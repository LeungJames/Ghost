#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/Data/GhostWarpSettings.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace GhostWarpAssets
{
UAnimSequence* CreateClip(const FGhostMoveDefinition& Move, int32 EndFrame)
{
	UAnimSequence* Source = Move.Animation;
	FString Name = Source->GetName();
	Name.RemoveFromEnd(TEXT("_Locked"));
	Name += TEXT("_Warp");
	const FString Path = TEXT("/Game/Combat/Animations/Warp/") + Name;
	if (FPackageName::DoesPackageExist(Path))
	{
		return LoadObject<UAnimSequence>(nullptr, *(Path + TEXT(".") + Name));
	}

	auto* Clip = DuplicateObject<UAnimSequence>(Source, CreatePackage(*Path), *Name);
	if (!Clip) return nullptr;
	Clip->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	const auto* Model = Clip->GetDataModel();
	const FName Root(TEXT("root"));
	if (!Model || Model == Source->GetDataModel() || !Model->IsValidBoneTrackName(Root)
		|| Model->GetFrameRate() != Source->GetSamplingFrameRate() || Model->GetNumberOfKeys() <= EndFrame)
	{
		UE_LOG(LogTemp, Error, TEXT("Cannot build a matching root track for %s"), *Source->GetPathName());
		return nullptr;
	}

	// Quinn's forward axis in this animation set is local +Y. Replace only the root track.
	// The original short bursts (up to 49 cm per frame) would otherwise survive skew warping.
	const int32 Keys = Model->GetNumberOfKeys();
	const FTransform First = Model->GetBoneTrackTransform(Root, FFrameNumber(0));
	TArray<FVector3f> Positions;
	TArray<FQuat4f> Rotations;
	TArray<FVector3f> Scales;
	Positions.Reserve(Keys);
	Rotations.Init(FQuat4f(First.GetRotation()), Keys);
	Scales.Init(FVector3f(First.GetScale3D()), Keys);
	const float BaseDistance = FMath::Max(1.f, Move.Distance);
	for (int32 Frame = 0; Frame < Keys; ++Frame)
	{
		const float Alpha = FMath::SmoothStep(float(Move.StartFrame), float(EndFrame), float(Frame));
		Positions.Add(FVector3f(First.GetTranslation()) + FVector3f(0.f, BaseDistance * Alpha, 0.f));
	}
	Clip->bEnableRootMotion = true;
	Clip->bForceRootLock = false;
	Clip->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
	IAnimationDataController& Controller = Clip->GetController();
	Controller.OpenBracket(FText::FromString(TEXT("Smooth strike root motion")), false);
	const bool bUpdated = Controller.SetBoneTrackKeys(Root, Positions, Rotations, Scales, false);
	Controller.CloseBracket(false);
	if (!bUpdated || !Model->GetBoneTrackTransform(Root, FFrameNumber(EndFrame)).GetLocation().Equals(
		FVector(Positions[EndFrame]), .1))
	{
		UE_LOG(LogTemp, Error, TEXT("Root track write failed for %s"), *Path);
		return nullptr;
	}
	Clip->PostEditChange();
	UPackage* Package = Clip->GetOutermost();
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	if (!UPackage::SavePackage(Package, Clip, *File, Args)) return nullptr;
	FAssetRegistryModule::AssetCreated(Clip);
	return Clip;
}

bool Configure(UGhostMoveSetDataAsset* Set)
{
	if (!Set) return false;
	struct FStrike
	{
		const TCHAR* ID;
		int32 EndFrame;
		float MaxDistance;
	};
	static const FStrike Strikes[] = {
		{ TEXT("Katana.Ground.Light01"), 11, 200.f },
		{ TEXT("Katana.Ground.Light02"),  7, 100.f },
		{ TEXT("Katana.Ground.Light03"),  9, 110.f },
		{ TEXT("Katana.Ground.Light04"), 14, 140.f },
		{ TEXT("Katana.Ground.Heavy"), 69, 220.f },
		{ TEXT("Katana.Ground.Finisher"),  7, 120.f },
		{ TEXT("Katana.Ground.Launcher"), 10, 120.f }
	};
	for (const FStrike& Strike : Strikes)
	{
		auto* Move = Set->Moves.FindByPredicate([&](const FGhostMoveDefinition& M) { return M.ID == Strike.ID; });
		if (Move && (!Move->Warp.Source.IsNull() || Move->Warp.Animation)) continue;
		if (!Move || !Move->Animation || Strike.EndFrame <= Move->StartFrame || Strike.EndFrame > Move->EndFrame)
		{
			UE_LOG(LogTemp, Error, TEXT("Missing or incompatible ground strike %s"), Strike.ID);
			return false;
		}
		// Do not overwrite an artist's tuned warp or silently reconnect it after a pose swap.
		FGhostWarpSettings Settings;
		Settings.bEnabled = true;
		Settings.Source = Move->Animation.Get();
		Settings.Animation = CreateClip(*Move, Strike.EndFrame);
		Settings.EndFrame = Strike.EndFrame;
		Settings.MaxDistance = Strike.MaxDistance;
		Settings.MissDistance = FMath::Clamp(Move->Distance, 0.f, Strike.MaxDistance);
		if (!Settings.IsValidFor(*Move))
		{
			UE_LOG(LogTemp, Error, TEXT("Invalid generated warp clip for %s"), Strike.ID);
			return false;
		}
		Move->Warp = Settings;
	}
	return true;
}
}
