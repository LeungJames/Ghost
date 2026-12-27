#pragma once

#include "CoreMinimal.h"

class ACharacter;
struct FGhostHitWindow;
struct FGhostHitContext;

/** A shot is consumed at its animation marker even on a miss. The caller owns hit resolution. */
struct GHOST_API FGhostRangedAttack
{
	static bool Fire(ACharacter* Owner, ACharacter* Target, const FGhostHitWindow& Hit,
		FName MoveID, int32 HitIndex, FGhostHitContext& Out);
};
