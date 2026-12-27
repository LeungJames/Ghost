#include "Characters/GhostEnemyCharacter.h"

#include "Combat/GhostCombatComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "AI/GhostEnemyAIController.h"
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
#include "GameFramework/CharacterMovementComponent.h"
#include "UObject/ConstructorHelpers.h"

AGhostEnemyCharacter::AGhostEnemyCharacter()
{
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
	// ABP_Unarmed tests acceleration as well as speed before entering locomotion.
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

void AGhostEnemyCharacter::SetPassive(bool bNewPassive)
{
	if (bPassive == bNewPassive)
	{
		return;
	}
	bPassive = bNewPassive;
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
	const float Range = bPursuing ? FMath::Min(ChaseStopDistance, PunchRange) : PunchRange;
	return Combat->MoveSet && GetDistanceTo(&Target) <= Range ? Combat->MoveSet->GroundLight : NAME_None;
}

void AGhostEnemyCharacter::ResetAI()
{
	RestartBehavior();
}

void AGhostEnemyCharacter::RestartBehavior()
{
	if (AGhostEnemyAIController* AI = Cast<AGhostEnemyAIController>(GetController()))
	{
		AI->ResetBehavior();
	}
}
