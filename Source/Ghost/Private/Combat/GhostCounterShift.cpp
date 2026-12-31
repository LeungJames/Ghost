#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCounterShiftSettings.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Feedback/GhostCombatTime.h"
#include "../Feedback/GhostCounterShiftFX.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/App.h"

namespace GhostShift
{
	using Timing = FGhostCounterShiftSettings;

	// Sweep against the same obstacles as the player, except for the opponent
	// we pass through. At the destination the opponent blocks like any pawn.
	static bool Clear(const ACharacter& Hero, const ACharacter& Foe, const FVector& End)
	{
		auto* World = Hero.GetWorld();
		const auto* Capsule = Hero.GetCapsuleComponent();
		const float Radius = Capsule->GetScaledCapsuleRadius();
		const float Half = Capsule->GetScaledCapsuleHalfHeight();
		const auto Channel = Capsule->GetCollisionObjectType();
		const FCollisionResponseParams Response(Capsule->GetCollisionResponseToChannels());
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostShiftClear), false, &Hero);
		if (World->OverlapBlockingTestByChannel(End, FQuat::Identity, Channel,
			FCollisionShape::MakeCapsule(Radius, Half), Query, Response)) return false;
		Query.AddIgnoredActor(&Foe);
		return !World->SweepTestByChannel(Hero.GetActorLocation(), End, FQuat::Identity, Channel,
			FCollisionShape::MakeCapsule(Radius - 1.f, Half - 3.f), Query, Response);
	}

	static bool Supported(const ACharacter& Hero, const ACharacter& Foe, FVector& At)
	{
		const auto* Movement = Hero.GetCharacterMovement();
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostShiftFloor), false, &Hero);
		Query.AddIgnoredActor(&Foe);
		const FVector Extent = FVector::UpVector*Movement->MaxStepHeight;
		FHitResult Ground;
		if (!Hero.GetWorld()->LineTraceSingleByChannel(Ground,At+Extent,At-Extent,ECC_Visibility,Query)
			|| !Movement->IsWalkable(Ground) || Cast<APawn>(Ground.GetActor())) return false;
		At.Z = Ground.ImpactPoint.Z;
		return true;
	}

	static bool OpenLane(const ACharacter& Hero, const ACharacter& Foe, const FGhostShiftPath& Path)
	{
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostShiftLane),false,&Hero);
		Query.AddIgnoredActor(&Foe);
		const auto* Capsule = Hero.GetCapsuleComponent();
		const FCollisionResponseParams Response(Capsule->GetCollisionResponseToChannels());
		const auto Probe = FCollisionShape::MakeSphere(39.f*Path.Width);
		FVector Previous = Path.Start;
		for (int32 I=1; I<=16; ++I)
		{
			const FVector Next = Path.At(I/16.f);
			if (Hero.GetWorld()->SweepTestByChannel(Previous,Next,FQuat::Identity,
				Capsule->GetCollisionObjectType(),Probe,Query,Response)) return false;
			Previous = Next;
		}
		return true;
	}

	static bool FindLanding(const ACharacter& Hero, const ACharacter& Foe, float Side, bool bRed, FGhostShiftPath& Path)
	{
		const auto* Movement = Hero.GetCharacterMovement();
		const FVector Center = Foe.GetActorLocation();
		const FVector Back = -Foe.GetActorForwardVector().GetSafeNormal2D();
		const double Half = Hero.GetSimpleCollisionHalfHeight();
		const double Distance = Foe.GetSimpleCollisionRadius() + Hero.GetSimpleCollisionRadius() + 25.;
		const double FloorZ = Center.Z - Foe.GetSimpleCollisionHalfHeight();
		const double MaxStep = Movement->MaxStepHeight;
		const bool bAir = Movement->IsFalling();
		Path.Start = Hero.GetActorLocation();
		// Try the rear centre first, then either rear quarter. A wall, another
		// fighter or the edge of the arena may rule out all five positions.
		for (const float Angle : {0.f, 38.f, -38.f, 68.f, -68.f})
		{
			FVector At = Center + Back.RotateAngleAxis(Angle * Side, FVector::UpVector) * Distance;
			At.Z = FloorZ;
			if (!Supported(Hero,Foe,At)) continue;
			At.Z += Half + 2.;
			if (!bAir && FMath::Abs(At.Z - Hero.GetActorLocation().Z) > MaxStep) continue;
			if (!Clear(Hero, Foe, At)) continue;
			Path.End = At;
			const FVector Across = FVector::UpVector.Cross((At-Path.Start).GetSafeNormal2D());
			// Try a full bend on either side before narrowing against a wall.
			for (float Width : {1.f,.67f,.40f})
			{
				for (float Sign : {Side,-Side})
				{
					const double Offset = Foe.GetSimpleCollisionRadius() + Width*(bRed ? 113. : 85.);
					Path.Width = Width;
					Path.Control = Center + FVector::UpVector*(Width*(bRed ? 105. : 80.)) + Across*(Sign*Offset*2.);
					if (!OpenLane(Hero,Foe,Path)) continue;
					Path.Measure();
					return true;
				}
			}
		}
		return false;
	}
}

