#include "Characters/GhostEnemyCharacter.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostSparringComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"

bool AGhostEnemyCharacter::SampleCombatStance(FGhostGuardPose& Out) const
{
	const auto* Set = Combat ? Combat->MoveSet.Get() : nullptr;
	if (!Set || Set->GroundLight != TEXT("Enemy.Punch") || !Set->ParryPose ||
		(Combat->IsBusy() && !Combat->IsChasingMiss()) || !GetCharacterMovement()->IsMovingOnGround()) return false;
	// The relaxed strafe swings both arms at hip height. Keep the boxer's
	// hands high without replacing the weight transfer in the lower body.
	Out = {};
	Out.Stance = Set->ParryPose.Get();
	Out.StanceTime = Set->ParryFrame / Out.Stance->GetSamplingFrameRate().AsDecimal();
	Out.StanceWeight = Combat->IsChasingMiss() ? .84f : .92f;
	return true;
}

void AGhostEnemyCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const auto* Set = Combat->MoveSet.Get();
	if (!Set) return;
	const bool bBoxer = Set->GroundLight == TEXT("Enemy.Punch");
	if (!bBoxer && Set->GroundLight != TEXT("Enemy.Mage.Bolt")) return;
	auto* Anim = GetMesh()->GetAnimInstance();
	if (!Anim || Combat->IsBusy() || GetCharacterMovement()->IsFalling())
	{
		if (Anim && FootworkLoop && Anim->Montage_IsPlaying(FootworkLoop)) Anim->Montage_Stop(.09f, FootworkLoop);
		FootworkLoop = nullptr;
		FootworkClip = nullptr;
		return;
	}

	const FVector Velocity = GetVelocity();
	const float Speed = float(Velocity.Size2D());
	const auto* Stance = bBoxer ? FindComponentByClass<UGhostSparringComponent>() : nullptr;
	if (bBoxer && !IsPassive() && !(Stance && Stance->IsBracing()))
	{
		if (const auto* Hero = UGameplayStatics::GetPlayerPawn(this,0))
		{
			const double Facing = (Hero->GetActorLocation()-GetActorLocation()).Rotation().Yaw;
			const double Yaw = FMath::FixedTurn(GetActorRotation().Yaw,Facing,500.*DeltaSeconds);
			SetActorRotation(FRotator(0,Yaw,0));
		}
	}
	if (bBoxer && Speed > 14.f)
	{
		const double Heading = FRotator::ClampAxis(Velocity.Rotation().Yaw - GetActorRotation().Yaw);
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(FootworkSector * 45., Heading)) > 28.)
			FootworkSector = FMath::RoundToInt(Heading / 45.) % 8;
	}
	bRunningFootwork = Speed > (bBoxer ? (bRunningFootwork ? 140.f : 170.f) : 213.f);
	const auto& Loops = bRunningFootwork ? Set->Run : Set->Walk;
	const int32 Direction = bBoxer ? FootworkSector : 0;
	auto* Pose = Speed > 14.f && Loops.IsValidIndex(Direction) ? Loops[Direction].Get() : Set->Idle.Get();
	if (!Pose) return;
	// Boxer stride lengths measured in source space: 131 cm / 46 frames
	// walking and 290 cm / 20 frames running. Mage retains its original gait.
	const float Base = bBoxer ? (bRunningFootwork ? 435.f : 86.f) : (bRunningFootwork ? 310.f : 150.f);
	const float Rate = Pose == Set->Idle ? 1.f : FMath::Clamp(Speed/Base, bBoxer ? .36f : .65f, bBoxer ? 1.95f : 1.5f);
	if (FootworkClip == Pose && FootworkLoop && Anim->Montage_IsPlaying(FootworkLoop))
	{
		Anim->Montage_SetPlayRate(FootworkLoop, Rate);
		return;
	}
	FootworkClip = Pose;
	FootworkLoop = Anim->PlaySlotAnimationAsDynamicMontage(Pose, TEXT("DefaultSlot"), .13f, .1f, Rate);
	if (FootworkLoop)
	{
		const FName Section = FootworkLoop->GetSectionName(0);
		Anim->Montage_SetNextSection(Section, Section, FootworkLoop);
	}
}
