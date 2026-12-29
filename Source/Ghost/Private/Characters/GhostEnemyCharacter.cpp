#include "Characters/GhostEnemyCharacter.h"

#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Feedback/GhostDeathBurst.h"
#include "Combat/GhostCombatComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "AI/GhostEnemyAIController.h"
#include "AI/GhostMeleeCombo.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostSparringComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostWoundComponent.h"
#include "Combat/GhostGravityMarkComponent.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "Feedback/GhostHitFlashComponent.h"
#include "Animation/AnimInstance.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Ghost/Ghost.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostQuickTraining.h"
#include "UObject/ConstructorHelpers.h"

AGhostEnemyCharacter::AGhostEnemyCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	AIControllerClass = AGhostEnemyAIController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	bUseControllerRotationYaw = false;
	GetCapsuleComponent()->InitCapsuleSize(35.f, 90.f);
	// A close lock can put the spring arm's probe inside a large opponent.
	// Only scenery should push the camera forward.
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	GetMesh()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);

	UCharacterMovementComponent* Movement = GetCharacterMovement();
	Movement->bOrientRotationToMovement = true;
	Movement->RotationRate = FRotator(0.f, 600.f, 0.f);
	Movement->MaxWalkSpeed = 300.f;
	// Accelerate into and out of combat footwork while following a path.
	Movement->GetNavMovementProperties()->bUseAccelerationForPaths = true;

	static ConstructorHelpers::FObjectFinder<USkeletalMesh> Manny(
		TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
	static ConstructorHelpers::FClassFinder<UAnimInstance> Unarmed(
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed"));
	GetMesh()->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -90.f), FRotator(0.f, -90.f, 0.f));
	GetMesh()->SetSkeletalMesh(Manny.Object);
	GetMesh()->SetAnimInstanceClass(Unarmed.Class);

	CreateDefaultSubobject<UGhostWoundComponent>(TEXT("Wounds"));
	CreateDefaultSubobject<UGhostGravityMarkComponent>(TEXT("GravityMark"));
	Health = CreateDefaultSubobject<UGhostHealthComponent>(TEXT("Health"));
	Health->MaxHealth = 300.f;
	HitDetection = CreateDefaultSubobject<UGhostHitDetectionComponent>(TEXT("HitDetection"));
	CreateDefaultSubobject<UGhostBoneImpactComponent>(TEXT("BoneImpact"));
	CreateDefaultSubobject<UGhostWeaponFXComponent>(TEXT("WeaponFX"));
	CreateDefaultSubobject<UGhostHitFlashComponent>(TEXT("HitFlash"));
	Combat = CreateDefaultSubobject<UGhostCombatComponent>(TEXT("Combat"));
}

void AGhostEnemyCharacter::BeginPlay()
{
	Super::BeginPlay();
	// The giant and the duelist keep their authored death poses.
	if (IsA<AGhostBossCharacter>() || IsA<AGhostRivalCharacter>()) return;
	if (Combat->MoveSet && Combat->MoveSet->GroundLight == TEXT("Enemy.Punch"))
	{
		// Path following and combat steps own translation. Extract and discard
		// the root travel in the shared strafe clips, including a miss pursuit.
		GetCharacterMovement()->bOrientRotationToMovement = false;
		if (auto* Anim = GetMesh()->GetAnimInstance()) Anim->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	}
	if (auto* Burst = GetWorld()->GetSubsystem<UGhostDeathBurst>()) Burst->Prepare(GetActorLocation());
	Health->OnDied.AddUObject(this, &AGhostEnemyCharacter::Disperse);
	Health->OnHealthChanged.AddUniqueDynamic(this, &AGhostEnemyCharacter::RestoreBody);
}

void AGhostEnemyCharacter::Disperse(const FGhostHitContext* Contact)
{
	bDispersed = true;
	if (auto* Burst = GetWorld()->GetSubsystem<UGhostDeathBurst>()) Burst->Emit(*this, Contact);
	// Keep the paired animation, sockets and camera target alive through the follow-through.
	SetActorHiddenInGame(true);
	SetActorEnableCollision(false);
}

void AGhostEnemyCharacter::RestoreBody(float Current, float Maximum)
{
	if (!bDispersed || Current <= 0.f) return;
	bDispersed = false;
	if (auto* Burst = GetWorld()->GetSubsystem<UGhostDeathBurst>()) Burst->Cancel(*this);
	SetActorHiddenInGame(false);
	SetActorEnableCollision(true);
}

void AGhostEnemyCharacter::SetPassive(bool bNewPassive)
{
	if (bPassive == bNewPassive)
	{
		return;
	}
	bPassive = bNewPassive;
	if (auto* Stance = FindComponentByClass<UGhostSparringComponent>()) Stance->Reset();
	if (bPassive && Combat->MoveSet)
	{
		const auto* Move = Combat->MoveSet->Find(Combat->CurrentMove());
		if (Move && !Move->Hits.IsEmpty()) Combat->InterruptMove();
	}
	// Toggling the dummy must not refill per-attack cooldowns.
	RestartBehavior();
}