float UGhostCombatComponent::CounterShiftAlpha() const
{
	if (!IsCounterShifting()) return 0.f;
	return FMath::Clamp(float(GetWorld()->GetAudioTimeSeconds() - Shift.StartTime) / GhostShift::Timing::Duration, 0.f, 1.f);
}

ACharacter* UGhostCombatComponent::CounterShiftTarget() const
{
	return IsCounterShifting() ? CounterTarget.Get() : nullptr;
}

ACharacter* UGhostCombatComponent::ShiftOpeningTarget() const
{
	if (!bShiftOpening || (!IsCounterShifting() && !CanCounter())) return nullptr;
	auto* Foe = CounterTarget.Get();
	const auto* Enemy = Foe ? Foe->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	if (!Enemy || Enemy->ResetSerial != CounterReset || !Enemy->Health || Enemy->Health->IsDead() ||
		UGhostExecutionComponent::Protected(Foe)) return nullptr;
	if (!IsCounterShifting())
	{
		// A new lock after arrival is an explicit decision to aim elsewhere.
		if (auto* Lock = Targeting ? Targeting->GetLockedTarget() : nullptr; Lock && Lock != Foe) return nullptr;
		if (Character->GetHorizontalDistanceTo(Foe) > 320.f) return nullptr;
	}
	return Foe;
}

bool UGhostCombatComponent::BeginCounterShift(UGhostCombatComponent& Enemy, bool bRed, FVector Contact)
{
	auto* Foe = Enemy.Character.Get();
	if (IsCounterShifting() || !Character->IsPlayerControlled() || Character->IsHidden() ||
		!Foe || !SelectedSet() || !Enemy.Health || Enemy.Health->IsDead() || IsStunned() ||
		UGhostExecutionComponent::Protected(Foe) || UGhostExecutionComponent::Occupied(Character)) return false;

	const float Side = bRed ? (AttackDirection.Dot(Character->GetActorRightVector()) < 0. ? -1.f : 1.f)
		: (bCounterLeft ? -1.f : 1.f);
	// Award the counter even if there is no safe rear position.
	CounterTarget = Foe;
	CounterReset = Enemy.ResetSerial;
	CounterRemaining = SelectedSet()->PerfectClash.CounterSeconds;
	bCounterLeft = Side < 0.f;
	if (!Enemy.Movement->IsMovingOnGround() || !GhostShift::FindLanding(*Character, *Foe, Side, bRed, Shift.Path)) return false;
	Shift.StartTime = GetWorld()->GetAudioTimeSeconds();
	Shift.bRed = bRed;
	bShiftOpening = true;
	if (Targeting) Targeting->FocusCounter(Foe);
	ResumeLight = 0;
	ResetDirection();
	// Keep the enemy's stagger, but do not slide it into the new landing spot.
	Enemy.StopStep();
	StopStep();
	Character->ConsumeMovementInputVector();
	Movement->StopMovementImmediately();
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->ClearResistance();
	if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->CounterShift(*this);
	Shift.bVisual = GhostCounterShiftFX::Play(*Character, Shift.Path, bRed, Contact);
	return true;
}

void UGhostCombatComponent::PrepareShiftPose()
{
	// Reveal the windup of the buffered attack without running any gameplay
	// windows, contacts or movement before control returns.
	const auto* Set = SelectedSet();
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Set || !Anim) return;
	FName Next;
	const bool bAir = Movement->IsFalling();
	if (Pending.Technique != EGhostTechnique::Normal)
	{
		if (const auto* Skill = Set->FindSkill(Pending.Technique, Pending.Input, bAir))
			Next = Pending.Technique == EGhostTechnique::Counter && !CounterFromLeft() && !Skill->Alternate.IsNone()
				? Skill->Alternate : Skill->Move;
	}
	else if (Pending.Input == EGhostCommand::Light) Next = bAir ? Set->AirLight : Set->GroundLight;
	else if (Pending.Input == EGhostCommand::Launch && !bAir) Next = Set->Launcher;
	const auto* Move = Next.IsNone() ? nullptr : Set->Find(Next);
	auto* Clip = Move ? Move->Animation.Get() : Set->ParryPose.Get();
	if (!Clip) return;
	const int32 Key = Move ? Move->StartFrame : Set->ParryFrame;
	const float Time = Key / Clip->GetSamplingFrameRate().AsDecimal();
	Shift.Pose = Anim->PlaySlotAnimationAsDynamicMontage(Clip,TEXT("DefaultSlot"),0.f,.08f,1.f,1,0.f,Time);
	if (auto* Pose = Shift.Pose.Get())
	{
		Anim->Montage_SetPlayRate(Pose,0.f);
		SetDrawn(Move ? Move->DrawFrame >= 0 && Move->DrawFrame <= Key : Set == MoveSet);
	}
}

