#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostPoiseComponent.generated.h"

struct FGhostHitWindow;

/** Optional super armor. The combat component retains ownership of montage and damage events. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostPoiseComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostPoiseComponent();
	UPROPERTY(EditAnywhere, Category=Poise, meta=(ClampMin="1")) float Maximum = 100.f;
	UPROPERTY(EditAnywhere, Category=Poise, meta=(ClampMin="0")) float StandardDamageScale = .38f;
	UPROPERTY(EditAnywhere, Category=Poise, meta=(ClampMin="0", Units="s")) float RegenDelay = 4.f;
	UPROPERTY(EditAnywhere, Category=Poise, meta=(ClampMin="0")) float RegenPerSecond = 6.f;
	UPROPERTY(EditAnywhere, Category=Poise, meta=(ClampMin=".1", Units="s")) float BreakSeconds = 3.f;
	UPROPERTY(EditAnywhere, Category=Poise) FName BreakMove = TEXT("Boss.Stagger");

	UFUNCTION(BlueprintPure) float GetRatio() const { return Remaining / FMath::Max(1.f, Maximum); }
	UFUNCTION(BlueprintPure) bool IsBroken() const { return BreakTime > 0.f; }
	/** True only on the edge into stagger. Damage during the opening cannot extend it. */
	bool Apply(const FGhostHitWindow& Hit);
	void ResetPoise();

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	float Remaining = 0.f;
	float BreakTime = 0.f;
	float Delay = 0.f;
};
