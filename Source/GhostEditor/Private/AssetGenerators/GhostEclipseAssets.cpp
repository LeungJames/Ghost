#include "Training/GhostEclipseArena.h"
#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Factories/FbxFactory.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionScreenPosition.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionObjectPositionWS.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "StaticMeshCompiler.h"
#include "UObject/SavePackage.h"

namespace GhostEclipseAssets
{
static bool Save(UObject* Asset)
{
	auto* Out = Asset->GetOutermost();
	const FString File = FPackageName::LongPackageNameToFilename(Out->GetName(), FPackageName::GetAssetPackageExtension());
	if (!FPaths::FileExists(File)) FAssetRegistryModule::AssetCreated(Asset);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public|RF_Standalone;
	return UPackage::SavePackage(Out, Asset, *File, Args);
}

template<class T> static T* Node(UMaterial* M, int X, int Y)
{
	auto* Expr = NewObject<T>(M);
	Expr->MaterialExpressionEditorX = X;
	Expr->MaterialExpressionEditorY = Y;
	M->GetExpressionCollection().AddExpression(Expr);
	return Expr;
}

static void Input(UMaterialExpressionCustom* Fn, FName Name, UMaterialExpression* Expr)
{
	auto& Pin = Fn->Inputs.AddDefaulted_GetRef();
	Pin.InputName = Name;
	Pin.Input.Connect(0,Expr);
}

static void Output(UMaterialExpressionCustom* Fn, FName Name, ECustomMaterialOutputType Type)
{
	auto& Pin = Fn->AdditionalOutputs.AddDefaulted_GetRef();
	Pin.OutputName = Name;
	Pin.OutputType = Type;
}

enum class ESurface { Corona, Mirror, Curtain, Stone, Ember, Glow, Inlay };

static UMaterial* Surface(const FString& Name, ESurface Kind, FLinearColor Color = FLinearColor::Black)
{
	const FString Path = TEXT("/Game/Combat/Eclipse/Materials/") + Name;
	if (FPackageName::DoesPackageExist(Path) && !(IsRunningCommandlet() && FParse::Param(FCommandLine::Get(),TEXT("GhostRebuildEclipse"))))
		return LoadObject<UMaterial>(nullptr, *(Path+TEXT(".")+Name));
	if (FindPackage(nullptr,*Path)) return nullptr;
	// One generated material per package. On explicit rebuild, the new graph
	// replaces this entire package without loading a second copy of its nodes.
	auto* Out = CreatePackage(*Path);
	Out->MarkAsFullyLoaded();
	auto* M = NewObject<UMaterial>(Out,*Name,RF_Public|RF_Standalone|RF_Transactional);
	auto* Ports = M->GetEditorOnlyData();
	const bool Stone = Kind==ESurface::Stone, Ground = Kind==ESurface::Mirror;
	const bool Sky = Kind==ESurface::Corona, Wall = Kind==ESurface::Curtain;
	const bool Spark = Kind==ESurface::Ember;
	M->SetShadingModel(Stone || Ground ? MSM_DefaultLit : MSM_Unlit);
	M->bIsSky = Sky;
	M->TwoSided = Sky || Wall || Kind==ESurface::Inlay;
	if (Wall || Kind==ESurface::Inlay) M->BlendMode = BLEND_Additive;
	if (!Sky && !Ground && !Wall) M->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);

