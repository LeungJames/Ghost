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

namespace GhostMoonArt
{
	constexpr EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	const FString Root(TEXT("/Game/Combat/Moon/"));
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
		const FString Name(TEXT("SM_Moonblade"));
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
				/ TEXT("V5Art") / (Name + TEXT(".fbx")));
			if (!FPaths::FileExists(File))
			{
				UE_LOG(LogTemp, Error, TEXT("Missing moonblade mesh %s and FBX source %s"), *Path, *File);
				return false;
			}
			// Same rigid import convention as the training guards. The source is already in cm
			// with FBX handedness accounted for. Local X joins the tips, Z is the face normal.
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
			{TEXT("MoonPearl"), {.84f,.895f,1.f}, .56f,.22f,.34f},
			{TEXT("MoonSteel"), {.405f,.455f,.64f}, .79f,.26f,.12f},
			{TEXT("MoonOnyx"), {.038f,.022f,.106f}, .69f,.32f,.035f},
			{TEXT("MoonAmethyst"), {.215f,.043f,.63f}, .42f,.23f,.52f},
			{TEXT("MoonFire"), {.57f,.258f,1.f}, .12f,.21f,3.7f}
		};
		if (bNew)
		{
			const FBox Bounds = Mesh->GetBoundingBox();
			if (!Bounds.GetCenter().IsNearlyZero(.1) || !Bounds.GetSize().Equals(FVector(80,28,7.3),.1)
				|| Mesh->GetStaticMaterials().Num() != int32(UE_ARRAY_COUNT(Palette)))
			{
				UE_LOG(LogTemp, Error, TEXT("Unexpected moonblade bounds %s to %s, slots %d"),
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
				UE_LOG(LogTemp, Error, TEXT("Missing moonblade material for slot %s"), *Slot.ToString());
				return false;
			}
			Mesh->SetMaterial(I,Material);
			bChanged = true;
		}
		return !bChanged || GhostCombatAssets::Save(Mesh);
	}
}

bool BuildGhostMoonArt()
{
	using GhostEffectsAssets::CreateSparks;
	return GhostMoonArt::Blade()
		&& CreateSparks(TEXT("MoonHit"), .84f, {.61f,.32f,1.f})
		&& CreateSparks(TEXT("MoonBurst"), 1.78f, {.84f,.64f,1.f});
}
