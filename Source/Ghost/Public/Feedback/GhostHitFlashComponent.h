#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostHitFlashComponent.generated.h"

struct FGhostResolvedHit;
class UProceduralMeshComponent;
struct FGhostWound;

UCLASS(ClassGroup=Combat)
class UGhostHitFlashComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostHitFlashComponent();
	void Flash(const FGhostResolvedHit& Hit, float Opacity = 1.f);
	void ClearExecution();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	UFUNCTION() void Restore();
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Overlay;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Ink;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Glow;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Prism;
	UPROPERTY(Transient) TMap<TObjectPtr<UMeshComponent>,TObjectPtr<UMaterialInterface>> Saved;
	TSharedPtr<FGhostWound> Wound;
	void Paint(double Now);
};