	if (Stone || Ground || Sky || Wall)
	{
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/TEXT("Tools/Eclipse/Shaders")/
			(Stone ? TEXT("Stone.ush") : Ground ? TEXT("Mirror.ush") : Sky ? TEXT("Corona.ush") : TEXT("Curtain.ush")));
		auto* Fn = Node<UMaterialExpressionCustom>(M,-420,0);
		Fn->Inputs.Reset();
		Fn->Description = Name;
		Fn->OutputType = CMOT_Float3;
		if (!FFileHelper::LoadFileToString(Fn->Code,*File))
		{
			UE_LOG(LogTemp, Error, TEXT("Missing shader body %s"),*File);
			return nullptr;
		}
		if (!Sky) Input(Fn,TEXT("Pos"),Node<UMaterialExpressionWorldPosition>(M,-1000,-330));
		if (!Wall) Input(Fn,TEXT("Eye"),Node<UMaterialExpressionCameraVectorWS>(M,-1000,-170));
		if (Wall || Sky) Input(Fn,TEXT("Clock"),Node<UMaterialExpressionTime>(M,-1000,0));
		if (Ground || Wall)
		{
			auto* At = Node<UMaterialExpressionVectorParameter>(M,-1000,150);
			At->ParameterName=TEXT("Fighter");
			At->DefaultValue=FLinearColor(0,0,2400);
			Input(Fn,At->ParameterName,At);
		}
		if (Ground)
		{
			auto* Target=Node<UMaterialExpressionTextureObjectParameter>(M,-1000,1360);
			Target->Texture = LoadObject<UTexture2D>(nullptr,TEXT("/Engine/EngineResources/Black.Black"));
			if (!Target->Texture) return nullptr;
			Target->AutoSetSampleType();
			Target->ParameterName=TEXT("MirrorMap");
			Input(Fn,TEXT("Glass"),Target);
			Input(Fn,TEXT("Coords"),Node<UMaterialExpressionScreenPosition>(M,-1000,1640));
			int Y=400;
			for (const TCHAR* Wave : {TEXT("PulseA"),TEXT("PulseB"),TEXT("PulseC"),TEXT("Life")})
			{
				auto* Pulse = Node<UMaterialExpressionVectorParameter>(M,-1000,Y);
				Y+=230;
				Pulse->ParameterName = Wave;
				Pulse->DefaultValue=FLinearColor::Black;
				Input(Fn,Wave,Pulse);
			}
			Output(Fn,TEXT("Albedo"),CMOT_Float3);
			Output(Fn,TEXT("Rough"),CMOT_Float1);
			Output(Fn,TEXT("Bump"),CMOT_Float3);
			Ports->BaseColor.Connect(1,Fn);
			Ports->Roughness.Connect(2,Fn);
			Ports->Normal.Connect(3,Fn);
			Ports->Metallic.UseConstant=true;
			Ports->Metallic.Constant=.83f;
		}
		if (Stone)
		{
			Input(Fn,TEXT("Norm"),Node<UMaterialExpressionPixelNormalWS>(M,-1000,0));
			auto* Tint=Node<UMaterialExpressionConstant3Vector>(M,-1000,130);
			Tint->Constant=Color;
			Input(Fn,TEXT("StoneTint"),Tint);
			Output(Fn,TEXT("Albedo"),CMOT_Float3);
			Ports->BaseColor.Connect(1,Fn);
			Ports->Metallic.UseConstant=true;
			Ports->Metallic.Constant=.35f;
			Ports->Roughness.UseConstant=true;
			Ports->Roughness.Constant=.48f;
		}
		if (Wall)
		{
			Output(Fn,TEXT("Visibility"),CMOT_Float1);
			Ports->Opacity.Connect(1,Fn);
		}
		Fn->RebuildOutputs();
		Ports->EmissiveColor.Connect(0,Fn);
	}
	else
	{
		auto* Tint = Node<UMaterialExpressionConstant3Vector>(M,-420,-100);
		Tint->Constant = Color;
		Ports->EmissiveColor.Connect(0,Tint);
	}
	if (Stone || Kind==ESurface::Glow || Spark)
	{
		auto* Float = Node<UMaterialExpressionCustom>(M,-420,550);
		Float->Description = TEXT("Slow drift");
		Float->Inputs.Reset();
		Float->OutputType = CMOT_Float3;
		Input(Float,TEXT("Origin"),Node<UMaterialExpressionObjectPositionWS>(M,-1000,550));
		Input(Float,TEXT("Clock"),Node<UMaterialExpressionTime>(M,-1000,700));
		Float->Code = Spark
			? TEXT("float t = Clock*.65 + Origin.x*.091; return float3(15*sin(t),20*cos(t),85*sin(t*.57));")
			: TEXT("return float3(0,0,22*sin(Clock*.39+Origin.x*.006+Origin.y*.004));");
		Float->RebuildOutputs();
		Ports->WorldPositionOffset.Connect(0,Float);
	}
	M->PostEditChange();
	return Save(M) ? M : nullptr;
}

