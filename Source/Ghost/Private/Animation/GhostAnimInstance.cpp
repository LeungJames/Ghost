#include "Animation/GhostAnimInstance.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "GameFramework/CharacterMovementComponent.h"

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

void UGhostAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	// CharacterMovement owns translation and the character drives yaw during turns.
	SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	ReturnToIdle();
	LastTurnAngle = 0.f;
	TravelSector = 0;
	bLandingInMotion = false;
	bAirStrikeRecovery = false;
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
	UAnimSequence* Sequence = MotionClips.FindRef(Clip).Get();
	if (!ensureMsgf(Sequence, TEXT("Missing Katana animation %s"), *Clip.ToString()))
	{
		ReturnToIdle();
		return;
	}

	const float Length = Sequence->GetPlayLength();
	const float Rate = Duration > 0.f ? Length / Duration : 1.f;
	UAnimMontage* Next = PlaySlotAnimationAsDynamicMontage(Sequence, TEXT("DefaultSlot"),
		BlendTime, BlendTime, Rate, 1, -1.f, Phase * Length);
	if (!Next)
	{
		ReturnToIdle();
		return;
	}

	if (State == EState::Loop || State == EState::Airborne)
	{
		const FName Section = Next->GetSectionName(0);
		Montage_SetNextSection(Section, Section, Next);
	}
	ActiveMontage = Next;
	ActiveClip = Clip;
	LocomotionState = State;
}

bool UGhostAnimInstance::IsEnding() const
{
	return !ActiveMontage || !Montage_IsActive(ActiveMontage) ||
		ActiveMontage->GetPlayLength() - Montage_GetPosition(ActiveMontage) <= BlendTime * Montage_GetPlayRate(ActiveMontage);
}

void UGhostAnimInstance::PlayEquippedLoop(UAnimSequence* Clip)
{
	if (Clip == EquippedLoop && ActiveMontage && Montage_IsActive(ActiveMontage)) return;
	ActiveMontage = PlaySlotAnimationAsDynamicMontage(Clip, TEXT("DefaultSlot"), BlendTime, BlendTime);
	if (!ActiveMontage) return;
	const FName Section = ActiveMontage->GetSectionName(0);
	Montage_SetNextSection(Section, Section, ActiveMontage);
	EquippedLoop = Clip;
	ActiveClip = Clip->GetFName();
}

void UGhostAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const AGhostCharacter* Character = Cast<AGhostCharacter>(TryGetPawnOwner());
	if (!Character || MotionClips.IsEmpty())
	{
		return;
	}

	const UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	const auto* Combat = Character->FindComponentByClass<UGhostCombatComponent>();
	if (Combat && Combat->IsBusy())
	{
		bAirStrikeRecovery = false;
		// Combat owns DefaultSlot. Forget the previous gait so it can be reacquired on recovery.
		ActiveMontage = nullptr;
		LocomotionState = EState::Idle;
		LastTurnAngle = 0.f;
		EquippedLoop = nullptr;
		ActiveClip = Combat->CurrentMove();
		return;
	}
	if (const auto* Guard = Character->FindComponentByClass<UGhostGuardComponent>(); Guard && Guard->IsHolding())
	{
		// The raised stance owns DefaultSlot. Released input reacquires the gait next tick.
		ActiveMontage = nullptr;
		LocomotionState = EState::Idle;
		LastTurnAngle = 0.f;
		EquippedLoop = nullptr;
		return;
	}
	if (LocomotionState == EState::Idle) ActiveClip = TEXT("AS_Idle_Seq");
	const FVector Velocity = Character->GetVelocity();
	const FVector Acceleration = Movement->GetCurrentAcceleration();
	GroundSpeed = Velocity.Size2D();
	const bool bWasWalking = bWalking;
	if (Acceleration.SizeSquared2D() > 1.f)
	{
		bWalking = Character->IsWalkingSlowly();
	}
	const bool bTraveling = LocomotionState == EState::Start || LocomotionState == EState::Loop;
	const bool bMoving = GroundSpeed > 5.f || Acceleration.SizeSquared2D() > 1.f;
	if (bMoving)
	{
		const FVector Local = Character->GetActorQuat().UnrotateVector(GroundSpeed > 5.f ? Velocity : Acceleration);
		MovementAngle = FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X));
	}

	const auto* Set = Combat ? Combat->SelectedSet() : nullptr;
	const bool bInAir = LocomotionState == EState::JumpStart || LocomotionState == EState::Airborne;
	// Equipped stance loops must not swallow the landing. Combat and a
	// change of movement input can still take over immediately.
	const bool bLanding = LocomotionState == EState::Land && bLandingInMotion == bMoving && !IsEnding();
	if (Set && Set->Idle && Movement->IsMovingOnGround() && !(bAirStrikeRecovery && (bInAir || bLanding)))
	{
		const auto& Loops = bWalking ? Set->Walk : Set->Run;
		const bool bStrafe = bMoving && Loops.Num() == 8;
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(TravelSector * 45.f, MovementAngle)) > 28.f)
			TravelSector = (FMath::RoundToInt(MovementAngle / 45.f) + 8) % 8;
		PlayEquippedLoop(bStrafe ? Loops[TravelSector].Get() : Set->Idle.Get());
		LocomotionState = bStrafe ? EState::Loop : EState::Idle;
		if (bStrafe && ActiveMontage)
			Montage_SetPlayRate(ActiveMontage, FMath::Clamp(GroundSpeed / FMath::Max(1.f, Movement->MaxWalkSpeed), .65f, 1.25f));
		return;
	}
	if (EquippedLoop)
	{
		EquippedLoop = nullptr;
		ReturnToIdle();
		return;
	}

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

	const float TurnAngle = Character->GetTurnAngle();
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
			PlayClip(EState::Stop, GroundClip(bWasWalking, TEXT("Stop"), TravelSector), 1.f);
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
	if (!bTraveling && !bResume)
	{
		PlayClip(EState::Start, GroundClip(bWalking, TEXT("Start"), TravelSector), bWalking ? 1.f : 0.72f);
		return;
	}

	const bool bChanged = PreviousSector != TravelSector || bWasWalking != bWalking;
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
		const float Rate = GroundSpeed / FMath::Max(1.f, Movement->MaxWalkSpeed);
		Montage_SetPlayRate(ActiveMontage, FMath::Clamp(Rate, 0.65f, 1.25f));
	}
}
