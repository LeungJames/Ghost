#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostApproachComponent.generated.h"

class UGhostCombatComponent;
class UGhostMoveSetDataAsset;
class ACharacter;

// Combat owns the clock. A run-in ends before the actual move and its root motion start.
UCLASS()
class GHOST_API UGhostApproachComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	bool Begin(UGhostCombatComponent& Combat, UGhostMoveSetDataAsset& Set, FName Move, ACharacter* Broken = nullptr);
	void Advance(UGhostCombatComponent& Combat, float Delta);
	void Cancel(bool bRestoreGrip = true);
	static bool Enabled();
	bool Running() const { return !Entry.IsNone(); }
	float RushPulse() const;
	FVector RushFocus() const;
	static bool SafeStep(ACharacter& Pawn, FVector Delta, bool bCheckGround);
	/** Only a committed, grounded follow-up may spend a parry or break opening. */
	ACharacter* OpeningTarget(const UGhostCombatComponent& Combat, const UGhostMoveSetDataAsset& Set,
		FName Move, ACharacter* Candidate) const;
	void TrackOpening(UGhostCombatComponent& Combat);
	void Align(UGhostCombatComponent& Combat, float Delta);
	void Track(float Limit) { Correction = Limit; bFollowOpening = false; }
private:
	TWeakObjectPtr<ACharacter> Focus;
	TWeakObjectPtr<UGhostMoveSetDataAsset> Weapon;
	FName Entry;
	bool bLocked = false;
	bool bPursueBreak = false;
	bool bFollowOpening = false;
	uint32 FocusReset = 0;
	float Intensity = 0.f;
	float Elapsed = 0, Seconds = 0, Correction = 0, MaxTravel = 0;
};