static UStaticMesh* Import(const FString& Label, const TArray<UMaterial*>& Stone)
{
	const FString Name = TEXT("SM_Eclipse")+Label;
	const FString Path = TEXT("/Game/Combat/Eclipse/Ruins/")+Name;
	// The source art is local. Only a missing mesh needs a Blender export.
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<UStaticMesh>(nullptr,*(Path+TEXT(".")+Name));

	const FString Source = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/TEXT("SourceArt/Eclipse")/(Name+TEXT(".fbx")));
	if (!FPaths::FileExists(Source))
	{
		UE_LOG(LogTemp, Error, TEXT("Missing %s. Restore the mesh or run Tools/Eclipse/Blender/build_eclipse.py in Blender to generate %s."), *Path, *Source);
		return nullptr;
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
	Data->bConvertSceneUnit = true;
	bool Cancel = false;
	auto* Mesh = Cast<UStaticMesh>(Factory->ImportObject(UStaticMesh::StaticClass(),CreatePackage(*Path),*Name,
		RF_Public|RF_Standalone|RF_Transactional,Source,nullptr,Cancel));
	if (!Mesh || Cancel) return nullptr;
	FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
	const TArray<FName> Names = {TEXT("Stone"),TEXT("Trim"),TEXT("Gold"),TEXT("Glow")};
	for (int I=0; I<Mesh->GetStaticMaterials().Num(); ++I)
	{
		const int Index = Names.IndexOfByKey(Mesh->GetStaticMaterials()[I].ImportedMaterialSlotName);
		Mesh->SetMaterial(I,Stone[Index==INDEX_NONE ? I%4 : Index]);
	}
	UE_LOG(LogTemp,Display,TEXT("Eclipse %s size %s slots %d"),*Name,*Mesh->GetBoundingBox().GetSize().ToString(),Mesh->GetStaticMaterials().Num());
	return Save(Mesh) ? Mesh : nullptr;
}

