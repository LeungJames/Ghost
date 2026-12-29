#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "GhostEquipmentComponent.generated.h"

class UGhostMoveSetDataAsset;
class UStaticMeshComponent;
class UProceduralMeshComponent;
class UPointLightComponent;
namespace GhostMorph { struct FState; }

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
	UGhostEquipmentComponent();
	UPROPERTY(EditDefaultsOnly, Category=Equipment) TObjectPtr<UGhostLoadoutDataAsset> Loadout;
	void Initialize(UGhostMoveSetDataAsset* InPrimary);
	void Cycle(int32 Direction = 1);
	int32 SlotIndex() const { return SelectedIndex; }
	int32 ReserveSlotIndex() const;
	/** Restore both fighters without queuing a wheel change or playing materialization FX. */
	void RestoreSelection(int32 ActiveSlot, int32 ReserveSlot);
	int32 SlotCount() const { return Slots.Num(); }
	const UGhostMoveSetDataAsset* Neighbor(int32 Direction) const;
	bool HasQueuedChange() const { return bQueuedChange; }
	float WheelAlpha() const;
	void SetFighter(UGhostMoveSetDataAsset* Alternate, UGhostLoadoutDataAsset* InLoadout);
	void ResetSelection();
	void Present(UGhostMoveSetDataAsset* Set);
	/** The visible grip can be temporary during a shot, handoff or execution. */
	const UGhostMoveSetDataAsset* PresentedSet() const { return Displayed.Get(); }
	UFUNCTION(BlueprintPure) UGhostMoveSetDataAsset* Selected() const;
	UGhostMoveSetDataAsset* Ranged() const;

protected:
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;

private:
	UPROPERTY(Transient) TArray<TObjectPtr<UGhostMoveSetDataAsset>> Slots;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> Displayed;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> Primary;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> Standby;
	UPROPERTY(Transient) TObjectPtr<UGhostLoadoutDataAsset> CurrentLoadout;
	UPROPERTY(Transient) TMap<TObjectPtr<UGhostMoveSetDataAsset>, int32> Choices;
	double WheelStart = -1.;
	int32 SelectedIndex = 0;
	bool bQueuedChange = false;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> MorphSurface;
	UPROPERTY(Transient) TObjectPtr<UPointLightComponent> MorphLight;
	TSharedPtr<GhostMorph::FState> Morph;
	void SaveOldGrip();
	void Reveal();
	void StopMorph();
	void DrawMorph(float Age);
};
