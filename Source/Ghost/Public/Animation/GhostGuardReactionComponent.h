#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostGuardReactionComponent.generated.h"

class UAnimSequence;
class UGhostCombatComponent;
class UGhostGuardComponent;
struct FGhostGuardResult;

/** Game-thread snapshot consumed by the existing post-process AnimBP. */
struct FGhostGuardPose
{
	const UAnimSequence* Stance = nullptr;
	float StanceTime = 0.f;
	float StanceWeight = 0.f;
	const UAnimSequence* Clip = nullptr;
	FVector Away = FVector::ZeroVector;
	float ClipTime = 0.f;
	float ClipWeight = 0.f;
	float Lean = 0.f;
	float Twist = 0.f;
	float Arm = 0.f;
	float Wrist = 0.f;
	float Drop = 0.f;
	float Step = 0.f;
	float StepPhase = 0.f;
	bool bPlantRearFoot = false;
};

/** Cosmetic layer only. Guard owns the stance, collision, displacement and stun. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostGuardReactionComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostGuardReactionComponent();
	bool Sample(FGhostGuardPose& Out);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;

private:
	UPROPERTY(Transient) TObjectPtr<UGhostGuardComponent> Guard;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(EditDefaultsOnly, Category=Guard) TObjectPtr<UAnimSequence> BladeHit;
	UPROPERTY(EditDefaultsOnly, Category=Guard) TObjectPtr<UAnimSequence> BladeBreak;
	UPROPERTY(EditDefaultsOnly, Category=Guard) TObjectPtr<UAnimSequence> FistBreak;
	UPROPERTY(EditDefaultsOnly, Category=Guard) TObjectPtr<UAnimSequence> AxeBlock;
	FGhostGuardPose Pose;
	double RaisedAt = 0.;
	uint32 RaisedSerial = 0;
	double Start = 0.;
	float Duration = 0.f;
	uint32 Serial = 0;
	bool bBreak = false;
	bool bParry = false;
	bool SampleImpact(FGhostGuardPose& Out);
	void OnImpact(const FGhostGuardResult& Result);
	UFUNCTION() void OnHit(AActor* Attacker, float Damage);
};
