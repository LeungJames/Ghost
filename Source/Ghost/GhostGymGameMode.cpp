#include "GhostGymGameMode.h"
#include "GhostCombatComponent.h"
#include "GhostEnemyCharacter.h"
#include "GhostGymHUD.h"
#include "GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

AGhostGymGameMode::AGhostGymGameMode()
{
	static ConstructorHelpers::FClassFinder<APawn> PlayerClass(TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter"));
	static ConstructorHelpers::FClassFinder<APlayerController> ControllerClass(TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonPlayerController"));
	DefaultPawnClass = PlayerClass.Class;
	PlayerControllerClass = ControllerClass.Class;
	HUDClass = AGhostGymHUD::StaticClass();
}

void AGhostGymGameMode::BeginPlay()
{
	Super::BeginPlay();
	// Keep contact poses readable during high-speed dives without changing other maps.
	if (auto* Volume = GetWorld()->SpawnActor<APostProcessVolume>())
	{
		Volume->bUnbound = true;
		Volume->Settings.bOverride_MotionBlurAmount = true;
		Volume->Settings.MotionBlurAmount = 0.f;
	}
	// A three-quarter view separates the fighters during the opening exchange.
	if (auto* PC = GetWorld()->GetFirstPlayerController()) PC->SetControlRotation(FRotator(-13,-48,0));
	Enemy = Cast<AGhostEnemyCharacter>(UGameplayStatics::GetActorOfClass(this, AGhostEnemyCharacter::StaticClass()));
	if (ensure(Enemy.IsValid()))
	{
		EnemyStartTransform = Enemy->GetActorTransform();
		Enemy->Health->OnHealthChanged.AddUniqueDynamic(this, &AGhostGymGameMode::OnFighterHealthChanged);
	}
}

void AGhostGymGameMode::SetPlayerDefaults(APawn* PlayerPawn)
{
	Super::SetPlayerDefaults(PlayerPawn);
	PlayerStartTransform = PlayerPawn->GetActorTransform();
	if (auto* Health = PlayerPawn->FindComponentByClass<UGhostHealthComponent>())
	{
		Health->OnHealthChanged.AddUniqueDynamic(this, &AGhostGymGameMode::OnFighterHealthChanged);
	}
}

void AGhostGymGameMode::OnFighterHealthChanged(float Current, float Maximum)
{
	if (Current <= 0.f && !GetWorldTimerManager().IsTimerActive(ResetTimer))
	{
		GetWorldTimerManager().SetTimer(ResetTimer, this, &AGhostGymGameMode::ResetGym, 1.5f, false);
	}
}

AGhostEnemyCharacter* AGhostGymGameMode::GetEnemy() const
{
	return Enemy.Get();
}

void AGhostGymGameMode::ToggleEnemy()
{
	if (Enemy.IsValid())
	{
		Enemy->SetPassive(!Enemy->IsPassive());
	}
}

void AGhostGymGameMode::ResetGym()
{
	GetWorldTimerManager().ClearTimer(ResetTimer);
	auto Restore = [](ACharacter* Fighter, const FTransform& Start)
	{
		if (!Fighter)
		{
			return;
		}
		if (auto* Health = Fighter->FindComponentByClass<UGhostHealthComponent>())
		{
			Health->ResetHealth();
		}
		if (auto* Combat = Fighter->FindComponentByClass<UGhostCombatComponent>())
		{
			Combat->ResetCombat();
		}

		Fighter->StopJumping();
		Fighter->ConsumeMovementInputVector();
		auto* Movement = Fighter->GetCharacterMovement();
		Movement->ClearAccumulatedForces();
		Movement->StopMovementImmediately();
		Movement->SetMovementMode(MOVE_Walking);
		Fighter->SetActorLocationAndRotation(Start.GetLocation(), Start.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
		if (AController* Controller = Fighter->GetController())
		{
			Controller->SetControlRotation(Fighter->IsPlayerControlled() ? FRotator(-13,-48,0) : Start.Rotator());
		}
	};
	Restore(UGameplayStatics::GetPlayerCharacter(this, 0), PlayerStartTransform);
	Restore(Enemy.Get(), EnemyStartTransform);
	if (Enemy.IsValid())
	{
		Enemy->ResetAI();
	}
	OnGymReset.Broadcast();
}
