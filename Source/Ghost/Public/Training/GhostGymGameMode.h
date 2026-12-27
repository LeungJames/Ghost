#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GhostGymGameMode.generated.h"

class ACharacter;
class AGhostEnemyCharacter;
class UGhostHordeDirector;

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
	bool UseTrainingEnemy(TSubclassOf<AGhostEnemyCharacter> Type);
	AGhostEnemyCharacter* GetEnemy() const;
	const TArray<TObjectPtr<AGhostEnemyCharacter>>& GetEnemies() const { return Enemies; }
	int32 AliveCount() const;
	int32 GetWave() const { return Wave; }
	bool IsHorde() const { return Director != nullptr; }
	bool BetweenWaves() const { return bIntermission; }
	bool IsPassive() const;
	void SetExecuting(bool bValue);
	bool bExecuting = false;
	UPROPERTY(VisibleAnywhere, Category=Combat) TObjectPtr<UGhostHordeDirector> Director;
	virtual float GetHalfExtent() const { return 1600.f; }
	virtual bool IsEclipse() const { return false; }
	FSimpleMulticastDelegate OnGymReset;

private:
	UPROPERTY(Transient) TArray<TObjectPtr<AGhostEnemyCharacter>> Enemies;
	UPROPERTY(Transient) TSubclassOf<AGhostEnemyCharacter> OriginalOpponent;
	FTransform OriginalStart;
	FTransform PlayerStartTransform = FTransform::Identity;
	TArray<FTransform> StartingPositions;
	FTimerHandle ResetTimer, ProtectionTimer;
	FRotator OpeningView = FRotator(-13,-48,0);
	int32 Wave = 1;
	bool bIntermission = false;

	void FinishRound();
	void Restore(ACharacter* Fighter, const FTransform& Start);
	void RegisterFighter(AGhostEnemyCharacter& Fighter);
	void Reinforce();

	UFUNCTION()
	void OnFighterHealthChanged(float Current, float Maximum);
};

/** Alternate arena presentation. The original practice map keeps its own HUD and materials. */
UCLASS()
class GHOST_API AGhostEclipseGameMode : public AGhostGymGameMode
{
	GENERATED_BODY()

public:
	AGhostEclipseGameMode();
	virtual void SetPlayerDefaults(APawn* PlayerPawn) override;
	virtual float GetHalfExtent() const override { return 2400.f; }
	virtual bool IsEclipse() const override { return true; }
};

/** Enables team tactics only in the separate two-wave training arena. */
UCLASS()
class GHOST_API AGhostHordeGameMode final : public AGhostEclipseGameMode
{
	GENERATED_BODY()
public:
	AGhostHordeGameMode();
};
