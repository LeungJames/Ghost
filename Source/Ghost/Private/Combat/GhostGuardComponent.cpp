#include "Combat/GhostGuardComponent.h"
#include "AI/GhostRivalProfile.h"
#include "Animation/AnimSequence.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Components/SkeletalMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostCombatTime.h"
#include "Training/GhostQuickTraining.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"

UGhostGuardComponent::UGhostGuardComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostGuardComponent::BeginPlay()
{
	Super::BeginPlay();
	Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (Combat) AddTickPrerequisiteComponent(Combat);
	// The hero holds the stance with a button. The rival plays an authored guard move instead.
	bPlayer = GetOwner()->IsA<AGhostCharacter>();
}

void UGhostGuardComponent::Reset()
{
	ClearResistance();
	EndBreakPose();
	++StanceId;
	SlideBudget = 0.f;
	ParryDistance = 0.f;
	bBraced = false;
	LastBlock = -1.;
	Posture = 100.f;
	bBroken = false;
	bLaunchOpening = false;
	PressuredAt = -10.;
	VulnerableUntil = -1.;
	Lower();
}

void UGhostGuardComponent::Expose(float Seconds)
{
	OpenLaunchWindow();
	VulnerableUntil = GetWorld()->GetTimeSeconds()+Seconds;
}

bool UGhostGuardComponent::CanExecute() const
{
	// The hero's guard only staggers. Enemy executions never target the player.
	if (bPlayer) return false;
	return Combat && Combat->Health && !Combat->Health->IsDead() &&
		Combat->Health->Health < .15f * Combat->Health->MaxHealth &&
		GetWorld()->GetTimeSeconds() < VulnerableUntil;
}

bool UGhostGuardComponent::IsGuarding(float Fraction) const
{
	if (!Combat || bBroken || Combat->IsStunned() || Combat->Movement->IsFalling() ||
		UGhostExecutionComponent::Protected(GetOwner())) return false;
	if (bPlayer) return bHolding && !Combat->Active;
	if (Combat->CurrentMove()!=GuardMove) return false;
	const auto& M = *Combat->Active;
	const float Frame = Combat->SampleTick == GFrameCounter ?
		FMath::Lerp(Combat->SampleStart,Combat->Frame,Fraction) : Combat->Frame;
	const float Seconds = (Frame-M.StartFrame)/(M.FPS()*M.Rate);
	return Seconds >= Start && Seconds < End;
}

bool UGhostGuardComponent::Faces(FVector Toward) const
{
	return GetOwner()->GetActorForwardVector().Dot(Toward.GetSafeNormal2D()) >= FMath::Cos(FMath::DegreesToRadians(HalfAngle))-UE_KINDA_SMALL_NUMBER;
}

void UGhostGuardComponent::Raise()
{
	if (bHolding || bBroken || !Combat || !Combat->Movement) return;
	if (Combat->IsStunned() || Combat->Active ||
		Combat->Movement->IsFalling() || UGhostExecutionComponent::Occupied(GetOwner())) return;
	bHolding = true;
	++StanceId;
	StanceSet = Combat->CurrentSet();
	// Locomotion and the upper-body layer own the pose while the button is down.
	bDrewBlade = bDrewBlade || !Combat->bDrawn;
	Combat->SetDrawn(true);
}

void UGhostGuardComponent::Lower(bool bKeepButton)
{
	// A parry suspends the pose only. An explicit release or reset must still
	// clear the button while the pose is already down.
	const bool bWasHolding = bHolding;
	bHolding = false;
	if (!bKeepButton && bPlayer && Combat && Combat->IsGuardHeld()) Combat->ReleaseGuard();
	if (!bWasHolding) return;
	++StanceId;
	StanceSet = nullptr;
	if (Combat)
	{
		// Mirror the raise: only the stance that unsheathed the blade puts it back.
		if (bDrewBlade && !bKeepButton && RetainBladeForRecovery()) return;
		if (bDrewBlade) Combat->SetDrawn(false);
		bDrewBlade = false;
	}
}

