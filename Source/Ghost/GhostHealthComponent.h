#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostHealthComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FGhostHealthChanged, float, Current, float, Maximum);

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostHealthComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Health, meta=(ClampMin="1"))
	float MaxHealth = 100;

	UPROPERTY(Transient, BlueprintReadOnly, Category=Health)
	float Health = 100;

	UPROPERTY(BlueprintAssignable)
	FGhostHealthChanged OnHealthChanged;

	UFUNCTION(BlueprintPure)
	bool IsDead() const { return Health <= 0; }

	UFUNCTION(BlueprintCallable)
	void ResetHealth() { Health = MaxHealth; OnHealthChanged.Broadcast(Health, MaxHealth); }

	void TakeHit(float Damage)
	{
		Health = FMath::Clamp(Health - Damage, 0.f, MaxHealth);
		OnHealthChanged.Broadcast(Health, MaxHealth);
	}

protected:
	virtual void BeginPlay() override { Super::BeginPlay(); ResetHealth(); }
};
