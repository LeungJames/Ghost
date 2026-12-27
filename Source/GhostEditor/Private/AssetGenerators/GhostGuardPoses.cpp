#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"
#include "HAL/IConsoleManager.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostBrace
{
static bool Install()
{
	struct FGuard { const TCHAR* Weapon; const TCHAR* Pose; int32 Frame; };
	const FGuard Rows[] = {
		{TEXT("Katana"),TEXT("Katana/Animations/08_Hit/08_Block/AS_Parry_R_Seq"),7},
		{TEXT("Gauntlet"),TEXT("AnimationPacks/MartialArtsFightGame/Animations/Volume2/Side_HighBlock"),6},
		{TEXT("Axe"),TEXT("AnimationPacks/Frank_RPG_2Handed/Animations/Frank_RPG_2Hand_Block_in_Place"),10},
		{TEXT("Mage"),TEXT("AnimationPacks/Witch_Animation_Set/Animations/skill11"),61},
		{TEXT("Orbit"),TEXT("AnimationPacks/Witch_Animation_Set/Animations/skill11"),66}
	};
	for (const auto& Row : Rows)
	{
		const FString Name = FString::Printf(TEXT("DA_%sMoveSet"),Row.Weapon);
		auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr,*(TEXT("/Game/Combat/Data/")+Name+TEXT(".")+Name));
		if (!Set) return false;
		if (Set->ParryPose) continue;
		const FString Path = FString(TEXT("/Game/"))+Row.Pose;
		auto* Pose = LoadObject<UAnimSequence>(nullptr,*(Path+TEXT(".")+FPaths::GetCleanFilename(Path)));
		const auto* Entry = Set->Find(Set->GroundLight);
		if (!Pose || !Entry || !Entry->Animation || Pose->GetSkeleton()!=Entry->Animation->GetSkeleton()) return false;
		Set->ParryPose = Pose;
		Set->ParryFrame = FMath::Min(Row.Frame,Pose->GetNumberOfSampledKeys()-1);
		if (!GhostCombatAssets::Save(Set)) return false;
	}
	return true;
}

static FAutoConsoleCommand Build(TEXT("Ghost.BuildGuardPoses"),TEXT("Set missing instant clash poses"),
	FConsoleCommandDelegate::CreateLambda([]{
		const bool bOK = Install();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildGuardPoses %s"),bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));
}
