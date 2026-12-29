#include "Combat/GhostCombatComponent.h"
#include "Training/GhostCombatRecorder.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostBladeHeatComponent.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostThreat.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"

#include "Characters/GhostCharacter.h"
#include "Combat/GhostCommandInputComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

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
	if (!Victim || !Victim->IsMeleeBroken() || !Victim->Health || Victim->Health->IsDead()) return;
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
		Victim->IsMeleeBroken() && !UGhostExecutionComponent::Protected(Broken);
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
	if (CommandInput) CommandInput->ResetHistory();
	if (GhostCommands::IsMotion(Pending.Technique)) Pending = {};
}

void UGhostCombatComponent::ReleaseHeavy()
{
	bHeavyDown = false;
}

void UGhostCombatComponent::SubmitCommand(EGhostCommand Command)
{
	// Any action lowers the guard. Attack keys never open a parry window of their own.
	if (bGuardDown) ReleaseGuard();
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

void UGhostCombatComponent::SubmitGuard()
{
	auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>();
	const bool bEligible = Character && Character->IsPlayerControlled() && Movement && SelectedSet() && Guard &&
		!bGuardDown && !Guard->IsBroken() && !Guard->IsHolding() && !UGhostExecutionComponent::Occupied(Character) &&
		!IsStunned() && !IsFrozen() && !Movement->IsFalling() && !Active && !(Chain && Chain->Pulling()) &&
		!(Approach && Approach->Running());
	if (auto* Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>())
		Recorder->Edge(TEXT("LB"),bEligible,false);
	if (!bEligible) return;
	// Raise first: a refused stance must never leave the held mark or the parry
	// timestamp behind. Both are only meaningful while the guard is actually up.
	Guard->Press();
	if (!Guard->IsHolding()) return;
	// A successful parry spends its edge, not the next distinct raise.
	bClashed = false;
	bGuardDown = true;
	// Only the defense button may arm the instant clash window.
	GuardPressedAt = GetWorld()->GetAudioTimeSeconds();
	GuardInputFrame = GFrameCounter;
	GuardAttack = AttackSerial;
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
	if (UGhostExecutionComponent::Occupied(Character) || IsStunned() || !MoveSet || !Movement || Command == C::None) return;
	const bool bAir = Movement->IsFalling();
	// An unavailable command cannot break an ongoing pull or run-in.
	if (bAir && (Command == C::Launch || (Command == C::Dodge && bAirDodged))) return;
	const bool bSlam = Active && Active->AxeSlam != EGhostAxeSlam::None && Active->bAir;
	if (bSlam && (Command != C::Light || bAutomatic)) return;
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
			(Command != C::Light && Command != C::Heavy && Command != C::Shoot)) return;
	}
	if (Approach && Approach->Running())
	{
		if (Command != C::Dodge && Command != C::Launch) return;
		Approach->Cancel();
	}
	const bool bShoot = Command == C::Shoot;
	auto* Set = bShoot ? (Equipment ? Equipment->Ranged() : nullptr) : SelectedSet();
	if (!Set) return;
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
	if (bSlam)
	{
		// This edge belongs to the first ground cut. Even a blade break must
		// allow the slam to reach its impact before spending its one link.
		Pending = Request;
		ResetDirection();
		return;
	}
	Request.bBreakLink = bFresh && (Command == C::Light || Command == C::Heavy || Command == C::Launch) &&
		CanBreakLink() && !(Chain && Chain->Pulling());
	if (Command == C::Heavy) Request.PressLocation = Character->GetActorLocation();
	const auto Gesture = bFresh && CommandInput
		? CommandInput->Consume(GetWorld()->GetTimeSeconds(), Set->CommandTiming) : T::Normal;
	if (Command == C::Launch)
	{
		if (Set->Launcher.IsNone() || (!Request.bBreakLink && Active && Active->LinkFrom < 0)) return;
		bLaunchDown = true;
		Request.Press = ++LaunchPress;
	}
	else if (bFresh && Command == C::Light && !Request.bBreakLink && !bShootDown && !CanCounter() &&
		!IsMotion(Gesture) && CanLandLight())
		Request.bOnLanding = true;
	else if (Command == C::Heavy && CanCounter() && Set->FindSkill(T::Counter, Command, bAir))
		Request.Technique = T::Counter;
	else if (Command == C::Dodge)
	{
		if (Active && !CanCounter() && Active->DodgeFrom < 0) return;
	}
	else if (IsMotion(Gesture) && Set->FindSkill(Gesture, Command, bAir))
	{
		if (!Request.bBreakLink && Active && Active->LinkFrom < 0 && !Match(*Active, Command, Gesture, Frame, Active->EndFrame, true)) return;
		Request.Technique = Gesture;
		if (Targeting) Request.Direction = Targeting->MovementRotation().Vector();
	}
	else if (Active && (Request.bBreakLink || !(CanCounter() && (bShoot || Command == C::Light))))
	{
		const bool bSwap = Set != ActiveSet;
		if (bSwap && !Request.bBreakLink && Active->LinkFrom < 0 && Active->Action != EGhostAction::Dodge) return;
		// Classify on the button edge, never on the eventual dispatch frame after a freeze.
		if (bFresh && !bClashed && Match(*Active, Command, T::Pause, Frame, Frame, bConfirmed))
			Request.Technique = T::Pause;
		else if (!Request.bBreakLink && !bSwap && !Match(*Active, Command, T::Normal, Frame, Active->EndFrame, true))
		{
			// A final tap during recovery may start a new attack. Never turn a missed rush
			// into a confirmed follow-up or cancel a charge, dive, or assist.
			if (!bFresh || bAir || (Command != C::Light && Command != C::Heavy) || Active->bUninterruptible ||
				(Active->Action != EGhostAction::Dodge && (Active->Action != EGhostAction::Strike || Active->Hits.IsEmpty() ||
					Active->Branches.ContainsByPredicate([Command](const auto& B) { return B.Command == Command && B.bRequireHit; })))) return;
		}
	}
	// A landing tap may be refreshed but always yields to a legal air action.
	const bool bRepeat = bFresh && Command == C::Light && Pending.Input == C::Light &&
		Request.Technique == T::Normal && Pending.Technique == T::Normal && !Pending.bBreakLink;
	if (!Pending.bOnLanding && !bRepeat && Request.Order() <= Pending.Order()) return;
	Pending = Request;
	if (!IsFrozen()) Consume(Frame);
}

