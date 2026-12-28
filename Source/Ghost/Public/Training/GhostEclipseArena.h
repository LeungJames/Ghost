#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GhostEclipseArena.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class USceneCaptureComponent2D;
class UStaticMeshComponent;
struct FGhostHitContext;

/** Components belong to the map. Only the training surface responds to combat. */
UCLASS()
class GHOST_API AGhostEclipseArena : public AActor
{
	GENERATED_BODY()
public:
	AGhostEclipseArena();
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Mirror;
	UPROPERTY(VisibleAnywhere) TArray<TObjectPtr<UStaticMeshComponent>> Limits;
	UPROPERTY(VisibleAnywhere) TArray<TObjectPtr<UInstancedStaticMeshComponent>> Ruins;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UInstancedStaticMeshComponent> Embers;
	UPROPERTY(EditAnywhere, Category="Arena") float HalfExtent = 2400.f;
	/** Move ID -> maximum radius (cm) and duration (s). Only confirmed hits emit. */
	UPROPERTY(EditAnywhere, Category="Arena") TMap<FName,FVector2D> RippleSettings;

	virtual void BeginPlay() override;
	virtual void Tick(float Dt) override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;

private:
	struct FWave
	{
		FVector Center;
		float Radius, Duration;
		double Start;
		float Age = 0;
	};
	TArray<FWave> Waves;
	TWeakObjectPtr<APawn> Player;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Ground;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Barriers;
	UPROPERTY(Transient) TObjectPtr<USceneCaptureComponent2D> Reflection;
	void UpdateReflection();
	void TrackPlayer(APawn* Pawn);
	void AddWave(const FVector& Center, float Radius, float Duration);
	UFUNCTION() void ClearWaves();
	void Contact(const FGhostHitContext& Hit);
};
