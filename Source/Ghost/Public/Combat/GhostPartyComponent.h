#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostPartyComponent.generated.h"

class AController;
class AGhostCharacter;
class APawn;
class UGhostCombatComponent;
class UGhostMoveSetDataAsset;
class UGhostPartyProfile;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;
class UPoseableMeshComponent;
class UStaticMeshComponent;
class USoundBase;
struct FGhostHitContext;
struct FMinimalViewInfo;

/** Pose and equipment snapshots have no gameplay collision, tick or independent animation. */
USTRUCT()
struct FGhostSwitchPose
{
	GENERATED_BODY()

	UPROPERTY(Transient) TObjectPtr<UPoseableMeshComponent> Body;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> Sources;
	void Capture(AGhostCharacter& Hero);
	void Follow(AGhostCharacter& Hero);
	void Paint(UMaterialInterface* Material);
	void Hide();
};

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostPartyComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostPartyComponent();
	UFUNCTION(BlueprintPure) bool IsMage() const { return bMage; }
	UFUNCTION(BlueprintPure) float Cooldown() const;
	UFUNCTION(BlueprintPure) bool IsSwitching() const;
	UFUNCTION(BlueprintPure) float AssistAge() const;
	UFUNCTION(BlueprintCallable) bool TrySwitch();
	UFUNCTION(BlueprintCallable) void ResetParty();
	void ModifyCamera(FMinimalViewInfo& View) const;
	/** Called by melee or bolt collision resolution, with the actual fraction of this frame. */
	bool TryAssist(UGhostCombatComponent& Enemy, const FGhostHitContext& Contact, bool bProjectile, float ContactTime);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	UPROPERTY(EditDefaultsOnly, Category=Party) TObjectPtr<UGhostPartyProfile> Profile;
	UPROPERTY(Transient) TObjectPtr<AGhostCharacter> Hero;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> Swordsman;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> OriginalSkin;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> MageSkin;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Echo;
	UPROPERTY(Transient) FGhostSwitchPose Outgoing;
	UPROPERTY(Transient) FGhostSwitchPose Incoming;
	TArray<TWeakObjectPtr<UNiagaraComponent>> Bursts;
	TArray<TWeakObjectPtr<class UAudioComponent>> Sounds;
	double SwitchedAt = -1000., ReadyAt = 0., AssistedAt = -1000.;
	bool bMage = false, bChanging = false, bArriving = false, bFading = false;
	FTransform Departed = FTransform::Identity;
	FVector Entrance = FVector::ZeroVector, Exit = FVector::ZeroVector;
	FVector Facing = FVector::ForwardVector;
	float Side = 1.f, EntrySeconds = .18f;
	float PredictArrival() const;

	void ReleaseMove();
	void SetFighter(bool bToMage);
	void ChooseSide();
	void BeginTransition();
	void EndArrival();
	void FinishTransition();
	void Burst(UNiagaraSystem* FX, USoundBase* Sound, FVector Point);
	UFUNCTION() void OnStarted(FName Move);
	UFUNCTION() void OnHurt(AActor* Source, float Damage);
	UFUNCTION() void OnControl(APawn* Pawn, AController* Old, AController* Next);
};
