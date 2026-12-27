#include "Characters/GhostBossCharacter.h"

#include "AI/GhostBossMoveSet.h"
#include "Animation/AnimInstance.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostThreat.h"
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
	Health->MaxHealth = 2600.f;
	WindupTurnRate = 135.f;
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
	const auto* Movement = Target.GetMovementComponent();
	const bool bAirborne = Movement && Movement->IsFalling();
	// The StateTree can query multiple times before commitment. Keep the scores stable
	// across those queries, then vary them on the next attack to avoid a fixed rotation.
	FRandomStream Variation(AttackCount);
	double BestScore = -1.;
	FName Best;
	FName Special;
	double Oldest = TNumericLimits<double>::Max();
	for (const auto& Choice : Set->Attacks)
	{
		if (Distance < Choice.MinRange || Distance > Choice.MaxRange || (Choice.bSecondPhaseOnly && !bPhaseTwo)
			|| (Choice.bFirstPhaseOnly && bPhaseTwo)) continue;
		const double* Last = LastAttackTimes.Find(Choice.MoveID);
		if (Last && Now - *Last < Choice.Cooldown) continue;
		const auto* Move = Set->Find(Choice.MoveID);
		if (Move && FGhostThreat::IsSpecial(*Move))
		{
			if (AttackCount > 0 && Now >= SpecialReadyAt && (!Last || *Last < Oldest))
			{
				Special = Choice.MoveID;
				Oldest = Last ? *Last : -1.;
			}
			continue;
		}
		if (bAirborne)
		{
			if (Move && Move->Hits.ContainsByPredicate([](const FGhostHitWindow& Hit) { return Hit.LaunchSpeed > 0.f; }))
				return Choice.MoveID;
		}
		// Introduce new moves in asset order. Vary the order by about one attack,
		// so an older option cannot repeatedly lose to a more recent one.
		double Score = TNumericLimits<double>::Max();
		if (Last)
			Score = Choice.MoveID == LastAttack ? 0. : Now - *Last + Variation.FRandRange(0.f, 4.5f);
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Choice.MoveID;
		}
	}
	return Special.IsNone() ? Best : Special;
}

void AGhostBossCharacter::AttackStarted(FName MoveID)
{
	const auto* Set = CastChecked<UGhostBossMoveSet>(Combat->MoveSet.Get());
	LastAttackTimes.Add(MoveID, GetWorld()->GetTimeSeconds());
	if (const auto* Move = Set->Find(MoveID); Move && FGhostThreat::IsSpecial(*Move))
		SpecialReadyAt = GetWorld()->GetTimeSeconds() + FGhostThreat::BossCooldown;
	LastAttack = MoveID;
	++AttackCount;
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
	SpecialReadyAt = 0.;
	LastAttack = NAME_None;
	AttackCount = 0;
	Recovery = 0.f;
	Super::ResetAI();
}
