#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostWoundComponent.generated.h"

class UGhostMoveSetDataAsset;

/** The defender owns the timer. A cleave can tear exactly the enemies it contacts. */
UCLASS()
class GHOST_API UGhostWoundComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostWoundComponent();
	int32 Stacks() const;
	float Remaining() const;
	void Mark(AActor* Attacker, uint32 Serial, UGhostMoveSetDataAsset* Set);
	void Clear();
	UPROPERTY(EditAnywhere,Category=Wounds) float Lifetime = 8.f;
protected:
	virtual void TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick) override;
private:
	TWeakObjectPtr<AActor> Source;
	uint32 Last = 0;
	int32 Layers = 0;
	double Until = 0.;
	UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> Surface;
};
