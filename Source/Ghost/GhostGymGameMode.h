#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GhostGymGameMode.generated.h"

class AGhostEnemyCharacter;

/** Single-player practice rules, enabled only by the combat gym map. */
UCLASS()
class GHOST_API AGhostGymGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AGhostGymGameMode();
	virtual void BeginPlay() override;
	virtual void SetPlayerDefaults(APawn* PlayerPawn) override;

	void ToggleEnemy();
	void ResetGym();
	AGhostEnemyCharacter* GetEnemy() const;
	virtual float GetHalfExtent() const { return 1600.f; }
	virtual bool IsEclipse() const { return false; }
	FSimpleMulticastDelegate OnGymReset;

private:
	TWeakObjectPtr<AGhostEnemyCharacter> Enemy;
	FTransform PlayerStartTransform = FTransform::Identity;
	FTransform EnemyStartTransform = FTransform::Identity;
	FTimerHandle ResetTimer;

	UFUNCTION()
	void OnFighterHealthChanged(float Current, float Maximum);
};
