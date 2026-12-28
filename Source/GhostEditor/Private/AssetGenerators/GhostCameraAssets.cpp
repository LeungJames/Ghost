#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Nodes/Blends/SmoothBlendCameraNode.h"
#include "Nodes/Common/ArrayCameraNode.h"
#include "Nodes/Common/FieldOfViewCameraNode.h"
#include "Nodes/Common/OffsetCameraNode.h"
#include "Nodes/Shakes/EnvelopeShakeCameraNode.h"
#include "Nodes/Shakes/PerlinNoiseRotationShakeCameraNode.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace GhostCameraAssets
{
template<class TAsset, class TConfigure>
bool CreateAsset(const TCHAR* Name, TConfigure Configure)
{
	const FString PackageName = FString(TEXT("/Game/Combat/Camera/")) + Name;
	if (FPackageName::DoesPackageExist(PackageName))
	{
		// Leave hand-tuned assets intact when other combat content is regenerated.
		TAsset* Existing = LoadObject<TAsset>(nullptr, *(PackageName + TEXT(".") + Name));
		if (!Existing || !Existing->RootNode)
		{
			UE_LOG(LogTemp, Error, TEXT("Invalid existing camera asset %s"), *PackageName);
			return false;
		}
		return true;
	}

	UPackage* Package = CreatePackage(*PackageName);
	TAsset* Asset = NewObject<TAsset>(Package, FName(Name), RF_Public | RF_Standalone | RF_Transactional);
	if (!Configure(Asset) || Asset->BuildStatus == ECameraBuildStatus::WithErrors)
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to build camera asset %s"), *PackageName);
		return false;
	}
	FAssetRegistryModule::AssetCreated(Asset);
	Package->MarkPackageDirty();
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, Asset, *Filename, Args);
}

// Register the nodes with the graph editor too. Otherwise opening a generated rig can show an empty graph.
template<class TNode>
void Place(IObjectTreeGraphRootObject* Graph, FName GraphName, TNode* Node, int32 X, int32 Y)
{
	Graph->AddConnectableObject(GraphName, Node);
	static_cast<IObjectTreeGraphObject*>(Node)->OnGraphNodeMoved(GraphName, X, Y, false);
}

UCameraRigTransition* MakeTransition(UCameraRigAsset* Rig, float Duration, int32 Y)
{
	UCameraRigTransition* Transition = NewObject<UCameraRigTransition>(Rig, NAME_None, RF_Transactional);
	USmoothBlendCameraNode* Blend = NewObject<USmoothBlendCameraNode>(Rig, NAME_None, RF_Transactional);
	Blend->SetDefaultBlendTime(Duration);
	Transition->Blend = Blend;
	Place(Rig, UCameraRigAsset::TransitionsGraphName, Transition, 400, Y);
	Place(Rig, UCameraRigAsset::TransitionsGraphName, Blend, 800, Y);
	return Transition;
}

bool BuildRig(const TCHAR* Name, float Fov, double Pitch, float BlendIn, float BlendOut)
{
	return CreateAsset<UCameraRigAsset>(Name, [=](UCameraRigAsset* Rig)
	{
		UFieldOfViewCameraNode* Lens = NewObject<UFieldOfViewCameraNode>(Rig, NAME_None, RF_Transactional);
		Lens->FieldOfView.Value = Fov;
		const FName Graph = UCameraRigAsset::NodeTreeGraphName;
		if (Pitch != 0.0)
		{
			// Apply tilt in camera space and leave the collision-tested spring arm position untouched.
			UArrayCameraNode* Sequence = NewObject<UArrayCameraNode>(Rig, NAME_None, RF_Transactional);
			UOffsetCameraNode* Tilt = NewObject<UOffsetCameraNode>(Rig, NAME_None, RF_Transactional);
			Tilt->RotationOffset.Value = FRotator(Pitch, 0.0, 0.0);
			Sequence->Children.Add(Lens);
			Sequence->Children.Add(Tilt);
			Rig->RootNode = Sequence;
			Place(Rig, Graph, Sequence, 360, 0);
			Place(Rig, Graph, Lens, 720, -100);
			Place(Rig, Graph, Tilt, 720, 140);
		}
		else
		{
			Rig->RootNode = Lens;
			Place(Rig, Graph, Lens, 360, 0);
		}
		if (BlendIn > 0.f)
		{
			Rig->EnterTransitions.Add(MakeTransition(Rig, BlendIn, -120));
			Rig->ExitTransitions.Add(MakeTransition(Rig, BlendOut, 190));
		}
		Rig->BuildCameraRig();
		return true;
	});
}