FName AGhostEnemyCharacter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->Behavior == EGhostBehavior::Defense) return NAME_None;
	const float Range = bPursuing ? FMath::Min(ChaseStopDistance, PunchRange) : PunchRange;
	const auto* Set = Combat->MoveSet.Get();
	if (!Set || GetDistanceTo(&Target) > Range) return NAME_None;
	if (auto* Stance = FindComponentByClass<UGhostSparringComponent>(); Stance && Stance->IsBracing()) return NAME_None;
	return Combat->UsesMeleePoise() && Set->Find(GhostMelee::Fast1) ? GhostMelee::Fast1 : Set->GroundLight;
}

float AGhostEnemyCharacter::AttackRecovery() const
{
	return Combat->UsesMeleePoise() ? MeleeComboCooldown : PunchCooldown;
}

void AGhostEnemyCharacter::AttackStarted(FName MoveID)
{
	MeleeStep = Combat->UsesMeleePoise() && GhostMelee::CanLink(MoveID) ? 1 : 0;
	bPreviousBlock = false;
}

bool AGhostEnemyCharacter::StartMeleeLink(const APawn& Target, TConstArrayView<FName> Choices)
{
	return Combat->TryStartMove(Choices[0]);
}

bool AGhostEnemyCharacter::ContinueMeleeCombo()
{
	const FName Current = Combat->CurrentMove();
	if (!Combat->UsesMeleePoise() || !GhostMelee::CanLink(Current) || bPassive || Health->IsDead() ||
		Combat->IsStunned() || Combat->IsFrozen() || !GetCharacterMovement()->IsMovingOnGround()) return false;
	auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
	const auto* HP = IsValid(Player) ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	const auto* AI = Cast<AGhostEnemyAIController>(GetController());
	if (!HP || HP->IsDead() || !AI || (Gym && (Gym->bExecuting || Gym->BetweenWaves())) ||
		UGhostExecutionComponent::Protected(Player) || !AI->LineOfSightTo(Player)) return false;

	const FVector Delta = Player->GetActorLocation() - GetActorLocation();
	const double Distance = Delta.Size2D();
	const float Turn = FMath::FindDeltaAngleDegrees(float(GetActorRotation().Yaw), float(Delta.Rotation().Yaw));
	if (FMath::Abs(Turn) > 55.f || FMath::Abs(Delta.Z) > 100.) return false;
	const auto* Guard = Player->FindComponentByClass<UGhostGuardComponent>();
	const auto Outcome = Combat->LastMeleeOutcome();
	const int32 Step = FMath::Max(1, MeleeStep);
	auto Choices = GhostMelee::Choices(Current,Step,Outcome,bPreviousBlock,Guard && Guard->IsHolding(),
		Combat->EnemyPoiseRatio(),Distance);
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->Behavior == EGhostBehavior::Fixed)
	{
		// Fixed strings keep their exact order even after blocks and at low poise.
		Choices.Reset();
		const bool bPursuit = S->Pattern == 4;
		if (S->Pattern >= 1 && Step <= (bPursuit ? 2 : 1) && Distance <= GhostMelee::JabReach)
			Choices.Add(Step == 1 ? GhostMelee::Fast2 : GhostMelee::Fast1);
		else if (S->Pattern >= 2 && Step == (bPursuit ? 3 : 2) && Distance <= GhostMelee::FinishReach)
			Choices.Add(S->Pattern == 3 ? GhostMelee::FinishSlow : GhostMelee::FinishFast);
	}
	const auto* Set = Combat->CurrentSet();
	Choices.RemoveAll([Set](FName ID)
	{
		const auto* Move = Set ? Set->Find(ID) : nullptr;
		return !Move || !Move->Animation || Move->Hits.IsEmpty() ||
			(!GhostMelee::CanLink(ID) && !GhostMelee::IsFinisher(*Move));
	});
	if (Choices.IsEmpty())
	{
		UE_LOG(LogGhost,Verbose,TEXT("%s ends %s: no move in reach at %.0f cm"),*GetName(),*Current.ToString(),Distance);
		return false;
	}
	// Only correct aim between attacks. A dodge after the next tell still
	// beats the committed step, including during a delayed finisher.
	const FRotator Before = GetActorRotation();
	SetActorRotation(FRotator(0, Before.Yaw + FMath::Clamp(Turn,-24.f,24.f), 0));
	if (!StartMeleeLink(*Player,Choices))
	{
		SetActorRotation(Before);
		UE_LOG(LogGhost,Verbose,TEXT("%s ends %s: no legal slot or move failed"),*GetName(),*Current.ToString());
		return false;
	}
	MeleeStep = Step + 1;
	bPreviousBlock = Outcome == EGhostMeleeOutcome::Block;
	UE_LOG(LogGhost,Verbose,TEXT("%s link %d %s -> %s result=%d range=%.0f at=%.3f"),*GetName(),MeleeStep,
		*Current.ToString(),*Combat->CurrentMove().ToString(),int32(Outcome),Distance,GetWorld()->GetTimeSeconds());
	return true;
}

void AGhostEnemyCharacter::ResetAI()
{
	MeleeStep = 0;
	bPreviousBlock = false;
	RestartBehavior();
}

void AGhostEnemyCharacter::RestartBehavior()
{
	if (AGhostEnemyAIController* AI = Cast<AGhostEnemyAIController>(GetController()))
	{
		AI->ResetBehavior();
	}
}
