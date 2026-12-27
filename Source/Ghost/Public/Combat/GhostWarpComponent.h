#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimEnums.h"
#include "MotionWarpingComponent.h"
#include "GhostWarpComponent.generated.h"

class ACharacter;
class UAnimInstance;
class UAnimMontage;
struct FGhostMoveDefinition;

/** Runs the character adapter only for ground attacks with matching root-motion clips. */
UCLASS()
class GHOST_API UGhostWarpComponent : public UMotionWarpingComponent
{
	GENERATED_BODY()

public:
	/** Returns nullptr before moving the character if the caller should use its regular clip and dash. */
	UAnimMontage* TryPlay(const FGhostMoveDefinition& Move, ACharacter* Target, FVector Direction);
	void Stop();
	void CancelApproach();
	float GetTravelDistance() const { return TravelDistance; }
	float GetDistanceMoved() const;
	FVector GetAimDirection() const { return AimDirection; }

protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	UFUNCTION()
	void UpdateTarget(UMotionWarpingComponent* Component);

	void SetDestination(ACharacter& Fighter, float Remaining);

	TWeakObjectPtr<UAnimInstance> Instance;
	TWeakObjectPtr<UAnimMontage> AttackMontage;
	TWeakObjectPtr<ACharacter> Focus;
	ERootMotionMode::Type PreviousMode = ERootMotionMode::IgnoreRootMotion;
	FVector Origin = FVector::ZeroVector;
	FVector AimDirection = FVector::ZeroVector;
	float TravelDistance = 0.f;
	float MaxDistance = 0.f;
	float StandOff = 0.f;
	float LockTime = 0.f;
};
