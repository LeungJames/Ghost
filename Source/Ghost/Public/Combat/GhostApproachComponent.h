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
	void Align(UGhostCombatComponent& Combat, float Delta);
	void Track(float Limit) { Correction = Limit; }
private:
	TWeakObjectPtr<ACharacter> Focus;
	TWeakObjectPtr<UGhostMoveSetDataAsset> Weapon;
	FName Entry;
	bool bLocked = false;
	bool bPursueBreak = false;
	uint32 BreakReset = 0;
	float Intensity = 0.f;
	float Elapsed = 0, Seconds = 0, Correction = 0, MaxTravel = 0;
};
