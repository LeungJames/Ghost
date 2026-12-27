#include "Characters/GhostHordeFighter.h"

#include "AI/GhostHordeDirector.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostGymGameMode.h"
#include "UObject/ConstructorHelpers.h"

AGhostHordeFighter::AGhostHordeFighter()
{
	PrimaryActorTick.bCanEverTick = true;
	Health->MaxHealth = 155.f;
	PunchCooldown = 1.15f;
	GetCharacterMovement()->bOrientRotationToMovement = false;
	GetCharacterMovement()->MaxWalkSpeed = 370.f;
}

void AGhostHordeFighter::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (!Combat->MoveSet)
	{
		const TCHAR* Name = IsRanged()
			? TEXT("/Game/Combat/Data/DA_HordeMageMoveSet.DA_HordeMageMoveSet")
			: TEXT("/Game/Combat/Data/DA_HordeMeleeMoveSet.DA_HordeMeleeMoveSet");
		Combat->MoveSet = LoadObject<UGhostMoveSetDataAsset>(nullptr, Name);
	}
}

FName AGhostHordeFighter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	if (Gym && Gym->Director) return Gym->Director->ProposedAttack(*this, Target);
	return Super::SelectAttack(Target, bPursuing);
}

void AGhostHordeFighter::AttackStarted(FName MoveID)
{
	if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>(); Gym && Gym->Director)
		Gym->Director->Commit(*this, MoveID);
}

AGhostRangedEnemyCharacter::AGhostRangedEnemyCharacter()
{
	GetCharacterMovement()->bOrientRotationToMovement = true;
	static ConstructorHelpers::FObjectFinder<USkeletalMesh> Body(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple"));
	GetMesh()->SetSkeletalMesh(Body.Object);
	Health->MaxHealth = 115.f;
	PunchCooldown = 2.15f;
	GetCharacterMovement()->MaxWalkSpeed = 305.f;
}

void AGhostHordeFighter::Tick(float Delta)
{
	Super::Tick(Delta);
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	if (Health->IsDead())
	{
		DeadFor += Delta;
		if ((DeadFor > 2.f || (DeadFor > .2f && Combat->CurrentMove().IsNone())) && !IsHidden() && (!Gym || !Gym->bExecuting))
			SetActorHiddenInGame(true);
	}
	else DeadFor = 0.f;
	auto* Anim = GetMesh()->GetAnimInstance();
	const auto* Set = Combat->MoveSet.Get();
	if (!Anim || !Set || Combat->IsBusy() || GetCharacterMovement()->IsFalling() || (Gym && Gym->bExecuting))
	{
		if (Anim && Gait && Anim->Montage_IsPlaying(Gait)) Anim->Montage_Stop(.09f, Gait);
		Gait = nullptr;
		Clip = nullptr;
		return;
	}
	const float Speed = float(GetVelocity().Size2D());
	const bool bRun = Speed > 213.f;
	const auto& Loops = bRun ? Set->Run : Set->Walk;
	int32 Direction = 0;
	if (!IsRanged() && !IsPassive())
	{
		if (const auto* Hero = UGameplayStatics::GetPlayerPawn(this,0))
		{
			const double Facing = (Hero->GetActorLocation()-GetActorLocation()).Rotation().Yaw;
			const double Yaw = FMath::FixedTurn(GetActorRotation().Yaw,Facing,500.*Delta);
			SetActorRotation(FRotator(0,Yaw,0));
			Direction = FMath::RoundToInt(FRotator::ClampAxis(GetVelocity().Rotation().Yaw-Yaw)/45.) % 8;
		}
	}
	auto* Pose = Speed > 14.f && Loops.IsValidIndex(Direction) ? Loops[Direction].Get() : Set->Idle.Get();
	if (!Pose) return;
	const float Rate = Pose == Set->Idle ? 1.f : FMath::Clamp(Speed / (bRun ? 310.f : 150.f), .65f, 1.5f);
	if (Clip == Pose && Gait && Anim->Montage_IsPlaying(Gait))
	{
		Anim->Montage_SetPlayRate(Gait, Rate);
		return;
	}
	Clip = Pose;
	Gait = Anim->PlaySlotAnimationAsDynamicMontage(Pose, TEXT("DefaultSlot"), .13f, .1f, Rate);
	if (Gait)
	{
		const FName Section = Gait->GetSectionName(0);
		Anim->Montage_SetNextSection(Section, Section, Gait);
	}
}
