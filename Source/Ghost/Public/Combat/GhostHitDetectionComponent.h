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
	void MarkEvaded(int32 HitIndex, AActor* Victim);

	// Sample even outside the active frames to preserve the arc entering the window.
	void Sample(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move, float From, float To, ACharacter* Aim,
		TFunctionRef<bool(const FGhostHitContext&, const FGhostHitWindow&)> OnHit);

private:
	TMap<int32, TSet<TWeakObjectPtr<AActor>>> Victims;
	TMap<FName, FTransform> Previous;
	TSet<int32> Fired;
};
