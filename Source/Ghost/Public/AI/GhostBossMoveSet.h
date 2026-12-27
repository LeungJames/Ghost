#pragma once

#include "CoreMinimal.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostBossMoveSet.generated.h"

class UAnimInstance;

/** Distances are horizontal capsule center distances. Cooldowns start on attack commitment. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostBossAttack
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName MoveID;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="cm")) float MinRange = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="1", Units="cm")) float MaxRange = 300.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s")) float Cooldown = 3.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s")) float Recovery = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bSecondPhaseOnly = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bFirstPhaseOnly = false;
};

UCLASS(BlueprintType)
class GHOST_API UGhostBossMoveSet : public UGhostMoveSetDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Locomotion) TSubclassOf<UAnimInstance> AnimClass;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(TitleProperty="MoveID")) TArray<FGhostBossAttack> Attacks;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(ClampMin="0", ClampMax="1")) float SecondPhaseAt = .5f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(ClampMin="0")) float SecondPhaseRecoveryScale = .75f;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif
};
