#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostGrappleComponent.generated.h"

class ACharacter;
class UAnimMontage;
class UAnimSequence;
class UGhostCombatComponent;
struct FGhostGrappleVisuals;

UCLASS()
class GHOST_API UGhostGrappleComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostGrappleComponent();
	bool TryLaunch();
	void Advance(UGhostCombatComponent& Combat, float Delta);
	void Cancel();
	void Reset();
	void Land() { bAirSpent = false; AirTarget.Reset(); }
	bool IsAnchor(const ACharacter* Enemy) const { return Enemy && AirTarget.Get() == Enemy; }
	bool CanBufferAttack() const { return Pulling() && bCaught && Duration - Elapsed <= .16f; }
	bool Pulling() const { return Duration > 0.f; }
	bool AirSpent() const { return bAirSpent; }
	float Cooldown() const;
	UPROPERTY(EditDefaultsOnly,Category=Chain) float Range = 1600.f;
	UPROPERTY(EditDefaultsOnly,Category=Chain) float GroundDelay = 1.2f;
	UPROPERTY(EditDefaultsOnly,Category=Chain) float Resistance = 2.f;
private:
	UPROPERTY(EditDefaultsOnly, Category=Chain) TObjectPtr<UAnimSequence> CastAndReel;
	UPROPERTY(EditDefaultsOnly, Category=Chain) TObjectPtr<UAnimSequence> Vault;
	UPROPERTY(EditDefaultsOnly, Category=Chain) TObjectPtr<UAnimSequence> DragReaction;
	TWeakObjectPtr<UAnimMontage> HeroPose, DragPose;
	TWeakObjectPtr<ACharacter> AirTarget;
	FVector Departure = FVector::ZeroVector;
	void EndTether();
	void Draw(ACharacter& Hero, ACharacter& Other);
	void ClearVisuals();
	TSharedPtr<FGhostGrappleVisuals> Visuals;
	UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<class UPointLightComponent> HookLight;
	TWeakObjectPtr<ACharacter> Target;
	TMap<TWeakObjectPtr<ACharacter>,double> ImmuneUntil;
	float StowWeight = 0.f;
	float Duration = 0.f, Elapsed = 0.f, Stop = 120.f;
	double Ready = 0.;
	bool bAirSpent = false, bPullSelf = false, bCaught = false;
};
