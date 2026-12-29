#pragma once

#include "CoreMinimal.h"
#include "Characters/GhostEnemyCharacter.h"
#include "AI/GhostRivalBrain.h"
#include "GhostRivalCharacter.generated.h"

class UAnimMontage;
class UAnimSequence;
class UGhostRivalVisualComponent;
class UGhostGuardComponent;
struct FGhostMoveDefinition;
struct FGhostResolvedHit;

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
	/** The preselected ending of an Eclipse or Tempest string, including passive drills. */
	FName PendingFinisher() const;
	/** Consume a parried cut. Returns true if this contact broke the rival's stance. */
	bool Deflected(FName MoveID, int32 Window, ACharacter& Defender);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category=Combat) TObjectPtr<UGhostGuardComponent> Guard;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category=Combat) TObjectPtr<UGhostRivalVisualComponent> Visual;

private:
	void OnBlock(bool bLeft);
	void OnHitResolved(const FGhostResolvedHit& Hit);
	UFUNCTION() void BeginAction(FName Move);
	void Footwork();
	void PrepareEscape(FName Move);
	void AdvanceEscape(const ACharacter& Player,float Frame);
	void AdvanceString(const FGhostMoveDefinition& Move,const ACharacter& Player,float Frame);
	void AdvanceFinisher(const FGhostMoveDefinition& Move,const ACharacter& Player,float Frame);
	void UpdateGait();
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> Gait;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> GaitClip;
	int32 WalkSector = 0;
	bool bCloseStep = false;
	FVector SideAxis = FVector::ZeroVector;
	double LastOffset = 0.;
	// A group step owns one immutable line. It ends before the next dodge
	// prediction interval and cannot track a late sidestep or roll.
	struct FGroupStep
	{
		int32 Group = INDEX_NONE;
		FVector Translation = FVector::ZeroVector;
		double Turn = 0.;
		double Progress = 0.;
	};
	FGroupStep Step;
	FName Ending;
	FName Reply;
	FVector EscapeTravel = FVector::ZeroVector;
	float LastMotionFrame = 0.f;
	FName Riposte;
	float RiposteFrame = 0.f;
	bool bPursueHit = false;
	float Recovery = 0.f;
	double PracticeGuardReady = 0.;
	FGhostRivalBrain Brain;
};
