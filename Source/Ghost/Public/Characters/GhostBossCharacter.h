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
	virtual FName SelectAttack(const APawn& Target, bool bPursuing) const override;
	virtual void AttackStarted(FName MoveID) override;
	virtual float AttackRecovery() const override;
	virtual void ResetAI() override;

	UFUNCTION(BlueprintPure, Category="Combat|AI")
	bool IsSecondPhase() const;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostPoiseComponent> Poise;

private:
	TMap<FName, double> LastAttackTimes;
	double SpecialReadyAt = 0.;
	FName LastAttack;
	int32 AttackCount = 0;
	float Recovery = 0.f;
};
