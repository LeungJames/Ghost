#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostBriarFXComponent.generated.h"

class UProceduralMeshComponent;
class UPointLightComponent;
namespace GhostBriarVisuals { struct FState; }

/** The ring follows the hand. Seeds and released spells stay in world space. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostBriarFXComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostBriarFXComponent();
	void ShowRing(bool bShow);
	void SetSeeds(const TArray<FVector>& Points);
	void Bind(FVector Center);
	void Bloom(FVector Center, float Radius);
	void RecallBloom(FVector Center);
	void Cast(FVector Target, bool bHeavy);
	void Reset();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Ring;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<UPointLightComponent> HeartLight;
	TSharedPtr<GhostBriarVisuals::FState> Visuals;
};
