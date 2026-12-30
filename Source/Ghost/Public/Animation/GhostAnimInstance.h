#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "GhostAnimInstance.generated.h"

class UAnimMontage;
class UAnimSequence;
struct FGhostGuardPose;

/** Cosmetic weight transfer, in world space. Never drives capsule movement. */
struct FGhostTravelBalance
{
	FVector Lean = FVector::ZeroVector;
	FVector Shift = FVector::ZeroVector;
	float Twist = 0.f;
};

UENUM(BlueprintType)
enum class EGhostLocomotionState : uint8
{
	Idle, Start, Loop, Stop, Turn, JumpStart, Airborne, Land, Pivot
};

/** The graph supplies the idle pose. Movement clips blend over it on DefaultSlot. */
UCLASS(Blueprintable)
class GHOST_API UGhostAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	UGhostAnimInstance(const FObjectInitializer& ObjectInitializer);

	/** Hard references on the animation blueprint, keyed by sequence asset name. */
	UPROPERTY(EditDefaultsOnly, Category="Katana")
	TMap<FName, TObjectPtr<UAnimSequence>> MotionClips;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Katana")
	EGhostLocomotionState LocomotionState = EGhostLocomotionState::Idle;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Katana")
	FName ActiveClip = TEXT("AS_Idle_Seq");

	UPROPERTY(Transient, BlueprintReadOnly, Category="Katana")
	float GroundSpeed = 0.f;

	/** Degrees relative to the character, positive to the right. */
	UPROPERTY(Transient, BlueprintReadOnly, Category="Katana")
	float MovementAngle = 0.f;

	UPROPERTY(Transient, BlueprintReadOnly, Category="Katana")
	bool bWalking = false;

	virtual void NativeInitializeAnimation() override;
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	bool SampleRunCarry(FGhostGuardPose& Out) const;
	const FGhostTravelBalance& TravelBalance() const { return Balance; }
	static UAnimSequence* GuardWalk(int32 Sector);

private:
	/** Guard clips use the same directional keys as the unarmed walk graph. */
	UPROPERTY() TMap<FName, TObjectPtr<UAnimSequence>> GuardClips;
	UPROPERTY() TObjectPtr<UAnimSequence> DodgeToRun;
	bool bBladeGuard = false;
	void PlayClip(EGhostLocomotionState State, FName Clip, float Duration = 0.f, float Phase = 0.f);
	void ReturnToIdle();
	bool IsEnding() const;

	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> ActiveMontage;

	UPROPERTY(Transient) TObjectPtr<UAnimSequence> EquippedLoop;
	void PlayEquippedLoop(UAnimSequence* Clip, float Phase = 0.f);
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> ForwardCarry;
	float CarryPhase() const;
	float PhaseOffset = 0.f;
	float CarryRelease = 0.f;
	float LastCarryPhase = 0.f;
	int32 TravelSector = 0;
	float LastTurnAngle = 0.f;
	bool bLandingInMotion = false;
	bool bAirStrikeRecovery = false;
	bool bFastGait = false;
	bool bFromDodge = false;
	bool bPlantCarry = false;
	float Bank = 0.f;
	FVector LastVelocity = FVector::ZeroVector;
	FGhostTravelBalance Balance;
	void UpdateBalance(const FVector& Velocity, const FVector& Input, float Delta, bool bSprint);
};
