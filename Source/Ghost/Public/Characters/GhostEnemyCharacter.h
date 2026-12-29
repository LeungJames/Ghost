#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GhostEnemyCharacter.generated.h"

class UGhostCombatComponent;
class UGhostHealthComponent;
class UGhostHitDetectionComponent;
class UAnimMontage;
class UAnimSequence;
struct FGhostGuardPose;
struct FGhostHitContext;

/** Shared enemy pawn. Fixed training drills may still play individual moves. */
UCLASS()
class GHOST_API AGhostEnemyCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AGhostEnemyCharacter();
	virtual void Tick(float DeltaSeconds) override;
	virtual bool SampleCombatStance(FGhostGuardPose& Out) const;

	UFUNCTION(BlueprintCallable, Category="Combat|AI")
	void SetPassive(bool bNewPassive);

	UFUNCTION(BlueprintPure, Category="Combat|AI")
	bool IsPassive() const { return bPassive; }

	UFUNCTION(BlueprintCallable, Category="Combat|AI")
	virtual void ResetAI();

	/** Called by both the StateTree condition and its task. Selection must be side-effect free. */
	virtual FName SelectAttack(const APawn& Target, bool bPursuing) const;
	virtual void AttackStarted(FName MoveID);
	virtual float AttackRecovery() const;
	/** Called after the last active frame has resolved, before recovery. */
	bool ContinueMeleeCombo();
	int32 MeleeComboStep() const { return MeleeStep; }

	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="1", Units="cm"))
	float PunchRange = 150.f;

	/** Maximum degrees per second before the first step or telegraph lock, whichever comes first. */
	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="0"))
	float WindupTurnRate = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="0", Units="cm"))
	float ChaseStopDistance = 115.f;

	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="0", Units="s"))
	float PunchCooldown = 1.5f;

	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="0", Units="s"))
	float MeleeComboCooldown = .65f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostHealthComponent> Health;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostCombatComponent> Combat;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostHitDetectionComponent> HitDetection;

protected:
	virtual void BeginPlay() override;
	virtual bool StartMeleeLink(const APawn& Target, TConstArrayView<FName> Choices);

private:
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> FootworkLoop;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> FootworkClip;
	int32 FootworkSector = 0;
	bool bRunningFootwork = false;
	void Disperse(const FGhostHitContext* Contact);
	UFUNCTION() void RestoreBody(float Current, float Maximum);
	bool bDispersed = false;
	void RestartBehavior();
	int32 MeleeStep = 0;
	bool bPreviousBlock = false;

	UPROPERTY(EditInstanceOnly, Category="Combat|AI")
	bool bPassive = false;
};
