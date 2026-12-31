#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostHandShape.generated.h"

/** Baked hand poses share vertex order and triangle winding for runtime interpolation. */
UCLASS()
class GHOST_API UGhostHandShape : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY() TArray<FVector3f> Open;
	UPROPERTY() TArray<FVector3f> Curl;
	UPROPERTY() TArray<FVector3f> Grip;
	UPROPERTY() TArray<int32> Indices;
};