static void Skyline(AGhostEclipseArena* Arena, UStaticMesh* Cube, UMaterial* Sparks)
{
	enum { Arch, Rose, Pillar, Gallery, Shards, Seal };
	FRandomStream Stream(30487);
	auto Place = [&](int Kind, double Angle, double Distance, double Z, double Scale, double Lean=0, double Twist=0)
	{
		const FVector At = FRotator(0,Angle,0).Vector()*Distance+FVector(0,0,Z);
		auto* Group = Arena->Ruins[Kind].Get();
		const FVector Dimensions = Group->GetStaticMesh()->GetBoundingBox().GetSize();
		double Turn = Dimensions.X >= Dimensions.Y ? 90 : 0;
		Group->AddInstance(FTransform(FRotator(Lean,Angle+Turn+Twist,0),At,FVector(Scale)));
	};
	Place(Seal,0,0,-.32,1);
	// Leave open sky to the left of the duellists. Frame the eclipse between two broken spires.
	Place(Arch,-88,5500,-590,1.77,-8);
	Place(Arch,-31,5900,-830,1.65,17,-19);
	Place(Gallery,-16,9500,-1100,1.52,-9,9);
	Place(Rose,-13,8200,1310,1.26,-5);
	Place(Pillar,-45,4970,-400,.93,-13);
	Place(Pillar,-39,4850,-450,.75,-22);
	Place(Gallery,-75,13200,-2350,2.2,5,-20);
	Place(Pillar,-100,5300,-600,2.62,17);
	for (int I=0; I<12; ++I)
	{
		const double Angle = 5+I*21.7;
		Place(I%3==0?Gallery:Arch, Angle,Stream.FRandRange(6100,8250),Stream.FRandRange(-1300,-400),
			Stream.FRandRange(1.15f,2.f),Stream.FRandRange(-21,21),Stream.FRandRange(-27,27));
		if (I%3==0) Place(Rose,Angle+7,11900,1690,1.56,12);
		Place(Pillar,Angle-10,Stream.FRandRange(4100,6000),-510,Stream.FRandRange(.75f,1.9f),Stream.FRandRange(-15,15));
	}
	for (int I=0; I<32; ++I)
	{
		const double Angle = I*11.25;
		if (FMath::Abs(FMath::UnwindDegrees(Angle+65.))<12) continue;
		Place(I%3 ? Pillar : Gallery,Angle,Stream.FRandRange(14200,21000),-2050,Stream.FRandRange(2.f,4.4f),
			Stream.FRandRange(-23,23),Stream.FRandRange(-33,33));
	}
	for (int I=0; I<178; ++I)
	{
		const double Angle=Stream.FRandRange(-180,180);
		const bool Open = FMath::Abs(Angle+65)<10;
		Place(Shards,Angle,Stream.FRandRange(4400,12800),Stream.FRandRange(-1100,Open?0:3000),
			Stream.FRandRange(.1f,.88f),Stream.FRandRange(-88,88),Stream.FRandRange(-180,180));
	}
	Arena->Embers->SetStaticMesh(Cube);
	Arena->Embers->SetMaterial(0,Sparks);
	for (int I=0; I<560; ++I)
	{
		const double Size = Stream.FRandRange(.004f,.018f);
		const FVector At = FRotator(0,Stream.FRandRange(-180,180),0).Vector()*Stream.FRandRange(780,4350)
			+FVector(0,0,Stream.FRandRange(60,910));
		Arena->Embers->AddInstance(FTransform(FRotator(-25,0,25),At,FVector(Size,Size,Size*2.2)));
	}
}

