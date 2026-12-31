#include "Combat/GhostCombatComponent.h"
#include "Training/GhostCombatRecorder.h"
#include "Feedback/GhostCombatTime.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostThreat.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"

#include "Characters/GhostCharacter.h"
#include "Combat/GhostCommandInputComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace GhostCommands
{
	using T = EGhostTechnique;
	using C = EGhostCommand;

	bool IsMotion(T Technique)
	{
		return Technique == T::ForwardForward || Technique == T::BackForward;
	}

	const FGhostBranch* Match(const FGhostMoveDefinition& Move, C Command, T Technique, float From, float To, bool bConfirmed)
	{
		const FGhostBranch* Best = nullptr;
		for (const auto& Branch : Move.Branches)
		{
			if (Branch.Command != Command || Branch.Technique != Technique || Branch.Start > To ||
				From >= Branch.End + 1 || (Branch.bRequireHit && !bConfirmed)) continue;
			if (!Best || Branch.Priority > Best->Priority) Best = &Branch;
		}
		return Best;
	}

	// The old clip supplies the timing, the new grip supplies the move.
	FName Transfer(const FGhostMoveDefinition& Playing, const FGhostBranch& Link,
		const UGhostMoveSetDataAsset& Source, const UGhostMoveSetDataAsset& Destination)
	{
		if (&Source == &Destination) return Link.Next;
		if (const auto* Incoming = Destination.LightAt(Playing.GroundBeat))
		{
			if (const auto* B = Match(*Incoming, Link.Command, Link.Technique, Incoming->StartFrame, Incoming->EndFrame, false))
				return B->Next;
		}
		// A skill such as Return or Elbow can rejoin at beat three without being a light itself.
		if (const auto* Out = Source.Find(Link.Next))
		{
			if (const auto* In = Destination.LightAt(Out->GroundBeat)) return In->ID;
			if (Out->Action == EGhostAction::Launcher) return Destination.Launcher;
		}
		return NAME_None;
	}

	// Weapons without shared ground ordinals keep their authored pause chains.
	static FName CrossPause(const FGhostMoveDefinition& Playing, const UGhostMoveSetDataAsset& Source,
		const UGhostMoveSetDataAsset& Destination, bool bAir)
	{
		const EGhostAction Strike = bAir ? EGhostAction::AirStrike : EGhostAction::Strike;
		if (Playing.Action != Strike || Playing.bAir != bAir || !Source.GroundFire.IsNone() ||
			!Destination.GroundFire.IsNone()) return NAME_None;

		auto* Out = Source.Find(bAir ? Source.AirLight : Source.GroundLight);
		auto* In = Destination.Find(bAir ? Destination.AirLight : Destination.GroundLight);
		// Walk the normal light links together. Bound the search for looping move sets.
		for (int32 Beat = 0; Out && In && Beat < Source.Moves.Num(); ++Beat)
		{
			if (Out->Action != Strike || In->Action != Strike) break;
			if (Out->ID == Playing.ID)
			{
				const auto* Branch = Match(*In, C::Light, T::Pause, In->StartFrame, In->EndFrame, true);
				const auto* Skill = Branch ? Destination.Find(Branch->Next) : nullptr;
				if (Skill && Skill->Action == Strike && Skill->bAir == bAir) return Skill->ID;
				break;
			}
			const auto* OldLink = Match(*Out, C::Light, T::Normal, Out->StartFrame, Out->EndFrame, true);
			const auto* NewLink = Match(*In, C::Light, T::Normal, In->StartFrame, In->EndFrame, true);
			if (!OldLink || !NewLink) break;
			Out = Source.Find(OldLink->Next);
			In = Destination.Find(NewLink->Next);
		}
		return NAME_None;
	}
}

int32 UGhostCombatComponent::FBufferedCommand::Order() const
{
	if (Input == EGhostCommand::None) return 0;
	if (bAutomatic) return 1;
	if (Input == EGhostCommand::Dodge) return 6;
	if (Technique == EGhostTechnique::Counter || bBreakLink) return 5;
	if (GhostCommands::IsMotion(Technique)) return 4;
	return Technique == EGhostTechnique::Pause ? 3 : 2;
}

void UGhostCombatComponent::GrantBreakLink(ACharacter* Broken)
{
	if (!Character || !Character->IsPlayerControlled() || IsStunned() || (!Active && !CanCounter()) ||
		!IsValid(Broken) || Broken == Character || (Approach && Approach->Running())) return;
	const auto* Victim = Broken->FindComponentByClass<UGhostCombatComponent>();
	if (!Victim || !Victim->IsDefenseBroken() || !Victim->Health || Victim->Health->IsDead()) return;
	// An area strike has a single follow-up. Prefer the intended target over a
	// bystander and never accumulate several cancels from the same swing.
	const auto* Lock = Targeting ? Targeting->GetLockedTarget() : nullptr;
	if (Lock && Lock != Broken) return;
	if (CanBreakLink() && Target.Get() != Broken) return;
	BreakLinkTarget = Broken;
	BreakLinkAttack = AttackSerial;
	BreakLinkReset = Victim->ResetSerial;
}

