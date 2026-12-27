#pragma once

#include "CoreMinimal.h"
#include "Characters/GhostEnemyCharacter.h"
#include "GhostHordeFighter.generated.h"

class UAnimMontage;
class UAnimSequence;

/** Horde-specific loadout and appearance. The original gym boxer stays unchanged. */
UCLASS()
class GHOST_API AGhostHordeFighter : public AGhostEnemyCharacter
{
	GENERATED_BODY()
public:
	AGhostHordeFighter();
	virtual void BeginPlay() override;
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual FName SelectAttack(const APawn& Target, bool bPursuing) const override;
	virtual void AttackStarted(FName MoveID) override;
	virtual bool IsRanged() const { return false; }
	virtual void Tick(float Delta) override;
private:
	UFUNCTION() void AttackEnded(FName MoveID);
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> Gait;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> Clip;
	float DeadFor = 0.f;
};

UCLASS()
class GHOST_API AGhostRangedEnemyCharacter final : public AGhostHordeFighter
{
	GENERATED_BODY()
public:
	AGhostRangedEnemyCharacter();
	virtual bool IsRanged() const override { return true; }
	void ResetSight() { Observations.Reset(); }
	void Observe(const APawn& Player, double Now);
	FVector BoltAim(FVector From, FVector Fallback, float Speed) const;
private:
	struct FSighting
	{
		double At;
		FVector Point;
		FVector Velocity;
	};
	TArray<FSighting, TInlineAllocator<5>> Observations;
};