void UGhostGuardComponent::Press()
{
	Raise();
}

void UGhostGuardComponent::Release()
{
	Lower();
}

void UGhostGuardComponent::Suspend()
{
	Lower(true);
}

void UGhostGuardComponent::ResumeAfterParry()
{
	if (!bPlayer || bHolding || !Combat || !Combat->IsGuardHeld() || Combat->IsFrozen()) return;
	// Only SubmitGuard may timestamp a new parry. A held press just blocks.
	if (Combat->Character && Combat->Character->IsPlayerControlled() && !Combat->IsBusy()) Raise();
}

bool UGhostGuardComponent::Strain(float Amount, FVector Away, bool bLaunchOnBreak)
{
	if (bBroken || !Combat || Amount <= 0.f) return false;
	PressuredAt = GetWorld()->GetTimeSeconds();
	Posture = FMath::Max(0.f,Posture-Amount);
	if (Posture > 0.f) return false;
	bBroken = true;
	ClearResistance();
	VulnerableUntil = GetWorld()->GetTimeSeconds()+BreakSeconds;
	Lower();
	if (bLaunchOnBreak)
	{
		// The incoming launch owns the reaction, stun and movement this frame.
		UGhostCombatTime::Broken(*Combat);
		OnBroken.Broadcast();
		return true;
	}
	Combat->InterruptMove();
	Combat->Movement->StopMovementImmediately();
	Combat->StunRemaining = BreakSeconds;
	// A broken guard only staggers the hero. Only enemies enter a break reaction and execution.
	if (bPlayer)
	{
		bBreakDrawn = !Combat->bDrawn;
		if (bBreakDrawn) Combat->SetDrawn(true);
	}
	if (!bPlayer && !BreakMove.IsNone()) Combat->TryStartMove(BreakMove);
	const float Distance = bPlayer ? 110.f : 100.f;
	bBraced = Combat->BeginRecoil(Away, Distance, bPlayer ? .27f : .26f) < Distance * .75f;
	UGhostCombatTime::Broken(*Combat);
	OnBroken.Broadcast();
	return true;
}

bool UGhostGuardComponent::InLaunchWindow() const
{
	// Only uninterrupted hit reactions prolong a parry. A fresh action, including
	// a new guard, must never inherit vulnerability from an earlier exchange.
	return bLaunchOpening && Combat && !Combat->Health->IsDead() &&
		!UGhostExecutionComponent::Occupied(GetOwner()) &&
		(Combat->StunRemaining > 0.f || Combat->Movement->IsFalling() ||
		 (Combat->Active && Combat->Active->Action == EGhostAction::Reaction));
}

static constexpr float GhostLiftBraceSeconds = .32f;

bool UGhostGuardComponent::ResistLauncher(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact)
{
	if (!Attacker || bPlayer || !Combat || bBroken || !Combat->Movement->IsMovingOnGround() ||
		Hit.LaunchSpeed <= 0.f || Hit.Rebound.Height > 0.f) return false;
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	if (!Profile) return false;
	if (const auto* Quick = GhostQuick::Active(GetWorld()); Quick &&
		Quick->Behavior == EGhostBehavior::Dummy && !Quick->bRealPoise) return false;

	// A ground spell has no incoming edge. Orbiting blades may cut from behind
	// even with the caster in front, using the same approach vector as Block.
	using H = EGhostHitShape;
	const bool bOrbit = Hit.Shape == H::OrbitBlade && Hit.Orbit == EGhostOrbitPath::Lift && Contact;
	if (!bOrbit && Hit.Shape != H::Blade && Hit.Shape != H::Fist) return false;
	const FVector Toward = bOrbit ? -Contact->SlashDirection : Attacker->GetActorLocation()-GetOwner()->GetActorLocation();
	if (!Faces(Toward) || InLaunchWindow()) return false;
	const FVector Away = -Toward.GetSafeNormal2D();
	if (Strain(Profile->LaunchStrain, Away, true)) return false;

	// Health was already resolved. This is a hit reaction, never a successful
	// guard, so it cannot prime a riposte or supply a launcher confirmation.
	Combat->PlayDeflection(Profile->DefaultDeflection.Clip.Get(), 0.f, GhostLiftBraceSeconds, Away, 18.f, .16f);
	LiftBraceAway = Away;
	return true;
}

