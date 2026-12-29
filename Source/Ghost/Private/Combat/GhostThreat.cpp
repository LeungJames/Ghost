#include "Combat/GhostThreat.h"
#include "Combat/GhostGuardComponent.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameTime.h"

bool FGhostThreat::IsSpecial(const FGhostMoveDefinition& Move)
{
	return Move.Hits.ContainsByPredicate([](const FGhostHitWindow& H){ return H.Threat != EGhostThreatType::Normal; });
}

bool FGhostThreat::IsSpecialAttack(const AActor* Actor)
{
	const auto* Enemy = Cast<AGhostEnemyCharacter>(Actor);
	const auto* Combat = Enemy ? Enemy->Combat.Get() : nullptr;
	if (!Combat || !Combat->Active || Combat->IsStunned()) return false;
	for (const auto& Hit : Combat->Active->Hits)
		if (Hit.Threat != EGhostThreatType::Normal && Combat->Frame < Hit.End + 1.f) return true;
	return false;
}

bool FGhostThreat::CanClash(const FGhostHitWindow& Hit)
{
	return Hit.Threat != EGhostThreatType::Red && Hit.bCanBeClashed &&
		(Hit.Shape == EGhostHitShape::Blade || Hit.Shape == EGhostHitShape::Fist || Hit.Shape == EGhostHitShape::OrbitBlade);
}

bool FGhostThreat::CanDodge(const FGhostHitWindow& Hit)
{
	return Hit.Threat != EGhostThreatType::Blue;
}

bool FGhostThreat::CanPress(const FGhostMoveDefinition* Move, float Frame)
{
	if (!Move) return true;
	if (Move->bUninterruptible || Move->Hits.IsEmpty() ||
		(Move->Action != EGhostAction::Strike && Move->Action != EGhostAction::AirStrike &&
		 Move->Action != EGhostAction::Shoot)) return false;
	if (Frame < Move->Hits[0].Start) return true;
	return Move->DodgeFrom >= 0 && Frame >= Move->DodgeFrom && Frame >= Move->Hits.Last().End + 1.f;
}

bool FGhostThreat::IsInstant(double Age, double Facing)
{
	return Age >= 0. && Age <= InstantSeconds + UE_SMALL_NUMBER && Facing >= .5 - UE_KINDA_SMALL_NUMBER;
}

int32 FGhostThreat::Warning(const FGhostMoveDefinition& Move, float Frame, float& Progress)
{
	float Earliest = Move.StartFrame;
	for (int32 I = 0; I < Move.Hits.Num(); ++I)
	{
		const auto& H = Move.Hits[I];
		if (Frame >= H.End + 1.f) { Earliest = FMath::Max(Earliest, H.End + 1.f); continue; }
		if (H.Threat == EGhostThreatType::Normal || Frame >= H.Start) return INDEX_NONE;
		const float At = FMath::Max(Earliest, H.Start - WarningSeconds * Move.FPS() * Move.Rate);
		if (Frame < At) return INDEX_NONE;
		Progress = (Frame - At) / FMath::Max(.001f,H.Start - At);
		return I;
	}
	return INDEX_NONE;
}

bool UGhostCombatComponent::CanInstantGuard(float ContactTime, double Facing) const
{
	if (GuardPressedAt < 0. || GuardAttack != AttackSerial || IsFrozen() ||
		(Active && Active->bUninterruptible)) return false;
	// The timestamp alone is not a stance: a refused or already lowered guard
	// must never keep the instant window armed.
	const auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>();
	if (!Guard || !Guard->IsHolding()) return false;
	// Input is sampled once before physics. Never backdate an older contact into the edge.
	const auto* World = GetWorld();
	const double Tail = GuardInputFrame == GFrameCounter ? 0. :
		World->GetTime().GetDeltaRealTimeSeconds() * (1.f - FMath::Clamp(ContactTime,0.f,1.f));
	return FGhostThreat::IsInstant(World->GetAudioTimeSeconds() - GuardPressedAt - Tail, Facing);
}

FVector FGhostThreat::Landing(const UGhostCombatComponent& Combat, const FGhostHitWindow& Hit)
{
	const ACharacter& Enemy = *Combat.Character;
	const FVector Z = FVector::UpVector;
	if (Hit.Shape == EGhostHitShape::Spell && Combat.Telegraph.IsValid())
	{
		const FVector Center = Combat.Telegraph->WarningCenter();
		FHitResult Floor;
		if (Enemy.GetWorld()->LineTraceSingleByObjectType(Floor,Center,Center-Z*900.,FCollisionObjectQueryParams(ECC_WorldStatic)))
			return Floor.ImpactPoint + Z*6.;
		return Center - Z*95.;
	}
	const auto& Move = *Combat.Active;
	const float Elapsed = (Combat.Frame - Move.StartFrame) / FMath::Max(1.f, Move.FPS() * Move.Rate);
	const float Progress = FMath::Clamp((Elapsed - Move.TravelDelay) / FMath::Max(.001f,Move.TravelSeconds),0.f,1.f);
	const FVector Offset = Enemy.GetActorQuat().RotateVector(Hit.OriginOffset);
	return Enemy.GetActorLocation() + Enemy.GetActorForwardVector() * Move.Distance * (1.f-Progress)
		+ FVector(Offset.X,Offset.Y,6. - Enemy.GetSimpleCollisionHalfHeight());
}

void UGhostCombatComponent::DefeatThreat()
{
	if (!Health || Health->IsDead()) return;
	const bool bBoss = Poise && !UsesMeleePoise();
	if (bBoss)
	{
		FGhostHitWindow Cost;
		Cost.PoiseDamage = 30.f;
		ApplyPoise(Cost);
		if (Poise->IsBroken()) return; // Keep the full break pose and its own recovery.
	}
	InterruptMove();
	Movement->StopMovementImmediately();
	StunRemaining = bBoss ? 1.8f : 1.5f;
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->Expose(StunRemaining);
	const FName Reaction = bBoss ? FName(TEXT("Boss.OffBalance")) : FName(TEXT("Enemy.Knockdown"));
	if (!TryStartMove(Reaction) && MoveSet)
		TryStartMove(bBoss ? Poise->BreakMove : MoveSet->Reactions.Moves.FindRef(EGhostReactionType::Slam));
}
