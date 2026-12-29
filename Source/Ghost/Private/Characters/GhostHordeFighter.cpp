#include "Characters/GhostHordeFighter.h"

#include "AI/GhostHordeDirector.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostHitFlashComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostGymGameMode.h"
#include "UObject/ConstructorHelpers.h"

AGhostHordeFighter::AGhostHordeFighter()
{
	PrimaryActorTick.bCanEverTick = true;
	Health->MaxHealth = 155.f;
	PunchCooldown = 1.15f;
	MeleeComboCooldown = .85f;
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

void AGhostHordeFighter::BeginPlay()
{
	Super::BeginPlay();
	Combat->OnMoveEnded.AddUniqueDynamic(this, &AGhostHordeFighter::AttackEnded);
}

void AGhostHordeFighter::AttackEnded(FName MoveID)
{
	if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>(); Gym && Gym->Director)
		Gym->Director->FinishAttack(*this, MoveID, bLinking);
}

FName AGhostHordeFighter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	if (Gym && Gym->Director) return Gym->Director->ProposedAttack(*this, Target);
	return Super::SelectAttack(Target, bPursuing);
}

void AGhostHordeFighter::AttackStarted(FName MoveID)
{
	Super::AttackStarted(MoveID);
	if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>(); Gym && Gym->Director)
		Gym->Director->Commit(*this, MoveID);
}

bool AGhostHordeFighter::StartMeleeLink(const APawn& Target, TConstArrayView<FName> Choices)
{
	auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	if (!Gym || !Gym->Director) return Super::StartMeleeLink(Target, Choices);
	auto* Director = Gym->Director.Get();
	const FName Next = Director->ChooseContinuation(*this,Target,Choices);
	if (Next.IsNone()) return false;
	const FName Previous = Combat->CurrentMove();
	// StartMove ends the old montage synchronously. Retire its bookings but
	// hold this turn until we know whether the new montage actually started.
	TGuardValue<bool> Linking(bLinking,true);
	if (!Combat->TryStartMove(Next) || Combat->CurrentMove() != Next)
	{
		if (Combat->CurrentMove() != Previous) Director->FinishAttack(*this, Previous);
		return false;
	}
	Director->Commit(*this, Next, true);
	return true;
}

void AGhostHordeFighter::ClearRecoil()
{
	SlamFrame = MAX_uint64;
	WaveFrame = MAX_uint64;
	Recoil = FVector::ZeroVector;
	RecoilAge = 0.f;
}

void AGhostHordeFighter::ReceiveBreakWave(const AGhostEnemyCharacter& Broken)
{
	// A slam may hit the primary before or after the nearby fighters in a
	// single resolver tick. Its slide takes precedence in either order.
	if (SlamFrame == GFrameCounter) return;
	if (&Broken == this)
	{
		ClearRecoil();
		return;
	}
	const FVector Offset = GetActorLocation() - Broken.GetActorLocation();
	const double Distance = Offset.Size2D();
	if (Distance > 400. || Health->IsDead() || Combat->IsStunned() || IsPassive()) return;
	const FVector Away = Offset.GetSafeNormal2D();
	if (Combat->IsBusy())
	{
		// A windup already promised to the player never changes course.
		const auto* Set = Combat->CurrentSet();
		const auto* Move = Set ? Set->Find(Combat->CurrentMove()) : nullptr;
		if (Move && !Move->Hits.IsEmpty() && WaveFrame != GFrameCounter)
		{
			WaveFrame = GFrameCounter;
			if (auto* Flash = FindComponentByClass<UGhostHitFlashComponent>())
			{
				FGhostResolvedHit Pulse;
				Pulse.bArmored = true;
				Pulse.Contact.Victim = this;
				Pulse.Contact.ImpactPoint = GetActorLocation() - Away * GetSimpleCollisionRadius();
				Pulse.Contact.AttackDirection = Away;
				Flash->Flash(Pulse,.75f);
			}
		}
		return;
	}
	if (!GetCharacterMovement()->IsMovingOnGround()) return;
	const FVector Push = Away * FMath::Lerp(45.,20.,Distance/400.);
	// Resolve every break in the same simulation frame before moving anyone.
	if (WaveFrame == GFrameCounter && Recoil.SizeSquared() >= Push.SizeSquared()) return;
	WaveFrame = GFrameCounter;
	Recoil = Push;
	RecoilAge = 0.f;
	if (auto* AI = GetController()) AI->StopMovement();
	GetCharacterMovement()->StopMovementImmediately();
}

void AGhostHordeFighter::TickRecoil(float Delta)
{
	if (!IsRecoiling() || WaveFrame == GFrameCounter) return;
	if (Combat->IsBusy() || IsPassive() || !GetCharacterMovement()->IsMovingOnGround())
	{
		ClearRecoil();
		return;
	}
	constexpr float Duration = .15f;
	const float Before = 1.f - RecoilAge / Duration;
	RecoilAge = FMath::Min(RecoilAge + Delta, Duration);
	const float After = 1.f - RecoilAge / Duration;
	const FVector Step = Recoil * (Before*Before - After*After);
	if (!UGhostApproachComponent::SafeStep(*this,Step,true) || RecoilAge >= Duration) ClearRecoil();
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

void AGhostRangedEnemyCharacter::Observe(const APawn& Player, double Now)
{
	Observations.RemoveAll([Now](const FSighting& Sample){ return Now - Sample.At > .48; });
	if (IsPassive() || Health->IsDead()) return;
	const FVector Eye = GetActorLocation() + FVector::UpVector * GetSimpleCollisionHalfHeight() * .26;
	const FVector Point = Player.GetActorLocation() + FVector::UpVector * Player.GetSimpleCollisionHalfHeight() * .26;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostMageSight), false, this);
	Query.AddIgnoredActor(&Player);
	if (GetWorld()->LineTraceTestByChannel(Eye,Point,ECC_Visibility,Query)) return;
	FVector Velocity = Player.GetVelocity();
	Velocity.Z = 0.;
	Observations.Add({Now,Point,Velocity.GetClampedToMaxSize(430.)});
}

FVector AGhostRangedEnemyCharacter::BoltAim(FVector From, FVector Fallback, float Speed) const
{
	if (IsPassive()) return Fallback;
	const double Now = GetWorld()->GetTimeSeconds();
	// Aim from the last visible motion the caster had time to react to. A late
	// dodge or reversal beats the prediction, even before the projectile spawns.
	for (int32 I = Observations.Num()-1; I >= 0; --I)
	{
		const auto& Sample = Observations[I];
		const double Age = Now - Sample.At;
		if (Age < .15 || Age > .48) continue;
		const double Flight = FVector::Dist2D(From,Sample.Point) / FMath::Max(1.f,Speed);
		const FVector Lead = (Sample.Velocity * (Age + Flight*.65)).GetClampedToMaxSize(215.);
		return Sample.Point + Lead;
	}
	// Lost sight during the cast. Follow through on the committed facing.
	return From + GetActorForwardVector()*900.;
}

void AGhostHordeFighter::Tick(float Delta)
{
	Super::Tick(Delta);
	TickRecoil(Delta);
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
	if (!Anim || !Set || Combat->IsBusy() || GetCharacterMovement()->IsFalling())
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
