#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostMoonFXComponent.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;
class UProceduralMeshComponent;
namespace GhostMoonVisuals { struct FState; }

/** Consumes world-space blade poses. Combat owns their movement, timing and collision. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostMoonFXComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostMoonFXComponent();
	void Update(const FTransform& Left, const FTransform& Right, bool bAttacking, bool bRecall, bool bExpiring);
	void Impact(FVector Point, bool bBurst);
	void Reset();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> HitSystem;
	UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> BurstSystem;
	TArray<TWeakObjectPtr<UNiagaraComponent>> Systems;
	TSharedPtr<GhostMoonVisuals::FState> Visuals;
	void Emit(FVector At, bool bBurst, float Density);
};
