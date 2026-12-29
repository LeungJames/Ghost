#include "Characters/GhostRivalCharacter.h"

#include "AI/GhostRivalProfile.h"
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
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	return Profile && Health->Health <= Health->MaxHealth*Profile->PhaseThreshold;
}

FName AGhostRivalCharacter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	if (!Profile || IsDrawing() || Guard->IsBroken() || IsPassive() || Combat->IsStunned() ||
		Combat->IsFrozen() || GetCharacterMovement()->IsFalling()) return NAME_None;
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
	return false;
}

void AGhostRivalCharacter::Struck(AActor*,float Damage)
{
	if (Damage > 0 && Combat->CurrentMove() == TEXT("Rival.Chase")) bPursueHit = true;
}

void AGhostRivalCharacter::Footwork()
{
	const FName Move = Combat->CurrentMove();
	const float Frame = Combat->GetFrame();
	if (Move == TEXT("Rival.Guard") && !IsPassive() && !Riposte.IsNone() && Frame >= RiposteFrame)
	{
		const FName Next = Riposte;
		if (Combat->TryStartMove(Next)) AttackStarted(Next);
		return;
	}
	if (Move == TEXT("Rival.Chase") && bPursueHit && Frame >= 26.f)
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
	if (Combat->IsBusy()) Footwork();
	else UpdateGait();
}

void AGhostRivalCharacter::UpdateGait()
{
	const auto* Profile = Combat->MoveSet.Get();
	auto* Anim = GetMesh()->GetAnimInstance();
	if (!Profile || !Anim) return;
	const float Speed = GetVelocity().Size2D();
	UAnimSequence* Clip = Speed > 15.f && !Profile->Run.IsEmpty() ? Profile->Run[0].Get() : Profile->Idle.Get();
	if (!Clip) return;
	const float Rate = Clip == Profile->Idle ? 1.f : FMath::Clamp(Speed/360.f,.55f,1.25f);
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
	WindupTurnRate = 160.f;
	Riposte = NAME_None;
	bPursueHit = false;
	Recovery = 0.f;
	Super::ResetAI();
}