struct FImpact
{
	float Seconds, Attack, Decay;
	float Yaw, Pitch, Roll;
	float YawHz, PitchHz, RollHz;
};

bool BuildImpact(const TCHAR* Name, FImpact Shape)
{
	return CreateAsset<UCameraShakeAsset>(Name, [Shape](UCameraShakeAsset* Shake)
	{
		// In UE 5.8 these two native nodes do not export StaticClass from GameplayCameras.
		UClass* EnvelopeClass = LoadClass<UShakeCameraNode>(nullptr, TEXT("/Script/GameplayCameras.EnvelopeShakeCameraNode"));
		UClass* NoiseClass = LoadClass<UShakeCameraNode>(nullptr, TEXT("/Script/GameplayCameras.PerlinNoiseRotationShakeCameraNode"));
		if (!EnvelopeClass || !NoiseClass) return false;
		auto* Envelope = static_cast<UEnvelopeShakeCameraNode*>(NewObject<UShakeCameraNode>(Shake, EnvelopeClass, NAME_None, RF_Transactional));
		auto* Noise = static_cast<UPerlinNoiseRotationShakeCameraNode*>(NewObject<UShakeCameraNode>(Shake, NoiseClass, NAME_None, RF_Transactional));
		Noise->Yaw.Amplitude = Shape.Yaw;
		Noise->Yaw.Frequency = Shape.YawHz;
		Noise->Pitch.Amplitude = Shape.Pitch;
		Noise->Pitch.Frequency = Shape.PitchHz;
		Noise->Roll.Amplitude = Shape.Roll;
		Noise->Roll.Frequency = Shape.RollHz;
		Envelope->EaseInTime.Value = Shape.Attack;
		Envelope->TotalTime.Value = Shape.Seconds;
		Envelope->EaseOutTime.Value = Shape.Decay;
		Envelope->Shake = Noise;
		Shake->RootNode = Envelope;
		Shake->bIsSingleInstance = true;
		Place(Shake, NAME_None, Envelope, 360, 0);
		Place(Shake, NAME_None, Noise, 760, 0);
		Shake->BuildCameraShake();
		return true;
	});
}
}

bool BuildGhostCameraAssets()
{
	using namespace GhostCameraAssets;
	return BuildRig(TEXT("CR_GhostFollow"), 90.f, 0.0, 0.f, 0.f)
		&& BuildRig(TEXT("CR_GhostHeavy"), 86.f, 0.0, 0.045f, 0.14f)
		&& BuildRig(TEXT("CR_GhostLaunch"), 94.f, 2.0, 0.08f, 0.22f)
		&& BuildRig(TEXT("CR_GhostFinish"), 83.f, 0.0, 0.065f, 0.21f)
		&& BuildRig(TEXT("CR_GhostSlam"), 87.f, -1.6, 0.045f, 0.18f)
		// Preserve the legacy reference for existing move sets. New contacts
		// select a separate editable envelope according to the resolved outcome.
		&& BuildImpact(TEXT("CS_GhostImpact"),    {.115f,.008f,.090f, .46f, .75f,.10f, 23.f,29.f,17.f})
		&& BuildImpact(TEXT("CS_GhostLight"),     {.095f,.004f,.080f, .58f, .69f,.16f, 31.f,26.f,23.f})
		&& BuildImpact(TEXT("CS_GhostHeavy"),     {.145f,.007f,.120f, .79f,1.53f,.38f, 18.f,24.f,13.f})
		&& BuildImpact(TEXT("CS_GhostBreak"),     {.175f,.004f,.143f,1.22f,1.95f,.86f, 23.f,30.f,16.f})
		&& BuildImpact(TEXT("CS_GhostExecution"), {.158f,.008f,.128f,1.40f,2.42f,1.26f,15.f,22.f,11.f});
}