bool UGhostCombatComponent::CanBreakLink() const
{
	auto* Broken = BreakLinkTarget.Get();
	if (!Broken || AttackSerial != BreakLinkAttack || (!Active && !CanCounter()) || IsStunned()) return false;
	const auto* Lock = Targeting ? Targeting->GetLockedTarget() : nullptr;
	if (Lock && Lock != Broken) return false;
	const auto* Victim = Broken->FindComponentByClass<UGhostCombatComponent>();
	return Victim && Victim->ResetSerial == BreakLinkReset && Victim->Health && !Victim->Health->IsDead() &&
		Victim->IsDefenseBroken() && !UGhostExecutionComponent::Protected(Broken);
}

void UGhostCombatComponent::ClearBreakLink()
{
	BreakLinkTarget.Reset();
	if (Pending.bBreakLink) Pending = {};
}

void UGhostCombatComponent::RecordDirection(FVector2D Axis)
{
	if (!CommandInput || !MoveSet) return;
	CommandInput->Record(Axis, GetWorld()->GetTimeSeconds(), MoveSet->CommandTiming);
	if (IsStunned()) CommandInput->ResetHistory();
}

void UGhostCombatComponent::ResetDirection()
{
	// Lock changes, handoffs and incoming hits invalidate target-bound input.
	DelayedRise = {};
	RiseCorrectionLeft = 0.f;
	if (CommandInput) CommandInput->ResetHistory();
	if (GhostCommands::IsMotion(Pending.Technique)) Pending = {};
}

void UGhostCombatComponent::TraceInput(const TCHAR* Event, EGhostCommand Input, bool bAuto, FName Next) const
{
#if !UE_BUILD_SHIPPING
	static const bool bLog = FParse::Param(FCommandLine::Get(), TEXT("GhostInputLog"));
	if (!bLog || !Character || !Character->IsPlayerControlled()) return;
	const auto* World = GetWorld();
	const auto* Clock = World->GetSubsystem<UGhostCombatTime>();
	UE_LOG(LogTemp, Display, TEXT("GHOST_INPUT frame=%llu real=%.4f game=%.4f event=%s input=%s auto=%d grip=%s move=%s key=%.2f serial=%u window=%d target=%s pending=%s ms=%.1f held=%d swap=%d candidate=%s next=%s stop=%.3f rate=%.3f"),
		GFrameCounter,World->GetRealTimeSeconds(),World->GetTimeSeconds(),Event,*UEnum::GetValueAsString(Input),bAuto,
		*GetNameSafe(SelectedSet()),*CurrentMove().ToString(),Frame,AttackSerial,LastWindow,*GetNameSafe(Target.Get()),
		*UEnum::GetValueAsString(Pending.Input),Pending.Remaining*1000.f,bShootDown,Change.Requested(),
		*UEnum::GetValueAsString(Pending.OnSwap.Input),*Next.ToString(),FreezeRemaining,Clock ? Clock->Rate() : 1.f);
#endif
}

void UGhostCombatComponent::ReleaseShoot()
{
	bShootDown = false;
	TraceInput(TEXT("release"),EGhostCommand::Shoot);
}

void UGhostCombatComponent::ReleaseHeavy()
{
	bHeavyDown = false;
	TraceInput(TEXT("release"),EGhostCommand::Heavy);
}

void UGhostCombatComponent::QueuePlayerAttack(EGhostCommand Command)
{
	bCollectingAttack = true;
	SubmitCommand(Command);
}

void UGhostCombatComponent::FlushPlayerAttack()
{
	if (!bCollectingAttack) return;
	bCollectingAttack = false;
	if (Change.Requested()) return;
	// The wheel never arrived in this input pass. A later scroll cannot
	// resurrect a button that lost the ordinary same-grip priority check.
	Pending.OnSwap = {};
	Consume(Frame);
}

