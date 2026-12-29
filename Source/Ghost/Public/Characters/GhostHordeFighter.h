#pragma once

#include "CoreMinimal.h"
#include "Characters/GhostEnemyCharacter.h"
#include "GhostHordeFighter.generated.h"

class UAnimMontage;
class UAnimSequence;

/** Horde-specific loadout, movement and shared attack scheduling. */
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
	void ReceiveBreakWave(const AGhostEnemyCharacter& Broken);
	void ReserveSlamImpact() { ClearRecoil(); SlamFrame = GFrameCounter; }
	bool IsRecoiling() const { return !Recoil.IsNearlyZero(); }
	void ClearRecoil();
	virtual void Tick(float Delta) override;
private:
	virtual bool StartMeleeLink(const APawn& Target, TConstArrayView<FName> Choices) override;
	void TickRecoil(float Delta);
	UFUNCTION() void AttackEnded(FName MoveID);
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> Gait;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> Clip;
	float DeadFor = 0.f;
	bool bLinking = false;
	uint64 WaveFrame = MAX_uint64;
	uint64 SlamFrame = MAX_uint64;
	FVector Recoil = FVector::ZeroVector;
	float RecoilAge = 0.f;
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
