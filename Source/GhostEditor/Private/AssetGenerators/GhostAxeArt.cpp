#include "AssetImportTask.h"
#include "Engine/StaticMesh.h"
#include "Factories/FbxFactory.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "NiagaraSystem.h"
#include "StaticMeshCompiler.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }
namespace GhostEffectsAssets { UNiagaraSystem* CreateSparks(const FString&, float, FLinearColor); }

namespace GhostAxeArt
{
	constexpr EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	const FString Root(TEXT("/Game/Combat/Axe/"));
	struct FFinish
	{
		const TCHAR* Slot;
		FLinearColor Color;
		float Metal;
		float Rough;
		float Glow;
	};

	static UMaterial* Finish(const FFinish& Spec)
	{
		const FString Name = FString(TEXT("M_")) + Spec.Slot;
		const FString Path = Root + Name;
		if (FPackageName::DoesPackageExist(Path))
			return LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + Name));

		auto* Material = NewObject<UMaterial>(CreatePackage(*Path), *Name, Flags);
		auto Color = [Material](FLinearColor Tint, int32 Y)
		{
			auto* Node = NewObject<UMaterialExpressionConstant3Vector>(Material);
			Node->Constant = Tint;
			Node->MaterialExpressionEditorX = -360;
			Node->MaterialExpressionEditorY = Y;
			Material->GetExpressionCollection().AddExpression(Node);
			return Node;
		};
		auto* Ports = Material->GetEditorOnlyData();
		Ports->BaseColor.Connect(0, Color(Spec.Color, -125));
		Ports->Metallic.UseConstant = true;
		Ports->Metallic.Constant = Spec.Metal;
		Ports->Roughness.UseConstant = true;
		Ports->Roughness.Constant = Spec.Rough;
		Ports->EmissiveColor.Connect(0, Color(Spec.Color * Spec.Glow, 125));
		Material->PostEditChange();
		return GhostCombatAssets::Save(Material) ? Material : nullptr;
	}

	static bool Blade()
	{
		const FString Name(TEXT("SM_Axe"));
		const FString Path = Root + Name;
		const bool bNew = !FPackageName::DoesPackageExist(Path);
		UStaticMesh* Mesh = nullptr;
		if (!bNew)
		{
			Mesh = LoadObject<UStaticMesh>(nullptr, *(Path + TEXT(".") + Name));
		}
		else
		{
			const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()
				/ TEXT("V6/Axe") / (Name + TEXT(".fbx")));
			if (!FPaths::FileExists(File))
			{
				UE_LOG(LogTemp, Error, TEXT("Missing axe mesh %s and FBX source %s"), *Path, *File);
				return false;
			}
			// Same rigid import convention as the training guards. The source is already in cm
			// with FBX handedness accounted for. Local Z follows the handle, X faces the cutting edge.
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
			Data->CoordinateSystemPolicy = ECoordinateSystemPolicy::KeepXYZAxes;
			Data->bConvertScene = false;
			Data->bForceFrontXAxis = false;
			Data->bConvertSceneUnit = true;
			Data->ImportRotation = FRotator::ZeroRotator;
			Data->ImportTranslation = FVector::ZeroVector;
			Data->ImportUniformScale = 1.f;
			Data->NormalImportMethod = FBXNIM_ImportNormals;
			bool bCancelled = false;
			Mesh = Cast<UStaticMesh>(Factory->ImportObject(UStaticMesh::StaticClass(),
				CreatePackage(*Path), *Name, Flags, File, nullptr, bCancelled));
			if (bCancelled) return false;
		}
		if (!Mesh) return false;
		FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
		static const FFinish Palette[] = {
			{TEXT("AxeIron"), {.055f,.063f,.079f}, .73f,.36f,.04f},
			{TEXT("AxeSilver"), {.34f,.36f,.405f}, .79f,.28f,.09f},
			{TEXT("AxeHone"), {.70f,.71f,.73f}, .85f,.225f,.22f},
			{TEXT("AxeWrap"), {.022f,.017f,.022f}, .07f,.62f,0.f},
			{TEXT("AxeGarnet"), {.32f,.005f,.009f}, .52f,.24f,.34f},
			{TEXT("AxeEmber"), {.96f,.012f,.006f}, .23f,.19f,2.15f}
		};
		if (bNew)
		{
			const FBox Bounds = Mesh->GetBoundingBox();
			if (!Bounds.Min.Equals(FVector(-27.,-7.55,-36.),.1) || !Bounds.Max.Equals(FVector(43.62,7.55,119.),.1)
				|| Mesh->GetStaticMaterials().Num() != int32(UE_ARRAY_COUNT(Palette)))
			{
				UE_LOG(LogTemp, Error, TEXT("Unexpected axe bounds %s to %s, slots %d"),
					*Bounds.Min.ToString(), *Bounds.Max.ToString(), Mesh->GetStaticMaterials().Num());
				return false;
			}
		}
		bool bChanged = bNew;
		for (int32 I = 0; I < Mesh->GetStaticMaterials().Num(); ++I)
		{
			if (!bNew && Mesh->GetMaterial(I)) continue;
			const FName Slot = Mesh->GetStaticMaterials()[I].ImportedMaterialSlotName;
			UMaterial* Material = nullptr;
			for (const auto& Spec : Palette)
				if (FName(Spec.Slot) == Slot) { Material = Finish(Spec); break; }
			if (!Material)
			{
				UE_LOG(LogTemp, Error, TEXT("Missing axe material for slot %s"), *Slot.ToString());
				return false;
			}
			Mesh->SetMaterial(I,Material);
			bChanged = true;
		}
		return !bChanged || GhostCombatAssets::Save(Mesh);
	}
}

bool BuildGhostAxeArt()
{
	using GhostEffectsAssets::CreateSparks;
	return GhostAxeArt::Blade()
		&& CreateSparks(TEXT("AxeHit"), 1.25f, {1.f,.047f,.011f})
		&& CreateSparks(TEXT("AxeBurst"), 1.88f, {1.f,.19f,.037f});
}
