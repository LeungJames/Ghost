#include "Combat/GhostCombatComponent.h"
#include "Training/GhostCombatRecorder.h"
#include "Combat/GhostGuardComponent.h"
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

	// Carry the beat of a confirmed light chain into the incoming weapon. Only
	// the outgoing clip supplies timing; the new grip supplies its own skill.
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
	if (Technique == EGhostTechnique::Counter) return 5;
	if (GhostCommands::IsMotion(Technique)) return 4;
	return Technique == EGhostTechnique::Pause ? 3 : 2;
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
		!Guard->IsBroken() && !Guard->IsHolding() && !UGhostExecutionComponent::Occupied(Character) &&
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
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->Release();
}

void UGhostCombatComponent::QueueCommand(EGhostCommand Command, bool bAutomatic)
{
	using namespace GhostCommands;
	if (UGhostExecutionComponent::Occupied(Character) || IsStunned() || !MoveSet || !Movement || Command == C::None) return;
	const bool bAir = Movement->IsFalling();
	// An unavailable command cannot break an ongoing pull or run-in.
	if (bAir && (Command == C::Launch || (Command == C::Dodge && bAirDodged))) return;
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
			(Command != C::Light && Command != C::Heavy && Command != C::Shoot) ||
			(bAir && Command == C::Light && !HasAirStrikeRemaining())) return;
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
	if (Command == C::Heavy) Request.PressLocation = Character->GetActorLocation();
	const auto Gesture = bFresh && CommandInput
		? CommandInput->Consume(GetWorld()->GetTimeSeconds(), Set->CommandTiming) : T::Normal;
	if (Command == C::Launch)
	{
		if (Set->Launcher.IsNone() || (Active && Active->LinkFrom < 0)) return;
		bLaunchDown = true;
		Request.Press = ++LaunchPress;
	}
	else if (bAir && Command == C::Light && !HasAirStrikeRemaining())
	{
		// Only a fresh plain tap during free fall may open a ground combo.
		if (Active || bShootDown || IsMotion(Gesture)) return;
		Request.bOnLanding = true;
	}
	else if (Command == C::Heavy && CanCounter() && Set->FindSkill(T::Counter, Command, bAir))
		Request.Technique = T::Counter;
	else if (Command == C::Dodge)
	{
		if (Active && !CanCounter() && Active->DodgeFrom < 0) return;
	}
	else if (IsMotion(Gesture) && Set->FindSkill(Gesture, Command, bAir))
	{
		if (Active && Active->LinkFrom < 0 && !Match(*Active, Command, Gesture, Frame, Active->EndFrame, true)) return;
		Request.Technique = Gesture;
		if (Targeting) Request.Direction = Targeting->MovementRotation().Vector();
	}
	else if (Active && !(CanCounter() && (bShoot || Command == C::Light)))
	{
		if (Set != ActiveSet)
		{
			if (Active->LinkFrom < 0) return;
			if (bFresh && Command == C::Light && bConfirmed && !bClashed && Frame >= Active->LinkFrom &&
				Match(*Active, Command, T::Pause, Frame, Frame, true))
				Request.Technique = T::Pause;
		}
		// Classify on the actual button edge. Waiting for a link or a hit stop must not turn an early tap into a pause.
		else if (bFresh && Match(*Active, Command, T::Pause, Frame, Frame, bConfirmed))
			Request.Technique = T::Pause;
		else if (!Match(*Active, Command, T::Normal, Frame, Active->EndFrame, true))
			return;
	}
	// A landing tap can be refreshed and must always yield to a legal air action.
	if (!Pending.bOnLanding && Request.Order() <= Pending.Order()) return;
	Pending = Request;
	if (!IsFrozen()) Consume(Frame);
}

bool UGhostCombatComponent::Consume(float From)
{
	using namespace GhostCommands;
	// A late tap belongs to the arrival, never to the flight itself.
	if (Pending.Input == C::None || IsFrozen() || IsStunned() || (Chain && Chain->Pulling())) return false;
	if (Pending.bOnLanding && !Movement->IsMovingOnGround()) return false;
	const bool bAir = Movement->IsFalling();
	FName Next;
	const bool bShoot = Pending.Input == C::Shoot;
	auto* Set = bShoot ? Equipment->Ranged() : SelectedSet();
	if (!Set) return false;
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
		if (bAir || (Active && (Active->LinkFrom < 0 || Frame < Active->LinkFrom))) return false;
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
			if (Active && (Active->LinkFrom < 0 || Frame < Active->LinkFrom)) return false;
			if (const auto* Skill = Set->FindSkill(Pending.Technique, Pending.Input, bAir)) Next = Skill->Move;
		}
	}
	else if (CanCounter() && (bShoot || Pending.Input == C::Light))
	{
		// Keep the light chain without granting a hit confirm. Swaps and shots use their entry.
		const auto* Branch = Active && Set == ActiveSet
			? Match(*Active, Pending.Input, T::Normal, From, Active->EndFrame, bConfirmed) : nullptr;
		if (Branch) Next = Branch->Next;
		else if (bShoot && !Set->GroundFire.IsNone()) Next = bAir ? Set->AirFire : Set->GroundFire;
		else Next = bAir ? Set->AirLight : Set->GroundLight;
	}
	else if (!Active || Set != ActiveSet)
	{
		if (Active && (Active->LinkFrom < 0 || Frame < Active->LinkFrom)) return false;
		if (bShoot && !Set->GroundFire.IsNone()) Next = bAir ? Set->AirFire : Set->GroundFire;
		else if (bShoot || Pending.Input == C::Light)
		{
			if (Active && ActiveSet && !bShoot && Pending.Technique == T::Pause && bConfirmed && !bClashed)
				Next = CrossPause(*Active, *ActiveSet, *Set, bAir);
			if (Next.IsNone()) Next = bAir ? Set->AirLight : Set->GroundLight;
		}
		else if (!bAir && !Set->WaveCharge.IsNone()) Next = Set->WaveCharge;
		else Next = bAir ? Set->AirHeavy : Set->GroundHeavy;
	}
	else if (const auto* Branch = Match(*Active, Pending.Input, Pending.Technique, From, Frame, bConfirmed))
		Next = Branch->Next;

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
	if (bRunIn && Approach && Approach->Begin(*this,*Set,Next)) return true;
	if (!StartMove(Set, Next, bCounter, true)) return false;
	if (bLock)
		if (auto* Blades = Character->FindComponentByClass<UGhostOrbitBladeComponent>())
			Blades->LockReturn(Origin);
	return true;
}
