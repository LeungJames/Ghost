#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostCommandInputComponent.generated.h"

/** Edges in movement-input space. Camera and lock-on only affect the resulting world direction. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostCommandInputComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	void Record(FVector2D Axis, double Now, const FGhostCommandTiming& Timing);
	EGhostTechnique Consume(double Now, const FGhostCommandTiming& Timing);
	void ResetHistory();

private:
	int8 Held = 0;
	int8 Previous = 0;
	double LastPress = 0.;
	EGhostTechnique Gesture = EGhostTechnique::Normal;
};
