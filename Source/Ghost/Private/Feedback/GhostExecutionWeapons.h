#pragma once

#include "Combat/GhostExecutionProfile.h"
#include "GhostWeaponVisuals.h"

class ACharacter;
class UGhostMoveSetDataAsset;
struct FGhostHitWindow;

namespace GhostJudgment
{
const UGhostMoveSetDataAsset* VisibleWeapon(const ACharacter& Hero);
const FGhostHitWindow* Barrel(const ACharacter& Hero, bool bLeft);
FLinearColor WeaponTint(EGhostExecutionWeapon Weapon);
void PoseBlades(ACharacter& Hero, const FGhostExecutionScene& Shot, float Frame, FVector Contact);

/** Stateless, sampled from the same frame as the paired animation. No move or projectile dispatch. */
struct FWeaponView
{
	const GhostWeaponVisuals::FView& View;
	const FGhostExecutionScene& Shot;
	const ACharacter& Hero;
	const ACharacter& Victim;
	float Frame;
	FVector Chest, Floor, KillPoint;

	void Draw() const;
	void Rounds() const;
	void Vines() const;
	void Thorns() const;
	void Pulse(FVector Where, float Age, float Size, FLinearColor Hue) const;
};
}
