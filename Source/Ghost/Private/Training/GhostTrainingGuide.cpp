#include "Training/GhostTrainingComponent.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostPartyProfile.h"
#include "Combat/GhostThreat.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"

FString UGhostTrainingComponent::Status() const
{
	if (!IsActive()) return {};
	static const TCHAR* Free[] = { TEXT("自由对决"), TEXT("木桩"), TEXT("持续架刀") };
	const FString Title = IsDrilling() ? Setup.Label : Free[FMath::Clamp(Applied.Mode,0,2)];
	const FString Mode = bShowing ? TEXT("示范") : Phase == EStage::Ready ?
		TEXT("准备") : Phase == EStage::Respond ? TEXT("反击") : Phase == EStage::Review ? TEXT("复盘") : TEXT("训练");
	const float Speed = bShowing ? FMath::Min(Applied.Speed + 1, 2)*.25f : (Applied.Speed + 1)*.25f;
	return FString::Printf(TEXT("%s  ·  %s     场中 %.0f cm    %.0f°    %.0f%%"), *Mode, *Title, Setup.Gap, Angle, Speed*100.f);
}

FString UGhostTrainingComponent::Statistics() const
{
	if (!IsDrilling()) return {};
	return bShowing ? TEXT("示范") : FString::Printf(TEXT("连续成功 %d"), Consecutive);
}

FString UGhostTrainingComponent::Hint() const
{
	if (!IsDrilling()) return {};
	if (Phase == EStage::Review || Phase == EStage::Respond) return Outcome;
	return bShowing || Applied.Hint==0 ? Setup.Cue : FString();
}
