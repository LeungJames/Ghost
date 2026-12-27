#include "Training/GhostGymGameMode.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostHordeFighter.h"
#include "Combat/GhostCombatComponent.h"
#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "AI/NavigationSystemBase.h"
#include "ActorFactories/ActorFactory.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Builders/CubeBuilder.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Factories/WorldFactory.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "StaticMeshCompiler.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace GhostEclipseAssets { bool Populate(UWorld* World, UStaticMesh* Cube); }

static bool PopulateGrayGym(UWorld* World, UStaticMesh* Cube)
{
	auto* Floor = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/LevelPrototyping/Materials/MI_PrototypeGrid_Gray.MI_PrototypeGrid_Gray"));
	auto* Wall = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/LevelPrototyping/Materials/MI_PrototypeGrid_Gray_02.MI_PrototypeGrid_Gray_02"));
	auto* Trim = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/ThirdPerson/MI_ThirdPersonColWay.MI_ThirdPersonColWay"));
	if (!Cube || !Floor || !Wall || !Trim)
	{
		UE_LOG(LogTemp, Error, TEXT("Missing combat gym level geometry or materials"));
		return false;
	}

	auto Box = [&](const TCHAR* Label, FVector Center, FVector Size, UMaterialInterface* Material, bool bSolid)
	{
		auto* Block = World->SpawnActor<AStaticMeshActor>(Center, FRotator::ZeroRotator);
		Block->SetActorLabel(Label);
		auto* Mesh = Block->GetStaticMeshComponent();
		Mesh->SetStaticMesh(Cube);
		Mesh->SetMaterial(0, Material);
		Mesh->SetWorldScale3D(Size / 100.0);
		if (!bSolid)
		{
			Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Mesh->SetCanEverAffectNavigation(false);
			Mesh->SetCastShadow(false);
		}
	};

	// A continuous 32 m floor and four solid walls for testing corners and camera collision.
	Box(TEXT("Practice Floor"), FVector(0, 0, -50), FVector(3300, 3300, 100), Floor, true);
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		auto Orient = [Axis](double X, double Y, double Z)
		{
			return Axis ? FVector(Y, X, Z) : FVector(X, Y, Z);
		};
		for (int32 Sign : {-1, 1})
		{
			Box(TEXT("Perimeter"), Orient(Sign * 1625, 0, 300), Orient(50, Axis ? 3200 : 3300, 600), Wall, true);
			Box(TEXT("Wall Band"), Orient(Sign * 1599, 0, 130), Orient(2, 3200, 14), Trim, false);
			Box(TEXT("Boundary Line"), Orient(Sign * 1350, 0, 0), Orient(8, 2700, 1), Trim, false);
		}
	}

	auto* Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 1100), FRotator(-52, 38, 0));
	Sun->GetComponent()->SetMobility(EComponentMobility::Movable);
	Sun->GetComponent()->SetAtmosphereSunLight(true);
	Sun->GetComponent()->SetIntensity(8.f);
	World->SpawnActor<ASkyAtmosphere>();
	auto* Sky = World->SpawnActor<ASkyLight>();
	Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	Sky->GetLightComponent()->SetRealTimeCapture(true);
	return true;
}

enum class EGhostGymKind { Training, Eclipse, Boss, Horde, Rival };