bool UGhostGuardComponent::SampleLiftBrace(FGhostGuardPose& Out) const
{
	if (LiftBraceAway.IsNearlyZero() || !Combat || !Combat->bShortReaction ||
		Combat->StunRemaining <= 0.f || !Combat->Movement->IsMovingOnGround()) return false;
	const auto* Brace = Combat->MoveSet->Find(GuardMove);
	if (!Brace || !Brace->Animation) return false;
	const float T = FMath::Clamp(1.f - Combat->StunRemaining / GhostLiftBraceSeconds, 0.f, 1.f);
	const float Fade = 1.f - FMath::SmoothStep(.52f, 1.f, T);
	const float Load = (.55f + .45f * FMath::SmoothStep(0.f, .24f, T)) * Fade;
	Out = {};
	Out.Stance = Brace->Animation.Get();
	Out.StanceTime = FMath::Min(.44f, Brace->Animation->GetPlayLength());
	Out.StanceWeight = Fade;
	Out.Away = Combat->Character->GetMesh()->GetComponentQuat().UnrotateVector(LiftBraceAway);
	Out.Lean = -15.f * Load;
	Out.Twist = 9.f * Load;
	Out.Wrist = -8.f * Load;
	Out.Drop = 17.f * Load;
	Out.Step = 17.f;
	Out.StepPhase = T;
	Out.bPlantRearFoot = true;
	return true;
}

void UGhostGuardComponent::Present(FGhostGuardResult& Result, const FGhostHitWindow& Hit, FVector Toward)
{
	Result.PushDirection = -Toward.GetSafeNormal2D();
	const auto* Profile = Feedback ? Feedback.Get() : GetDefault<UGhostGuardFeedbackProfile>();
	Profile->Configure(Result,Hit,Combat->CurrentSet());
	if (Result.Outcome == EGhostGuardOutcome::Block || Result.Outcome == EGhostGuardOutcome::Parry) Slide(Result);
	OnGuardImpact.Broadcast(Result);
}

void UGhostGuardComponent::Parry(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, bool bLeft, bool bShatter)
{
	// Disabled hit stop has no thaw callback.
	ResumeAfterParry();
	FGhostGuardResult Result;
	Result.Contact = Contact;
	Result.Outcome = EGhostGuardOutcome::Parry;
	Result.bLeft = bLeft;
	Result.bShatter = bShatter;
	Result.PostureBefore = Result.PostureAfter = Posture;
	Present(Result, Hit, Hit.IsSwordWave() ? -Contact.AttackDirection :
		Contact.Attacker->GetActorLocation()-GetOwner()->GetActorLocation());
}

