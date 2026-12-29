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
#include "Components/ExponentialHeightFogComponent.h"
#include "Editor/UnrealEdTypes.h"
#include "Engine/CollisionProfile.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/TextureCube.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionWorldPosition.h"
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

// A single translucent print keeps the distance marks coplanar and out of gameplay traces.
static UMaterial* BuildPracticeMarkings()
{
	const TCHAR* Name = TEXT("M_PracticeMarkings");
	const FString Path = FString(TEXT("/Game/Combat/Maps/")) + Name;
	const bool bExists = FPackageName::DoesPackageExist(Path);
	if (bExists && !FParse::Param(FCommandLine::Get(), TEXT("GhostRebuildCombatGym")))
		return LoadObject<UMaterial>(nullptr, *Path);
	if (FindPackage(nullptr, *Path)) return nullptr;
	UPackage* Package = CreatePackage(*Path);
	if (bExists) Package->MarkAsFullyLoaded();
	auto* M = NewObject<UMaterial>(Package, Name, RF_Public | RF_Standalone | RF_Transactional);
	M->BlendMode = BLEND_Translucent;
	M->SetShadingModel(MSM_Unlit);
	M->TranslucencyPass = MTP_BeforeDOF;
	auto* Pos = NewObject<UMaterialExpressionWorldPosition>(M);
	auto* Print = NewObject<UMaterialExpressionCustom>(M);
	M->GetExpressionCollection().AddExpression(Pos);
	M->GetExpressionCollection().AddExpression(Print);
	Pos->MaterialExpressionEditorX = -720;
	Print->MaterialExpressionEditorX = -400;
	Print->Description = TEXT("Sparring distances and safe edge");
	Print->Inputs.SetNum(1);
	Print->Inputs[0].InputName = TEXT("PositionWS");
	Print->Inputs[0].Input.Connect(0, Pos);
	Print->OutputType = CMOT_Float3;
	auto& Alpha = Print->AdditionalOutputs.AddDefaulted_GetRef();
	Alpha.OutputName = TEXT("Coverage");
	Alpha.OutputType = CMOT_Float1;
	Print->Code = TEXT(R"(
// Integrate both sides of a thin stroke. A single SDF ramp gives even a
// subpixel stripe up to half a pixel of coverage, which flickers under jitter.
struct FStroke
{
    float Band(float d, float halfWidth, float pixel)
    {
        return saturate(.5 + (halfWidth - abs(d)) / pixel)
             - saturate(.5 - (halfWidth + abs(d)) / pixel);
    }
} stroke;

float2 p = abs(PositionWS.xy);
float2 pixel = max(1.25 * fwidth(PositionWS.xy), .25);
float r = length(p);
float2 dir = p / max(r, .001);
float radial = max(dot(dir, pixel), .25);
float tangent = max(dot(dir.yx, pixel), .25);
float sector = atan2(p.y, max(p.x, .001)) * (2.0 / 3.14159265);
float spoke = abs(frac(sector * 24.0 + .5) - .5) * 19.635;
float major = abs(frac(sector * 4.0 + .5) - .5);
float tick = stroke.Band(spoke, .82, tangent)
           * stroke.Band(r - 300., major < .06 ? 8. : 3.8, radial)
           * (1. - smoothstep(7., 16., tangent));
float arc = stroke.Band(r - 300., .8, radial);
float outer = stroke.Band(r - 600., 1.15, radial) * stroke.Band(major * 235.62, 27.1, tangent);
float ink = max(tick, max(arc, outer));

// Measure the pixel footprint before folding the perimeter into repeated metre marks.
float x = max(p.x, p.y);
float y = min(p.x, p.y);
float2 w = p.x > p.y ? pixel : pixel.yx;
float repeat = abs(frac(y / 100. + .5) - .5) * 100.;
float rim = stroke.Band(x - 1594., 2.2, w.x);
float rule = stroke.Band(x - 1550., .9, w.x) * stroke.Band(repeat, 32., w.y);
float divisions = stroke.Band(x - 1573., 13., w.x) * stroke.Band(repeat, 1.45, w.y);
float edge = max(rim, max(rule, divisions) * (1. - smoothstep(35., 80., w.y)));
float track = stroke.Band(x - 1578., 22., max(35., w.x));
Coverage = max(.56 * ink, (.89 * edge + .075 * track) * (1. - smoothstep(90., 160., w.x)));
return lerp(float3(1.05,1.12,1.26), float3(2.0,.66,.35), step(1450., x));
)");
	Print->RebuildOutputs();
	M->GetEditorOnlyData()->EmissiveColor.Connect(0, Print);
	M->GetEditorOnlyData()->Opacity.Connect(1, Print);
	M->PostEditChange();
	const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	if (!UPackage::SavePackage(Package, M, *File, Args)) return nullptr;
	if (!bExists) FAssetRegistryModule::AssetCreated(M);
	return M;
}