void UGhostCombatComponent::ReleaseShiftPose()
{
	if (auto* Pose = Shift.Pose.Get())
	{
		if (auto* Anim = Character->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(.08f,Pose);
		Shift.Pose.Reset();
		SetDrawn(false);
	}
}

void UGhostCombatComponent::AdvanceCounterShift()
{
	auto* Foe = ShiftOpeningTarget();
	if (!Foe || !Character->IsPlayerControlled() || UGhostExecutionComponent::Occupied(Character))
	{
		InterruptMove();
		return;
	}
	using Timing = FGhostCounterShiftSettings;
	const float Age = CounterShiftAlpha() * Timing::Duration;
	// Without a rendered trail keep the actual fighter visible on either side
	// of the crossing. Headless simulations retain the normal timing.
	const bool bFullTransit = Shift.bVisual || !FApp::CanEverRender();
	const float HideAt = bFullTransit ? Timing::Dissolve : Timing::Cross-.025f;
	const float ShowAt = bFullTransit ? Timing::Reveal : Timing::Cross+.025f;
	if (!Shift.bHidden && Age >= HideAt && Age < ShowAt)
	{
		Shift.bHidden = true;
		// The hidden mesh still supplies the destination skeleton and weapon sockets.
		auto* Mesh = Character->GetMesh();
		Shift.PreviousMeshTick = uint8(Mesh->VisibilityBasedAnimTickOption);
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Character->SetActorHiddenInGame(true);
	}
	if (!Shift.bArrived && Age >= Timing::Cross)
	{
		// The original dodge isn't a second source of travel or recovery.
		// Finish as a link, so its cleanup cannot erase a buffered button.
		if (Shift.bRed && Active && Active->Action == EGhostAction::Dodge)
		{
			if (auto* Anim = Character->GetMesh()->GetAnimInstance(); Anim && Montage)
				Anim->Montage_Stop(.06f, Montage);
			FinishMove(true);
			if (!IsCounterShifting()) return; // A move-end listener reset the gym.
			if (!ShiftOpeningTarget()) { InterruptMove(); return; }
			if (Equipment) Equipment->Present(SelectedSet());
		}
		const FVector End = Shift.Path.End;
		const auto Facing = (Foe->GetActorLocation() - End).GetSafeNormal2D();
		FVector Floor = End - FVector::UpVector*(Character->GetSimpleCollisionHalfHeight()+2.);
		const double PlannedZ = Floor.Z;
		if (!GhostShift::Supported(*Character,*Foe,Floor) || FMath::Abs(Floor.Z-PlannedZ)>3. ||
			!GhostShift::Clear(*Character,*Foe,End) ||
			!Character->SetActorLocationAndRotation(End, Facing.Rotation(), false, nullptr, ETeleportType::TeleportPhysics))
		{
			CancelCounterShift();
			return;
		}
		Shift.bArrived = true;
		Movement->StopMovementImmediately();
		if (Movement->IsFalling()) Movement->SetMovementMode(MOVE_Walking);
		Movement->bForceNextFloorCheck = true;
	}
	if (Shift.bArrived && !IsFrozen() && Age < Timing::Duration && !Shift.Pose.IsValid())
		PrepareShiftPose();
	if (Shift.bHidden && Age >= ShowAt)
	{
		Character->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption(Shift.PreviousMeshTick);
		Character->SetActorHiddenInGame(false);
		Shift.bHidden = false;
	}
	if (Age < Timing::Duration) return;
	ReleaseShiftPose();
	Shift = {};
	// Consume on the first controllable frame. If the player chose to wait,
	// the ordinary counter window starts here, not at the original contact.
	if (Pending.Input != EGhostCommand::None)
	{
		Pending.PressLocation = Character->GetActorLocation();
		if (!bCollectingAttack) Consume(Frame);
	}
}

void UGhostCombatComponent::CancelCounterShift()
{
	if (!Character || (!Character->IsPlayerControlled() && !IsCounterShifting() && !bShiftOpening)) return;
	GhostCounterShiftFX::Cancel(*Character);
	ReleaseShiftPose();
	if (Shift.bHidden)
	{
		if (auto* Mesh = Character->GetMesh()) Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption(Shift.PreviousMeshTick);
		Character->SetActorHiddenInGame(false);
	}
	if (IsCounterShifting())
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Cancel(Character);
	Shift = {};
	bShiftOpening = false;
}