bool UGhostGuardComponent::Block(const FGhostHitContext& Contact,const FGhostHitWindow& Hit,float Fraction, FGhostGuardResult* Out)
{
	if (!IsGuarding(Fraction) || !Contact.Attacker) return false;
	using H = EGhostHitShape;
	using W = EGhostWeaponFeel;
	const bool bShot = Hit.Shape == H::Shot;
	const bool bBolt = Hit.Shape == H::Spell && Hit.Spell == EGhostSpell::Bolt;
	// Red attacks must be dodged. Neither stance nor sword may absorb them.
	if (Hit.Threat == EGhostThreatType::Red) return false;
	if (Hit.Shape == H::Impact || (Hit.Shape == H::Spell && !bBolt)) return false;
	// A returning blade approaches from its anchor, not the caster's position.
	const FVector Toward = Hit.Shape == H::OrbitBlade ? -Contact.SlashDirection :
		bBolt || bShot || Hit.Shape == H::Wave ? -Contact.AttackDirection :
		Contact.Attacker->GetActorLocation()-GetOwner()->GetActorLocation();
	if (!Faces(Toward)) return false;
	const auto Cue = Hit.Presentation ? Hit.Presentation->Cue : FGhostPresentationCue();
	const bool bHeavy = Cue.bHeavy || Cue.bLaunch || Cue.bCharged || Cue.bCounter || Hit.Shape == H::Wave;
	float Cost = bHeavy ? (Hit.Ignition ? 37.5f+7.5f*Hit.Ignition : 38.f) : 15.f;
	if (bShot || bBolt)
	{
		Cost = bShot ? 3.f : 5.f;
		// Chip damage may kill, but never confirms the incoming attack or launches the guard.
		FGhostHitWindow Chip = Hit;
		Chip.Damage *= bShot ? .2f : .3f;
		Chip.bLowStagger = true;
		Chip.HitStop = 0.f;
		const uint32 Serial = Combat->ResetSerial;
		Combat->ResolveDamage(Contact.Attacker,Chip,&Contact);
		if (Serial != Combat->ResetSerial || Combat->Health->IsDead())
		{
			if (Out) Out->Outcome = EGhostGuardOutcome::Lethal;
			return true;
		}
	}
	else if (Cue.Weapon == W::Fist) Cost = Cue.bCharged ? 75.f : bHeavy ? 38.f : 12.f;
	else if (Cue.Weapon == W::Axe) Cost = Cue.bCharged ? 100.f : bHeavy ? 48.f : 24.f;
	if (Hit.GuardCostOverride >= 0.f) Cost = Hit.GuardCostOverride;
	bLaunchOpening = false;
	const bool bLeft = (Contact.ImpactPoint-GetOwner()->GetActorLocation()).Dot(GetOwner()->GetActorRightVector()) < 0.;
	const float Before = Posture;
	if (!Strain(Cost, -Toward)) OnBlocked.Broadcast(bLeft);
	if (bPlayer)
	{
		FGhostGuardResult Result;
		Result.Contact = Contact;
		Result.Outcome = bBroken ? EGhostGuardOutcome::Break : EGhostGuardOutcome::Block;
		Result.bLeft = bLeft;
		Result.PostureBefore = Before;
		Result.PostureAfter = Posture;
		Present(Result,Hit,Toward);
		if (Out) *Out = Result;
	}
	return true;
}

void UGhostGuardComponent::EndBreakPose()
{
	if (bBreakDrawn && Combat && !Combat->Active) Combat->SetDrawn(false);
	bBreakDrawn = false;
}

void UGhostGuardComponent::Slide(const FGhostGuardResult& Result)
{
	if (!Combat->Movement->IsMovingOnGround()) return;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (Now - LastBlock >= .3) SlideBudget = 75.f;
	LastBlock = Now;
	// Reserve the full requested path even if an obstacle stops travel. Opposite
	// impulses may cancel, but cannot fund further movement in the same volley.
	Motion = Result.Tuning.Motion;
	bParryStep = Result.Outcome == EGhostGuardOutcome::Parry;
	bAwaitThaw = Combat->IsFrozen();
	if (bParryStep)
	{
		ParryDistance = 0.f;
		Recoil = Result.PushDirection * Motion.Slide;
	}
	else
	{
		const float Distance = FMath::Clamp(Motion.Slide, 0.f, SlideBudget);
		SlideBudget -= Distance;
		Recoil += Result.PushDirection * Distance;
	}
	ContactTime = Now;
	RemainingTravel = 1.f;
	bBraced = false;
	// Arrest player locomotion even when a wall prevents all displacement.
	Combat->Movement->StopMovementImmediately();
	Combat->Character->ConsumeMovementInputVector();
}

bool UGhostGuardComponent::RetainBladeForRecovery()
{
	if (ContactTime < 0. || !Combat || !Combat->bDrawn) return false;
	bDrewBlade = true;
	return true;
}

