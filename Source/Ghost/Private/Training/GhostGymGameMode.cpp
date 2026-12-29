#include "Training/GhostGymGameMode.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "AI/GhostHordeDirector.h"
#include "Characters/GhostHordeFighter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostBossCharacter.h"
#include "Training/GhostGymHUD.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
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
	TArray<AGhostEnemyCharacter*> Opening;
	if (Director)
	{
		for (TActorIterator<AGhostHordeFighter> It(GetWorld()); It; ++It) Opening.Add(*It);
		Opening.Sort([](const AGhostEnemyCharacter& A, const AGhostEnemyCharacter& B){
			return A.GetFName().LexicalLess(B.GetFName());
		});
		OpeningView = FRotator(-13,0,0);
	}
	else if (auto* Enemy = Cast<AGhostEnemyCharacter>(UGameplayStatics::GetActorOfClass(this, AGhostEnemyCharacter::StaticClass())))
	{
		Opening.Add(Enemy);
		// Open broadside so the partner's wind-up stays clear of the player's silhouette.
		if (!IsEclipse()) OpeningView = FRotator(-10,-65,0);
		if (Enemy->IsA<AGhostBossCharacter>()) OpeningView = FRotator(-8,-10,0);
	}
	if (!ensure(!Opening.IsEmpty())) return;
	for (auto* Fighter : Opening)
	{
		StartingPositions.Add(Fighter->GetActorTransform());
		RegisterFighter(*Fighter);
	}
	if (auto* PC = GetWorld()->GetFirstPlayerController()) PC->SetControlRotation(OpeningView);
	if (Director) Director->ResetFormation();
}

void AGhostGymGameMode::SetPlayerDefaults(APawn* PlayerPawn)
{
	Super::SetPlayerDefaults(PlayerPawn);
	PlayerStartTransform = PlayerPawn->GetActorTransform();
	if (auto* Execution = PlayerPawn->FindComponentByClass<UGhostExecutionComponent>())
	{
		Execution->OnExecutionChanged.RemoveAll(this);
		Execution->OnExecutionChanged.AddWeakLambda(this, [this](bool bStarted, ACharacter*)
		{
			GetWorldTimerManager().ClearTimer(ProtectionTimer);
			if (bStarted) SetExecuting(true);
			else GetWorldTimerManager().SetTimer(ProtectionTimer,
				FTimerDelegate::CreateWeakLambda(this,[this] { SetExecuting(false); }),.35f,false);
		});
	}
	if (auto* Health = PlayerPawn->FindComponentByClass<UGhostHealthComponent>())
	{
		Health->OnHealthChanged.AddUniqueDynamic(this, &AGhostGymGameMode::OnFighterHealthChanged);
	}
}

void AGhostGymGameMode::OnFighterHealthChanged(float Current, float Maximum)
{
	if (Current > 0.f) return;
	if (Director)
	{
		for (const auto& Enemy : Enemies)
			if (IsValid(Enemy) && Enemy->Health->IsDead() && Enemy->GetActorEnableCollision())
			{
				Enemy->SetActorEnableCollision(false);
				Enemy->GetCharacterMovement()->DisableMovement();
			}
	}
	const auto* Hero = UGameplayStatics::GetPlayerCharacter(this,0);
	const auto* Health = Hero ? Hero->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	const bool bHeroAlive = Health && !Health->IsDead();
	if (bHeroAlive && AliveCount() > 0) return;
	const bool bNext = bHeroAlive && IsHorde() && Wave == 1;
	if (GetWorldTimerManager().IsTimerActive(ResetTimer) && bIntermission == bNext) return;
	bIntermission = bNext;
	if (Director)
	{
		Director->Suspend(true);
		AGhostCombatProjectile::Clear(*GetWorld());
	}
	GetWorldTimerManager().SetTimer(ResetTimer, this, &AGhostGymGameMode::FinishRound, bNext ? 2.f : 1.5f, false);
}

void AGhostGymGameMode::FinishRound()
{
	if (bExecuting)
	{
		GetWorldTimerManager().SetTimer(ResetTimer,this,&AGhostGymGameMode::FinishRound,.1f,false);
		return;
	}
	if (bIntermission) Reinforce();
	else ResetGym();
}

