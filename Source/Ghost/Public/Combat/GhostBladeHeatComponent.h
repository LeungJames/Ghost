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

UCLASS()
class GHOST_API UGhostBladeHeatComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostBladeHeatComponent();
	int32 Cells() const { return Energy; }
	int32 ActiveLevel() const { return Level; }
	float Pulse() const;
	static int32 Award(float ErrorSeconds);
	void Ignite();
	void Reset();
	void Open(const FGhostMoveDefinition& Move, bool bCarry);
	void Advance(UGhostCombatComponent& Combat);
	void Close();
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
		int32 Heat;
		bool bFull;
		double Start;
	};
	bool Draw(const UGhostCombatComponent& Combat);
	TArray<FAfterglow> Afterglows;
	UPROPERTY(Transient) TArray<FGhostWave> Waves;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<UPointLightComponent> Radiance;
	int32 Energy = 0, Level = 0;
	bool bAttempted = false, bSpent = false;
	double IgnitedAt = -2.;
	uint64 PressFrame = MAX_uint64;
};
