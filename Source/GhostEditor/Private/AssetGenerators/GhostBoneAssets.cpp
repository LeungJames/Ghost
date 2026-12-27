#include "Animation/GhostBoneAnimInstance.h"
#include "Combat/Data/GhostEffects.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/Skeleton.h"
#include "AnimationGraphSchema.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_Root.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Factories/AnimBlueprintFactory.h"
#include "HAL/FileManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"

namespace GhostBoneAssets
{
static bool Save(UObject* Asset)
{
	UPackage* Package = Asset->GetOutermost();
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, Asset, *File, Args);
}

static UEdGraphPin* PosePin(UEdGraphNode* Node, EEdGraphPinDirection Direction)
{
	for (auto* Pin : Node->Pins)
		if (Pin->Direction == Direction && UAnimationGraphSchema::IsLocalSpacePosePin(Pin->PinType)) return Pin;
	return nullptr;
}

static bool BuildGraph()
{
	auto* Skeleton = LoadObject<USkeleton>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SK_Mannequin.SK_Mannequin"));
	if (!Skeleton) return false;
	const FString Path = TEXT("/Game/Combat/Animation/ABP_GhostBoneImpact");
	const FString Name = FPackageName::GetLongPackageAssetName(Path);
	if (FPackageName::DoesPackageExist(Path))
	{
		auto* Existing = LoadObject<UAnimBlueprint>(nullptr, *(Path + TEXT(".") + Name));
		return Existing && UGhostBoneAnimInstance::CanApply(Existing->GeneratedClass, Skeleton);
	}

	auto* Factory = NewObject<UAnimBlueprintFactory>();
	Factory->ParentClass = UGhostBoneAnimInstance::StaticClass();
	Factory->TargetSkeleton = Skeleton;
	auto* BP = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(UAnimBlueprint::StaticClass(),
		CreatePackage(*Path), FName(*Name), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	if (!BP) return false;
	for (UEdGraph* Graph : BP->FunctionGraphs)
	{
		if (Graph->GetFName() != TEXT("AnimGraph")) continue;
		TArray<UAnimGraphNode_Root*> Roots;
		Graph->GetNodesOfClass(Roots);
		if (Roots.Num() != 1) return false;
		FGraphNodeCreator<UAnimGraphNode_LinkedInputPose> Creator(*Graph);
		auto* Input = Creator.CreateNode(false);
		Input->NodePosX = Roots[0]->NodePosX - 360;
		Input->NodePosY = Roots[0]->NodePosY;
		Creator.Finalize();
		auto* Out = PosePin(Input, EGPD_Output);
		auto* In = PosePin(Roots[0], EGPD_Input);
		if (!Out || !In || !Graph->GetSchema()->TryCreateConnection(Out, In)) return false;
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
		FKismetEditorUtilities::CompileBlueprint(BP);
		if (BP->Status == BS_Error || !UGhostBoneAnimInstance::CanApply(BP->GeneratedClass, Skeleton)) return false;
		FAssetRegistryModule::AssetCreated(BP);
		return Save(BP);
	}
	return false;
}

static FGhostBoneImpactSettings Tune(float Degrees, float Recoil, float Seconds)
{
	FGhostBoneImpactSettings Settings;
	Settings.VictimDegrees = Degrees;
	Settings.RecoilDegrees = Recoil;
	Settings.Duration = Seconds;
	return Settings;
}

static bool Configure(const FString& Suffix, const FGhostBoneImpactSettings& Settings)
{
	const FString Name = TEXT("DA_Impact") + Suffix;
	auto* Profile = LoadObject<UGhostImpactProfile>(nullptr, *(TEXT("/Game/Combat/Data/") + Name + TEXT(".") + Name));
	if (!Profile) return false;
	if (Profile->bBoneImpactConfigured) return true;
	Profile->BoneImpact = Settings;
	auto& Moves = Profile->BoneImpactOverrides;
	if (Suffix == TEXT("Light"))
	{
		Moves.Add(TEXT("Katana.Ground.Light02"), Tune(7, 1.8f, .12f));
		Moves.Add(TEXT("Katana.Ground.Light03"), Tune(9, 2.2f, .135f));
		for (int32 I = 1; I <= 3; ++I)
			Moves.Add(FName(*FString::Printf(TEXT("Katana.Air.Light%02d"), I)), Tune(6, 1.5f, .10f));
	}
	else if (Suffix == TEXT("Heavy"))
	{
		Moves.Add(TEXT("Katana.Ground.Light04"), Tune(13, 3, .17f));
		Moves.Add(TEXT("Katana.Ground.Finisher"), Tune(13, 3, .17f));
	}
	Profile->bBoneImpactConfigured = true;
	return Save(Profile);
}
}

bool BuildGhostBoneAssets()
{
	using namespace GhostBoneAssets;
	if (!BuildGraph())
	{
		UE_LOG(LogTemp, Error, TEXT("Could not create or validate the Ghost bone post-process graph"));
		return false;
	}
	return Configure(TEXT("Light"), Tune(6, 1.5f, .11f))
		&& Configure(TEXT("Heavy"), Tune(16, 4, .20f))
		&& Configure(TEXT("Launch"), Tune(12, 2.8f, .16f))
		&& Configure(TEXT("Slam"), Tune(15, 3.5f, .19f))
		&& Configure(TEXT("Punch"), Tune(8, 0, .13f));
}