static bool BuildGym(EGhostGymKind Kind)
{
	const bool bEclipse = Kind != EGhostGymKind::Training;
	const bool bBoss = Kind == EGhostGymKind::Boss;
	const bool bHorde = Kind == EGhostGymKind::Horde;
	const bool bRival = Kind == EGhostGymKind::Rival;
	const FString MapPath(bRival ? TEXT("/Game/Combat/Maps/Lvl_EclipseRival") : bHorde ? TEXT("/Game/Combat/Maps/Lvl_EclipseHorde") : bBoss ? TEXT("/Game/Combat/Maps/Lvl_EclipseBoss")
		: bEclipse ? TEXT("/Game/Combat/Maps/Lvl_EclipseGym") : TEXT("/Game/Combat/Maps/Lvl_CombatGym"));
	const bool bExisting = FPackageName::DoesPackageExist(MapPath);
	const bool bRebuild = IsRunningCommandlet() && ((Kind == EGhostGymKind::Eclipse && FParse::Param(FCommandLine::Get(), TEXT("GhostRebuildEclipse")))
		|| (bHorde && FParse::Param(FCommandLine::Get(), TEXT("GhostRebuildHorde"))));
	if (bExisting && !bRebuild)
	{
		UE_LOG(LogTemp, Display, TEXT("Keeping existing %s"), *MapPath);
		return true;
	}
	if (FindPackage(nullptr, *MapPath))
	{
		UE_LOG(LogTemp, Error, TEXT("Cannot create %s while its package is loaded"), *MapPath);
		return false;
	}

	auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube) return false;
	// Use an isolated world so generating the gym never replaces the level open in the editor.
	UPackage* Package = CreatePackage(*MapPath);
	if (bExisting) Package->MarkAsFullyLoaded(); // Explicit commandlet rebuild of the standalone generated map.
	UWorldFactory* Factory = NewObject<UWorldFactory>();
	Factory->WorldType = EWorldType::Editor;
	Factory->bCreateWorldPartition = false;
	Factory->bEnableWorldPartitionStreaming = false;
	UWorld* World = Cast<UWorld>(Factory->FactoryCreateNew(UWorld::StaticClass(), Package,
		*FPackageName::GetLongPackageAssetName(MapPath), RF_Standalone | RF_Public, nullptr, GWarn));
	if (!World)
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	World->GetWorldSettings()->DefaultGameMode = bHorde ? AGhostHordeGameMode::StaticClass()
		: bEclipse ? AGhostEclipseGameMode::StaticClass() : AGhostGymGameMode::StaticClass();
	if (!(bEclipse ? GhostEclipseAssets::Populate(World, Cube) : PopulateGrayGym(World, Cube))) return false;

	const FVector PlayerPosition(bBoss ? -350 : bRival ? -300 : 0, 0, 100);
	auto* Start = World->SpawnActor<APlayerStart>(PlayerPosition, FRotator::ZeroRotator);
	if (!Start) return false;
	TArray<FVector> Spawns{PlayerPosition};
	auto Place = [&](UClass* Type, FVector Position, const TCHAR* Label)
	{
		const FRotator Facing(0,(PlayerPosition-Position).Rotation().Yaw,0);
		auto* Enemy = World->SpawnActor<AGhostEnemyCharacter>(Type, Position, Facing);
		if (!Enemy || ((bHorde || bRival) && !Enemy->Combat->MoveSet))
		{
			UE_LOG(LogTemp, Error, TEXT("Could not place %s or load its moves"), Label);
			return false;
		}
		Enemy->SetActorLabel(Label);
		Spawns.Add(Enemy->GetActorLocation() - FVector::UpVector * Enemy->GetSimpleCollisionHalfHeight());
		return true;
	};
	if (bHorde)
	{
		if (!Place(AGhostHordeFighter::StaticClass(), FVector(315,-180,100), TEXT("Vanguard West"))
			|| !Place(AGhostHordeFighter::StaticClass(), FVector(350,195,100), TEXT("Vanguard East"))
			|| !Place(AGhostRangedEnemyCharacter::StaticClass(), FVector(890,35,100), TEXT("Ember Caster"))) return false;
	}
	else if (bRival)
	{
		if (!Place(AGhostRivalCharacter::StaticClass(), FVector(300,0,100), TEXT("Waning Moon"))) return false;
	}
	else if (bBoss)
	{
		if (!Place(AGhostBossCharacter::StaticClass(), FVector(350,0,165), TEXT("Warden"))) return false;
	}
	else if (!Place(AGhostEnemyCharacter::StaticClass(), FVector(165,0,100), TEXT("Sparring Partner"))) return false;

	auto* Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
	auto* Brush = NewObject<UCubeBuilder>();
	Brush->X = Brush->Y = bEclipse ? 4800.f : 3200.f;
	Brush->Z = 600.f;
	UActorFactory::CreateBrushForVolumeActor(Bounds, Brush);
	World->UpdateWorldComponents(true, true);
	FStaticMeshCompilingManager::Get().FinishCompilation({Cube});
	FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::EditorMode);
	auto* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	// Commandlets do not tick the editor's delayed async-load unlock. The only
	// collision mesh in this private world has already finished compilation.
	if (!Navigation) return false;
	Navigation->RemoveNavigationBuildLock(ENavigationBuildLock::AsyncLoadLock, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
	FNavigationSystem::Build(*World);
	FNavLocation Projected;
	const FVector QueryExtent(50, 50, 150);
	for (const FVector& Spawn : Spawns)
	{
		if (!Navigation->ProjectPointToNavigation(Spawn, Projected, QueryExtent))
		{
			UE_LOG(LogTemp, Error, TEXT("Combat gym navigation build missed spawn %s"), *Spawn.ToString());
			return false;
		}
	}

	const FString Filename = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	if (!UPackage::SavePackage(Package, World, *Filename, Args))
	{
		UE_LOG(LogTemp, Error, TEXT("Failed to save %s"), *MapPath);
		return false;
	}
	if (!bExisting) FAssetRegistryModule::AssetCreated(World);
	UE_LOG(LogTemp, Display, TEXT("Saved %s with navigation at %d spawns"), *MapPath, Spawns.Num());
	return true;
}


bool BuildGhostGymAssets() { return BuildGym(EGhostGymKind::Training); }
bool BuildGhostEclipseAssets() { return BuildGym(EGhostGymKind::Eclipse); }
bool BuildGhostRivalGym() { return BuildGym(EGhostGymKind::Rival); }
bool BuildGhostBossGym() { return BuildGym(EGhostGymKind::Boss); }
namespace GhostCombatAssets { bool CreateInputs(); }
bool BuildGhostHordeMoves();
bool BuildGhostHorde() { return GhostCombatAssets::CreateInputs() && BuildGhostHordeMoves() && BuildGym(EGhostGymKind::Horde); }
