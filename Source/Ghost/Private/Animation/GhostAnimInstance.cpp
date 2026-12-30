#include "Animation/GhostAnimInstance.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	using EState = EGhostLocomotionState;
	constexpr float BlendTime = 0.12f;

	FName GroundClip(bool bWalk, const TCHAR* Phase, int32 Sector)
	{
		static const TCHAR* const Directions[] = {
			TEXT("F_0"), TEXT("F_R_45"), TEXT("F_R_90"), TEXT("B_R_45"),
			TEXT("B_180"), TEXT("B_L_45"), TEXT("F_L_90"), TEXT("F_L_45")
		};
		return FName(*FString::Printf(TEXT("AS_%s_%s_%s_Seq"), bWalk ? TEXT("Walk") : TEXT("Run"), Phase, Directions[Sector]));
	}

	FName JumpClip(const TCHAR* Phase, bool bMoving, float Angle)
	{
		static const TCHAR* const Directions[] = { TEXT("F_0"), TEXT("R_90"), TEXT("B_180"), TEXT("L_90") };
		const TCHAR* Direction = bMoving ? Directions[(FMath::RoundToInt(Angle / 90.f) + 4) % 4] : TEXT("0");
		return FName(*FString::Printf(TEXT("AS_Jump_%s_%s_Seq"), Phase, Direction));
	}
}

