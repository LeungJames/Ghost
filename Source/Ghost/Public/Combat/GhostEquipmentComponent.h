#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "GhostEquipmentComponent.generated.h"

class UGhostMoveSetDataAsset;
class UStaticMeshComponent;

UCLASS(BlueprintType)
class GHOST_API UGhostLoadoutDataAsset : public UDataAsset
{
	GENERATED_BODY()
public:
	/** The combat component's default MoveSet always occupies the first slot. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TArray<TObjectPtr<UGhostMoveSetDataAsset>> AdditionalMelee;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UGhostMoveSetDataAsset> Ranged;
};

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostEquipmentComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, Category=Equipment) TObjectPtr<UGhostLoadoutDataAsset> Loadout;
	void Initialize(UGhostMoveSetDataAsset* InPrimary);
	void Cycle();
	void SetFighter(UGhostMoveSetDataAsset* Alternate, UGhostLoadoutDataAsset* InLoadout);
	void ResetSelection();
	void Present(UGhostMoveSetDataAsset* Set);
	UFUNCTION(BlueprintPure) UGhostMoveSetDataAsset* Selected() const;
	UGhostMoveSetDataAsset* Ranged() const;

private:
	UPROPERTY(Transient) TArray<TObjectPtr<UGhostMoveSetDataAsset>> Slots;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> Displayed;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> Primary;
	UPROPERTY(Transient) TObjectPtr<UGhostLoadoutDataAsset> CurrentLoadout;
	UPROPERTY(Transient) TMap<TObjectPtr<UGhostMoveSetDataAsset>, int32> Choices;
	int32 SelectedIndex = 0;
};