int32 AGhostGymGameMode::AliveCount() const
{
	int32 Count = 0;
	for (const auto& Enemy : Enemies)
		if (IsValid(Enemy) && !Enemy->Health->IsDead()) ++Count;
	return Count;
}

AGhostEnemyCharacter* AGhostGymGameMode::GetEnemy() const
{
	for (const auto& Enemy : Enemies)
		if (IsValid(Enemy) && !Enemy->Health->IsDead()) return Enemy.Get();
	return !Enemies.IsEmpty() && IsValid(Enemies[0]) ? Enemies[0].Get() : nullptr;
}

bool AGhostGymGameMode::IsPassive() const
{
	const auto* Enemy = GetEnemy();
	return Enemy && Enemy->IsPassive();
}

void AGhostGymGameMode::ToggleEnemy()
{
	const bool bPassive = !IsPassive();
	if (Director && bPassive) AGhostCombatProjectile::Clear(*GetWorld());
	for (const auto& Enemy : Enemies)
		if (IsValid(Enemy)) Enemy->SetPassive(bPassive);
	if (Director) Director->Suspend(bPassive || bExecuting || bIntermission);
}

void AGhostGymGameMode::SetExecuting(bool bValue)
{
	if (bExecuting == bValue) return;
	bExecuting = bValue;
	if (Director) Director->Suspend(bValue || IsPassive() || bIntermission);
	if (!bValue)
	{
		if (GetWorldTimerManager().IsTimerActive(ResetTimer))
			GetWorldTimerManager().SetTimer(ResetTimer,this,&AGhostGymGameMode::FinishRound,bIntermission ? 2.f : 1.5f,false);
		return;
	}
	AGhostCombatProjectile::Clear(*GetWorld());
	for (const auto& Enemy : Enemies)
	{
		if (!IsValid(Enemy)) continue;
		const auto* Set = Enemy->Combat->CurrentSet();
		const auto* Move = Set ? Set->Find(Enemy->Combat->CurrentMove()) : nullptr;
		if (Move && !Move->Hits.IsEmpty()) Enemy->Combat->InterruptMove();
	}
}

