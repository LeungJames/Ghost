#include "Training/GhostGymGameMode.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostBossCharacter.h"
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

enum class EGhostGymKind { Training, Eclipse, Boss };

static bool BuildGym(EGhostGymKind Kind)
{
	const bool bEclipse = Kind != EGhostGymKind::Training;
	const bool bBoss = Kind == EGhostGymKind::Boss;
	const FString MapPath(bBoss ? TEXT("/Game/Combat/Maps/Lvl_EclipseBoss") : bEclipse ? TEXT("/Game/Combat/Maps/Lvl_EclipseGym") : TEXT("/Game/Combat/Maps/Lvl_CombatGym"));
	const bool bExisting = FPackageName::DoesPackageExist(MapPath);
	if (bExisting && !(bEclipse && !bBoss && IsRunningCommandlet() && FParse::Param(FCommandLine::Get(), TEXT("GhostRebuildEclipse"))))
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
	World->GetWorldSettings()->DefaultGameMode = bEclipse ? AGhostEclipseGameMode::StaticClass() : AGhostGymGameMode::StaticClass();
	if (!(bEclipse ? GhostEclipseAssets::Populate(World, Cube) : PopulateGrayGym(World, Cube))) return false;

	const FVector PlayerPosition(bBoss ? -350 : 0, 0, 100);
	const FVector EnemyPosition = bBoss ? FVector(350, 0, 165) : FVector(165, 0, 100);
	auto* Start = World->SpawnActor<APlayerStart>(PlayerPosition, FRotator::ZeroRotator);
	const auto EnemyClass = bBoss ? AGhostBossCharacter::StaticClass() : AGhostEnemyCharacter::StaticClass();
	auto* Opponent = World->SpawnActor<AGhostEnemyCharacter>(EnemyClass, EnemyPosition, FRotator(0, 180, 0));
	if (!Start || !Opponent)
	{
		UE_LOG(LogTemp, Error, TEXT("Could not place gym fighters"));
		return false;
	}
	Opponent->SetActorLabel(bBoss ? TEXT("Warden") : TEXT("Sparring Partner"));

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
	if (!Navigation->ProjectPointToNavigation(PlayerPosition, Projected, QueryExtent)
		|| !Navigation->ProjectPointToNavigation(EnemyPosition - FVector::UpVector * Opponent->GetSimpleCollisionHalfHeight(), Projected, QueryExtent))
	{
		UE_LOG(LogTemp, Error, TEXT("Combat gym navigation build missed a spawn point"));
		return false;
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
	UE_LOG(LogTemp, Display, TEXT("Saved %s with navigation at both spawns"), *MapPath);
	return true;
}


bool BuildGhostGymAssets() { return BuildGym(EGhostGymKind::Training); }
bool BuildGhostEclipseAssets() { return BuildGym(EGhostGymKind::Eclipse); }
bool BuildGhostBossGym() { return BuildGym(EGhostGymKind::Boss); }
