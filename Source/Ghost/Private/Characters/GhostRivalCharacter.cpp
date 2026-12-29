#include "Characters/GhostRivalCharacter.h"

#include "AI/GhostRivalProfile.h"
#include "Animation/GhostAnimInstance.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostRivalVisualComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostQuickTraining.h"

AGhostRivalCharacter::AGhostRivalCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	Guard = CreateDefaultSubobject<UGhostGuardComponent>(TEXT("Guard"));
	Visual = CreateDefaultSubobject<UGhostRivalVisualComponent>(TEXT("RivalVisual"));
	GetCapsuleComponent()->InitCapsuleSize(36.75f,94.5f);
	GetMesh()->SetRelativeScale3D(FVector(1.05));
	GetMesh()->SetRelativeLocation(FVector(0,0,-94.5));
	GetCharacterMovement()->MaxWalkSpeed = 395.f;
	GetCharacterMovement()->RotationRate = FRotator(0,450,0);
	Health->MaxHealth = 1200.f;
	ChaseStopDistance = 112.f;
	WindupTurnRate = 160.f;
}

void AGhostRivalCharacter::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (!Combat->MoveSet)
		Combat->MoveSet = LoadObject<UGhostRivalProfile>(nullptr,TEXT("/Game/Combat/Data/DA_RivalMoveSet.DA_RivalMoveSet"));
}

void AGhostRivalCharacter::BeginPlay()
{
	Super::BeginPlay();
	GetCharacterMovement()->bOrientRotationToMovement = false;
	if (auto* Anim = GetMesh()->GetAnimInstance()) Anim->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	Guard->OnBlocked.AddUObject(this,&AGhostRivalCharacter::OnBlock);
	Combat->OnMoveStarted.AddUniqueDynamic(this,&AGhostRivalCharacter::BeginAction);
	Combat->OnHit.AddUniqueDynamic(this,&AGhostRivalCharacter::Struck);
}

bool AGhostRivalCharacter::IsDrawing() const
{
	return Visual && Visual->IsDrawing();
}

bool AGhostRivalCharacter::IsSecondPhase() const
{
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->IsRival() && S->Stage != EGhostStage::Auto)
		return S->Stage == EGhostStage::Second;
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	return Profile && Health->Health <= Health->MaxHealth*Profile->PhaseThreshold;
}

FName AGhostRivalCharacter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	if (!Profile || IsDrawing() || Guard->IsBroken() || IsPassive() || Combat->IsStunned() ||
		Combat->IsFrozen() || GetCharacterMovement()->IsFalling()) return NAME_None;
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->IsRival())
	{
		if (S->Behavior == EGhostBehavior::Defense || S->Behavior == EGhostBehavior::Dummy) return NAME_None;
		if (S->Behavior == EGhostBehavior::Fixed)
		{
			const auto* Choice = Profile->Choice(S->FixedMove());
			const float Gap = GetHorizontalDistanceTo(&Target);
			return Choice && (!Choice->bLate || IsSecondPhase()) && Gap >= Choice->NearRange && Gap <= Choice->FarRange
				? Choice->ID : NAME_None;
		}
	}
	return Brain.Choose(*this,*Profile,Target,GetWorld()->GetTimeSeconds());
}

void AGhostRivalCharacter::AttackStarted(FName MoveID)
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	const auto* Choice = Profile ? Profile->Choice(MoveID) : nullptr;
	Recovery = Choice ? Choice->Recovery : .5f;
	if (!IsPassive()) Brain.Commit(*this,MoveID,GetWorld()->GetTimeSeconds());
}

void AGhostRivalCharacter::BeginAction(FName Move)
{
	LastOffset = 0.;
	SideAxis = GetActorRightVector();
	Riposte = NAME_None;
	bPursueHit = false;
}

void AGhostRivalCharacter::OnBlock(bool bLeft)
{
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->Behavior != EGhostBehavior::Duel) return;
	if (IsPassive() || Combat->CurrentMove() != TEXT("Rival.Guard")) return;
	// Absorb sustained pressure. Each successive contact defers the answer.
	Riposte = bLeft ? TEXT("Rival.ReturnL") : TEXT("Rival.ReturnR");
	RiposteFrame = FMath::Min(78.f,Combat->GetFrame()+17.f);
}

