#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Factories/FbxFactory.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "StaticMeshCompiler.h"
#include "UObject/SavePackage.h"

namespace GhostGuardAssets
{
static const FString Root(TEXT("/Game/Combat/Guards/"));

static bool Save(UObject* Asset)
{
	UPackage* Package = Asset->GetOutermost();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	FAssetRegistryModule::AssetCreated(Asset);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, Asset, *File, Args);
}

struct FFinish
{
	const TCHAR* Slot;
	FLinearColor Color;
	float Metallic;
	float Roughness;
	float Glow;
};

static UMaterial* CreateFinish(const FFinish& Finish)
{
	const FString Name = FString(TEXT("M_")) + Finish.Slot;
	const FString Path = Root + Name;
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + Name));

	auto* Material = NewObject<UMaterial>(CreatePackage(*Path), *Name, RF_Public | RF_Standalone | RF_Transactional);
	auto* Ports = Material->GetEditorOnlyData();
	auto Color = [Material](FLinearColor Value, int Y)
	{
		auto* Node = NewObject<UMaterialExpressionConstant3Vector>(Material);
		Node->Constant = Value;
		Node->MaterialExpressionEditorX = -360;
		Node->MaterialExpressionEditorY = Y;
		Material->GetExpressionCollection().AddExpression(Node);
		return Node;
	};
	Ports->BaseColor.Connect(0, Color(Finish.Color, -100));
	Ports->Metallic.UseConstant = true;
	Ports->Metallic.Constant = Finish.Metallic;
	Ports->Roughness.UseConstant = true;
	Ports->Roughness.Constant = Finish.Roughness;
	if (Finish.Glow > 0.f)
		Ports->EmissiveColor.Connect(0, Color(Finish.Color * Finish.Glow, 120));
	Material->PostEditChange();
	return Save(Material) ? Material : nullptr;
}

static bool Import(const FString& Name, const TMap<FName, UMaterial*>& Finishes)
{
	const FString Path = Root + Name;
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<UStaticMesh>(nullptr, *(Path + TEXT(".") + Name)) != nullptr;

	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("SourceArt/Guards") / (Name + TEXT(".fbx")));
	if (!FPaths::FileExists(File))
	{
		UE_LOG(LogTemp, Error, TEXT("Missing guard mesh %s and local source %s"), *Path, *File);
		return false;
	}

	auto* Factory = NewObject<UFbxFactory>();
	auto* Task = NewObject<UAssetImportTask>();
	auto* Options = Factory->ImportUI.Get();
	Task->bAutomated = true;
	Task->Options = Options;
	Factory->SetAssetImportTask(Task);
	Factory->SetDetectImportTypeOnImport(false);
	Options->bAutomatedImportShouldDetectType = false;
	Options->MeshTypeToImport = FBXIT_StaticMesh;
	Options->bImportAsSkeletal = false;
	Options->bImportMaterials = false;
	Options->bImportTextures = false;
	Options->bImportMesh = true;
	auto* Data = Options->StaticMeshImportData.Get();
	Data->bCombineMeshes = true;
	Data->bGenerateLightmapUVs = false;
	Data->bAutoGenerateCollision = false;
	// Meshes are authored in bone space with FBX's Y handedness already accounted for.
	Data->CoordinateSystemPolicy = ECoordinateSystemPolicy::KeepXYZAxes;
	Data->bConvertScene = false;
	Data->bForceFrontXAxis = false;
	Data->bConvertSceneUnit = true;
	Data->ImportRotation = FRotator::ZeroRotator;
	Data->ImportTranslation = FVector::ZeroVector;
	Data->ImportUniformScale = 1.f;
	Data->NormalImportMethod = FBXNIM_ImportNormals;
	bool bCancelled = false;
	auto* Mesh = Cast<UStaticMesh>(Factory->ImportObject(UStaticMesh::StaticClass(), CreatePackage(*Path), *Name,
		RF_Public | RF_Standalone | RF_Transactional, File, nullptr, bCancelled));
	if (!Mesh || bCancelled) return false;
	FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
	if (Mesh->GetStaticMaterials().IsEmpty()) return false;
	for (int32 Index = 0; Index < Mesh->GetStaticMaterials().Num(); ++Index)
	{
		const FName Slot = Mesh->GetStaticMaterials()[Index].ImportedMaterialSlotName;
		UMaterial* Finish = Finishes.FindRef(Slot);
		if (!Finish)
		{
			UE_LOG(LogTemp, Error, TEXT("Unknown guard finish %s on %s"), *Slot.ToString(), *Name);
			return false;
		}
		Mesh->SetMaterial(Index, Finish);
	}
	const FBox Bounds = Mesh->GetBoundingBox();
	UE_LOG(LogTemp, Display, TEXT("Guard %s bounds %s to %s"), *Name, *Bounds.Min.ToString(), *Bounds.Max.ToString());
	return Save(Mesh);
}
}

bool BuildGhostGuards()
{
	using namespace GhostGuardAssets;
	static const FFinish Palette[] = {
		{TEXT("GuardCarbon"), {.021f, .028f, .042f}, .35f, .57f, 0.f},
		{TEXT("GuardSteel"), {.29f, .33f, .38f}, .72f, .28f, 0.f},
		{TEXT("GuardOxide"), {.22f, .024f, .016f}, .48f, .35f, 0.f},
		{TEXT("GuardEmber"), {1.f, .037f, .008f}, .1f, .27f, 4.0f},
		{TEXT("GuardFrost"), {.046f, .68f, 1.f}, .1f, .28f, 3.8f}
	};
	TMap<FName, UMaterial*> Finishes;
	for (const FFinish& Finish : Palette)
	{
		UMaterial* Material = CreateFinish(Finish);
		if (!Material) return false;
		Finishes.Add(FName(Finish.Slot), Material);
	}
	for (const TCHAR* Mesh : {TEXT("SM_Gauntlet_L"), TEXT("SM_Gauntlet_R"), TEXT("SM_WardenHelm"),
		TEXT("SM_WardenShoulder_L"), TEXT("SM_WardenShoulder_R")})
	{
		if (!Import(Mesh, Finishes)) return false;
	}
	return true;
}