bool UGhostCombatComponent::Consume(float From)
{
	using namespace GhostCommands;
	// A late tap belongs to the arrival, never to the flight itself.
	if (Pending.Input == C::None || IsFrozen() || IsStunned() || (Chain && Chain->Pulling())) return false;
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
	if (Pending.Technique == T::Counter)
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
				if (bSwap && ActiveSet && !bShoot && Pending.Technique == T::Pause && !bClashed)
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
	// Input delegates on a frame may be dispatched in either order.
	if (BladeHeat && Active && Active->BeatFrame>=0)
		if (const auto* PC = Cast<APlayerController>(Character->GetController()))
			if (PC->WasInputKeyJustPressed(EKeys::Q) || PC->WasInputKeyJustPressed(EKeys::Gamepad_RightShoulder))
				BladeHeat->Ignite();
	if (bShoot && Set->GroundFire.IsNone() && !bAir && Pending.Technique == T::Normal && Targeting &&
		Pending.Direction.Dot(Targeting->MovementRotation().Vector()) < -.5)
		Next = Set->GroundHeavy;
	bStandaloneLaunch = Pending.Input == C::Launch;
	MovePress = Pending.Press;
	AttackDirection = Pending.Direction.GetSafeNormal2D();
	const bool bLock = Set->OrbitProfile && Pending.Input == C::Heavy;
	const FVector Origin = Pending.PressLocation;
	const bool bCounter = Pending.Technique == T::Counter;
	const bool bRunIn = (Pending.Input == C::Launch || Pending.Input == C::Light) && Pending.Technique == T::Normal;
	Pending = {};
	if (bRunIn && Approach && Approach->Begin(*this,*Set,Next,Broken)) return true;
	if (!StartMove(Set, Next, bCounter, true, Broken)) return false;
	if (bLock)
		if (auto* Blades = Character->FindComponentByClass<UGhostOrbitBladeComponent>())
			Blades->LockReturn(Origin);
	return true;
}
