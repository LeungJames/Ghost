#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostBladeTrajectoryProfile.generated.h"

/** World distances in centimetres. The same curves drive the mesh and damage sweep. */
UCLASS(BlueprintType)
class GHOST_API UGhostBladeTrajectoryProfile final : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere) TObjectPtr<class UStaticMesh> Mesh;
	UPROPERTY(EditAnywhere) TObjectPtr<class UCurveFloat> Outbound;
	UPROPERTY(EditAnywhere) TObjectPtr<class UCurveFloat> Inbound;
	UPROPERTY(EditAnywhere) float Reach = 280.f;
	UPROPERTY(EditAnywhere) float DashReach = 450.f;
	UPROPERTY(EditAnywhere) float Behind = 70.f;
	UPROPERTY(EditAnywhere) float Spread = 66.f;
	UPROPERTY(EditAnywhere) float OrbitRadius = 74.f;
	UPROPERTY(EditAnywhere) float GuardRadius = 118.f;
	UPROPERTY(EditAnywhere) float HalfBlade = 36.f;
	UPROPERTY(EditAnywhere) float Roll = 62.f;
	UPROPERTY(EditAnywhere) float HoldSeconds = 2.5f;
	UPROPERTY(EditAnywhere) float Leash = 800.f;
};
