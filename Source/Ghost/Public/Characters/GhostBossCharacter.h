#pragma once

#include "CoreMinimal.h"
#include "Characters/GhostEnemyCharacter.h"
#include "GhostBossCharacter.generated.h"

class UGhostPoiseComponent;

UCLASS()
class GHOST_API AGhostBossCharacter : public AGhostEnemyCharacter
{
	GENERATED_BODY()

public:
	AGhostBossCharacter();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual FName SelectAttack(const APawn& Target, bool bPursuing) const override;
	virtual void AttackStarted(FName MoveID) override;
	virtual float AttackRecovery() const override;
	virtual void ResetAI() override;

	UFUNCTION(BlueprintPure, Category="Combat|AI")
	bool IsSecondPhase() const;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostPoiseComponent> Poise;

private:
	// Updated by sight samples only. The StateTree is free to query selection repeatedly.
	struct FObservation
	{
		TWeakObjectPtr<APawn> Target;
		double AirborneSince = -1.;
		double LandingAt = -1.;
		FVector LandingPoint = FVector::ZeroVector;
		FVector DodgeStart = FVector::ZeroVector;
		double DodgeSeenAt = -1.;
		int32 DodgeSide = 0;
		bool bDodging = false;
		bool bCountedDodge = false;
		bool bRepeatedDodge = false;
	};
	FObservation Seen;
	double NextLookAt = 0.;

	TMap<FName, double> LastAttackTimes;
	double SpecialReadyAt = 0.;
	FName LastAttack;
	int32 AttackCount = 0;
	float Recovery = 0.f;
};
