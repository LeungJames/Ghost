#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostGrappleComponent.generated.h"

class ACharacter;
class UGhostCombatComponent;

UCLASS()
class GHOST_API UGhostGrappleComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	bool TryLaunch();
	void Advance(UGhostCombatComponent& Combat, float Delta);
	void Cancel();
	void Reset();
	void Land() { bAirSpent = false; }
	bool Pulling() const { return Duration > 0.f; }
	bool AirSpent() const { return bAirSpent; }
	float Cooldown() const;
	UPROPERTY(EditDefaultsOnly,Category=Chain) float Range = 1600.f;
	UPROPERTY(EditDefaultsOnly,Category=Chain) float GroundDelay = 1.2f;
	UPROPERTY(EditDefaultsOnly,Category=Chain) float Resistance = 2.f;
private:
	void Draw(ACharacter& Hero, ACharacter& Other);
	UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> Surface;
	TWeakObjectPtr<ACharacter> Target;
	TMap<TWeakObjectPtr<ACharacter>,double> ImmuneUntil;
	float Duration = 0.f, Elapsed = 0.f, Stop = 120.f;
	double Ready = 0.;
	bool bAirSpent = false, bPullSelf = false, bCaught = false;
};