bool Populate(UWorld* World, UStaticMesh* Cube)
{
	auto* Sphere = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	auto* Plane = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane"));
	auto* Sky = Surface(TEXT("M_Corona"), ESurface::Corona);
	auto* Floor = Surface(TEXT("M_BlackMirror"), ESurface::Mirror);
	auto* Curtain = Surface(TEXT("M_Veil"), ESurface::Curtain);
	auto* Sparks = Surface(TEXT("M_Cinders"), ESurface::Ember, {2.7f,.17f,.05f});
	auto* Inlay = Surface(TEXT("M_Filigree"), ESurface::Inlay, {.015f,.021f,.032f});
	TArray<UMaterial*> Stone = {
		Surface(TEXT("M_Obsidian"), ESurface::Stone, {.019f,.017f,.027f}),
		Surface(TEXT("M_Carving"), ESurface::Stone, {.071f,.044f,.052f}),
		Surface(TEXT("M_Brass"), ESurface::Stone, {.17f,.078f,.035f}),
		Surface(TEXT("M_Fire"), ESurface::Glow, {1.65f,.049f,.014f}) };
	if (!Sky || !Floor || !Curtain || !Sparks || !Inlay || Stone.Contains(nullptr) || !Plane || !Sphere) return false;
	auto* Arena = World->SpawnActor<AGhostEclipseArena>();
	Arena->SetActorEnableCollision(false);
	const double Half = Arena->HalfExtent;
	const double Span = 2*Half;
	Arena->Mirror->SetStaticMesh(Plane);
	Arena->Mirror->SetMaterial(0,Floor);
	Arena->Mirror->SetRelativeTransform(FTransform(FRotator::ZeroRotator,FVector(0,0,.07),FVector(Span/100)));
	auto Box = [&](const TCHAR* Label, FVector Position, FVector Size)
	{
		auto* Part = World->SpawnActor<AStaticMeshActor>(Position,FRotator::ZeroRotator);
		Part->SetActorLabel(Label);
		auto* Mesh = Part->GetStaticMeshComponent();
		Mesh->SetStaticMesh(Cube);
		Mesh->SetWorldScale3D(Size/100.);
		Mesh->SetCastShadow(false);
		Mesh->SetVisibility(false);
		Part->SetActorHiddenInGame(true);
	};
	Box(TEXT("Arena collision"),{0,0,-50},{Span+100,Span+100,100});
	for (int I=0; I<4; ++I)
	{
		const FVector Dir = (I<2?FVector::ForwardVector:FVector::RightVector)*(I%2 ? -1 : 1);
		Box(TEXT("Perimeter collision"),Dir*(Half+25)+FVector(0,0,600),
			I<2 ? FVector(50,Span+100,1200) : FVector(Span,50,1200));
		auto* Face = Arena->Limits[I].Get();
		Face->SetStaticMesh(Plane);
		Face->SetMaterial(0,Curtain);
		Face->SetRelativeTransform(FTransform(FRotator(0,Dir.Rotation().Yaw-90,90),Dir*(Half-1)+FVector(0,0,160),
			FVector(Span/100,3.2,1)));
		Face->SetVisibility(false);
	}
	for (auto& Group : Arena->Ruins)
	{
		const bool bSeal = Group->GetFName()==TEXT("Seal");
		auto* Mesh = Import(Group->GetName(),Stone);
		if (!Mesh) return false;
		Group->SetStaticMesh(Mesh);
		if (bSeal) for (int I=0; I<Mesh->GetStaticMaterials().Num(); ++I) Group->SetMaterial(I,Inlay);
	}
	Skyline(Arena,Cube,Sparks);
	auto* Dome = World->SpawnActor<AStaticMeshActor>();
	Dome->SetActorLabel(TEXT("Crimson firmament"));
	auto* Shell = Dome->GetStaticMeshComponent();
	Shell->SetStaticMesh(Sphere);
	Shell->SetWorldScale3D(FVector(1450));
	Shell->SetMaterial(0,Sky);
	Shell->SetCastShadow(false);
	// A mesh's default BlockAll profile can be restored on reload. The sky must
	// remain outside both character sweeps and camera obstruction tests.
	Shell->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	Dome->SetActorEnableCollision(false);
	Shell->SetCanEverAffectNavigation(false);
	auto Sun = [World](const TCHAR* Label, FRotator Angle, FLinearColor Color, float Intensity, bool Shadows)
	{
		auto* Light = World->SpawnActor<ADirectionalLight>(FVector(0,0,1100),Angle);
		Light->SetActorLabel(Label);
		auto* C = Light->GetComponent();
		C->SetMobility(EComponentMobility::Movable);
		C->SetAtmosphereSunLight(false);
		C->SetLightColor(Color);
		C->SetIntensity(Intensity);
		C->SetCastShadows(Shadows);
		if (Shadows) C->SetForwardShadingPriority(1);
	};
	Sun(TEXT("Silver"),{-52,-38,0},{.72f,.85f,1},5.35f,true);
	Sun(TEXT("Eclipse rim"),{-16,115,0},{1,.12f,.055f},4.8f,false);
	Sun(TEXT("Cool fill"),{-27,28,0},{.58f,.78f,1},2.45f,false);
	auto* Fill = World->SpawnActor<ASkyLight>()->GetLightComponent();
	Fill->SetMobility(EComponentMobility::Movable);
	Fill->SetRealTimeCapture(true);
	Fill->SetIntensity(.55f);

	auto* Volume = World->SpawnActor<APostProcessVolume>();
	Volume->bUnbound = true;
	auto& Look = Volume->Settings;
	Look.bOverride_AutoExposureMethod = true;
	Look.AutoExposureMethod = AEM_Manual;
	Look.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Look.AutoExposureApplyPhysicalCameraExposure = false;
	Look.bOverride_AutoExposureBias = true;
	Look.AutoExposureBias = 0;
	Look.bOverride_BloomIntensity = true;
	Look.BloomIntensity = .28f;
	Look.bOverride_VignetteIntensity = true;
	Look.VignetteIntensity = .24f;
	Look.bOverride_MotionBlurAmount = true;
	Look.MotionBlurAmount = 0;
	return true;
}
}
