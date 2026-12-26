#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GhostEnemyCharacter.generated.h"

class UGhostCombatComponent;
class UGhostHealthComponent;
class UGhostHitDetectionComponent;

/** Both the sparring partner and the passive practice target use this pawn. */
UCLASS()
class GHOST_API AGhostEnemyCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AGhostEnemyCharacter();

	UFUNCTION(BlueprintCallable, Category="Combat|AI")
	void SetPassive(bool bNewPassive);

	UFUNCTION(BlueprintPure, Category="Combat|AI")
	bool IsPassive() const { return bPassive; }

	UFUNCTION(BlueprintCallable, Category="Combat|AI")
	void ResetAI();

	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="1", Units="cm"))
	float PunchRange = 150.f;

	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="0", Units="cm"))
	float ChaseStopDistance = 115.f;

	UPROPERTY(EditDefaultsOnly, Category="Combat|AI", meta=(ClampMin="0", Units="s"))
	float PunchCooldown = 1.5f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostHealthComponent> Health;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostCombatComponent> Combat;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat")
	TObjectPtr<UGhostHitDetectionComponent> HitDetection;

private:
	UPROPERTY(EditInstanceOnly, Category="Combat|AI")
	bool bPassive = false;
};
