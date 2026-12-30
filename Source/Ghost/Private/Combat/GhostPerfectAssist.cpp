#include "Combat/GhostPartyComponent.h"
#include "Training/GhostCombatRecorder.h"
#include "Combat/GhostThreat.h"

#include "Animation/AnimSequence.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostApproachComponent.h"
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

namespace GhostAssist
{
	static bool StepsBack(FName ID)
	{
		// The orbit loadout still lunges on a close parry. Only its countershot retreats.
		return ID == TEXT("Mage.Assist.Storm") || ID == TEXT("Mage.Assist.Storm.Air") ||
			ID == TEXT("Briar.Assist.Storm") || ID == TEXT("Briar.Assist.Storm.Air") ||
			ID == TEXT("Orbit.Wave") || ID == TEXT("Orbit.Wave.Air");
	}

	static bool VisibleAfter(const ACharacter& Hero, const ACharacter& Focus, FVector Step, bool bBriar = false)
	{
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostAssistLOS), false, &Hero);
		Query.AddIgnoredActor(&Focus);
		// The briar field tests actor centers. Other spells and the camera aim at chest height.
		const FVector From = bBriar ? Hero.GetActorLocation() : UGhostTargetingComponent::AimPoint(Hero);
		const FVector To = bBriar ? Focus.GetActorLocation() : UGhostTargetingComponent::AimPoint(Focus);
		return !Hero.GetWorld()->LineTraceTestByChannel(From + Step, To, ECC_Visibility, Query);
	}

	// In midair the ordinary step-height probe cannot reach the landing surface.
	// Compare the floor below both ends of this substep without changing the fall.
	static bool CanLandAfter(const ACharacter& Hero, FVector Step)
	{
		const FVector From = Hero.GetActorLocation();
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostAssistFloor), false, &Hero);
		FHitResult Below, Ahead;
		if (!Hero.GetWorld()->LineTraceSingleByChannel(Below, From, From - FVector::UpVector * 2500.,
			ECC_Visibility, Query)) return false;
		return Hero.GetWorld()->LineTraceSingleByChannel(Ahead, From + Step,
			Below.ImpactPoint + Step - FVector::UpVector * Hero.GetCharacterMovement()->MaxStepHeight,
			ECC_Visibility, Query) && Hero.GetCharacterMovement()->IsWalkable(Ahead);
	}
}

void UGhostPartyComponent::StartRetreat(FVector Away, float Range)
{
	if (Combat->Approach) Combat->Approach->Track(0.f);
	const float Limit = Combat->Movement->IsFalling() ? Profile->AirRetreat : Profile->GroundRetreat;
	RetreatDistance = FMath::Clamp(Profile->AssistRange - Range, 0.f, FMath::Max(0.f, Limit));
	if (RetreatDistance <= 0.f) return;
	RetreatDirection = Away;
	RetreatAge = 0.f;
	Combat->Movement->Velocity.X = Combat->Movement->Velocity.Y = 0.;
	// Movement pauses during hit stop and outlives the real-time switch camera.
	Hero->OnCharacterMovementUpdated.AddUniqueDynamic(this, &UGhostPartyComponent::AdvanceRetreat);
}

void UGhostPartyComponent::StopRetreat()
{
	if (RetreatDistance > 0.f && IsValid(Hero))
		Hero->OnCharacterMovementUpdated.RemoveDynamic(this, &UGhostPartyComponent::AdvanceRetreat);
	RetreatDistance = 0.f;
}

