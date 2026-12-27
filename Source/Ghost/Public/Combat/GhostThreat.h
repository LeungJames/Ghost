#pragma once

#include "CoreMinimal.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"

/** Contact policy is shared by previews, crowd scheduling and the actual resolver. */
struct GHOST_API FGhostThreat
{
	static constexpr float InstantSeconds = .15f;
	static constexpr float WarningSeconds = .9f;
	static constexpr float GroupSeparation = .8f;
	static constexpr float GroupCooldown = 8.f;
	static constexpr float BossCooldown = 7.f;
	static constexpr int32 InstantGuard = -2;

	static bool IsSpecial(const FGhostMoveDefinition& Move);
	static bool IsSpecialAttack(const AActor* Actor);
	static bool CanClash(const FGhostHitWindow& Hit);
	static bool CanDodge(const FGhostHitWindow& Hit);
	static bool CanPress(const FGhostMoveDefinition* Move, float Frame);
	static bool IsInstant(double Age, double Facing);
	/** Next readable special window, excluding any preceding active swing. */
	static int32 Warning(const FGhostMoveDefinition& Move, float Frame, float& Progress);
	static FVector Landing(const class UGhostCombatComponent& Combat, const FGhostHitWindow& Hit);
};
