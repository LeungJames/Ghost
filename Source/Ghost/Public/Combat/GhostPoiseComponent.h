#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostPoiseComponent.generated.h"

struct FGhostHitWindow;

/** The victim owns its opening. Bosses retain their original fixed break timer. */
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
	UPROPERTY(EditAnywhere, Category="Poise|Pressure") float PressureLimit = 5.f;
	UPROPERTY(EditAnywhere, Category="Poise|Pressure") float RefreshSeconds = .9f;
	UPROPERTY(EditAnywhere, Category="Poise|Pressure") float ClashCost = 3.f;
	UPROPERTY(EditAnywhere, Category="Poise|Pressure") float ParryCost = 8.f;
	UPROPERTY(EditAnywhere, Category="Poise|Pressure") float RecoveryBonus = 3.f;

	UFUNCTION(BlueprintPure) float GetRatio() const { return Remaining / FMath::Max(1.f, Maximum); }
	UFUNCTION(BlueprintPure) bool IsBroken() const { return TimeLeft() > 0.f; }
	void ConfigureMelee();
	float TimeLeft() const;
	bool IsRecovering() const { return bMelee && Deadline > 0. && !IsBroken(); }
	void RefreshPressure();
	/** True only on the edge into stagger. */
	bool Apply(const FGhostHitWindow& Hit);
	void ResetPoise();

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	bool bMelee = false;
	double Deadline = 0., Limit = 0.;
	float Remaining = 0.f;
	float BreakTime = 0.f;
	float Delay = 0.f;
};