void AGhostGymGameMode::Restore(ACharacter* Fighter, const FTransform& Start)
{
	if (!IsValid(Fighter)) return;
	if (auto* Health = Fighter->FindComponentByClass<UGhostHealthComponent>()) Health->ResetHealth();
	if (auto* Combat = Fighter->FindComponentByClass<UGhostCombatComponent>()) Combat->ResetCombat();
	Fighter->StopJumping();
	Fighter->ConsumeMovementInputVector();
	auto* Movement = Fighter->GetCharacterMovement();
	Movement->ClearAccumulatedForces();
	Movement->StopMovementImmediately();
	Fighter->SetActorLocationAndRotation(Start.GetLocation(), Start.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
	Fighter->SetActorEnableCollision(true);
	Fighter->SetActorHiddenInGame(false);
	Movement->SetMovementMode(MOVE_Walking);
	if (AController* Controller = Fighter->GetController())
		Controller->SetControlRotation(Fighter->IsPlayerControlled() ? OpeningView : Start.Rotator());
	if (auto* Enemy = Cast<AGhostEnemyCharacter>(Fighter)) Enemy->ResetAI();
}

void AGhostGymGameMode::Reinforce()
{
	const auto* Hero = UGameplayStatics::GetPlayerCharacter(this,0);
	if (!Hero) { ResetGym(); return; }
	const bool bPassive = IsPassive();
	Wave = 2;
	bIntermission = false;
	// Keep the new formation inside the arena, even after a finisher against a wall.
	// Face the inward fan towards the hero, with a clear approach for each caster.
	FVector Origin = Hero->GetActorLocation();
	Origin.Z = StartingPositions[0].GetLocation().Z;
	const float Bearing = Origin.SizeSquared2D() > FMath::Square(950.) ? (-Origin).Rotation().Yaw : Hero->GetControlRotation().Yaw;
	int32 Melee = 0, Ranged = 0;
	const auto SpawnPoint = [&](bool bRanged)
	{
		const float Angle = bRanged ? (Ranged++ ? 25.f : -25.f) : (Melee++ - 1)*50.f;
		const FRotator Facing(0, Bearing + Angle, 0);
		const FVector Position = Origin + Facing.Vector() * (bRanged ? 925.f : 415.f);
		return FTransform(FRotator(0,Facing.Yaw + 180,0), Position);
	};
	for (const auto& Enemy : Enemies)
		Restore(Enemy.Get(), SpawnPoint(Enemy->IsA<AGhostRangedEnemyCharacter>()));
	for (bool bRanged : {false, true})
	{
		auto* Type = bRanged ? AGhostRangedEnemyCharacter::StaticClass() : AGhostHordeFighter::StaticClass();
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (auto* Fighter = GetWorld()->SpawnActor<AGhostHordeFighter>(Type, SpawnPoint(bRanged), Params))
		{
			RegisterFighter(*Fighter);
			Fighter->SetPassive(bPassive);
		}
	}
	Director->ResetFormation();
}

bool AGhostGymGameMode::UseTrainingEnemy(TSubclassOf<AGhostEnemyCharacter> Type)
{
	if (Director || bExecuting || Enemies.Num()!=1 || StartingPositions.Num()!=1 || !IsValid(Enemies[0])) return false;
	auto* Old = Enemies[0].Get();
	if (!OriginalOpponent)
	{
		OriginalOpponent = Old->GetClass();
		OriginalStart = StartingPositions[0];
	}
	if (!Type) Type = OriginalOpponent;
	if (Type == Old->GetClass()) return true;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Partner = GetWorld()->SpawnActor<AGhostEnemyCharacter>(Type, OriginalStart, Params);
	if (!Partner || !Partner->Combat->MoveSet)
	{
		if (Partner) Partner->Destroy();
		return false;
	}
	Old->Health->OnHealthChanged.RemoveDynamic(this,&AGhostGymGameMode::OnFighterHealthChanged);
	Old->SetPassive(true);
	Old->Destroy();
	Enemies.Reset();
	StartingPositions[0] = OriginalStart;
	RegisterFighter(*Partner);
	return true;
}

void AGhostGymGameMode::ResetGym()
{
	GetWorldTimerManager().ClearTimer(ResetTimer);
	GetWorldTimerManager().ClearTimer(ProtectionTimer);
	bExecuting = bIntermission = false;
	Wave = 1;
	AGhostCombatProjectile::Clear(*GetWorld());
	// Release a possible execution partner before removing the second-wave actors.
	Restore(UGameplayStatics::GetPlayerCharacter(this, 0), PlayerStartTransform);
	while (Enemies.Num() > StartingPositions.Num())
	{
		auto* Extra = Enemies.Pop().Get();
		if (IsValid(Extra)) Extra->Destroy();
	}
	for (int32 I=0; I<Enemies.Num(); ++I) Restore(Enemies[I], StartingPositions[I]);
	if (Director) Director->ResetFormation();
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

void AGhostGymGameMode::RegisterFighter(AGhostEnemyCharacter& Fighter)
{
	Enemies.Add(&Fighter);
	Fighter.Health->OnHealthChanged.AddUniqueDynamic(this, &AGhostGymGameMode::OnFighterHealthChanged);
	if (Fighter.FindComponentByClass<UGhostGuardComponent>()) return;
	if (!IsEclipse())
	{
		GhostEclipse::TintArmor(&Fighter, FLinearColor(.067f,.076f,.095f), FLinearColor(.27f,.075f,.049f));
		return;
	}
	if (Fighter.IsA<AGhostRangedEnemyCharacter>())
		GhostEclipse::TintArmor(&Fighter, FLinearColor(.045f,.023f,.071f), FLinearColor(.41f,.062f,.011f));
	else if (Fighter.IsA<AGhostBossCharacter>())
		GhostEclipse::TintArmor(&Fighter, FLinearColor(.045f,.054f,.073f), FLinearColor(.34f,.034f,.016f));
	else
		GhostEclipse::TintArmor(&Fighter, FLinearColor(.086f,.095f,.11f), FLinearColor(.51f,.014f,.024f));
}

AGhostHordeGameMode::AGhostHordeGameMode()
{
	Director = CreateDefaultSubobject<UGhostHordeDirector>(TEXT("HordeDirector"));
}
