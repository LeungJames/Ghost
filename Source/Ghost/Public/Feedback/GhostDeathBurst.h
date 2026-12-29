#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GhostDeathBurst.generated.h"

class AGhostEnemyCharacter;
class UProceduralMeshComponent;
struct FGhostHitContext;

/** Detached world-space debris. A single pair of mesh sections serves all simultaneous kills. */
UCLASS()
class GHOST_API UGhostDeathBurst final : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	void Prepare(const FVector& At);
	void Emit(const AGhostEnemyCharacter& Enemy, const FGhostHitContext* Contact);
	void Cancel(const AGhostEnemyCharacter& Enemy);
	virtual void Deinitialize() override;

private:
	struct FGrain
	{
		FVector Start, Velocity;
		float Size, Phase, Life;
		bool bEmber, bSmoke;
	};
	struct FBurst
	{
		TWeakObjectPtr<const AGhostEnemyCharacter> Victim;
		TArray<FGrain> Grains;
		double ReleaseAt;
		uint64 Frame;
		FVector Pivot;
		FVector Outward = FVector::ZeroVector;
	};
	TArray<FBurst> Bursts;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	FDelegateHandle AfterTick;
	void Draw(UWorld* World, ELevelTick TickType, float Delta);
	void Stop();
};