bool AGhostRivalCharacter::Deflected(FName MoveID, int32 Window, ACharacter& Defender)
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	const auto* Move = Profile ? Profile->Find(MoveID) : nullptr;
	if (!Move || !Move->Hits.IsValidIndex(Window) || Combat->CurrentMove() != MoveID ||
		Health->IsDead() || Guard->IsBroken() || UGhostExecutionComponent::Occupied(this)) return false;

	const FGhostDeflection* Reaction = Profile->Deflections.Find(MoveID);
	if (!Reaction || (Reaction->bFinalOnly && Window != Move->Hits.Num()-1))
		Reaction = &Profile->DefaultDeflection;
	const bool bBlue = Move->Hits[Window].Threat == EGhostThreatType::Blue;
	const FVector Away = (GetActorLocation()-Defender.GetActorLocation()).GetSafeNormal2D(
		UE_SMALL_NUMBER, -GetActorForwardVector());

	// An intercepted chase or riposte cannot carry its next cut into the opening.
	Riposte = NAME_None;
	bPursueHit = false;
	if (Guard->Strain(Reaction->PostureCost, Away)) return true;
	Combat->PlayDeflection(Reaction->Clip.Get(), Reaction->StartSeconds, Reaction->StunSeconds,
		Away, Reaction->Distance, Reaction->TravelSeconds);
	if (bBlue) Guard->Expose(Reaction->StunSeconds);
	else Guard->OpenLaunchWindow();
	return false;
}

void AGhostRivalCharacter::Struck(AActor*,float Damage)
{
	if (Damage > 0 && Combat->CurrentMove() == TEXT("Rival.Chase")) bPursueHit = true;
}

void AGhostRivalCharacter::Footwork()
{
	if (Combat->IsChasingMiss()) return;
	const FName Move = Combat->CurrentMove();
	const float Frame = Combat->GetFrame();
	if (Move == TEXT("Rival.Guard") && !IsPassive() && Combat->CanFollowUp() && !Riposte.IsNone() && Frame >= RiposteFrame)
	{
		const FName Next = Riposte;
		if (Combat->TryStartMove(Next)) AttackStarted(Next);
		return;
	}
	if (Move == TEXT("Rival.Chase") && !IsPassive() && Combat->CanFollowUp() && bPursueHit && Frame >= 26.f)
	{
		// The follow-up is a new attack and travels on the already committed line.
		const FName Next(TEXT("Rival.Follow"));
		if (Combat->TryStartMove(Next)) AttackStarted(Next);
		return;
	}
	const bool bFeint = Move == TEXT("Rival.Feint");
	if (!bFeint && Move != TEXT("Rival.StepL") && Move != TEXT("Rival.StepR")) return;
	// End lateral motion before the dodge prediction interval opens.
	const double Offset = bFeint ? 61.*FMath::SmoothStep(14.,32.,double(Frame))
		: (Move == TEXT("Rival.StepL") ? -153. : 153.)*FMath::SmoothStep(2.,17.,double(Frame));
	if (Offset != LastOffset)
	{
		UGhostApproachComponent::SafeStep(*this,SideAxis*(Offset-LastOffset),true);
		LastOffset = Offset;
	}
}

void AGhostRivalCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get()))
		Brain.Observe(*this,*Profile,GetWorld()->GetTimeSeconds());
	if (IsDrawing() || Health->IsDead() || Combat->IsFrozen() || Combat->IsStunned() ||
		Guard->IsBroken() || UGhostExecutionComponent::Occupied(this) || !GetCharacterMovement()->IsMovingOnGround()) return;
	if (Combat->IsBusy())
	{
		Footwork();
		return;
	}
	// A high-frequency practice guard can start as soon as the previous
	// block ends. Don't blend a single frame of idle into the same slot.
	const auto* S = GhostQuick::Active(GetWorld());
	if (S && S->Behavior == EGhostBehavior::Defense && !IsPassive() && S->GuardWeight() > 0.f)
	{
		const double Now = GetWorld()->GetTimeSeconds();
		const auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
		if (Now >= PracticeGuardReady && Player && !UGhostExecutionComponent::Protected(Player)
			&& Combat->TryStartMove(TEXT("Rival.Guard")))
		{
			PracticeGuardReady = Now + 2. / S->GuardWeight();
			return;
		}
	}
	UpdateGait();
}