void UGhostPartyComponent::AdvanceRetreat(float DeltaSeconds, FVector, FVector)
{
	auto* Focus = Combat->Target.Get();
	if (!Combat->Active || !Focus || Combat->IsStunned() || !Hero->IsPlayerControlled())
	{
		StopRetreat();
		return;
	}
	if (Combat->IsFrozen() || DeltaSeconds <= 0.f) return;
	const float Duration = FMath::Max(.01f, Profile->RetreatSeconds);
	const float Before = 1.f - RetreatAge / Duration;
	RetreatAge = FMath::Min(RetreatAge + DeltaSeconds, Duration);
	const float After = 1.f - RetreatAge / Duration;
	float Travel = RetreatDistance * (Before * Before - After * After);
	const auto* Locked = Combat->Targeting ? Combat->Targeting->GetLockedTarget() : nullptr;
	const bool bBriar = Combat->ActiveSet->bBriar;
	// Bound the final step even at low frame rates or if the attacker backs away.
	while (Travel > UE_KINDA_SMALL_NUMBER && RetreatDistance > 0.f)
	{
		const float Room = Profile->AssistRange - Hero->GetHorizontalDistanceTo(Focus);
		const float Amount = FMath::Min3(Travel, Room, 24.f);
		const FVector Step = RetreatDirection * Amount;
		const FVector Next = Hero->GetActorLocation() + Step;
		if (Amount <= UE_KINDA_SMALL_NUMBER ||
			!GhostAssist::VisibleAfter(*Hero, *Focus, Step, bBriar) ||
			(Locked && (Locked != Focus || bBriar) && (FVector::Dist(Next, Locked->GetActorLocation()) > UGhostTargetingComponent::ShotRange ||
				!GhostAssist::VisibleAfter(*Hero, *Locked, Step))) ||
			(Combat->Movement->IsFalling() && !GhostAssist::CanLandAfter(*Hero, Step)) ||
			!UGhostApproachComponent::SafeStep(*Hero, Step, Combat->Movement->IsMovingOnGround()))
		{
			StopRetreat();
			return;
		}
		Travel -= Amount;
	}
	if (RetreatAge >= Duration) StopRetreat();
}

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
	bool bProjectile, float ContactTime, bool bSwordWave)
{
	if (bChanging || SwitchedAt < 0. || AssistedAt >= SwitchedAt || !Profile || !Combat || Combat->IsStunned() || Combat->IsCounterShifting() ||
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
		if (!GhostAssist::VisibleAfter(*Hero, *Enemy.Character, FVector::ZeroVector)) return false;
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
	if (bSwordWave)
	{
		// The returning edge *is* the ranged assist. Keep the entrance pose but
		// never spawn a second remote attack or stagger the caster on reflection.
		Combat->Playing.Hits.Reset();
		Combat->Playing.bUninterruptible = false;
		Combat->Playing.GuardCancel = EGhostGuardCancel::Immediate;
		Combat->Playing.DodgeFrom = Combat->Playing.StartFrame;
		if (auto* Warning = Combat->Telegraph.Get()) Warning->Destroy();
		Combat->Telegraph.Reset();
	}
	if (!bProjectile) Enemy.Trace->MarkResolved(Contact.HitIndex, Hero);
	if (bMage && GhostAssist::StepsBack(ID))
		StartRetreat(-Toward, float(Offset.Size2D()));
	else if (!bProjectile)
	{
		const double Gap = Offset.Size2D() - Hero->GetSimpleCollisionRadius() - Enemy.Character->GetSimpleCollisionRadius();
		Combat->Dash(Toward, FMath::Clamp(float(Gap) - 14.f, 0.f, Row->Approach), .11f, nullptr);
	}
	if (!bSwordWave && bBlue)
		Enemy.DefeatThreat();
	else if (!bSwordWave && Enemy.Poise)
	{
		FGhostHitWindow Cost;
		Cost.PoiseDamage = Profile->PoiseDamage;
		Enemy.ApplyPoise(Cost);
	}
	else if (!bSwordWave)
	{
		Enemy.InterruptMove();
		Enemy.Movement->StopMovementImmediately();
		Enemy.StunRemaining = FMath::Max(Enemy.StunRemaining, Profile->Stun);
	}
	if (Combat->ResetSerial != Serial || Enemy.ResetSerial != EnemySerial) return true;
	if (!bSwordWave) Enemy.Freeze(Profile->HitStop);
	Combat->Freeze(Profile->HitStop);
	if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>())
		Time->Assist(*Combat, Enemy.Poise && Enemy.Poise->IsBroken());
	if (auto* FX = Hero->FindComponentByClass<UGhostClashFeedbackComponent>()) FX->Assist(Contact);
	// PerfectClash has already emitted directional sparks at this contact.
	Burst(nullptr, Profile->AssistSound, Contact.ImpactPoint);
	return true;
}
