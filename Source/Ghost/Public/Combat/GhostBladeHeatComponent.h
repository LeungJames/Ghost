#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostBladeHeatComponent.generated.h"

class UGhostCombatComponent;
class UProceduralMeshComponent;
class UPointLightComponent;

USTRUCT()
struct FGhostWave
{
	GENERATED_BODY()
	UPROPERTY() FGhostHitWindow Payload;
	FVector Pos = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
	FName ID;
	uint32 Serial = 0;
	float Travel = 0, Width = 0, Remaining = 0;
	TSet<TWeakObjectPtr<AActor>> Victims;
	bool bHit = false;
};

/** Owns the katana's charge and travelling sword waves. Keep the original
 * component type so character Blueprints retain their inherited subobject. */
UCLASS()
class GHOST_API UGhostBladeHeatComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostBladeHeatComponent();
	void Reset();
	void BeginCharge();
	void Fire(UGhostCombatComponent& Combat, const FGhostHitWindow& Hit);
protected:
	virtual void TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick) override;
private:
	// Once a wave stops, only this presentation snapshot survives. No payload
	// or victim list is retained during the last beat of the wing stroke.
	struct FAfterglow
	{
		FVector At, Direction;
		float Travel, Width;
		bool bFull;
		double Start;
	};
	bool Draw(const UGhostCombatComponent& Combat);
	TArray<FAfterglow> Afterglows;
	UPROPERTY(Transient) TArray<FGhostWave> Waves;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<UPointLightComponent> Radiance;
};
