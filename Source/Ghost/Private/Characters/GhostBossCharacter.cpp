#include "Characters/GhostBossCharacter.h"

#include "AI/GhostBossMoveSet.h"
#include "Animation/AnimInstance.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

AGhostBossCharacter::AGhostBossCharacter()
{
	constexpr float Scale = 1.8f;
	GetCapsuleComponent()->InitCapsuleSize(35.f * Scale, 90.f * Scale);
	GetMesh()->SetRelativeLocation(FVector(0.f, 0.f, -90.f * Scale));
	GetMesh()->SetRelativeScale3D(FVector(Scale));
	GetCharacterMovement()->RotationRate = FRotator(0.f, 225.f, 0.f);
	GetCharacterMovement()->MaxWalkSpeed = 475.f;
	ChaseStopDistance = 150.f;
	Health->MaxHealth = 1500.f;
	Poise = CreateDefaultSubobject<UGhostPoiseComponent>(TEXT("Poise"));
}

void AGhostBossCharacter::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	auto* Set = Cast<UGhostBossMoveSet>(Combat->MoveSet.Get());
	if (!Set)
	{
		Set = LoadObject<UGhostBossMoveSet>(nullptr, TEXT("/Game/Combat/Data/DA_BossMoveSet.DA_BossMoveSet"));
		if (!ensure(Set)) return;
		Combat->MoveSet = Set;
	}
	GetMesh()->SetAnimInstanceClass(Set->AnimClass);
	for (const auto& Part : Set->Parts)
	{
		// Construction components are saved with a placed actor and rebuilt on an editor rerun.
		auto* Visual = NewObject<UStaticMeshComponent>(this);
		Visual->CreationMethod = EComponentCreationMethod::UserConstructionScript;
		Visual->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Visual->SetGenerateOverlapEvents(false);
		Visual->SetCanEverAffectNavigation(false);
		Visual->SetStaticMesh(Part.Mesh);
		Visual->SetupAttachment(GetMesh(), Part.Bone);
		Visual->SetRelativeTransform(Part.Offset);
		FinishAndRegisterComponent(Visual);
	}
}

bool AGhostBossCharacter::IsSecondPhase() const
{
	const auto* Set = Cast<UGhostBossMoveSet>(Combat->MoveSet.Get());
	return Set && Health->Health <= Health->MaxHealth * Set->SecondPhaseAt;
}

FName AGhostBossCharacter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	const auto* Set = Cast<UGhostBossMoveSet>(Combat->MoveSet.Get());
	if (!Set) return NAME_None;
	const bool bPhaseTwo = IsSecondPhase();
	const double Distance = FVector::Dist2D(GetActorLocation(), Target.GetActorLocation());
	const double Now = GetWorld()->GetTimeSeconds();
	// Prefer unseen and then least recently used attacks. Asset order breaks ties deterministically.
	double Oldest = TNumericLimits<double>::Max();
	FName Best;
	for (const auto& Choice : Set->Attacks)
	{
		if (Distance < Choice.MinRange || Distance > Choice.MaxRange || (Choice.bSecondPhaseOnly && !bPhaseTwo)) continue;
		const double* Last = LastAttackTimes.Find(Choice.MoveID);
		if (!Last) return Choice.MoveID;
		if (Now - *Last >= Choice.Cooldown && *Last < Oldest)
		{
			Oldest = *Last;
			Best = Choice.MoveID;
		}
	}
	return Best;
}

void AGhostBossCharacter::AttackStarted(FName MoveID)
{
	const auto* Set = CastChecked<UGhostBossMoveSet>(Combat->MoveSet.Get());
	LastAttackTimes.Add(MoveID, GetWorld()->GetTimeSeconds());
	const auto* Choice = Set->Attacks.FindByPredicate([MoveID](const auto& Entry) { return Entry.MoveID == MoveID; });
	Recovery = Choice ? Choice->Recovery : 0.f;
}

float AGhostBossCharacter::AttackRecovery() const
{
	const auto* Set = Cast<UGhostBossMoveSet>(Combat->MoveSet.Get());
	return Set && IsSecondPhase() ? Recovery * Set->SecondPhaseRecoveryScale : Recovery;
}

void AGhostBossCharacter::ResetAI()
{
	LastAttackTimes.Reset();
	Recovery = 0.f;
	Super::ResetAI();
}