bool AGhostRivalCharacter::SampleCombatStance(FGhostGuardPose& Out) const
{
	if (!bCloseStep || Combat->IsBusy() || IsDrawing() || !GetCharacterMovement()->IsMovingOnGround()) return false;
	Out = {};
	// Hold a lower line while circling. The high cross-body block is reserved for Rival.Guard.
	const bool bStill = GetVelocity().SizeSquared2D() < 225.;
	Out.Stance = bStill ? UGhostAnimInstance::GuardWalk(0) : Combat->MoveSet->Idle.Get();
	Out.StanceWeight = bStill ? .46f : .54f;
	Out.StanceTime = .14f;
	return Out.Stance != nullptr;
}

void AGhostRivalCharacter::UpdateGait()
{
	const auto* Profile = Combat->MoveSet.Get();
	auto* Anim = GetMesh()->GetAnimInstance();
	if (!Profile || !Anim) return;
	const auto* Hero = UGameplayStatics::GetPlayerPawn(this,0);
	const float Speed = GetVelocity().Size2D();
	const float Gap = Hero ? GetHorizontalDistanceTo(Hero) : BIG_NUMBER;
	bCloseStep = Gap < (bCloseStep ? 325.f : 275.f) && Speed < 248.f;
	GetCharacterMovement()->MaxWalkSpeed = Gap < 285.f ? 182.f : 395.f;
	if (Hero && !IsPassive())
	{
		const double Aim = (Hero->GetActorLocation()-GetActorLocation()).Rotation().Yaw;
		const double Yaw = FMath::FixedTurn(GetActorRotation().Yaw,Aim,420.*GetWorld()->GetDeltaSeconds());
		SetActorRotation(FRotator(0.,Yaw,0.));
	}
	const double Angle = FRotator::ClampAxis(GetVelocity().Rotation().Yaw - GetActorRotation().Yaw);
	if (Speed > 15.f && FMath::Abs(FMath::FindDeltaAngleDegrees(WalkSector*45.,Angle)) > 28.)
		WalkSector = FMath::RoundToInt(Angle/45.)%8;
	const bool bWalk = bCloseStep || (Speed > 15.f && WalkSector != 0);
	UAnimSequence* Clip = bWalk ? UGhostAnimInstance::GuardWalk(Speed > 15.f ? WalkSector : 0) : nullptr;
	if (Speed <= 15.f) Clip = Profile->Idle;
	if (!Clip && !Profile->Run.IsEmpty()) Clip = Profile->Run[0];
	if (!Clip) return;
	const float Rate = Clip == Profile->Idle ? 1.f : FMath::Clamp(Speed/(bWalk ? 155.f : 360.f),.55f,1.65f);
	if (Gait && GaitClip == Clip && Anim->Montage_IsPlaying(Gait))
	{
		Anim->Montage_SetPlayRate(Gait,Rate);
		return;
	}
	GaitClip = Clip;
	Gait = Anim->PlaySlotAnimationAsDynamicMontage(Clip,TEXT("DefaultSlot"),.16f,.12f,Rate);
	if (Gait)
	{
		const FName Section = Gait->GetSectionName(0);
		Anim->Montage_SetNextSection(Section,Section,Gait);
	}
}

void AGhostRivalCharacter::ResetAI()
{
	Brain.Reset();
	PracticeGuardReady = 0.;
	bCloseStep = false;
	WalkSector = 0;
	GetCharacterMovement()->MaxWalkSpeed = 395.f;
	WindupTurnRate = 160.f;
	Riposte = NAME_None;
	bPursueHit = false;
	Recovery = 0.f;
	Super::ResetAI();
}
