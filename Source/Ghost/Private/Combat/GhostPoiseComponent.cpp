#include "Combat/GhostPoiseComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostCombatComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"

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
	Deadline = Limit = 0.;
	BreakTime = Delay = 0.f;
	Remaining = Maximum;
	SetComponentTickEnabled(false);
}

void UGhostPoiseComponent::ConfigureMelee()
{
	bMelee = true;
	Maximum = 30.f;
	BreakSeconds = 1.5f;
	BreakMove = TEXT("Enemy.PoiseBreak");
	ResetPoise();
}

float UGhostPoiseComponent::TimeLeft() const
{
	if (!bMelee) return BreakTime;
	return Deadline > 0. ? FMath::Max(0.f, float(Deadline - GetWorld()->GetTimeSeconds())) : 0.f;
}

void UGhostPoiseComponent::RefreshPressure()
{
	// Check the absolute deadline here too. A hit may arrive before this component ticks.
	if (bMelee && IsBroken())
		Deadline = FMath::Min(Limit, FMath::Max(Deadline, GetWorld()->GetTimeSeconds() + RefreshSeconds));
}

bool UGhostPoiseComponent::Apply(const FGhostHitWindow& Hit)
{
	const float Cost = Hit.PoiseDamage >= 0.f ? Hit.PoiseDamage : Hit.Damage * StandardDamageScale;
	if (Deadline > 0. || IsBroken() || Cost <= 0.f) return false;
	Remaining = FMath::Max(0.f, Remaining - Cost);
	Delay = RegenDelay;
	SetComponentTickEnabled(true);
	if (Remaining > 0.f) return false;
	if (bMelee)
	{
		const double Now = GetWorld()->GetTimeSeconds();
		Limit = Now + FMath::Max(.1f,PressureLimit);
		Deadline = FMath::Min(Limit,Now + BreakSeconds);
	}
	else BreakTime = BreakSeconds;
	return true;
}

void UGhostPoiseComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (Deadline > 0.)
	{
		if (IsBroken()) return;
		// Never restart the meter mid-juggle or while a previously committed reaction ends.
		const auto* Enemy = Cast<ACharacter>(GetOwner());
		if (Enemy && Enemy->GetCharacterMovement()->IsFalling()) return;
		if (const auto* Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>(); Combat && Combat->IsBusy()) return;
		ResetPoise();
		return;
	}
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
