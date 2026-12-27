#include "Training/GhostGymGameMode.h"
#include "Combat/GhostCombatComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostBossCharacter.h"
#include "Training/GhostGymHUD.h"
#include "Combat/GhostHealthComponent.h"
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
	Enemy = Cast<AGhostEnemyCharacter>(UGameplayStatics::GetActorOfClass(this, AGhostEnemyCharacter::StaticClass()));
	if (ensure(Enemy.IsValid()))
	{
		if (Enemy->IsA<AGhostBossCharacter>()) OpeningView = FRotator(-8,-10,0);
		if (auto* PC = GetWorld()->GetFirstPlayerController()) PC->SetControlRotation(OpeningView);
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
	auto Restore = [this](ACharacter* Fighter, const FTransform& Start)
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
			Controller->SetControlRotation(Fighter->IsPlayerControlled() ? OpeningView : Start.Rotator());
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

namespace GhostEclipse
{
	static void TintArmor(ACharacter* Fighter, FLinearColor Limbs, FLinearColor Body)
	{
		if (!Fighter) return;
		USkeletalMeshComponent* Mesh = Fighter->GetMesh();
		static const FName Tint(TEXT("Paint Tint"));
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Material = Mesh->GetMaterial(Slot);
			FLinearColor Original;
			if (!Material || !Material->GetVectorParameterValue(Tint, Original)) continue;
			// The 02 material carries the torso and logo on the supplied mannequin meshes.
			const bool bBody = Material->GetName().Contains(TEXT("_02"));
			if (auto* Instance = Mesh->CreateDynamicMaterialInstance(Slot, Material))
			{
				Instance->SetVectorParameterValue(Tint, bBody ? Body : Limbs);
			}
		}
	}
}

AGhostEclipseGameMode::AGhostEclipseGameMode()
{
	HUDClass = AGhostEclipseHUD::StaticClass();
}

void AGhostEclipseGameMode::SetPlayerDefaults(APawn* PlayerPawn)
{
	Super::SetPlayerDefaults(PlayerPawn);
	GhostEclipse::TintArmor(Cast<ACharacter>(PlayerPawn), FLinearColor(.56f,.67f,.76f), FLinearColor(.024f,.031f,.043f));
}

void AGhostEclipseGameMode::BeginPlay()
{
	Super::BeginPlay();
	if (Cast<AGhostBossCharacter>(GetEnemy()))
		GhostEclipse::TintArmor(GetEnemy(), FLinearColor(.045f,.054f,.073f), FLinearColor(.34f,.034f,.016f));
	else
		GhostEclipse::TintArmor(GetEnemy(), FLinearColor(.086f,.095f,.11f), FLinearColor(.51f,.014f,.024f));
}
