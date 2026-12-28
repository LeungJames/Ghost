#include "Combat/GhostPartyComponent.h"
#include "Training/GhostCombatRecorder.h"
#include "Combat/GhostThreat.h"

#include "Animation/AnimSequence.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Combat/GhostPartyProfile.h"
#include "Combat/GhostPoiseComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatTime.h"
#include "Feedback/GhostClashFeedbackComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatProjectile.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameTime.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

float UGhostPartyComponent::PredictArrival() const
{
	// Purely visual. Damage, cooldown and support moves are resolved at actual contact.
	float Soonest = BIG_NUMBER;
	for (TActorIterator<AGhostCombatProjectile> It(GetWorld()); It; ++It)
		Soonest = FMath::Min(Soonest, It->TimeToContact(*Hero));
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
	{
		const auto* Source = It->Combat.Get();
		if (!Source || !Source->Active || !Source->Trace || !Source->CurrentSet() || Source->IsStunned()) continue;
		const auto& M = *Source->Active;
		for (int32 I = 0; I < M.Hits.Num(); ++I)
		{
			const auto& H = M.Hits[I];
			if (!FGhostThreat::CanClash(H) || H.End + 1.f <= Source->Frame ||
				(H.Shape != EGhostHitShape::Blade && H.Shape != EGhostHitShape::Fist) ||
				Source->Trace->HasResolved(I,Hero)) continue;
			const float Seconds = (H.Start - Source->Frame) / FMath::Max(1.f, M.FPS() * M.Rate);
			if (Seconds < Soonest && Seconds <= Profile->AssistWindow &&
				Source->Trace->WouldHit(*Source->CurrentSet(),M,I,Source->Frame,*Hero)) Soonest = Seconds;
		}
	}
	return Soonest > Profile->AssistWindow ? .18f : FMath::Clamp(Soonest, .067f, .14f);
}

