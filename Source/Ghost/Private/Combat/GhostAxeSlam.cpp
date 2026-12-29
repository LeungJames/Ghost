#include "Combat/GhostCombatComponent.h"

#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostThreat.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"

FGhostReboundSettings FGhostReboundSettings::DefaultFor(FName Move)
{
	// Shared by the editor and existing move sets saved before rebound data existed.
	if (Move == TEXT("Axe.Land"))        return {210.f,  85.f, 180.f};
	if (Move == TEXT("Axe.MeteorLand"))  return {240.f, 115.f, 240.f};
	if (Move == TEXT("Axe.CounterLand")) return {225.f, 100.f, 215.f};
	if (Move == TEXT("Axe.Breaker"))     return {200.f, 105.f, 200.f};
	return {0.f, 0.f, 0.f};
}

void UGhostCombatComponent::PrepareAxeSlam()
{
	if (Playing.AxeSlam != EGhostAxeSlam::Heavy) return;
	// Fit the entire raise into a shorter interval near a walkable floor.
	// Never seek past its first pose or require the player to hold the key.
	FFindFloorResult Floor;
	Movement->ComputeFloorDist(Character->GetActorLocation(), 180.f, 180.f, Floor, Character->GetSimpleCollisionRadius());
	const float Height = Floor.IsWalkableFloor() ? float(Floor.GetDistanceToFloor()) : 180.f;
	const float Seconds = FMath::Lerp(.08f,.20f,FMath::SmoothStep(60.f,180.f,Height));
	Playing.Rate = (Playing.EndFrame - Playing.StartFrame) / (Seconds * Playing.FPS());
}

void UGhostCombatComponent::StartAxeSlam(bool bCarry)
{
	// A low jump can touch down before the first post-physics combat tick.
	bWasAir = true;
	if (Playing.AxeSlam == EGhostAxeSlam::Special)
	{
		BeginDive(Playing.VerticalSpeed,bCarry);
		return;
	}
	SetHang(0.f);
	Movement->Velocity = FVector::ZeroVector;
	Movement->GravityScale = 0.f;
	// A lock by itself may aim the swing, but cannot suspend a new target.
	if (bCarry && Target.IsValid() && Character->GetDistanceTo(Target.Get()) <= 190.f &&
		!FGhostThreat::IsSpecialAttack(Target.Get()))
		if (auto* Victim = Target->FindComponentByClass<UGhostCombatComponent>())
			PairAirTarget(*Victim);

	// Away from a confirmed juggle the light strike starts descending at
	// once. Close to the floor it can land before reaching its blade window.
	if (Playing.AxeSlam == EGhostAxeSlam::Light && !AirPartner.IsValid())
		BeginDive(-580.f,false);
}

void UGhostCombatComponent::DropAxeTarget(UGhostCombatComponent& Victim)
{
	AxeCutTarget = Victim.Character.Get();
	Target = AxeCutTarget;
	if (AirPartner.Get() == &Victim) EndAirMotion();
	if (!Victim.Movement->IsFalling() || Victim.Health->IsDead() || Victim.ResistsControl() ||
		FGhostThreat::IsSpecialAttack(Victim.Character) || UGhostExecutionComponent::Protected(Victim.Character)) return;
	// The blade releases the victim first. The attacker follows on entry to
	// the falling loop, after the remainder of the swing and its hit stop.
	Victim.SetHang(0.f);
	Victim.Movement->Velocity = FVector(0.,0.,-1710.);
}

void UGhostCombatComponent::ApplyAxeImpact(UGhostCombatComponent& Victim, FGhostHitWindow& Damage)
{
	if (Damage.Rebound.Height < 0.f)
		Damage.Rebound = FGhostReboundSettings::DefaultFor(Active->ID);
	if (Damage.Rebound.Height <= 0.f && Active->AxeSlam == EGhostAxeSlam::None) return;
	if (Active->AxeSlam == EGhostAxeSlam::Light && AxeCutTarget.Get() == Victim.Character.Get())
	{
		const auto* Cut = ActiveSet->Find(ActiveSet->AirLight);
		if (Cut && !Cut->Hits.IsEmpty())
		{
			Damage.Damage = FMath::Max(0.f,Damage.Damage - Cut->Hits[0].Damage);
			Damage.PoiseDamage = FMath::Max(0.f,Damage.PoiseDamage - Cut->Hits[0].PoiseDamage);
		}
	}
	// The first valid contact becomes the primary on a blind, vertical drop.
	if (!Target.IsValid()) Target = Victim.Character.Get();
	if (Damage.Rebound.Height > 0.f && Victim.ReboundGroundTime >= 0.f)
	{
		// A second smash still owns its damage, wound detonation and knockdown.
		Damage.Rebound.Height = 0.f;
		Damage.Reaction.Type = EGhostReactionType::Slam;
		Damage.Reaction.PushDistance = 0.f;
		Damage.Knockback = 0.f;
	}
}

void UGhostCombatComponent::TickRebound(float Delta)
{
	// The victim can touch down before the attacker's landing window opens.
	// A single walking frame between two dives is still the same juggle.
	if (!Movement->IsMovingOnGround()) ReboundGroundTime = 0.f;
	else if ((ReboundGroundTime += Delta) >= .20f) ReboundGroundTime = -1.f;
}

bool UGhostCombatComponent::TryRebound(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact)
{
	// ResolveDamage has already applied poise. A fresh break qualifies just like
	// an existing one, while an armored opening tap never launches its victim.
	if (!Attacker || ReboundGroundTime >= 0.f || ResistsControl() || (UsesMeleePoise() && !IsMeleeBroken()) ||
		Health->IsDead() || UGhostExecutionComponent::Protected(Character) || FGhostThreat::IsSpecialAttack(Character))
		return false;
	auto* Source = Attacker->FindComponentByClass<UGhostCombatComponent>();
	const bool bPrimary = !Source || !Source->Target.IsValid() || Source->Target.Get() == Character.Get();
	const auto& Arc = Hit.Rebound;
	const double Height = Arc.Height * (bPrimary ? 1. : .60);
	const double Travel = FMath::Max(0.f, bPrimary ? Arc.Distance : Arc.ScatterDistance);
	FVector Origin = Attacker->GetActorLocation();
	if (!bPrimary)
	{
		// Impact traces share their floor center. The charged axe is swept along
		// its edge, so use one point under the blade instead of each struck bone.
		Origin = Contact && Hit.Shape == EGhostHitShape::Impact
			? Contact->ImpactPoint : Origin + Attacker->GetActorForwardVector() * 88.;
	}
	const FVector Away = (Character->GetActorLocation() - Origin).GetSafeNormal2D(
		UE_SMALL_NUMBER, Attacker->GetActorForwardVector().GetSafeNormal2D());
	EndAirMotion();
	StopStep();
	const double Gravity = -double(Movement->GetGravityZ());
	if (Gravity <= UE_SMALL_NUMBER) return false;
	const double Lift = FMath::Sqrt(2. * Gravity * Height);
	const double FlightTime = 2. * Lift / Gravity;
	Character->ConsumeMovementInputVector();
	Movement->SetMovementMode(MOVE_Falling);
	Movement->Velocity = Away * (Travel / FlightTime) + FVector::UpVector * Lift;
	ReboundGroundTime = 0.f;
	if (bPrimary && Source && Source->Active && Contact && Source->Active->ID == Contact->MoveID)
		Source->OfferDelayedRise(*this);
	return true;
}
