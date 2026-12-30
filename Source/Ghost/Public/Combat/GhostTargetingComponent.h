#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostTargetingComponent.generated.h"

class ACharacter;
class USpringArmComponent;

/** A player lock owns the camera only while active. Soft targeting never moves it. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostTargetingComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostTargetingComponent();

	UFUNCTION(BlueprintCallable) void ToggleLock();
	UFUNCTION(BlueprintCallable) void CycleTarget(int32 Direction);
	UFUNCTION(BlueprintCallable) void ResetLock();
	void FocusCounter(ACharacter* Enemy);
	FRotator MovementRotation() const;
	UFUNCTION(BlueprintPure) ACharacter* GetLockedTarget() const;
	ACharacter* SelectTarget(FVector Direction, bool bRanged, ACharacter* Previous, float OverrideRange = 0.f) const;

	static FVector AimPoint(const ACharacter& Fighter);
	static constexpr float ShotRange = 2400.f;

protected:
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	void Acquire(ACharacter* Target);
	UPROPERTY(EditDefaultsOnly, Category=Targeting, meta=(ClampMin="1", Units="cm"))
	float MeleeRange = 450.f;
	UPROPERTY(EditDefaultsOnly, Category=Targeting, meta=(ClampMin="1", ClampMax="2400", Units="cm"))
	float LockRange = 2000.f;
	UPROPERTY(EditDefaultsOnly, Category=Targeting, meta=(ClampMin="0", Units="s"))
	float OcclusionGrace = .35f;

	TWeakObjectPtr<ACharacter> Locked;
	TWeakObjectPtr<USpringArmComponent> Boom;
	float RestLength = 0.f;
	FVector RestOffset = FVector::ZeroVector;
	float OccludedFor = 0.f;
	float OrbitSide = 1.f;
};
