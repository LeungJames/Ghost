#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Sound/SoundBase.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace GhostAudioAssets { bool Generate(); }
namespace GhostWarpAssets { bool Configure(UGhostMoveSetDataAsset*); }
namespace GhostReactionAssets { bool Configure(UGhostMoveSetDataAsset*,UGhostMoveSetDataAsset*); }

namespace GhostEffectsAssets
{
template<class T> T* Load(const FString& Path)
{
	return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

static bool Write(UObject* Asset, bool bNew = true)
{
	if (!Asset) return false;
	if (bNew) FAssetRegistryModule::AssetCreated(Asset);
	auto* Package = Asset->GetOutermost();
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, Asset, *File, Args);
}

template<class T> T* Node(UMaterial* M, int32 X, int32 Y)
{
	T* N = NewObject<T>(M);
	N->MaterialExpressionEditorX = X;
	N->MaterialExpressionEditorY = Y;
	M->GetExpressionCollection().AddExpression(N);
	return N;
}

static UMaterial* Material(const TCHAR* Name, bool Additive, float Gain, bool bPose = false)
{
	const FString Path = FString(TEXT("/Game/Combat/FX/Materials/")) + Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UMaterial>(Path);
	auto* M = NewObject<UMaterial>(CreatePackage(*Path),Name,RF_Public|RF_Standalone|RF_Transactional);
	M->SetShadingModel(MSM_Unlit);
	M->BlendMode = Additive ? BLEND_Additive : BLEND_Translucent;
	M->TwoSided = !bPose;
	auto* Output = M->GetEditorOnlyData();
	auto* Mul = Node<UMaterialExpressionMultiply>(M,-300,-180);
	Mul->ConstB = Gain;
	if (bPose)
	{
		M->SetMaterialUsage(MATUSAGE_SkeletalMesh);
		auto* Tint = Node<UMaterialExpressionVectorParameter>(M,-650,-240);
		Tint->ParameterName = TEXT("Tint");
		Tint->DefaultValue = FLinearColor(.02f,.55f,1.f);
		auto* Opacity = Node<UMaterialExpressionScalarParameter>(M,-650,110);
		Opacity->ParameterName = TEXT("Opacity");
		Opacity->DefaultValue = .4f;
		Mul->A.Connect(0,Tint);
		Output->Opacity.Connect(0,Opacity);
	}
	else
	{
		auto* Color = Node<UMaterialExpressionVertexColor>(M,-620,-200);
		Mul->A.Connect(0,Color);
		Output->Opacity.Connect(4,Color);
	}
	Output->EmissiveColor.Connect(0,Mul);
	M->PostEditChange();
	return Write(M) ? M : nullptr;
}

// Lightweight modules are internal in 5.8. Edit their reflected, public
// distribution structs without including private Niagara implementation headers.
template<class T> static T* GetDistribution(UObject* Module, const TCHAR* Name, FName Type)
{
	const auto* P = FindFProperty<FStructProperty>(Module->GetClass(),Name);
	if (!P || P->Struct->GetStructureSize() != sizeof(T) || P->Struct->GetFName() != Type)
		return nullptr;
	return P->ContainerPtrToValuePtr<T>(Module);
}

UNiagaraSystem* CreateSparks(const FString& Name, float Scale, FLinearColor Color)
{
	const FString Path = TEXT("/Game/Combat/FX/Niagara/NS_") + Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UNiagaraSystem>(Path);
	auto* Base = Load<UNiagaraSystem>(TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurstLightweight"));
	if (!Base) return nullptr;
	auto* System = DuplicateObject<UNiagaraSystem>(Base,CreatePackage(*Path),*FPackageName::GetLongPackageAssetName(Path));
	System->SetFlags(RF_Public|RF_Standalone|RF_Transactional);
	TArray<UObject*> Modules;
	GetObjectsWithOuter(System, Modules, EGetObjectsFlags::IncludeNestedObjects);
	int32 Initialized = 0;
	for (auto* Module : Modules)
	{
		if (auto* Life = GetDistribution<FNiagaraDistributionRangeFloat>(Module,TEXT("LifetimeDistribution"),TEXT("NiagaraDistributionRangeFloat")))
		{
			Life->InitRange(.08f,.245f);
			++Initialized;
		}
		if (auto* Size = GetDistribution<FNiagaraDistributionRangeVector2>(Module,TEXT("SpriteSizeDistribution"),TEXT("NiagaraDistributionRangeVector2")))
			Size->InitConstant(FVector2f(1.5f,3.5f)*Scale);
		if (auto* Tint = GetDistribution<FNiagaraDistributionColor>(Module,TEXT("ColorDistribution"),TEXT("NiagaraDistributionColor")))
			Tint->InitConstant(Color * 5.f);
		if (auto* Speed = GetDistribution<FNiagaraDistributionRangeFloat>(Module,TEXT("ConeVelocityDistribution"),TEXT("NiagaraDistributionRangeFloat")))
			Speed->InitRange(115.f,475.f*Scale);
	}
	if (!Initialized)
	{
		UE_LOG(LogTemp,Error,TEXT("Niagara burst template has no lifetime module"));
		return nullptr;
	}
	System->PostEditChange();
	return Write(System) ? System : nullptr;
}

static USoundBase* Sound(const TCHAR* ID)
{
	return Load<USoundBase>(FString(TEXT("/Game/Combat/Audio/S_")) + ID);
}

static UGhostImpactProfile* Profile(const FString& Name, const TCHAR* ID, float Scale, float Ring = 0, bool bGround = false)
{
	const FString Path = TEXT("/Game/Combat/Data/DA_Impact") + Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UGhostImpactProfile>(Path);
	auto* P = NewObject<UGhostImpactProfile>(CreatePackage(*Path), *FPackageName::GetLongPackageAssetName(Path), RF_Public|RF_Standalone|RF_Transactional);
	P->Sound = Sound(ID);
	P->Size = Scale;
	P->RingRadius = Ring;
	P->bGroundWave = bGround;
	P->FlashSeconds = Scale > 1.f ? .072f : .058f;
	P->Sparks = CreateSparks(Name,Scale,P->Color);
	return P->Sparks && P->Sound && Write(P) ? P : nullptr;
}

bool Upgrade()
{
	using E = EGhostAction;
	if (!GhostAudioAssets::Generate()) return false;
	auto* Hero = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
	auto* Enemy = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_UnarmedEnemyMoveSet"));
	if (!Hero || !Enemy || !GhostReactionAssets::Configure(Hero,Enemy) || !GhostWarpAssets::Configure(Hero)) return false;
	FGhostWeaponStyle Style;
	Style.Slash = Material(TEXT("M_KatanaSlash"),false,1.9f);
	Style.Glow = Material(TEXT("M_ImpactGlow"),true,6.5f);
	Style.Silhouette = Material(TEXT("M_Echo"),false,3.f,true);
	if (!Style.Slash || !Style.Glow || !Style.Silhouette) return false;
	if (!Enemy->Style.Slash) Enemy->Style = Style;
	Style.Jump = Sound(TEXT("Jump"));
	Style.Land = Sound(TEXT("Land"));
	Style.Draw = Sound(TEXT("Draw"));
	Style.Sheathe = Sound(TEXT("Sheathe"));
	if (!Hero->Style.Slash) Hero->Style = Style;
	auto* Light = Profile(TEXT("Light"), TEXT("HitLight"),1);
	auto* Heavy = Profile(TEXT("Heavy"), TEXT("HitHeavy"),1.36f,108);
	auto* Launch = Profile(TEXT("Launch"), TEXT("Launch"),1.2f,85);
	auto* Slam = Profile(TEXT("Slam"), TEXT("Slam"),1.65f,183,true);
	auto* Punch = Profile(TEXT("Punch"), TEXT("PunchHit"),.68f);
	if (!Light || !Heavy || !Launch || !Slam || !Punch) return false;
	for (auto* Set : {Hero,Enemy})
	{
		for (auto& Move : Set->Moves)
		{
			auto& F = Move.Effects;
			if (F.Sound || Move.Action == E::Reaction) continue;
			const FString ID = Move.ID.ToString();
			F.SoundFrame = Move.StartFrame;
			if (Move.Action == E::Dodge || Move.Action == E::Rise || Move.Action == E::DiveStart)
			{
				F.Sound = Sound(Move.Action == E::Dodge ? TEXT("Dodge") : Move.Action == E::Rise ? TEXT("Rise") : TEXT("Dive"));
				F.bEcho = true;
			}
			if (Move.Action == E::DiveLoop)
			{
				F.Start = 0;
				F.End = Move.EndFrame;
				F.ArcTilt = 90;
				F.Width = 57;
			}
			if (Move.Hits.IsEmpty()) continue;
			auto& H = Move.Hits[0];
			if (H.Impact) continue;
			if (Set == Enemy)
			{
				F.Sound = Sound(TEXT("Punch"));
				F.SoundFrame = H.Start-3;
				H.Impact = Punch;
				continue;
			}
			if (Move.Action == E::DiveLand) { H.Impact = Slam; continue; }
			const bool bPower = H.Damage >= 25;
			H.Impact = Move.Action == E::Launcher ? Launch : bPower ? Heavy : Light;
			F.Start = H.Start;
			F.End = FMath::Min(H.End+1,Move.EndFrame);
			F.SoundFrame = FMath::Max(Move.StartFrame,H.Start-(bPower?8:5));
			F.Sound = Sound(bPower ? TEXT("SwingHeavy") : TEXT("SwingLight"));
			F.bEcho = bPower;
			F.TrailSeconds = Move.bAir ? .115f : bPower ? .19f : .13f;
			F.Width = bPower ? 62.f : 42.f;
			F.ReachScale = bPower ? 1.32f : 1.16f;
			F.bReverse = ID.EndsWith(TEXT("02")) || ID.EndsWith(TEXT("04"));
			F.Pitch = F.bReverse ? 1.09f : ID.EndsWith(TEXT("03")) ? .93f : 1.f;
			F.ArcTilt = Move.Action == E::Launcher ? 83.f : ID.EndsWith(TEXT("03")) ? -9.f : bPower ? -28.f : 29.f;
			if (Move.Action == E::AirStrike) H.HitStop = .04f;
			else if (ID.EndsWith(TEXT("01"))) { H.HitStop = .045f; H.Radius = 9.f; }
			else if (ID.EndsWith(TEXT("02"))) H.HitStop = .050f;
			else if (ID.EndsWith(TEXT("03"))) H.HitStop = .055f;
			else if (ID.EndsWith(TEXT("04"))) H.HitStop = .085f;
			else if (Move.ID == Hero->GroundHeavy) H.HitStop = .10f;
			else if (Move.Action == E::Launcher) H.HitStop = .075f;
		}
		TArray<FText> Errors;
		if (!Set->CheckMoves(Errors))
		{
			for (const auto& Err : Errors) UE_LOG(LogTemp,Error,TEXT("%s"),*Err.ToString());
			return false;
		}
	}
	return Write(Hero,false) && Write(Enemy,false);
}
}

bool BuildGhostElementSounds();

namespace GhostEffectsAssets
{
static UMaterial* ElementSurface(const TCHAR* Name)
{
	const FString Path = FString(TEXT("/Game/Combat/FX/Materials/")) + Name;
	const bool bExists = FPackageName::DoesPackageExist(Path);
	auto* M = bExists ? Load<UMaterial>(Path) :
		NewObject<UMaterial>(CreatePackage(*Path),Name,RF_Public|RF_Standalone|RF_Transactional);
	if (!M) return nullptr;
	M->PreEditChange(nullptr);
	M->GetExpressionCollection().Empty();
	M->SetShadingModel(MSM_Unlit);
	M->BlendMode = BLEND_Translucent;
	M->TranslucencyPass = MTP_BeforeDOF;
	return M;
}

static bool Prism()
{
	auto* M = ElementSurface(TEXT("M_GhostPrism"));
	if (!M) return false;
	M->TwoSided = true;
	M->RefractionMethod = RM_IndexOfRefraction;
	auto* Out = M->GetEditorOnlyData();
	auto* Color = Node<UMaterialExpressionVertexColor>(M,-780,-175);
	auto* Mul = Node<UMaterialExpressionMultiply>(M,-250,-180);
	Mul->A.Connect(0,Color);
	Mul->ConstB = 1.25f;
	Out->EmissiveColor.Connect(0,Mul);
	Out->Opacity.Connect(4,Color);
	// Taper the optical displacement all the way to zero on a fading edge.
	auto* Power = Node<UMaterialExpressionScalarParameter>(M,-820,180);
	Power->ParameterName = TEXT("RefractionStrength");
	Power->DefaultValue = .021f;
	auto* Offset = Node<UMaterialExpressionMultiply>(M,-550,185);
	Offset->A.Connect(4,Color);
	Offset->B.Connect(0,Power);
	auto* Index = Node<UMaterialExpressionAdd>(M,-240,205);
	Index->A.Connect(0,Offset);
	Index->ConstB = 1.f;
	Out->Refraction.Connect(0,Index);
	M->PostEditChange();
	return Write(M,false);
}

static bool Wound()
{
	auto* M = ElementSurface(TEXT("M_GhostWound"));
	if (!M) return false;
	M->SetMaterialUsage(MATUSAGE_SkeletalMesh);
	auto* Fn = Node<UMaterialExpressionCustom>(M,-485,0);
	Fn->Description = TEXT("Bone-local fracture mask");
	Fn->OutputType = CMOT_Float4;
	Fn->Inputs.Reset();
	auto Pin = [Fn](FName Name, UMaterialExpression* Expr)
	{
		auto& Input = Fn->Inputs.AddDefaulted_GetRef();
		Input.InputName = Name;
		Input.Input.Connect(0,Expr);
	};
	Pin(TEXT("WorldPos"), Node<UMaterialExpressionWorldPosition>(M,-970,-400));
	auto Param = [&](FName Name, int32 Y)
	{
		auto* N = Node<UMaterialExpressionVectorParameter>(M,-970,Y);
		N->ParameterName = Name;
		Pin(Name,N);
	};
	Param(TEXT("Center"),-220);
	Param(TEXT("Along"),-35);
	Param(TEXT("Across"),155);
	Param(TEXT("Tint"),360);
	Param(TEXT("Shape"),575);
	Fn->Code = TEXT(R"(
float3 delta = float3(WorldPos) - Center;
float3 p = float3(dot(delta,Along),dot(delta,Across),dot(delta,cross(Along,Across)));
float radius = max(Shape.x,.001);
float density = Shape.y;
float kind = Shape.z;
float dist = length(p * float3(.78,1,1.12));
float2 q = p.xy + p.z * float2(.57,-.41);
float vein = abs(frac((q.y + 2.3*sin(q.x*.37) + .52*sin(q.x*1.37))*.079) - .5);
float ridge = abs(frac((dot(q,float2(.74,.58)) + 1.2*cos(q.y*.91))*.113) - .5);
float n = sin(q.x*.49+cos(q.y*.31))*cos(q.y*.6-q.x*.19);
float mask = (1 - smoothstep(.48,1,dist/radius+n*.1))*density;
float edges = 1-smoothstep(.01,.096,min(vein,ridge));
float slash = 1-smoothstep(.32,2.75,abs(p.y+n*.4));
float3 color = Tint * (.48+.24*n+edges*1.22) + slash*.75;
float alpha = mask * (.54+.28*edges+.26*slash);
if(kind>2.5) {
    float seam = abs(p.y+.006*p.x*p.x);
    float rim = 1-smoothstep(.13,1.14,abs(seam-1.45));
    color = float3(.01,.002,.032)+rim*(Tint*2+.63);
    alpha = mask*(1-smoothstep(2,4,seam));
} else if(kind>.5) {
    float crack = pow(edges,2);
    color = float3(.021,.006,.022)+crack*(Tint*2.9+.13)+Tint*.1*(1+n);
    alpha = mask*(.48+.52*crack);
}
return float4(color,alpha);
)");
	Fn->RebuildOutputs();
	auto Mask = [&](bool bAlpha, int32 Y)
	{
		auto* Part = Node<UMaterialExpressionComponentMask>(M,-215,Y);
		Part->Input.Connect(0,Fn);
		Part->R = Part->G = Part->B = !bAlpha;
		Part->A = bAlpha;
		return Part;
	};
	M->GetEditorOnlyData()->EmissiveColor.Connect(0,Mask(false,-120));
	M->GetEditorOnlyData()->Opacity.Connect(0,Mask(true,110));
	M->PostEditChange();
	return Write(M,false);
}

static FAutoConsoleCommand ElementCommand(TEXT("Ghost.BuildElementFX"),
	TEXT("Build combat refraction, wound masks and elemental audio"),FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool Ok = Prism() && Wound() && BuildGhostElementSounds();
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildElementFX %s"),Ok ? TEXT("PASS") : TEXT("FAIL"));
	}));
}
