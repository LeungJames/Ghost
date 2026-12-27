#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostHitDetectionComponent.generated.h"

class ACharacter;

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostHitDetectionComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	// A grip change breaks the sweep but leaves this attack's resolved targets intact.
	void ResetTrace();
	void ResetAttack();
	bool WouldHit(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move,
		int32 HitIndex, float CurrentFrame, const ACharacter& Defender) const;
	// A confirmed hit, perfect dodge or clash consumes just this window against this actor.
	void MarkResolved(int32 HitIndex, AActor* Victim);
	bool HasResolved(int32 HitIndex, AActor* Victim) const;

	// Collect only. Damage can cancel a move and invalidate its trace while sampling.
	// The callback receives the fraction of the current tick and the unprojected contact point.
	void Sample(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move, float From, float To, ACharacter* Aim,
		TFunctionRef<void(const FGhostHitContext&, float, FVector)> Collect);

private:
	TMap<int32, TSet<TWeakObjectPtr<AActor>>> Victims;
	FTransform PreviousRoot;
	TMap<FName, FTransform> Previous;
	TSet<int32> Fired;
};