void UGhostCombatComponent::SubmitCommand(EGhostCommand Command)
{
	// Only an action that actually starts may suspend a held stance.
	if (bGuardDown && GuardInputFrame == GFrameCounter && !CanCounter()) return;
	const bool bAttack = Command == EGhostCommand::Light || Command == EGhostCommand::Heavy;
	const bool bEligible = bAttack && Character && Character->IsPlayerControlled() && Movement && SelectedSet() && (Active || !IsBusy()) &&
		!UGhostExecutionComponent::Occupied(Character) && !IsStunned() && !IsFrozen() && !CanCounter() &&
		!bShootDown && (Command != EGhostCommand::Heavy || !bHeavyDown) && FGhostThreat::CanPress(Active,Frame);
	if (auto* Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>())
	{
		const FName Key = Command == EGhostCommand::Light ? TEXT("X") : Command == EGhostCommand::Heavy ? TEXT("Y") :
			Command == EGhostCommand::Dodge ? TEXT("SHIFT") : Command == EGhostCommand::Launch ? TEXT("CTRL") : TEXT("F");
		Recorder->Edge(Key,!bAttack || bEligible,Command == EGhostCommand::Heavy && bHeavyDown);
	}
	QueueCommand(Command, false);
}

bool UGhostCombatComponent::TrySprintFromDodge()
{
	if (IsCounterShifting() || !IsGroundDodging() ||
		!Movement->IsMovingOnGround() || IsFrozen() || IsStunned() || bGuardDown ||
		Pending.Input != EGhostCommand::None || Change.Requested() || UGhostExecutionComponent::Occupied(Character))
		return false;

	const float Seconds = (Frame - Active->StartFrame) / (Active->FPS() * Active->Rate);
	if (Seconds < FMath::Max(Active->TravelDelay + Active->TravelSeconds, Active->InvulnerableSeconds)) return false;
	FinishMove(false);
	return !IsBusy();
}

bool UGhostCombatComponent::CanRaiseAt(float AtFrame, bool bFresh) const
{
	if (!Active) return true;
	const auto& M = *Active;
	if (M.bAir || M.bUninterruptible || M.GuardCancel == EGhostGuardCancel::Locked) return false;
	using A = EGhostAction;
	if (M.Action == A::Charge) return bFresh;
	if (M.Action != A::Strike && M.Action != A::Launcher && M.Action != A::Shoot) return false;
	if (bFresh && (M.GuardCancel == EGhostGuardCancel::Immediate ||
		(M.GuardCancel == EGhostGuardCancel::Automatic &&
			(M.GroundBeat || M.ID == ActiveSet->LandingLight)))) return true;
	if (M.Hits.IsEmpty()) return false;
	// A deliberate press can cut a flurry between hits. Holding through a
	// strike always lets the entire attack play out before ordinary defense.
	bool bPassedHit = false;
	for (const auto& H : M.Hits)
	{
		if (AtFrame >= H.End + 1.f) bPassedHit = true;
		else if (!bFresh || AtFrame >= H.Start) return false;
	}
	return bPassedHit;
}

void UGhostCombatComponent::LeaveStanceForAction()
{
	if (!bGuardDown) return;
	GuardPressedAt = -1.;
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->Suspend();
}

void UGhostCombatComponent::RememberGuardLink(float AtFrame)
{
	GuardLink = {};
	if (!Active || Active->Action != EGhostAction::Strike || Active->Hits.IsEmpty()) return;
	if (AtFrame < Active->Hits[0].Start && !bConfirmed)
	{
		// Cancelling the wind-up cannot skip a light or earn a heavy exit.
		ResumeLight = Active->GroundBeat;
		return;
	}
	if (!bSwapStrike && !Active->Branches.IsEmpty())
		GuardLink = { ActiveSet.Get(), Active->ID, GetWorld()->GetTimeSeconds(), AtFrame, bConfirmed };
}

FName UGhostCombatComponent::GuardBranch(EGhostCommand Button, EGhostTechnique Technique) const
{
	if (Active || !GuardLink.Set.IsValid() || GuardLink.Set.Get() != SelectedSet()) return NAME_None;
	const auto* M = GuardLink.Set->Find(GuardLink.Move);
	if (!M) return NAME_None;
	const float Key = GuardLink.Frame + float(GetWorld()->GetTimeSeconds()-GuardLink.Start)*M->FPS()*M->Rate;
	// An early follow-up still takes the normal link. A pause is earned only
	// at the actual press, even though the held stance replaced the recovery.
	const float To = Technique == EGhostTechnique::Normal ? Key + M->BufferSeconds*M->FPS()*M->Rate : Key;
	const auto* B = GhostCommands::Match(*M,Button,Technique,Key,To,GuardLink.bHit);
	return B ? B->Next : NAME_None;
}