void UGhostGuardComponent::ClearResistance()
{
	LiftBraceAway = FVector::ZeroVector;
	if (bDrewBlade && !bHolding)
	{
		if (Combat && !Combat->Active) Combat->SetDrawn(false);
		bDrewBlade = false;
	}
	ContactTime = -1.;
	bAwaitThaw = bParryStep = false;
	Recoil = FVector::ZeroVector;
	bBraced = false;
}

float UGhostGuardComponent::ResistancePhase() const
{
	if (ContactTime < 0.) return 1.f;
	if (bAwaitThaw) return 0.f;
	return FMath::Clamp(float(GetWorld()->GetAudioTimeSeconds() - ContactTime) /
		FMath::Max(.01f, Motion.Recovery), 0.f, 1.f);
}

float UGhostGuardComponent::FootworkScale() const
{
	if (ContactTime < 0.) return 1.f;
	const float Age = ResistancePhase() * Motion.Recovery;
	return FMath::SmoothStep(Motion.Brake, Motion.Recovery, Age);
}

void UGhostGuardComponent::UpdateSlide()
{
	if (Recoil.IsNearlyZero() || RemainingTravel <= 0.f) return;
	const float Age = float(GetWorld()->GetAudioTimeSeconds() - ContactTime);
	const float Remaining = FMath::Square(FMath::Max(0.f, 1.f - Age / FMath::Max(.01f, Motion.TravelSeconds)));
	const FVector Step = Recoil * (1.f - Remaining / RemainingTravel);
	const FVector Before = GetOwner()->GetActorLocation();
	const bool bFree = UGhostApproachComponent::SafeStep(*Combat->Character,Step,true);
	if (bParryStep) ParryDistance += FVector::Dist2D(Before,GetOwner()->GetActorLocation());
	if (!bFree)
	{
		bBraced = true;
		Recoil = FVector::ZeroVector;
		return;
	}
	Recoil -= Step;
	RemainingTravel = Remaining;
}

void UGhostGuardComponent::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (!Combat) return;
	if (bLaunchOpening && !InLaunchWindow()) bLaunchOpening = false;
	// A swap, a stun or an interrupted action cannot keep the raised pose.
	if (bPlayer && Combat->IsGuardHeld() && (!GetOwner<ACharacter>()->IsPlayerControlled() ||
		Combat->Movement->IsFalling())) Lower();
	if (bHolding && (Combat->IsStunned() || Combat->Active ||
		Combat->Movement->IsFalling() || StanceSet.Get() != Combat->CurrentSet())) Lower();
	if (bHolding && (UGhostExecutionComponent::Occupied(GetOwner()) || Combat->Health->IsDead())) Lower();
	if (ContactTime >= 0. && !Combat->IsFrozen())
	{
		if (Combat->IsBusy() || !Combat->Character->IsPlayerControlled() || !Combat->Movement->IsMovingOnGround())
			ClearResistance();
		else
		{
			if (bAwaitThaw)
			{
				bAwaitThaw = false;
				ContactTime = GetWorld()->GetAudioTimeSeconds();
			}
			UpdateSlide();
			if (ResistancePhase() >= 1.f) ClearResistance();
		}
	}
	if (!bPlayer && Combat->IsFrozen() && VulnerableUntil > GetWorld()->GetTimeSeconds())
		VulnerableUntil += Delta;
	if (bBreakDrawn && (Combat->Active || Combat->Health->IsDead() || !Combat->IsStunned())) EndBreakPose();
	if (Posture>=100.f || Combat->IsStunned() || Combat->IsFrozen() || Combat->Movement->IsFalling() ||
		UGhostExecutionComponent::Occupied(GetOwner())) return;
	if (bBroken)
	{
		if (GetWorld()->GetTimeSeconds() >= VulnerableUntil && !Combat->IsBusy()) Reset();
	}
	else
	{
		const double Time = GetWorld()->GetTimeSeconds()-PressuredAt-RecoveryDelay;
		if (Time>0.) Posture = FMath::Min(100.f,Posture+RecoveryPerSecond*FMath::Min(Delta,float(Time)));
	}
}
