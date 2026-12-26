#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostMoveSetDataAsset.h"
#include "GhostHitDetectionComponent.generated.h"

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostHitDetectionComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	void ResetTrace();
	// Sample even outside the active frames to preserve the arc entering the window.
	void Sample(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move, float From, float To,
		TFunctionRef<bool(const FGhostHitContext&, const FGhostHitWindow&)> OnHit);

private:
	TMap<int32, TSet<TWeakObjectPtr<AActor>>> Victims;
	FTransform Previous;
	bool bHasPrevious = false;
};
