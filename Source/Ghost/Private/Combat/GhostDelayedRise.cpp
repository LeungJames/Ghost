#include "Combat/GhostCombatComponent.h"

#include "Characters/GhostCharacter.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace GhostRise
{
	constexpr double Window = .600;
	constexpr double Hold = .110;
}

void UGhostCombatComponent::OfferDelayedRise(UGhostCombatComponent& Victim)
{
	if (!Character->IsA<AGhostCharacter>() || !Movement->IsMovingOnGround() || IsStunned() ||
		!Victim.Movement->IsFalling() || Victim.Movement->Velocity.Z <= 0. || Victim.Health->IsDead() ||
		Victim.ResistsControl() || UGhostExecutionComponent::Protected(Victim.Character)) return;
	// A radial launch can report several contacts. Prefer the original aim
	// over the iteration order, and never transfer a hard lock to a bystander.
	if (auto* Lock = Targeting ? Targeting->GetLockedTarget() : nullptr; Lock && Lock != Victim.Character) return;
	if (DelayedRise.Victim.IsValid() && Target.Get() != Victim.Character) return;
	DelayedRise = {};
	DelayedRise.Victim = &Victim;
	DelayedRise.VictimReset = Victim.ResetSerial;
}

bool UGhostCombatComponent::CanDelayRise() const
{
	const auto* Victim = DelayedRise.Victim.Get();
	if (!Victim || Victim->ResetSerial != DelayedRise.VictimReset || !Victim->Movement->IsFalling() ||
		Victim->Health->IsDead() || Victim->ResistsControl() || UGhostExecutionComponent::Protected(Victim->Character) ||
		!Movement->IsMovingOnGround() || IsStunned() || UGhostExecutionComponent::Occupied(Character)) return false;
	if (const auto* Lock = Targeting ? Targeting->GetLockedTarget() : nullptr; Lock && Lock != Victim->Character) return false;
	// Test the edge, not the end of the hold. A press at 500 ms is still legal.
	return DelayedRise.PressedAt >= 0. || DelayedRise.OpenedAt < 0. ||
		GetWorld()->GetTimeSeconds() - DelayedRise.OpenedAt <= GhostRise::Window + UE_KINDA_SMALL_NUMBER;
}

bool UGhostCombatComponent::BufferDelayedRise()
{
	if (!CanDelayRise() || CastChecked<AGhostCharacter>(Character)->GetRawMoveMagnitude() > .25f) return false;
	if (!bLaunchDown)
	{
		++LaunchPress;
		bLaunchDown = true;
		bChase = false;
		DelayedRise.PressedAt = GetWorld()->GetAudioTimeSeconds();
		TraceInput(TEXT("rise-hold"), EGhostCommand::Launch);
	}
	// A short second tap is intentionally spent here, not sent to the opener.
	return true;
}

void UGhostCombatComponent::ReleaseLaunch()
{
	bLaunchDown = false;
	DelayedRise.PressedAt = -1.;
}

