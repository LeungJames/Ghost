#pragma once

#include "CoreMinimal.h"
#include "Characters/GhostEnemyCharacter.h"
#include "AI/GhostRivalBrain.h"
#include "GhostRivalCharacter.generated.h"

class UAnimMontage;
class UAnimSequence;
class UGhostRivalVisualComponent;
class UGhostGuardComponent;

/** Human duelist. Retains ordinary juggle, displacement and death behaviour. */
UCLASS()
class GHOST_API AGhostRivalCharacter final : public AGhostEnemyCharacter
{
	GENERATED_BODY()
public:
	AGhostRivalCharacter();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual FName SelectAttack(const APawn& Target, bool bPursuing) const override;
	virtual void AttackStarted(FName MoveID) override;
	virtual float AttackRecovery() const override { return Recovery; }
	virtual void ResetAI() override;
	virtual bool SampleCombatStance(FGhostGuardPose& Out) const override;
	UFUNCTION(BlueprintPure, Category=Combat) bool IsSecondPhase() const;
	bool IsDrawing() const;
	/** Consume a parried cut. Returns true if this contact broke the rival's stance. */
	bool Deflected(FName MoveID, int32 Window, ACharacter& Defender);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category=Combat) TObjectPtr<UGhostGuardComponent> Guard;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category=Combat) TObjectPtr<UGhostRivalVisualComponent> Visual;

private:
	void OnBlock(bool bLeft);
	UFUNCTION() void BeginAction(FName Move);
	UFUNCTION() void Struck(AActor* Other, float Damage);
	void Footwork();
	void UpdateGait();
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> Gait;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> GaitClip;
	int32 WalkSector = 0;
	bool bCloseStep = false;
	FVector SideAxis = FVector::ZeroVector;
	double LastOffset = 0.;
	FName Riposte;
	float RiposteFrame = 0.f;
	bool bPursueHit = false;
	float Recovery = 0.f;
	double PracticeGuardReady = 0.;
	FGhostRivalBrain Brain;
};