bool UGhostCombatComponent::TryRaiseGuard(float AtFrame)
{
	if (IsCounterShifting() || !bGuardDown || !Character || !Character->IsPlayerControlled() || !Movement->IsMovingOnGround() ||
		IsStunned() || UGhostExecutionComponent::Occupied(Character) || (Chain && Chain->Pulling())) return false;
	auto* Guard = Character->FindComponentByClass<UGhostGuardComponent>();
	if (!Guard || Guard->IsHolding() || Guard->IsBroken()) return false;
	const double Press = GuardPressedAt;
	const bool bFresh = Press >= 0. && GetWorld()->GetAudioTimeSeconds()-Press <= GuardBufferSeconds;
	if (!CanRaiseAt(AtFrame,bFresh)) return false;
	if (!bFresh && (Change.Requested() || Pending.Input != EGhostCommand::None || bShootDown || bChase)) return false;

	if (Active || Change.Requested() || (Approach && Approach->Running()))
	{
		RememberGuardLink(AtFrame);
		FinishMove(false);
		if (Equipment) Equipment->Present(SelectedSet());
	}
	GuardPressedAt = bFresh ? Press : -1.;
	Guard->Press();
	return Guard->IsHolding();
}

void UGhostCombatComponent::SubmitGuard()
{
	auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>();
	const bool bEligible = !IsCounterShifting() && Character && Character->IsPlayerControlled() && Movement && Movement->IsMovingOnGround() &&
		SelectedSet() && Guard && !bGuardDown && !Guard->IsBroken() && !UGhostExecutionComponent::Occupied(Character) &&
		!IsStunned() && !(Chain && Chain->Pulling()) && (!Active || (!Active->bAir &&
		!Active->bUninterruptible && Active->GuardCancel != EGhostGuardCancel::Locked &&
		(Active->Action == EGhostAction::Strike || Active->Action == EGhostAction::Launcher ||
		 Active->Action == EGhostAction::Shoot || Active->Action == EGhostAction::Charge)));
	if (auto* Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>())
		Recorder->Edge(TEXT("LB"),bEligible,bGuardDown,0.f,bEligible && !CanRaiseAt(Frame,true));
	if (!bEligible) return;

	// Exactly one edge, measured on the pause-aware real clock, even when
	// a committed swing delays raising the weapon until its recovery.
	bGuardDown = true;
	GuardPressedAt = GetWorld()->GetAudioTimeSeconds();
	GuardInputFrame = GFrameCounter;
	bCollectingAttack = false;
	Pending = {};
	DelayedRise = {};
	bShootDown = bChase = bHeavyDown = bLaunchDown = false;
	// Don't let the wheel commit a preview while a heavy is finishing.
	if (Active && Change.Requested()) CancelWeaponChange();
	TryRaiseGuard(Frame);
}

void UGhostCombatComponent::ReleaseGuard()
{
	bGuardDown = false;
	GuardPressedAt = -1.;
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>(); Guard && Guard->IsHolding())
		Guard->Release();
}

bool UGhostCombatComponent::ShouldReserveLandingLight(const UGhostMoveSetDataAsset& Set) const
{
	if (!InAirDescent() || Movement->Velocity.Z >= 0 || Set.LandingLight.IsNone() ||
		(Active && (Active->Action != EGhostAction::AirStrike || Active->bUninterruptible))) return false;
	const auto* Next = Set.Find(Set.AirLight);
	if (Next && Next->AxeSlam != EGhostAxeSlam::None) return false;
	if (Active && &Set == ActiveSet.Get())
	{
		const auto* B = GhostCommands::Match(*Active, EGhostCommand::Light, EGhostTechnique::Normal, Frame, Active->EndFrame, bConfirmed);
		if (!B) return false;
		Next = Set.Find(B->Next);
	}
	if (!Next || Next->Hits.IsEmpty() || Next->FPS() <= 0.f || Next->Rate <= 0.f) return false;
	// Wait for the ground only if this edge could survive to landing but not connect in the air.
	const float Window = FMath::Min(Active ? Active->BufferSeconds : .2f,
		(Next->Hits[0].Start - Next->StartFrame) / (Next->FPS() * Next->Rate));
	if (Window <= 0.f) return false;
	const double Distance = -Movement->Velocity.Z * Window - .5 * Movement->GetGravityZ() * Window * Window;
	FFindFloorResult Floor;
	Movement->ComputeFloorDist(Character->GetActorLocation(), Distance, Distance, Floor, Character->GetSimpleCollisionRadius());
	return Floor.IsWalkableFloor() && Floor.GetDistanceToFloor() <= Distance;
}

