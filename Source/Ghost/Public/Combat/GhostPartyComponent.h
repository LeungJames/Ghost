#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Feedback/GhostWindEcho.h"
#include "GhostPartyComponent.generated.h"

class AController;
class AGhostCharacter;
class APawn;
class UGhostCombatComponent;
class UGhostMoveSetDataAsset;
class UGhostPartyProfile;
class UMaterialInterface;
class UNiagaraComponent;
class UNiagaraSystem;
class USoundBase;
struct FGhostHitContext;
struct FMinimalViewInfo;

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostPartyComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostPartyComponent();
	UFUNCTION(BlueprintPure) bool IsMage() const { return bMage; }
	UFUNCTION(BlueprintPure) float Cooldown() const;
	UFUNCTION(BlueprintPure) bool IsSwitching() const;
	bool IsHandingOff() const { return bChanging; }
	UFUNCTION(BlueprintPure) float AssistAge() const;
	UFUNCTION(BlueprintCallable) bool TrySwitch();
	UFUNCTION(BlueprintCallable) void ResetParty();
	void ModifyCamera(FMinimalViewInfo& View) const;
	/** Called by melee or bolt collision resolution, with the actual fraction of this frame. */
	bool TryAssist(UGhostCombatComponent& Enemy, const FGhostHitContext& Contact, bool bProjectile, float ContactTime,
		bool bSwordWave = false);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	friend class UGhostTrainingComponent;
	UPROPERTY(EditDefaultsOnly, Category=Party) TObjectPtr<UGhostPartyProfile> Profile;
	UPROPERTY(Transient) TObjectPtr<AGhostCharacter> Hero;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> Swordsman;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> OriginalSkin;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> MageSkin;
	UPROPERTY(Transient) FGhostWindEcho Outgoing;
	UPROPERTY(Transient) FGhostSwitchPose Incoming;
	TArray<TWeakObjectPtr<UNiagaraComponent>> Bursts;
	TArray<TWeakObjectPtr<class UAudioComponent>> Sounds;
	double SwitchedAt = -1000., ReadyAt = 0., AssistedAt = -1000.;
	bool bMage = false, bChanging = false, bArriving = false;
	FVector Entrance = FVector::ZeroVector, Exit = FVector::ZeroVector;
	FVector Facing = FVector::ForwardVector;
	float Side = 1.f, EntrySeconds = .18f;
	float PredictArrival() const;

	FVector RetreatDirection = FVector::ZeroVector;
	float RetreatDistance = 0.f, RetreatAge = 0.f;
	void StartRetreat(FVector Away, float Range);
	void StopRetreat();
	UFUNCTION() void AdvanceRetreat(float DeltaSeconds, FVector OldLocation, FVector OldVelocity);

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
