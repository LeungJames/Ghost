#include "Characters/GhostBossCharacter.h"

#include "AI/GhostBossMoveSet.h"
#include "Animation/AnimInstance.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostThreat.h"
#include "Combat/GhostPoiseComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"

namespace GhostBoss
{
	constexpr double Reaction = .20;
	constexpr double HabitMemory = 8.;
}

AGhostBossCharacter::AGhostBossCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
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

void AGhostBossCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now < NextLookAt) return;
	NextLookAt = Now + .05;
	auto* Hero = UGameplayStatics::GetPlayerCharacter(this, 0);
	const auto* Life = Hero ? Hero->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	if (IsPassive() || Health->IsDead() || !Life || Life->IsDead() || UGhostExecutionComponent::Occupied(Hero))
	{
		Seen = {};
		return;
	}

	const FVector Here = GetActorLocation(), There = Hero->GetActorLocation();
	const FVector Offset = There - Here;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostBossSight), false, this);
	Query.AddIgnoredActor(Hero);
	if (Offset.SizeSquared2D() > FMath::Square(1250.) || Offset.Dot(GetActorForwardVector()) <= 0. ||
		GetWorld()->LineTraceTestByChannel(GetPawnViewLocation(), There, ECC_Visibility, Query))
	{
		Seen = {};
		return;
	}
	if (Hero != Seen.Target.Get())
	{
		Seen = {};
		Seen.Target = Hero;
	}

	// A brief hop tells us nothing. Once descent is visible, project only as far as
	// the floor of the arena. This point influences move choice, never sword tracking.
	if (!Hero->GetCharacterMovement()->IsFalling()) Seen.AirborneSince = -1.;
	else
	{
		if (Seen.AirborneSince < 0.) Seen.AirborneSince = Now;
		const FVector Velocity = Hero->GetVelocity();
		Seen.LandingAt = -1.;
		if (Now - Seen.AirborneSince >= GhostBoss::Reaction && Velocity.Z < -60.)
		{
			const double Height = FMath::Max(0., Offset.Z + GetSimpleCollisionHalfHeight() - Hero->GetSimpleCollisionHalfHeight());
			const double Gravity = FMath::Max(1., -double(GetWorld()->GetGravityZ()));
			const double Time = (FMath::Sqrt(Velocity.Z * Velocity.Z + 2. * Gravity * Height) + Velocity.Z) / Gravity;
			if (Time < .55)
			{
				Seen.LandingAt = Now + Time;
				Seen.LandingPoint = There + (Velocity * Time).GetClampedToMaxSize2D(160.);
			}
		}
	}

	// Count movement during a visible dodge, never stick input or queued actions.
	const auto* Fighter = Hero->FindComponentByClass<UGhostCombatComponent>();
	const auto* Move = Fighter && Fighter->CurrentSet() ? Fighter->CurrentSet()->Find(Fighter->CurrentMove()) : nullptr;
	if (!Move || Move->Action != EGhostAction::Dodge)
	{
		Seen.bDodging = false;
		return;
	}
	if (!Seen.bDodging)
	{
		Seen.DodgeStart = There;
		Seen.bDodging = true;
		Seen.bCountedDodge = false;
	}
	const FVector Travel = There - Seen.DodgeStart;
	if (Seen.bCountedDodge || Travel.SizeSquared2D() < FMath::Square(35.)) return;
	const FVector Away = (Seen.DodgeStart - Here).GetSafeNormal2D();
	const double Sideways = FVector::CrossProduct(Away, Travel).Z;
	const double Radial = Away.Dot(Travel);
	const int32 Side = FMath::Abs(Sideways) > FMath::Abs(Radial) ? (Sideways > 0. ? 1 : -1) : (Radial > 0. ? 2 : -2);
	Seen.bRepeatedDodge = Side == Seen.DodgeSide && Now - Seen.DodgeSeenAt <= GhostBoss::HabitMemory;
	Seen.DodgeSeenAt = Now;
	Seen.DodgeSide = Side;
	Seen.bCountedDodge = true;
}

FName AGhostBossCharacter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	const auto* Set = Cast<UGhostBossMoveSet>(Combat->MoveSet.Get());
	if (!Set) return NAME_None;
	const bool bPhaseTwo = IsSecondPhase();
	const double Distance = FVector::Dist2D(GetActorLocation(), Target.GetActorLocation());
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bVisible = Seen.Target.Get() == &Target;
	const bool bLanding = bVisible && Seen.LandingAt >= 0. && Now <= Seen.LandingAt + .30;
	const bool bLift = bVisible && !bLanding && Seen.AirborneSince >= 0. && Now - Seen.AirborneSince >= GhostBoss::Reaction;
	const bool bHabit = bVisible && Seen.bRepeatedDodge && Now - Seen.DodgeSeenAt >= GhostBoss::Reaction &&
		Now - Seen.DodgeSeenAt <= GhostBoss::HabitMemory;
	const double Predicted = bLanding ? FVector::Dist2D(GetActorLocation(), Seen.LandingPoint) : Distance;
	FName Response;
	double BestResponse = -1.;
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
		if (Move && !Move->Hits.IsEmpty() && (bLift || bLanding || bHabit))
		{
			const auto& First = Move->Hits[0];
			const bool bLauncher = First.LaunchSpeed > 0.f;
			const bool bArea = Move->Hits.Last().Shape == EGhostHitShape::Impact;
			const bool bChain = Move->Hits.Num() > 1;
			const double Windup = (First.Start - Move->StartFrame) / (Move->FPS() * Move->Rate);
			// Pick a normal, fully telegraphed response. Prefer a second swing to
			// catch a habitual sidestep, or a wide slam covering the projected landing.
			double Fit = 0.;
			if (bLift && bLauncher) Fit = 4.;
			else if (!bLift && !bLauncher && Predicted >= Choice.MinRange && Predicted <= Choice.MaxRange &&
				(!bLanding || Now + Windup >= Seen.LandingAt))
			{
				if (bLanding) Fit = bArea ? 3. : bChain ? 2. : 1.;
				else if (Seen.DodgeSide == 2) Fit = Move->Distance > 300.f ? 3. : bArea ? 2. : bChain ? 1. : 0.;
				else Fit = bChain ? 3. : bArea ? 2. : 0.;
			}
			if (Fit > 0. && Fit - Windup > BestResponse)
			{
				BestResponse = Fit - Windup;
				Response = Choice.MoveID;
			}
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
	if (!Special.IsNone()) return Special;
	return Response.IsNone() ? Best : Response;
}

void AGhostBossCharacter::AttackStarted(FName MoveID)
{
	const auto* Set = CastChecked<UGhostBossMoveSet>(Combat->MoveSet.Get());
	// One commitment spends the read. Repeating a response requires fresh evidence.
	if (Seen.bRepeatedDodge && GetWorld()->GetTimeSeconds() - Seen.DodgeSeenAt >= GhostBoss::Reaction)
	{
		Seen.bRepeatedDodge = false;
		Seen.DodgeSide = 0;
	}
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
	Seen = {};
	NextLookAt = 0.;
	LastAttackTimes.Reset();
	SpecialReadyAt = 0.;
	LastAttack = NAME_None;
	AttackCount = 0;
	Recovery = 0.f;
	Super::ResetAI();
}
