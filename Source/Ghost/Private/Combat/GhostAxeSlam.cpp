#include "Combat/GhostCombatComponent.h"

#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostThreat.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"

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
	if (Active->AxeSlam == EGhostAxeSlam::Heavy && Target.Get() != Victim.Character.Get() &&
		!Victim.ResistsControl() && !Victim.HasAttackArmor() && !FGhostThreat::IsSpecialAttack(Victim.Character))
	{
		Damage.Reaction.PushDistance = 66.f;
		Damage.Reaction.PushSeconds = .16f;
	}
}