UGhostAnimInstance::UGhostAnimInstance(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Bind on the native CDO so cooking sees every sequence without changing
	// the AnimBP. Three folders actually contain clips named *_F_0_Seq.
	if (!HasAnyFlags(RF_ClassDefaultObject) || GetClass() != StaticClass()) return;
	DodgeToRun = ConstructorHelpers::FObjectFinder<UAnimSequence>(
		TEXT("/Game/Combat/Animations/AS_Dodge_to_Run_Fast_F_0_Seq_Locked")).Object;
	struct FWalkAsset { const TCHAR* Folder; const TCHAR* Suffix; };
	const FWalkAsset Walks[] = {
		{TEXT("01_Walk_Block_F_0"), TEXT("F_0")},
		{TEXT("03_Walk_BLock_F_R_45"), TEXT("F_R_45")},
		{TEXT("05_Walk_BLock_F_R_90"), TEXT("F_0")},
		{TEXT("08_Walk_Block_B_R_45"), TEXT("B_R_45")},
		{TEXT("06_Walk_Block_B_180"), TEXT("F_0")},
		{TEXT("07_Walk_Block_B_L_45"), TEXT("B_L_45")},
		{TEXT("04_Walk_BLock_F_L_90"), TEXT("F_L_90")},
		{TEXT("02_Walk_BLock_F_L_45"), TEXT("F_L_45")}
	};
	for (int32 Sector = 0; Sector < UE_ARRAY_COUNT(Walks); ++Sector)
	{
		for (const TCHAR* Phase : {TEXT("Start"), TEXT("Loop"), TEXT("Stop")})
		{
			const FString Path = FString::Printf(
				TEXT("/Game/Katana/Animations/03_Walk/02_Walk_Block/%s/AS_Walk_Block_%s_%s_Seq"),
				Walks[Sector].Folder, Phase, Walks[Sector].Suffix);
			GuardClips.Add(GroundClip(true, Phase, Sector), ConstructorHelpers::FObjectFinder<UAnimSequence>(*Path).Object);
		}
	}
	GuardClips.Add(TEXT("AS_Idle_Seq"), ConstructorHelpers::FObjectFinder<UAnimSequence>(
		TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_Loop_Seq")).Object);
}

UAnimSequence* UGhostAnimInstance::GuardWalk(int32 Sector)
{
	return GetDefault<UGhostAnimInstance>()->GuardClips.FindRef(GroundClip(true, TEXT("Loop"), Sector));
}

void UGhostAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	// CharacterMovement owns translation and the character drives yaw during turns.
	SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	if (auto* Link = GetDefault<UGhostAnimInstance>()->DodgeToRun.Get())
		MotionClips.Add(Link->GetFName(), Link);
	ReturnToIdle();
	LastTurnAngle = 0.f;
	TravelSector = 0;
	LastVelocity = FVector::ZeroVector;
	Balance = {};
	Bank = 0.f;
	bFromDodge = bFastGait = bPlantCarry = false;
	bLandingInMotion = false;
	bAirStrikeRecovery = false;
	bBladeGuard = false;
	EquippedLoop = nullptr;
	ForwardCarry = nullptr;
	CarryRelease = 0.f;
}

void UGhostAnimInstance::ReturnToIdle()
{
	if (ActiveMontage && Montage_IsActive(ActiveMontage))
	{
		Montage_Stop(BlendTime, ActiveMontage);
	}
	ActiveMontage = nullptr;
	LocomotionState = EState::Idle;
	ActiveClip = TEXT("AS_Idle_Seq");
}

void UGhostAnimInstance::PlayClip(EState State, FName Clip, float Duration, float Phase)
{
	const auto& Clips = bBladeGuard ? GetDefault<UGhostAnimInstance>()->GuardClips : MotionClips;
	UAnimSequence* Sequence = Clips.FindRef(Clip).Get();
	if (!ensureMsgf(Sequence, TEXT("Missing Katana animation %s"), *Clip.ToString()))
	{
		ReturnToIdle();
		return;
	}

	const float Length = Sequence->GetPlayLength();
	const float Rate = Duration > 0.f ? Length / Duration : 1.f;
	const float In = State == EState::Stop || State == EState::Pivot ? .075f : BlendTime;
	UAnimMontage* Next = PlaySlotAnimationAsDynamicMontage(Sequence, TEXT("DefaultSlot"),
		In, BlendTime, Rate, 1, -1.f, Phase * Length);
	if (!Next)
	{
		ReturnToIdle();
		return;
	}

	if (State == EState::Loop || State == EState::Airborne || State == EState::Idle)
	{
		const FName Section = Next->GetSectionName(0);
		Montage_SetNextSection(Section, Section, Next);
	}
	ActiveMontage = Next;
	ActiveClip = Sequence->GetFName();
	LocomotionState = State;
}

bool UGhostAnimInstance::IsEnding() const
{
	return !ActiveMontage || !Montage_IsActive(ActiveMontage) ||
		ActiveMontage->GetPlayLength() - Montage_GetPosition(ActiveMontage) <= BlendTime * Montage_GetPlayRate(ActiveMontage);
}

void UGhostAnimInstance::PlayEquippedLoop(UAnimSequence* Clip, float Phase)
{
	if (Clip == EquippedLoop && ActiveMontage && Montage_IsActive(ActiveMontage)) return;
	ActiveMontage = PlaySlotAnimationAsDynamicMontage(Clip, TEXT("DefaultSlot"), BlendTime, BlendTime);
	if (!ActiveMontage) return;
	if (Phase > 0.f) Montage_SetPosition(ActiveMontage, Phase * ActiveMontage->GetPlayLength());
	const FName Section = ActiveMontage->GetSectionName(0);
	Montage_SetNextSection(Section, Section, ActiveMontage);
	EquippedLoop = Clip;
	ActiveClip = Clip->GetFName();
}

float UGhostAnimInstance::CarryPhase() const
{
	const float Phase = Montage_GetPosition(ActiveMontage) / ActiveMontage->GetPlayLength();
	return FMath::Frac(1.f + Phase - PhaseOffset);
}

bool UGhostAnimInstance::SampleRunCarry(FGhostGuardPose& Out) const
{
	if (!ForwardCarry || !ActiveMontage || !Montage_IsActive(ActiveMontage)) return false;
	Out = {};
	Out.Stance = ForwardCarry;
	if (bPlantCarry)
	{
		Out.StanceWeight = 1.f;
		Out.StanceTime = 0.f;
		return true;
	}
	Out.StanceWeight = 1.f - FMath::SmoothStep(.5f * BlendTime, 1.5f * BlendTime, CarryRelease);
	Out.StanceTime = (CarryRelease > 0.f ? LastCarryPhase : CarryPhase()) * ForwardCarry->GetPlayLength();
	return true;
}

void UGhostAnimInstance::UpdateBalance(const FVector& Velocity, const FVector& Input, float Delta, bool bSprint)
{
	if (Delta <= UE_SMALL_NUMBER) return;
	const FVector Travel(Velocity.X, Velocity.Y, 0.);
	const FVector Heading = Travel.GetSafeNormal2D();
	const FVector Steer = Input.GetSafeNormal2D();
	const float Pace = FMath::SmoothStep(30.f, 425.f, GroundSpeed);
	const float Fast = FMath::SmoothStep(425.f, 720.f, GroundSpeed);
	const float BankTarget = FVector::CrossProduct(Heading, Steer).Z * Pace;
	const float Push = FMath::Clamp(float((GroundSpeed - LastVelocity.Size2D()) / Delta) / 3200.f, -1.f, 1.f);
	const float Brake = FMath::Max(0.f, -Push);
	const auto Axis = Push < 0.f ? LastVelocity.GetSafeNormal2D() : Steer;
	// In a reversal let the planted leg catch the old momentum before driving the new stride.
	const FVector Transfer = Axis * Push;
	const FVector Inside = FVector::UpVector.Cross(Heading) * BankTarget;
	const float Alpha = 1.f - FMath::Exp(-Delta * (Input.IsNearlyZero() ? 14.f : 20.f));
	Bank = FMath::Lerp(Bank, BankTarget, Alpha);
	const FVector Lean = Heading * (3.4f * Pace + (bSprint ? 3.f : 1.f) * Fast) +
		Transfer * 8.f + Inside * 9.f;
	const FVector Shift = Heading * (1.7f * Pace + 1.2f * Fast) + Transfer * 2.f + Inside * 2.f -
		FVector::UpVector * (1.3f * Pace + 3.6f * Brake + 2.f * FMath::Abs(BankTarget));
	Balance.Lean = FMath::Lerp(Balance.Lean, Lean, double(Alpha));
	Balance.Shift = FMath::Lerp(Balance.Shift, Shift, double(Alpha));
	Balance.Twist = Bank * 12.f;
	LastVelocity = Travel;
}

void UGhostAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const auto* PreviousCarry = ForwardCarry.Get();
	ForwardCarry = nullptr;
	bPlantCarry = false;
	const AGhostCharacter* Character = Cast<AGhostCharacter>(TryGetPawnOwner());
	if (!Character || MotionClips.IsEmpty())
	{
		return;
	}

	const UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	const auto* Combat = Character->FindComponentByClass<UGhostCombatComponent>();
	const auto* Guard = Character->FindComponentByClass<UGhostGuardComponent>();
	if (Combat && Combat->IsBusy())
	{
		bFromDodge = Combat->IsGroundDodging();
		bFastGait = false;
		Balance = {};
		LastVelocity = FVector::ZeroVector;
		Bank = 0.f;
		// A guard break can be entirely procedural. Stop our own looping
		// montage even if no attack or hit montage took over the slot.
		if ((bBladeGuard || (Guard && Guard->IsBroken())) && ActiveMontage && Montage_IsActive(ActiveMontage))
			Montage_Stop(BlendTime, ActiveMontage);
		bAirStrikeRecovery = false;
		bBladeGuard = false;
		// Combat owns DefaultSlot. Forget the previous gait so it can be reacquired on recovery.
		ActiveMontage = nullptr;
		LocomotionState = EState::Idle;
		LastTurnAngle = 0.f;
		EquippedLoop = nullptr;
		ActiveClip = Combat->CurrentMove();
		return;
	}
	const auto* Set = Combat ? Combat->SelectedSet() : nullptr;
	const bool bGuarding = Guard && Guard->IsHolding() && Movement->IsMovingOnGround();
	const bool bWasGuardingBlade = bBladeGuard;
	bBladeGuard = bGuarding && Set && Set->GroundLight == TEXT("Katana.Ground.Light01");
	const bool bStanceChanged = bBladeGuard != bWasGuardingBlade;
	if (bStanceChanged && LocomotionState != EState::Loop)
	{
		EquippedLoop = nullptr;
		ReturnToIdle();
	}
	if (LocomotionState == EState::Idle && !bBladeGuard) ActiveClip = TEXT("AS_Idle_Seq");
	const FVector Velocity = Character->GetVelocity();
	const FVector Acceleration = Movement->GetCurrentAcceleration();
	GroundSpeed = Velocity.Size2D();
	const bool bAfterDodge = bFromDodge;
	bFromDodge = false;
	const bool bDriven = Acceleration.SizeSquared2D() > 1.f;
	const bool bReverse = LastVelocity.SizeSquared2D() > FMath::Square(265.) &&
		LastVelocity.GetSafeNormal2D().Dot(Acceleration.GetSafeNormal2D()) < -.68;
	const bool bSprint = Character->IsSprinting();
	if (!bGuarding && Movement->IsMovingOnGround()) UpdateBalance(Velocity, Acceleration, DeltaSeconds, bSprint);
	else
	{
		Balance = {};
		LastVelocity = FVector::ZeroVector;
		Bank = 0.f;
	}
	const bool bWasWalking = bWalking;
	if (bGuarding || Acceleration.SizeSquared2D() > 1.f)
	{
		bWalking = Character->IsWalkingSlowly();
	}
	const bool bTraveling = LocomotionState == EState::Start || LocomotionState == EState::Loop;
	const bool bMoving = (!Guard || Guard->FootworkScale() > .2f) &&
		(GroundSpeed > 5.f || Acceleration.SizeSquared2D() > 1.f);
	if (bMoving)
	{
		const FVector Local = Character->GetActorQuat().UnrotateVector(GroundSpeed > 5.f ? Velocity : Acceleration);
		MovementAngle = FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X));
	}

	// The guard gait is authored at walking speed. Scale its cadence with
	// actual speed, including analog input and the slower backpedal.
	const float Rate = GroundSpeed / (bGuarding || bWalking ? 165.f : 425.f);
	const float GaitRate = FMath::Clamp(Rate, bGuarding ? .32f : .65f, bSprint ? 1.7f : 1.25f);
	const bool bInAir = LocomotionState == EState::JumpStart || LocomotionState == EState::Airborne;
	const bool bGround = Movement->IsMovingOnGround() && !bGuarding && !bInAir;
	const bool bWasFast = bFastGait;
	bFastGait = false;
	// Use the equipped upper body over the common planted footwork, including
	// on weapons that otherwise go straight from a directional loop to idle.
	auto CarryWeapon = [&]()
	{
		EquippedLoop = nullptr;
		CarryRelease = 0.f;
		if (Set && Set->Idle)
		{
			ForwardCarry = Set->Idle;
			bPlantCarry = true;
		}
	};
	if (bGround && !bDriven && (bTraveling || LocomotionState == EState::Pivot || LocomotionState == EState::Stop))
	{
		if (LocomotionState != EState::Stop)
		{
			const FName Stop = bWasFast ? FName(TEXT("AS_Run_Fast_Stop_Seq")) :
				GroundClip(bWasWalking, TEXT("Stop"), TravelSector);
			PlayClip(EState::Stop, Stop, bWasFast ? .58f : .52f, bWasFast ? .03f : .14f);
		}
		if (!IsEnding())
		{
			CarryWeapon();
			return;
		}
		ReturnToIdle();
	}

	const auto* Aim = Character->FindComponentByClass<UGhostTargetingComponent>();
	const bool bFree = !Aim || !Aim->GetLockedTarget();
	const bool bLanding = LocomotionState == EState::Land && bLandingInMotion == bMoving && !IsEnding();
	const bool bFastForward = bSprint && bDriven && (bFree || FMath::Abs(MovementAngle) < 26.f);
	if (bInAir && bFastForward)
	{
		bLandingInMotion = true;
		CarryWeapon();
		PlayClip(EState::Land, TEXT("AS_Jump_to_Run_Fast_F_0_Seq"), .38f);
		return;
	}
	if (bGround && bLanding && bDriven && !bReverse)
	{
		CarryWeapon();
		return;
	}
	if (bGround && bDriven && bFree && (bReverse || LocomotionState == EState::Pivot))
	{
		if (LocomotionState != EState::Pivot)
		{
			const float DeltaYaw = FMath::FindDeltaAngleDegrees(Character->GetActorRotation().Yaw, Acceleration.Rotation().Yaw);
			const FName Clip = DeltaYaw >= 0.f ? TEXT("AS_Run_Fast_Turn_R_Seq") : TEXT("AS_Run_Fast_Turn_L_Seq");
			PlayClip(EState::Pivot, Clip, .34f);
			TravelSector = 0;
		}
		if (!IsEnding())
		{
			CarryWeapon();
			return;
		}
	}
	if (bGround && bFastForward)
	{
		CarryWeapon();
		bFastGait = true;
		TravelSector = 0;
		if (!bWasFast && !bTraveling && LocomotionState != EState::Pivot && LocomotionState != EState::Land)
		{
			const auto* Link = GetDefault<UGhostAnimInstance>()->DodgeToRun.Get();
			if (bAfterDodge && Link)
				PlayClip(EState::Start, Link->GetFName(), .38f, .24f);
			else PlayClip(EState::Start, TEXT("AS_Run_Fast_Start_Seq"), .35f);
			return;
		}
		if (bWasFast && LocomotionState == EState::Start && !IsEnding()) return;
		const FName Left(TEXT("AS_Run_Fast_Lean_L_Loop_Seq")), Right(TEXT("AS_Run_Fast_Lean_R_Loop_Seq"));
		const FName Clip = FMath::Abs(Bank) > (ActiveClip == Left || ActiveClip == Right ? .16f : .38f) ?
			(Bank > 0.f ? Right : Left) : FName(TEXT("AS_Run_Fast_Loop_Seq"));
		if (ActiveClip != Clip || !ActiveMontage || !Montage_IsActive(ActiveMontage))
		{
			const float Phase = ActiveMontage && LocomotionState == EState::Loop ?
				Montage_GetPosition(ActiveMontage) / ActiveMontage->GetPlayLength() : 0.f;
			PlayClip(EState::Loop, Clip, 0.f, Phase);
		}
		if (ActiveMontage) Montage_SetPlayRate(ActiveMontage, FMath::Clamp(GroundSpeed / 700.f, .66f, 1.16f));
		return;
	}
	// Equipped stance loops must not swallow the landing. Combat and a
	// change of movement input can still take over immediately.
	if (!bBladeGuard && Set && Set->Idle && Movement->IsMovingOnGround() && !(bAirStrikeRecovery && (bInAir || bLanding)))
	{
		const auto& Loops = bWalking ? Set->Walk : Set->Run;
		const bool bStrafe = bMoving && Loops.Num() == 8;
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(TravelSector * 45.f, MovementAngle)) > 28.f)
			TravelSector = (FMath::RoundToInt(MovementAngle / 45.f) + 8) % 8;
		float Phase = 0.f;
		float PlayRate = GaitRate;
		auto* Carry = Set->RunStrides.Num() == 8 && Set->Walk.Num() == 8 ? Set->Walk[0].Get() : nullptr;
		if (bStrafe && !bWalking && Carry)
		{
			// Frank's sprint bends the torso by 48 degrees. Keep its legs and
			// drive the upright shoulder carry with the same foot on every heading.
			constexpr float CarryLeftPlant = 67.f / 70.f;
			const auto& Stride = Set->RunStrides[TravelSector];
			ForwardCarry = Carry;
			const float Offset = Stride.LeftPlant - CarryLeftPlant;
			if (PreviousCarry == Carry && CarryRelease == 0.f && ActiveMontage && Montage_IsActive(ActiveMontage))
				Phase = FMath::Frac(1.f + CarryPhase() + Offset);
			CarryRelease = 0.f;
			PhaseOffset = Offset;
			PlayRate = FMath::Clamp(GroundSpeed / FMath::Max(1.f, Stride.Speed), .35f, bSprint ? 1.7f : 1.35f);
		}
		else if (Carry && PreviousCarry == Carry && ActiveMontage && Montage_IsActive(ActiveMontage))
		{
			// Mask the outgoing sprint while its full-body slot blends to idle or walk.
			if (CarryRelease == 0.f) LastCarryPhase = CarryPhase();
			CarryRelease += DeltaSeconds;
			if (CarryRelease < 1.5f * BlendTime) ForwardCarry = Carry;
		}
		PlayEquippedLoop(bStrafe ? Loops[TravelSector].Get() : Set->Idle.Get(), Phase);
		LocomotionState = bStrafe ? EState::Loop : EState::Idle;
		if (bStrafe && ActiveMontage)
			Montage_SetPlayRate(ActiveMontage, PlayRate);
		return;
	}
	if (EquippedLoop && !bBladeGuard)
	{
		EquippedLoop = nullptr;
		ReturnToIdle();
		return;
	}
	EquippedLoop = nullptr;

	if (Movement->IsFalling())
	{
		if (!bInAir) bAirStrikeRecovery = Combat && Combat->IsReleasingAirStrike();
		LastTurnAngle = 0.f;
		if (!bInAir && Velocity.Z > 0.f)
		{
			PlayClip(EState::JumpStart, JumpClip(TEXT("Start"), bMoving, MovementAngle), 0.45f);
		}
		else if (!bInAir || (LocomotionState == EState::JumpStart && (Velocity.Z <= 0.f || IsEnding())))
		{
			PlayClip(EState::Airborne, TEXT("AS_Jump_Loop_0_Seq"));
		}
		return;
	}
	if (bInAir)
	{
		bLandingInMotion = bMoving;
		const TCHAR* Phase = bMoving && !bWalking ? TEXT("to_Run") : TEXT("End");
		// At capsule contact skip the airborne lead-in of the stationary landing.
		PlayClip(EState::Land, JumpClip(Phase, bMoving, MovementAngle), 0.45f, bAirStrikeRecovery && !bMoving ? .21f : 0.f);
		return;
	}

	const float TurnAngle = bGuarding ? 0.f : Character->GetTurnAngle();
	if (TurnAngle != 0.f)
	{
		if (TurnAngle != LastTurnAngle)
		{
			const FName Clip(*FString::Printf(TEXT("AS_Turn_%d_%s_Seq"),
				FMath::RoundToInt(FMath::Abs(TurnAngle)), TurnAngle > 0.f ? TEXT("R") : TEXT("L")));
			PlayClip(EState::Turn, Clip, Character->GetTurnDuration());
			LastTurnAngle = TurnAngle;
		}
		return;
	}
	LastTurnAngle = 0.f;

	if (bLanding)
	{
		return;
	}
	if (!bMoving)
	{
		if (bTraveling)
		{
			// The capsule brakes quickly. Blend into the planted half of the
			// guard stop without fast-forwarding the entire recovery.
			PlayClip(EState::Stop, GroundClip(bBladeGuard || bWasWalking, TEXT("Stop"), TravelSector), 1.f,
				bBladeGuard ? .52f : 0.f);
		}
		else if (bBladeGuard && (LocomotionState != EState::Stop || IsEnding()))
		{
			if (LocomotionState != EState::Idle || !ActiveMontage || !Montage_IsActive(ActiveMontage))
				PlayClip(EState::Idle, TEXT("AS_Idle_Seq"));
		}
		else if (LocomotionState == EState::Turn || LocomotionState == EState::Land ||
			(LocomotionState == EState::Stop && IsEnding()))
		{
			ReturnToIdle();
		}
		return;
	}

	// Keep a small dead band at the sector boundaries to avoid alternating poses.
	const int32 PreviousSector = TravelSector;
	if (!bTraveling || FMath::Abs(FMath::FindDeltaAngleDegrees(TravelSector * 45.f, MovementAngle)) > 28.f)
	{
		TravelSector = (FMath::RoundToInt(MovementAngle / 45.f) + 8) % 8;
	}
	const bool bResume = LocomotionState == EState::Land && bLandingInMotion;
	if (!bTraveling && !bResume && LocomotionState != EState::Pivot)
	{
		PlayClip(EState::Start, GroundClip(bWalking, TEXT("Start"), TravelSector), bWalking ? .66f : .42f,
			bBladeGuard ? .22f : .08f);
		return;
	}

	const bool bChanged = bWasFast || bStanceChanged || PreviousSector != TravelSector || bWasWalking != bWalking;
	if (LocomotionState == EState::Start && !bChanged && !IsEnding())
	{
		return;
	}
	if (LocomotionState != EState::Loop || bChanged || !Montage_IsActive(ActiveMontage))
	{
		// Carry foot phase across direction and gait changes.
		const float Phase = LocomotionState == EState::Loop && ActiveMontage
			? Montage_GetPosition(ActiveMontage) / ActiveMontage->GetPlayLength() : 0.f;
		PlayClip(EState::Loop, GroundClip(bWalking, TEXT("Loop"), TravelSector), 0.f, Phase);
	}
	if (ActiveMontage)
	{
		Montage_SetPlayRate(ActiveMontage, GaitRate);
	}
}
