#pragma once

#include "CoreMinimal.h"
#include "GhostWindEcho.generated.h"

class AGhostCharacter;
class USceneComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPoseableMeshComponent;
class UProceduralMeshComponent;
class UStaticMeshComponent;

/** Pose and equipment snapshots have no gameplay collision or independent animation. */
USTRUCT()
struct FGhostSwitchPose
{
	GENERATED_BODY()

	UPROPERTY(Transient) TObjectPtr<UPoseableMeshComponent> Body;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> Sources;
	void Capture(AGhostCharacter& Hero, USceneComponent* WorldRoot = nullptr);
	void Follow(AGhostCharacter& Hero);
	void Paint(UMaterialInterface* Material);
	void Hide();
};

/** One frozen pose, one world-space erosion front and one reusable debris mesh. */
USTRUCT()
struct FGhostWindEcho
{
	GENERATED_BODY()

	UPROPERTY(Transient) FGhostSwitchPose Pose;
	void Prepare(AGhostCharacter& Hero);
	void Start(AGhostCharacter& Hero, bool bMage, FVector Direction, const FLinearColor* Tint = nullptr);
	void Sample(AGhostCharacter& Hero, float Progress);
	void Clear();

private:
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Skin;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	struct FChip
	{
		FVector Start, Drift;
		float Detach, Weight, Size, Phase;
	};
	TArray<FChip> Chips;
	FVector Wind = FVector::RightVector;
	FLinearColor Hue = FLinearColor::White;
	bool bPainted = false;
};