bool UGhostPartyComponent::TryAssist(UGhostCombatComponent& Enemy, const FGhostHitContext& Contact,
	bool bProjectile, float ContactTime)
{
	if (bChanging || SwitchedAt < 0. || AssistedAt >= SwitchedAt || !Profile || !Combat || Combat->IsStunned() ||
		!Hero->IsPlayerControlled() || Contact.Victim != Hero || !IsValid(Enemy.Character) ||
		Contact.Attacker != Enemy.Character || Enemy.Character->IsA<AGhostCharacter>() ||
		!Enemy.Health || Enemy.Health->IsDead()) return false;

	// Wall-clock hit time, including the part of a long frame before the deadline.
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const float Tail = GetWorld()->GetTime().GetDeltaRealTimeSeconds() * (1.f - FMath::Clamp(ContactTime, 0.f, 1.f));
	if (Now - SwitchedAt - Tail > Profile->AssistWindow + UE_KINDA_SMALL_NUMBER) return false;
	if (const auto* Move = Combat->Active)
	{
		if (Move->bUninterruptible || Move->Action == EGhostAction::Dodge || Move->Action == EGhostAction::Reaction ||
			(Combat->Frame - Move->StartFrame) < Move->InvulnerableSeconds * Move->FPS() * Move->Rate) return false;
	}
	const FVector Offset = Enemy.Character->GetActorLocation() - Hero->GetActorLocation();
	const FVector Toward = Offset.GetSafeNormal2D(UE_SMALL_NUMBER, Hero->GetActorForwardVector());
	bool bBlue = false;
	if (bProjectile)
	{
		// Only direct bolt collisions reach this path. A caster behind cover cannot be reflected at.
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostAssistLOS), false, Hero);
		Query.AddIgnoredActor(Enemy.Character);
		if (GetWorld()->LineTraceTestByChannel(UGhostTargetingComponent::AimPoint(*Hero),
			UGhostTargetingComponent::AimPoint(*Enemy.Character), ECC_Visibility, Query)) return false;
	}
	else
	{
		const auto* M = Enemy.Active;
		if (!M || M->ID != Contact.MoveID || !M->Hits.IsValidIndex(Contact.HitIndex) || !Enemy.Trace ||
			Enemy.IsStunned() || Enemy.IsFrozen() || Enemy.Trace->HasResolved(Contact.HitIndex, Hero)) return false;
		const auto& Hit = M->Hits[Contact.HitIndex];
		if (!FGhostThreat::CanClash(Hit) || (Hit.Shape != EGhostHitShape::Blade && Hit.Shape != EGhostHitShape::Fist)) return false;
		bBlue = Hit.Threat == EGhostThreatType::Blue;
		const float FacingLimit = FMath::Cos(FMath::DegreesToRadians(Profile->HalfAngle));
		if (Hero->GetActorForwardVector().Dot(Toward) < FacingLimit - UE_KINDA_SMALL_NUMBER) return false;
	}

	auto* Set = Combat->SelectedSet();
	const auto* Row = Profile->Assists.FindByPredicate([Set](const FGhostAssistMoves& R) { return R.Set == Set; });
	if (!Row || !Set) return false;
	const FName ID = Row->Select(bProjectile, Combat->Movement->IsFalling());
	const auto* Move = Set->Find(ID);
	if (!Move || !Move->Animation || Move->Hits.IsEmpty()) return false;

	TGuardValue<bool> Guard(bChanging, true);
	const uint32 Serial = Combat->ResetSerial;
	const uint32 EnemySerial = Enemy.ResetSerial;
	ReleaseMove();
	if (Combat->ResetSerial != Serial || Enemy.ResetSerial != EnemySerial || Combat->IsStunned()) return false;
	Combat->Thaw();
	Combat->AttackDirection = Toward;
	Hero->SetActorRotation(Toward.Rotation());
	if (!Combat->StartMove(Set, ID, false, false, Enemy.Character)) return false;
	// A reset raised by a move-start subscriber invalidates the original collision too.
	if (Combat->ResetSerial != Serial || Enemy.ResetSerial != EnemySerial || Combat->CurrentMove() != ID) return true;
	if (!bProjectile) UGhostCombatRecorder::Resolve(Enemy,Enemy.AttackSerial,Contact.HitIndex,ContactTime,EGhostRead::Assist);
	AssistedAt = Now;
	ReadyAt = SwitchedAt + Profile->AssistCooldown;
	if (!bProjectile)
	{
		Enemy.Trace->MarkResolved(Contact.HitIndex, Hero);
		const double Gap = Offset.Size2D() - Hero->GetSimpleCollisionRadius() - Enemy.Character->GetSimpleCollisionRadius();
		Combat->Dash(Toward, FMath::Clamp(float(Gap) - 14.f, 0.f, Row->Approach), .11f, nullptr);
	}
	if (bBlue)
		Enemy.DefeatThreat();
	else if (Enemy.Poise)
	{
		FGhostHitWindow Cost;
		Cost.PoiseDamage = Profile->PoiseDamage;
		Enemy.ApplyPoise(Cost);
	}
	else
	{
		Enemy.InterruptMove();
		Enemy.Movement->StopMovementImmediately();
		Enemy.StunRemaining = FMath::Max(Enemy.StunRemaining, Profile->Stun);
	}
	if (Combat->ResetSerial != Serial || Enemy.ResetSerial != EnemySerial) return true;
	Enemy.Freeze(Profile->HitStop);
	Combat->Freeze(Profile->HitStop);
	if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>())
		Time->Assist(*Combat, Enemy.Poise && Enemy.Poise->IsBroken());
	if (auto* FX = Hero->FindComponentByClass<UGhostClashFeedbackComponent>()) FX->Assist(Contact);
	// PerfectClash has already emitted directional sparks at this contact.
	Burst(nullptr, Profile->AssistSound, Contact.ImpactPoint);
	return true;
}
