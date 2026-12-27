#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostMoonFXComponent.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;
class UProceduralMeshComponent;
class UPointLightComponent;
class ACharacter;
struct FGhostMoveDefinition;
namespace GhostMoonVisuals { struct FState; }

/** Consumes world-space blade poses. Combat owns their movement, timing and collision. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostMoonFXComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostMoonFXComponent();
	void Update(const FTransform& Left, const FTransform& Right, bool bAttacking, bool bRecall, bool bExpiring);
	void Windup(const FGhostMoveDefinition* Move, ACharacter* Target, uint32 Serial, float Frame);
	void Impact(FVector Point, bool bBurst, FVector Along, bool bHeavy);
	void EndPaths();
	void Reset();
#if !UE_BUILD_SHIPPING
	/** Presentation-only replay. Never requests an attack, writes a mark or changes the game clock. */
	void ReviewRift(FVector Center);
#endif

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<UPointLightComponent> RiftLight;
	UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> HitSystem;
	UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> BurstSystem;
	TArray<TWeakObjectPtr<UNiagaraComponent>> Systems;
	TSharedPtr<GhostMoonVisuals::FState> Visuals;
	void Emit(FVector At, bool bBurst, float Density);
};
