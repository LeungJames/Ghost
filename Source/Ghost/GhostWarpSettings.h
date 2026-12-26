#pragma once

#include "CoreMinimal.h"
#include "GhostWarpSettings.generated.h"

class UAnimSequence;
struct FGhostMoveDefinition;

/** A ground strike's alternate root-motion clip and horizontal movement budget, in cm. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostWarpSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Warp)
	bool bEnabled = false;

	/** The pose source used to generate Animation. Changing the move's clip bypasses the old warp. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Warp)
	TSoftObjectPtr<UAnimSequence> Source;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Warp)
	TObjectPtr<UAnimSequence> Animation;

	/** Absolute source frame at which the root has finished moving. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Warp, meta=(ClampMin="1"))
	int32 EndFrame = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Warp, meta=(ClampMin="0"))
	float MaxDistance = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Warp, meta=(ClampMin="0"))
	float StandOff = 110.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Warp, meta=(ClampMin="0"))
	float MissDistance = 0.f;

	bool IsValidFor(const FGhostMoveDefinition& Move) const;
};