void UGhostCombatComponent::QueueCommand(EGhostCommand Command, bool bAutomatic)
{
	using namespace GhostCommands;
	TraceInput(TEXT("press"),Command,bAutomatic);
	auto Reject = [&](const TCHAR* Why) { TraceInput(Why,Command,bAutomatic); };
	if (UGhostExecutionComponent::Occupied(Character) || IsStunned() || !MoveSet || !Movement || Command == C::None) return Reject(TEXT("unavailable"));
	// A shift already has a walkable destination. Buffer against the landing
	// stance even when the original perfect dodge was airborne.
	const bool bAir = Movement->IsFalling() && !IsCounterShifting();
	// An unavailable command cannot break an ongoing pull or run-in.
	if (bAir && (Command == C::Launch || (Command == C::Dodge && bAirDodged))) return Reject(TEXT("air-restricted"));
	if (IsCounterShifting() && (bAutomatic || Command == C::Dodge)) return Reject(TEXT("counter-shift"));
	if (Command == C::Launch && !bAutomatic && BufferDelayedRise()) return;
	const bool bSlam = Active && Active->AxeSlam != EGhostAxeSlam::None && Active->bAir;
	if (bSlam && (Command != C::Light || bAutomatic)) return Reject(TEXT("slam-locked"));
	if (Chain && Chain->Pulling())
	{
		if (Command == C::Dodge)
		{
			Chain->Cancel();
			Pending = {};
			bShootDown = false;
			SetHang(0);
		}
		else if (bAutomatic || !Chain->CanBufferAttack() ||
			(Command != C::Light && Command != C::Heavy && Command != C::Shoot)) return Reject(TEXT("pull"));
	}
	if (Approach && Approach->Running())
	{
		if (Command != C::Dodge && Command != C::Launch) return Reject(TEXT("approach"));
		Approach->Cancel();
	}
	const bool bShoot = Command == C::Shoot;
	auto* Set = bShoot ? (Equipment ? Equipment->Ranged() : nullptr) : SelectedSet();
	if (!Set) return Reject(TEXT("no-set"));
	// A deliberate attack after a quiet wheel selection still gets the
	// normal cross-grip entry, including a wheel and button on one frame.
	if (!bAutomatic && Command != C::Dodge && DelayedRise.GripFrom.IsValid() &&
		!Change.Requested() && CanDelayRise()) Change.From = DelayedRise.GripFrom;
	const bool bFresh = !bAutomatic && (!bShoot || !bShootDown);
	if (bShoot) bShootDown = true;
	if (Command == C::Heavy)
	{
		bHeavyDown = true;
		++HeavyPress;
	}

	const FVector Direction = Character->IsA<AGhostCharacter>()
		? CastChecked<AGhostCharacter>(Character)->GetCombatDirection() : Character->GetLastMovementInputVector();
	FBufferedCommand Request{Command, Active ? Active->BufferSeconds : .2f, HeavyPress, Direction, T::Normal, bAutomatic};
	if (bShoot && bFresh && Character->IsPlayerControlled() && Set != SelectedSet())
	{
		const auto* Party = Character->FindComponentByClass<UGhostPartyComponent>();
		if (!Party || !Party->IsMage()) Request.ShotGrip = SelectedSet();
	}
	if (bSlam)
	{
		// This edge belongs to the first ground cut. Even a blade break must
		// allow the slam to reach its impact before spending its one link.
		Pending = Request;
		TraceInput(TEXT("landing-buffer"),Command,bAutomatic);
		ResetDirection();
		return;
	}
	Request.bBreakLink = bFresh && (Command == C::Light || Command == C::Heavy || Command == C::Launch) &&
		CanBreakLink() && !(Chain && Chain->Pulling());
	if (Command == C::Heavy) Request.PressLocation = Character->GetActorLocation();
	const auto Gesture = bFresh && CommandInput
		? CommandInput->Consume(GetWorld()->GetTimeSeconds(), Set->CommandTiming) : T::Normal;
	// Keep the tie conditional until the final wheel choice. The outgoing
	// move's branches do not determine which exits the incoming grip has.
	// No extra command survives the shot itself.
	const bool bManualStrike = bFresh && (Command == C::Light || Command == C::Heavy || Command == C::Launch);
	const bool bSlamConversion = Change.Requested() && bAir && Command == C::Heavy && !bAutomatic &&
		!Set->AirSwap.IsNone() && Set->AirSwap == Set->AirLight;
	if (bManualStrike && !bShootDown && Pending.ShotGrip.IsValid() &&
		(bCollectingAttack || Change.Requested()) &&
		(Pending.OnSwap.Input == C::None || (bSlamConversion && Pending.OnSwap.Input == C::Light)))
	{
		Pending.OnSwap = {Command, Command == C::Launch ? LaunchPress + 1 : Request.Press, Direction};
		TraceInput(TEXT("swap-candidate"),Command);
	}
	if (Command == C::Heavy && CanCounter() && Set->FindSkill(T::Counter, Command, bAir))
	{
		if (Change.Requested()) CancelWeaponChange();
		Request.Technique = T::Counter;
	}
	else if (Change.Requested() && !bAutomatic && Command != C::Dodge && !bShoot)
	{
		// A buffered manual edge belongs to the selected weapon's exit. Don't
		// reject it against the outgoing grip or lose it during a long swing.
		if (Command == C::Launch)
		{
			bLaunchDown = true;
			Request.Press = ++LaunchPress;
		}
		else if (IsMotion(Gesture) && Set->FindSkill(Gesture, Command, bAir)) Request.Technique = Gesture;
		else if (Active && Match(*Active, Command, T::Pause, Frame, Frame, bConfirmed))
			Request.Technique = T::Pause;
	}
	else if (Command == C::Launch)
	{
		if (Set->Launcher.IsNone() || (!IsCounterShifting() && !Request.bBreakLink && Active && Active->LinkFrom < 0)) return Reject(TEXT("launcher-locked"));
		bLaunchDown = true;
		Request.Press = ++LaunchPress;
	}
	else if (bFresh && Command == C::Light && !Request.bBreakLink && !bShootDown && !CanCounter() &&
		!IsMotion(Gesture) && CanLandLight())
		Request.bOnLanding = true;
	else if (Command == C::Dodge)
	{
		if (Active && !CanCounter() && Active->DodgeFrom < 0) return Reject(TEXT("dodge-locked"));
	}
	else if (IsMotion(Gesture) && Set->FindSkill(Gesture, Command, bAir))
	{
		if (!Request.bBreakLink && Active && Active->LinkFrom < 0 && !Match(*Active, Command, Gesture, Frame, Active->EndFrame, true)) return Reject(TEXT("motion-locked"));
		Request.Technique = Gesture;
		if (Targeting) Request.Direction = Targeting->MovementRotation().Vector();
	}
	else if (!IsCounterShifting() && Active && (Request.bBreakLink || !(CanCounter() && (bShoot || Command == C::Light))))
	{
		const bool bSwap = Set != ActiveSet;
		if (bSwap && !Request.bBreakLink && Active->LinkFrom < 0 && Active->Action != EGhostAction::Dodge) return Reject(TEXT("swap-locked"));
		// Classify on the button edge, never on the eventual dispatch frame after a freeze.
		if (bFresh && Match(*Active, Command, T::Pause, Frame, Frame, bConfirmed))
			Request.Technique = T::Pause;
		else if (!Request.bBreakLink && !bSwap && !Match(*Active, Command, T::Normal, Frame, Active->EndFrame, true))
		{
			// A final tap during recovery may start a new attack. Never turn a missed rush
			// into a confirmed follow-up or cancel a charge, dive, or assist.
			if (!bFresh || bAir || (Command != C::Light && Command != C::Heavy) || Active->bUninterruptible ||
				(Active->Action != EGhostAction::Dodge && (Active->Action != EGhostAction::Strike || Active->Hits.IsEmpty() ||
					Active->Branches.ContainsByPredicate([Command](const auto& B) { return B.Command == Command && B.bRequireHit; })))) return Reject(TEXT("no-branch"));
		}
	}
	if (!Active && !bAir && !Change.Requested() && !CanCounter() && !Request.bBreakLink &&
		Request.Technique == T::Normal && (Command == C::Heavy || Command == C::Light))
	{
		Request.GuardExit = GuardBranch(Command,T::Pause);
		if (Request.GuardExit.IsNone()) Request.GuardExit = GuardBranch(Command,T::Normal);
	}
	// A landing tap may be refreshed but always yields to a legal air action.
	const bool bRepeat = bFresh && Command == C::Light && Pending.Input == C::Light &&
		Request.Technique == T::Normal && Pending.Technique == T::Normal && !Pending.bBreakLink;
	// A deliberate slam conversion supersedes a mash already waiting for landing.
	const bool bConvert = bSlamConversion && Pending.Input == C::Light;
	// The swap entry can already have started while its follow-up is still
	// buffered. A tap made on this new grip has no such exception.
	const bool bAfterSwap = bManualStrike && bSwapStrike && !Change.Requested() && ActiveSet == Set &&
		CanReplaceShot(*Set, Command, bAir);
	// During the shift the wheel selects a grip without playing a swap attack.
	// The first deliberate strike on that grip can replace the outgoing counter.
	const bool bNewGrip = IsCounterShifting() && bManualStrike && Shift.PendingGrip.IsValid() && Shift.PendingGrip.Get() != Set;
	if (!bNewGrip && !bAfterSwap && !bConvert && !Pending.bOnLanding && !bRepeat && Request.Order() <= Pending.Order()) return Reject(TEXT("priority"));
	DelayedRise = {};
	Pending = Request;
	if (IsCounterShifting())
	{
		Shift.PendingGrip = SelectedSet();
		ReleaseShiftPose();
	}
	TraceInput(TEXT("enqueue"),Command,bAutomatic);
	if (Command == C::Dodge && Change.Requested()) CancelWeaponChange();
	if (!IsFrozen() && !bCollectingAttack) Consume(Frame);
}