static bool PopulatePracticeGym(UWorld* World, UStaticMesh* Cube)
{
	auto* Floor = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Assets/LevelVisuals/MI_Floor.MI_Floor"));
	auto* Environment = LoadObject<UTextureCube>(nullptr, TEXT("/Game/Assets/LevelVisuals/T_sky_01_8k.T_sky_01_8k"));
	auto* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (!Floor || !Environment || !Plane) return false;
	auto* Markings = BuildPracticeMarkings();
	if (!Markings) return false;

	// The original 32 m collision box still stops fighters, projectiles and the follow camera.
	// The visible surface continues into the haze so the corners don't frame the fight.
	auto Box = [&](const TCHAR* Label, FVector Center, FVector Size)
	{
		auto* Block = World->SpawnActor<AStaticMeshActor>(Center, FRotator::ZeroRotator);
		Block->SetActorLabel(Label);
		auto* Mesh = Block->GetStaticMeshComponent();
		Mesh->SetStaticMesh(Cube);
		Mesh->SetWorldScale3D(Size / 100.);
		Mesh->SetVisibility(false);
		Mesh->SetCastShadow(false);
		Mesh->SetVisibleInRayTracing(false);
		Mesh->SetAffectDistanceFieldLighting(false);
	};
	Box(TEXT("Practice Floor Collision"), FVector(0,0,-50), FVector(3300,3300,100));
	for (int32 Sign : {-1, 1})
	{
		Box(TEXT("Perimeter X"), FVector(Sign*1625,0,300), FVector(50,3300,600));
		Box(TEXT("Perimeter Y"), FVector(0,Sign*1625,300), FVector(3200,50,600));
	}
	auto Surface = [&](const TCHAR* Label, float Z, float Metres, UMaterialInterface* Material)
	{
		auto* Actor = World->SpawnActor<AStaticMeshActor>(FVector(0,0,Z), FRotator::ZeroRotator);
		Actor->SetActorLabel(Label);
		Actor->SetActorEnableCollision(false);
		auto* Mesh = Actor->GetStaticMeshComponent();
		Mesh->SetStaticMesh(Plane);
		Mesh->bForceMipStreaming = Material == Floor;
		Mesh->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCastShadow(false);
		Mesh->SetWorldScale3D(FVector(Metres,Metres,1.));
		Mesh->SetMaterial(0, Material);
	};
	// Keep the editor's Z=0 grid behind the visible floor. Physics and nav stay at Z=0.
	constexpr float FloorZ = 2.f;
	Surface(TEXT("Infinite Studio Floor"), FloorZ, 500.f, Floor);
	// Leave room for the edge filter beyond the 32 m play area at grazing angles.
	Surface(TEXT("Range and Perimeter"), FloorZ + .45f, 34.f, Markings);

	// A freshly generated level otherwise opens with the perspective eye on the floor.
	auto& View = World->EditorViews[ELevelViewportType::LVT_Perspective];
	View.CamPosition = FVector(-610., 310., 395.);
	View.CamRotation = FRotator(-26., -25., 0.);

	const FVector Rig(0,0,320);
	auto* Sun = World->SpawnActor<ADirectionalLight>(Rig, FRotator(-17.75,58.63,0));
	Sun->GetComponent()->SetMobility(EComponentMobility::Movable);
	Sun->GetComponent()->SetIntensity(10.f);
	Sun->GetComponent()->SetAtmosphereSunLight(false);
	auto* Sky = World->SpawnActor<ASkyLight>(Rig, FRotator::ZeroRotator)->GetLightComponent();
	Sky->SetMobility(EComponentMobility::Movable);
	Sky->SourceType = SLS_SpecifiedCubemap;
	Sky->SetCubemap(Environment);
	Sky->SetIntensity(2.f);

	auto* Fog = World->SpawnActor<AExponentialHeightFog>(Rig, FRotator::ZeroRotator)->GetComponent();
	Fog->SetFogDensity(.2f);
	Fog->SetFogHeightFalloff(0.f);
	Fog->SetStartDistance(1005.f);
	Fog->SetFogInscatteringColor(FLinearColor(.791667f,.75f,1.f));
	auto* Grade = World->SpawnActor<APostProcessVolume>();
	Grade->bUnbound = true;
	auto& Settings = Grade->Settings;
	Settings.bOverride_AutoExposureMinBrightness = Settings.bOverride_AutoExposureMaxBrightness = true;
	Settings.AutoExposureMinBrightness = Settings.AutoExposureMaxBrightness = 2.f;
	Settings.bOverride_VignetteIntensity = true;
	Settings.VignetteIntensity = .82f;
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
	const bool bRebuild = IsRunningCommandlet() && ((Kind == EGhostGymKind::Training && FParse::Param(FCommandLine::Get(), TEXT("GhostRebuildCombatGym")))
		|| (Kind == EGhostGymKind::Eclipse && FParse::Param(FCommandLine::Get(), TEXT("GhostRebuildEclipse")))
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
	if (!(bEclipse ? GhostEclipseAssets::Populate(World, Cube) : PopulatePracticeGym(World, Cube))) return false;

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