void UGhostCombatComponent::AdvanceRise(float Delta)
{
	if (RiseCorrectionLeft > 0.f)
	{
		AlignDelayedRise(Delta);
		return;
	}
	const bool bImmediate = bChase && Active && (bStandaloneLaunch ?
		bLaunchDown && MovePress == LaunchPress : bHeavyDown && MovePress == HeavyPress);
	bChase = false;
	if (!bImmediate)
	{
		if (!CanDelayRise())
		{
			DelayedRise = {};
			return;
		}
		// This clock starts at thaw; a physical second press can already be
		// accumulating hold time during local hit stop.
		if (DelayedRise.OpenedAt < 0.) DelayedRise.OpenedAt = GetWorld()->GetTimeSeconds();
		if (DelayedRise.PressedAt < 0.) return;
		if (CastChecked<AGhostCharacter>(Character)->GetRawMoveMagnitude() > .25f)
		{
			DelayedRise.PressedAt = -1.;
			return;
		}
		if (GetWorld()->GetAudioTimeSeconds() - DelayedRise.PressedAt + UE_SMALL_NUMBER < GhostRise::Hold) return;
	}

	auto* Victim = bImmediate && Target.IsValid() ? Target->FindComponentByClass<UGhostCombatComponent>() : DelayedRise.Victim.Get();
	auto* Set = bImmediate ? ActiveSet.Get() : SelectedSet();
	const auto* Launcher = bImmediate ? Active : Set ? Set->Find(Set->Launcher) : nullptr;
	const auto* Rise = Launcher && Set ? Set->Find(Launcher->FollowUp) : nullptr;
	DelayedRise = {};
	if (!Victim || Victim->Health->IsDead() || !Victim->Movement->IsFalling() ||
		!Rise || Rise->Action != EGhostAction::Rise || !Rise->bAir) return;

	const FVector From = Character->GetActorLocation();
	const FVector To = Victim->Character->GetActorLocation();
	const double Speed = Victim->Movement->Velocity.Z;
	float Seconds = 0.f;
	if (!bImmediate)
	{
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostDelayedRise), false, Character);
		Query.AddIgnoredActor(Victim->Character);
		if (GetWorld()->LineTraceTestByChannel(From, To, ECC_Visibility, Query)) return;
		// Estimate the apex crossing, then close the actual residual every
		// physics step. A late takeoff can intercept a descending axe rebound.
		const double Lead = .18;
		const double Height = To.Z - From.Z + Speed * Lead + .5 * Victim->Movement->GetGravityZ() * Lead * Lead;
		if (Height <= 0.) return;
		Seconds = FMath::Clamp(.09f + float(Height) * .00038f, .14f, .23f);
		Pending = {};
		CancelWeaponChange();
	}

	// Natural recovery clears soft aim. A hitless Rise has no aim pass of
	// its own, so restore the confirmed fighter before committing the pose.
	Target = Victim->Character;
	const auto Launched = Target;
	const uint32 Before = ResetSerial;
	const FVector Previous = Movement->Velocity;
	Movement->SetMovementMode(MOVE_Falling);
	Movement->Velocity = FVector(0., 0., bImmediate ? Speed : FMath::Max(100., Speed));
	if (!StartMove(Set, Rise->ID))
	{
		if (ResetSerial == Before && !IsStunned())
		{
			Movement->SetMovementMode(MOVE_Walking);
			Movement->Velocity = Previous;
		}
		return;
	}
	if (!Active || Active->Action != EGhostAction::Rise || !Launched.IsValid() || Target != Launched) return;
	ChasedVictim = Victim;
	ChasedReset = Victim->ResetSerial;
	RiseCorrectionLeft = Seconds;
	if (!bImmediate)
	{
		// The authored caster takeoff includes a 465 cm dash whose final
		// velocity clamp also kills upward momentum. Remove the pending step
		// before physics runs. Only the swept intercept owns a delayed rise.
		StopStep();
		if (Approach) Approach->Track(0.f);
	}
}

void UGhostCombatComponent::AlignDelayedRise(float Delta)
{
	auto* Victim = ChasedVictim.Get();
	if (!Victim || Victim->ResetSerial != ChasedReset || !Victim->Movement->IsFalling() ||
		!Movement->IsFalling() || Victim->Health->IsDead() || UGhostExecutionComponent::Protected(Victim->Character) ||
		!Active || Active->Action != EGhostAction::Rise || Target.Get() != Victim->Character)
	{
		RiseCorrectionLeft = 0.f;
		ChasedVictim.Reset();
		return;
	}
	if (Delta <= 0.f) return;
	// CharacterMovement already integrated gravity. Sweep only the missing
	// offset, easing into the target's own vertical velocity without hovering.
	const FVector Gap = Victim->Character->GetActorLocation() - Character->GetActorLocation();
	const double Fraction = 1. - FMath::Square(FMath::Max(0.f, 1.f - Delta / RiseCorrectionLeft));
	FVector Step = FVector::UpVector * (Gap.Z * Fraction);
	if (ActiveSet->ChaseGap >= 0.f)
	{
		const double Reach = Character->GetSimpleCollisionRadius() + Victim->Character->GetSimpleCollisionRadius() + ActiveSet->ChaseGap;
		const double Travel = FMath::Clamp((Gap.Size2D() - Reach) * Fraction, 0., 1550. * Delta);
		Step += Gap.GetSafeNormal2D() * Travel;
	}
	if (!UGhostApproachComponent::SafeStep(*Character, Step, false))
	{
		RiseCorrectionLeft = 0.f;
		ChasedVictim.Reset();
		Movement->Velocity.Z = FMath::Min(0., Movement->Velocity.Z);
		return;
	}
	Movement->Velocity.Z = Victim->Movement->Velocity.Z;
	RiseCorrectionLeft = FMath::Max(0.f, RiseCorrectionLeft - Delta);
}
