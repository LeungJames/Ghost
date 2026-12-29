#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostSparringComponent.generated.h"

class AGhostEnemyCharacter;
struct FGhostGuardPose;
struct FGhostHitWindow;

/** A boxer's visible cover and his involuntary grounded response to an uppercut.
 * Both share the melee poise meter. Only deliberate cover can stop damage. */
UCLASS()
class GHOST_API UGhostSparringComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostSparringComponent();
	void Reset();
	void AfterVolley();
	void TookHit(const FGhostHitWindow& Hit, AActor* Attacker);
	bool IsBracing() const;
	bool IsCovering() const;
	bool IsResistingLift() const;
	bool CanCatch(const ACharacter& Attacker, const FGhostHitWindow& Hit) const;
	void CatchBlow(const ACharacter& Attacker, bool bHeavy);
	bool Sample(FGhostGuardPose& Pose) const;

private:
	virtual void BeginPlay() override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
	bool Grounded() const;
	UPROPERTY(Transient) TObjectPtr<AGhostEnemyCharacter> Boxer;
	UPROPERTY() TObjectPtr<class UAnimSequence> Cover;
	double AttemptUntil = -1.;
	double Start = -1.;
	double Ready = 0.;
	double ImpactAt = -1.;
	float Load = 0.f;
	bool bLift = false;
	FVector Away = FVector::ZeroVector;
};
