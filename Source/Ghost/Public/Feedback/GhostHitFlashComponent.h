#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostHitFlashComponent.generated.h"

struct FGhostResolvedHit;
class UGhostCombatComponent;
class UGhostImpactProfile;

UCLASS(ClassGroup=Combat)
class UGhostHitFlashComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostHitFlashComponent();
	void Flash(const FGhostResolvedHit& Hit, const UGhostImpactProfile& Profile, UMaterialInterface* Silhouette);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	UFUNCTION() void Restore();
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Overlay;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Base;
	UPROPERTY(Transient) TMap<TObjectPtr<UMeshComponent>,TObjectPtr<UMaterialInterface>> Saved;
	FLinearColor Tint;
	float Duration = 0.f, Peak = 0.f;
	double Started = 0.;
	void Paint(float Age);
};