bool UGhostCombatComponent::Consume(float From)
{
	using namespace GhostCommands;
	// A late tap belongs to the arrival, never to the flight itself.
	if (Pending.Input == C::None || IsCounterShifting() || Change.Requested() || IsFrozen() || IsStunned() || (Chain && Chain->Pulling())) return false;
	if (RiseCorrectionLeft > 0.f && Pending.Input != C::Dodge) return false;
	if (bSwapStrike && Frame < Active->LinkFrom && Pending.Input != C::Dodge) return false;
	if (Active && Active->AxeSlam != EGhostAxeSlam::None &&
		(Active->bAir || (!bConfirmed && !Active->Hits.IsEmpty() && Frame <= Active->Hits.Last().End))) return false;
	const bool bAir = Movement->IsFalling();
	if (Pending.bOnLanding && !bAir) return ConsumeLandingLight();
	FName Next;
	const bool bShoot = Pending.Input == C::Shoot;
	auto* Set = bShoot ? Equipment->Ranged() : SelectedSet();
	if (!Set) return false;
	// Re-evaluate at dispatch: a tap can enter the buffer well above the floor,
	// or a moving platform can leave the predicted trajectory during recovery.
	if (bAir && Pending.Input == C::Light && Pending.Technique == T::Normal &&
		!Pending.bAutomatic && !Pending.bBreakLink && !CanCounter())
	{
		Pending.bOnLanding = ShouldReserveLandingLight(*Set);
		if (Pending.bOnLanding) return false;
	}
	// Recheck after hit stop and resolve the currently selected grip. A queued
	// opener must not turn into an unrelated attack if the victim was reset.
	if (Pending.bBreakLink && !CanBreakLink())
	{
		ClearBreakLink();
		return false;
	}
	ACharacter* Broken = Pending.bBreakLink ? BreakLinkTarget.Get() : nullptr;
	if (!Active && !bAir && !Pending.GuardExit.IsNone() && Set->Find(Pending.GuardExit))
		Next = Pending.GuardExit;
	else if (Pending.Technique == T::Counter)
	{
		if (!CanCounter())
		{
			Pending = {};
			return false;
		}
		const auto* Branch = Active && Set == ActiveSet
			? Match(*Active, Pending.Input, T::Counter, From, Frame, bConfirmed) : nullptr;
		if (Branch) Next = Branch->Next;
		else if (const auto* Skill = Set->FindSkill(T::Counter, Pending.Input, bAir))
			Next = CounterFromLeft() || Skill->Alternate.IsNone() ? Skill->Move : Skill->Alternate;
	}
	else if (Pending.Input == C::Launch)
	{
		if (bAir || (!Broken && Active && (Active->LinkFrom < 0 || Frame < Active->LinkFrom))) return false;
		Next = Set->Launcher;
	}
	else if (Pending.Input == C::Dodge)
	{
		if (Active && !CanCounter() && (Active->DodgeFrom < 0 || Frame < Active->DodgeFrom)) return false;
		if (bAir && bAirDodged) return false;
		if ((bAir ? Set->AirDodges : Set->GroundDodges).IsEmpty()) Set = MoveSet;
		const auto& Dodges = bAir ? Set->AirDodges : Set->GroundDodges;
		const FVector Dir = Pending.Direction.IsNearlyZero() ? -Character->GetActorForwardVector() : Pending.Direction;
		const float LocalYaw = Character->GetActorQuat().UnrotateVector(Dir).Rotation().Yaw;
		const int32 Sector = (FMath::RoundToInt(LocalYaw / 45.f) + 8) % 8;
		if (Dodges.IsValidIndex(Sector)) Next = Dodges[Sector];
	}
	else if (IsMotion(Pending.Technique))
	{
		const auto* Branch = Active && ActiveSet == Set
			? Match(*Active, Pending.Input, Pending.Technique, From, Frame, bConfirmed) : nullptr;
		if (Branch) Next = Branch->Next;
		else
		{
			if (!Broken && Active && (Active->LinkFrom < 0 || Frame < Active->LinkFrom)) return false;
			if (const auto* Skill = Set->FindSkill(Pending.Technique, Pending.Input, bAir)) Next = Skill->Move;
		}
	}
	else
	{
		const bool bSwap = Active && Set != ActiveSet;
		const bool bEarly = Broken || (CanCounter() && (bShoot || Pending.Input == C::Light));
		const bool bShared = bSwap && !bAir && !bShoot && ActiveSet && ActiveSet->LightAt(1) && Set->LightAt(1);
		const auto* Link = Active ? Match(*Active, Pending.Input, Pending.Technique, From,
			bEarly ? Active->EndFrame : Frame, bConfirmed) : nullptr;
		if (Link && (!bSwap || bShared))
			Next = Transfer(*Active, *Link, *ActiveSet, *Set);

		if (Next.IsNone())
		{
			if (Active && !bEarly)
			{
				// A grip change cannot evade the outgoing move's hit-confirm requirement.
				if (!bConfirmed && Active->Branches.ContainsByPredicate([&](const auto& B)
					{ return B.Command == Pending.Input && B.Technique == Pending.Technique && B.bRequireHit; })) return false;
				if (bSwap && Active->Action != EGhostAction::Dodge)
				{
					if (Active->LinkFrom < 0 || Frame < Active->LinkFrom) return false;
					if (bShared && Active->GroundBeat && Match(*Active, Pending.Input, Pending.Technique, From, Active->EndFrame, true))
						return false;
				}
				else
				{
					if (bAir || bShoot || Pending.Technique != T::Normal) return false;
					if (Active->Action == EGhostAction::Dodge)
					{
						if (Frame < (Active->LinkFrom >= 0 ? Active->LinkFrom : Active->EndFrame)) return false;
					}
					else if (Active->Action != EGhostAction::Strike || Active->bUninterruptible ||
						Active->Hits.IsEmpty() || Frame <= Active->Hits.Last().End ||
						Frame < (Active->LinkFrom >= 0 ? Active->LinkFrom : Active->EndFrame) ||
						Match(*Active, Pending.Input, Pending.Technique, From, Active->EndFrame, true)) return false;
				}
			}
			if (bShoot && !Set->GroundFire.IsNone()) Next = bAir ? Set->AirFire : Set->GroundFire;
			else if (bShoot || Pending.Input == C::Light)
			{
				if (bSwap && ActiveSet && !bShoot && Pending.Technique == T::Pause)
					Next = CrossPause(*Active, *ActiveSet, *Set, bAir);
				if (!bShoot && !bAir && Next.IsNone() && ResumeLight &&
					((Active && Active->Action == EGhostAction::Strike) || GetWorld()->GetTimeSeconds() <= ResumeUntil))
					if (const auto* Resume = Set->LightAt(ResumeLight)) Next = Resume->ID;
				if (Next.IsNone()) Next = bAir ? Set->AirLight : Set->GroundLight;
			}
			else if (!bAir && !Set->WaveCharge.IsNone()) Next = Set->WaveCharge;
			else Next = bAir ? Set->AirHeavy : Set->GroundHeavy;
		}
	}

	if (Next.IsNone()) return false;
	ACharacter* ShiftTarget = Pending.Input != C::Dodge ? ShiftOpeningTarget() : nullptr;
	if (!ShiftTarget && bShoot && Set->GroundFire.IsNone() && !bAir && Pending.Technique == T::Normal && Targeting &&
		Pending.Direction.Dot(Targeting->MovementRotation().Vector()) < -.5)
		Next = Set->GroundHeavy;
	bStandaloneLaunch = Pending.Input == C::Launch;
	MovePress = Pending.Press;
	AttackDirection = ShiftTarget ? (ShiftTarget->GetActorLocation() - Character->GetActorLocation()).GetSafeNormal2D()
		: Pending.Direction.GetSafeNormal2D();
	const bool bLock = Set->OrbitProfile && Pending.Input == C::Heavy;
	const FVector Origin = Pending.PressLocation;
	const bool bCounter = Pending.Technique == T::Counter;
	const bool bRunIn = Pending.GuardExit.IsNone() && (Pending.Input == C::Launch || Pending.Input == C::Light) && Pending.Technique == T::Normal;
	ACharacter* Opening = Approach && !bAir && (bCounter || (Pending.Technique == T::Normal &&
		(Pending.Input == C::Light || (Broken && Pending.Input == C::Launch))))
		? Approach->OpeningTarget(*this,*Set,Next,Broken) : nullptr;
	TraceInput(TEXT("consume"),Pending.Input,Pending.bAutomatic,Next);
	Pending = {};
	if (!ShiftTarget && !Opening && bRunIn && Approach && Approach->Begin(*this,*Set,Next,Broken)) return true;
	if (!StartMove(Set, Next, bCounter, true, ShiftTarget ? ShiftTarget : Opening ? Opening : Broken)) return false;
	if (bLock)
		if (auto* Blades = Character->FindComponentByClass<UGhostOrbitBladeComponent>())
			Blades->LockReturn(Origin);
	return true;
}
