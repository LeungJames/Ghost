#include "Combat/GhostPoiseComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"

UGhostPoiseComponent::UGhostPoiseComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UGhostPoiseComponent::BeginPlay()
{
	Super::BeginPlay();
	ResetPoise();
}

void UGhostPoiseComponent::ResetPoise()
{
	BreakTime = Delay = 0.f;
	Remaining = Maximum;
	SetComponentTickEnabled(false);
}

bool UGhostPoiseComponent::Apply(const FGhostHitWindow& Hit)
{
	const float Cost = Hit.PoiseDamage >= 0.f ? Hit.PoiseDamage : Hit.Damage * StandardDamageScale;
	if (IsBroken() || Cost <= 0.f) return false;
	Remaining = FMath::Max(0.f, Remaining - Cost);
	Delay = RegenDelay;
	SetComponentTickEnabled(true);
	if (Remaining > 0.f) return false;
	BreakTime = BreakSeconds;
	return true;
}

void UGhostPoiseComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (IsBroken())
	{
		BreakTime -= Delta;
		if (!IsBroken()) ResetPoise();
	}
	else if (Delay > 0.f) Delay -= Delta;
	else
	{
		Remaining += RegenPerSecond * Delta;
		if (Remaining >= Maximum) ResetPoise();
	}
}
