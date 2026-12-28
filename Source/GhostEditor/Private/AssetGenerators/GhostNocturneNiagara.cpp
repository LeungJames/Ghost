#include "AssetRegistry/AssetRegistryModule.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDepthFade.h"
#include "Materials/MaterialExpressionFresnel.h"
#include "Materials/MaterialExpressionParticleColor.h"
#include "Materials/MaterialExpressionParticleRelativeTime.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Misc/PackageName.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeCustomHlsl.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemFactoryNew.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace GhostNocturneNiagara
{
enum class EPass : uint8 { Ring, Shale, Dust, Edge, Blood };

static bool Save(UObject& Asset)
{
	UPackage* Package = Asset.GetOutermost();
	if (!FPackageName::DoesPackageExist(Package->GetName()))
		FAssetRegistryModule::AssetCreated(&Asset);
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package,&Asset,*File,Args);
}

template<typename T>
static T* AssetAt(const FString& Folder, const TCHAR* Name)
{
	const FString Path = Folder + Name;
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<T>(nullptr,*(Path + TEXT(".") + Name));
	return NewObject<T>(CreatePackage(*Path),Name,RF_Public | RF_Standalone | RF_Transactional);
}

template<typename T>
static T* Expression(UMaterial* Material, int X, int Y)
{
	auto* Node = NewObject<T>(Material);
	Node->MaterialExpressionEditorX = X;
	Node->MaterialExpressionEditorY = Y;
	Material->GetExpressionCollection().AddExpression(Node);
	return Node;
}

// ParticleColor carries the cue radiance. The material shapes the light within
// each primitive, with a separate, soft silhouette for the physical debris.
static const TCHAR* Shader(EPass Pass)
{
	switch (Pass)
	{
	case EPass::Ring:
		return TEXT(R"(
float2 p = 2*Coord-1;
float radius = length(p);
float arc = atan2(p.y,p.x);
float grain = sin(arc*27+T*5)+.6*cos(arc*53-T*3);
float edge = radius-.88-.011*grain;
float crest = exp2(-72*abs(edge));
float echo = exp2(-95*abs(edge+.125+.008*grain))*.37;
float foam = (1-smoothstep(.01,.11,abs(edge+.03)))*(.20+.10*grain);
float fade = saturate(1-T*T)*(1-smoothstep(.93,.99,radius));
return float4(C.rgb*(1.2+2.5*crest)+crest*.24,C.a*fade*saturate(crest+echo+foam));
)");
	case EPass::Dust:
		return TEXT(R"(
float2 q = Coord*2-1;
float2 w = q*7.0+float2(-2,4)*T;
w += .75*sin(w.yx*1.3+T*2);
float n = .42*sin(w.x+w.y)*cos(1.55*w.y)+.22*cos(2.5*w.x-w.y)+.09*sin(5*w.y+4*w.x);
float a = 1-smoothstep(.07,.93,length(q)+.19*n);
float3 shade = float3(.047,.036,.039)+C.rgb*(.14-.11*T);
return float4(shade*(1.05+.47*n),C.a*a*saturate(.78+n)*.53*(1-T*T));
)");
	case EPass::Edge:
		return TEXT(R"(
float v = Coord.y;
float u = Coord.x;
float shear = v + .012*sin(25*u-3*T) + .005*sin(52*u+T*6);
float thread = exp2(-150*abs(shear-.96))+.38*exp2(-180*abs(shear-.885));
float vena = exp2(-60*abs(shear-.78-.14*sin(6*u+3*T)));
float blade = smoothstep(.04,.8,v)*(1-smoothstep(.974,1,v));
float fade = (1-smoothstep(.14,1,T))*smoothstep(0,.075,u);
return float4(C.rgb*(.35+thread*3.8+.7*vena)+thread*.82, C.a*fade*saturate(blade*(.34+.16*vena)+thread));
)");
	case EPass::Shale:
		return TEXT(R"(
float3 basalt = float3(.022,.012,.021)+C.rgb*(.12+.74*Rim+1.21*pow(1-T,5));
return float4(basalt,C.a*(1-smoothstep(.64,1,T)));
)");
	case EPass::Blood:
		return TEXT(R"(
float3 liquid = C.rgb*(.54+1.25*Rim)+float3(.021,.001,.003);
float shine = exp2(-34*abs(Rim-.42))*smoothstep(.1,.74,Coord.x);
return float4(liquid+float3(.72,.33,.34)*shine,C.a*(1-smoothstep(.73,1,T)));
)");
	}
	return nullptr;
}

static UMaterial* Surface(const TCHAR* Name, EPass Pass)
{
	auto* Material = AssetAt<UMaterial>(TEXT("/Game/Combat/FX/Materials/"),Name);
	if (!Material) return nullptr;
	const bool bMesh = Pass == EPass::Blood || Pass == EPass::Shale;
	Material->PreEditChange(nullptr);
	Material->GetExpressionCollection().Empty();
	Material->TwoSided = !bMesh;
	Material->BlendMode = Pass == EPass::Ring ? BLEND_Additive : BLEND_Translucent;
	Material->SetShadingModel(MSM_Unlit);
	Material->TranslucencyPass = MTP_BeforeDOF;
	Material->SetMaterialUsage(bMesh ? MATUSAGE_NiagaraMeshParticles :
		Pass == EPass::Edge ? MATUSAGE_NiagaraRibbons : MATUSAGE_NiagaraSprites);
	auto* Fn = Expression<UMaterialExpressionCustom>(Material,-660,0);
	Fn->Description = Name;
	Fn->Inputs.Reset();
	Fn->OutputType = CMOT_Float4;
	auto Pin = [Fn](FName Label, UMaterialExpression* Node, int Index=0)
	{
		auto& I = Fn->Inputs.AddDefaulted_GetRef();
		I.InputName = Label;
		I.Input.Connect(Index,Node);
	};
	Pin(TEXT("Coord"),Expression<UMaterialExpressionTextureCoordinate>(Material,-1070,-240));
	Pin(TEXT("C"),Expression<UMaterialExpressionParticleColor>(Material,-1070,-100),5);
	Pin(TEXT("T"),Expression<UMaterialExpressionParticleRelativeTime>(Material,-1070,130));
	if (bMesh) Pin(TEXT("Rim"),Expression<UMaterialExpressionFresnel>(Material,-1070,270));
	Fn->Code = Shader(Pass);
	Fn->RebuildOutputs();
	auto Mask = [Fn,Material](bool bAlpha)
	{
		auto* M = Expression<UMaterialExpressionComponentMask>(Material,-405,bAlpha ? 120 : -105);
		M->Input.Connect(0,Fn);
		M->R = M->G = M->B = !bAlpha;
		M->A = bAlpha;
		return M;
	};
	auto* Depth = Expression<UMaterialExpressionDepthFade>(Material,-215,85);
	Depth->InOpacity.Connect(0,Mask(true));
	Depth->FadeDistanceDefault = Pass == EPass::Dust ? 19.f : bMesh ? 1.6f : 3.f;
	Material->GetEditorOnlyData()->EmissiveColor.Connect(0,Mask(false));
	Material->GetEditorOnlyData()->Opacity.Connect(0,Depth);
	Material->PostEditChange();
	return Save(*Material) ? Material : nullptr;
}

using FType = FNiagaraTypeDefinition;
namespace Stack = FNiagaraStackGraphUtilities;

// NiagaraEditor exports its stack editing functions but not the custom
// expression setter. Construct the same two-pin dynamic input in the graph,
// with the parameter map from the previous module (not its own outputs).
static bool Formula(UEdGraphPin& Pin, const FType& Type, const TCHAR* Code)
{
	UEdGraphNode* Owner = Pin.GetOwningNode();
	auto* Text = FindFProperty<FStrProperty>(UNiagaraNodeCustomHlsl::StaticClass(),TEXT("CustomHlsl"));
	if (!Text || !Pin.LinkedTo.IsEmpty() || Owner->Pins.IsEmpty()) return false;
	auto* Previous = Owner->Pins[0];
	if (Previous->Direction != EGPD_Input || Previous->LinkedTo.Num()!=1) return false;
	FGraphNodeCreator<UNiagaraNodeCustomHlsl> Creator(*Owner->GetGraph());
	auto* Expr = Creator.CreateNode();
	Expr->ScriptUsage = ENiagaraScriptUsage::DynamicInput;
	Expr->Signature.Inputs.Emplace(FType::GetParameterMapDef(),TEXT("Map"));
	Expr->Signature.Outputs.Emplace(Type,TEXT("CustomHLSLOutput"));
	Text->SetPropertyValue_InContainer(Expr,FString(Code));
	Creator.Finalize();
	auto* Map = Expr->FindPin(TEXT("Map"), EGPD_Input);
	auto* Out = Expr->FindPin(TEXT("CustomHLSLOutput"), EGPD_Output);
	if (!Map || !Out) return false;
	Map->MakeLinkTo(Previous->LinkedTo[0]);
	Out->MakeLinkTo(&Pin);
	return true;
}

struct FValue
{
	const FType& Type;
	const TCHAR* Attribute;
	const TCHAR* Value;
	bool bLink = false;
};

static bool Assign(UNiagaraNodeOutput& Output, std::initializer_list<FValue> Values)
{
	TArray<FNiagaraVariable> Vars;
	TArray<FString> Defaults;
	for (const auto& V : Values)
	{
		Vars.Emplace(V.Type,V.Attribute);
		Defaults.Emplace();
	}
	auto* Set = Stack::AddParameterModuleToStack(Vars,Output,INDEX_NONE,Defaults);
	if (!Set) return false;
	for (const auto& V : Values)
	{
		const auto Input = FNiagaraParameterHandle::CreateModuleParameterHandle(V.Attribute);
		const auto Alias = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Input,Set);
		auto& Pin = Stack::GetOrCreateStackFunctionInputOverridePin(*Set,Alias,V.Type,{}, {});
		if (V.bLink)
		{
			const FNiagaraVariableBase Var(V.Type,V.Value);
			Stack::SetLinkedParameterValueForFunctionInput(Pin,Var,{Var});
		}
		else if (!Formula(Pin,V.Type,V.Value)) return false;
	}
	return true;
}

static bool Motion(UNiagaraNodeOutput& Spawn, UNiagaraNodeOutput& Update, EPass Pass)
{
	const auto& Scalar = FType::GetFloatDef();
	const auto& Vec = FType::GetVec3Def();
	const auto& Pair = FType::GetVec2Def();
	const auto& Tint = FType::GetColorDef();

	// Capture direction at spawn. A rotating blade must leave its previous
	// segments in place when the hand reverses, even during hit-stop.
	if (!Assign(Spawn,{
		{Tint, TEXT("Particles.CueTint"),TEXT("User.Color"),true},
		{Vec, TEXT("Particles.CueAxis"),TEXT("User.Direction"),true},
		{Scalar, TEXT("Particles.CueSize"),TEXT("User.Size"),true},
		{Scalar, TEXT("Particles.CuePower"),TEXT("User.Intensity"),true}
	})) return false;
	if (!Assign(Spawn,{
		{Tint,TEXT("Particles.Color"),TEXT("float4(Particles.CueTint.rgb*Particles.CuePower, Particles.CueTint.a)")}
	})) return false;

	if (Pass == EPass::Edge)
	{
		return Assign(Spawn,{
			{Scalar,TEXT("Particles.Lifetime"),TEXT("0.145")},
			{Scalar,TEXT("Particles.RibbonWidth"),TEXT("60.0*Particles.CueSize")},
			{Vec,TEXT("Particles.RibbonFacing"),TEXT("Particles.CueAxis")}
		});
	}
	if (Pass == EPass::Ring)
	{
		return Assign(Spawn,{
			{Scalar,TEXT("Particles.Lifetime"),TEXT("0.37")},
			{Pair,TEXT("Particles.SpriteSize"),TEXT("float2(56.0,56.0)*Particles.CueSize")},
			{Vec,TEXT("Particles.SpriteFacing"),TEXT("Particles.CueAxis")}
		}) && Assign(Update,{
			{Pair,TEXT("Particles.SpriteSize"),TEXT("float2(1.0,1.0)*Particles.CueSize*(330.0-274.0*(1.0-Particles.NormalizedAge)*(1.0-Particles.NormalizedAge))")}
		});
	}

	// The low discrepancy sequence separates the fast droplets from the
	// shorter arc of almost spherical beads. No per-frame noise or jitter.
	if (!Assign(Spawn,{
		{Scalar,TEXT("Particles.Phase"),TEXT("float(Particles.UniqueID)*2.399963")},
		{Scalar,TEXT("Particles.Grain"),TEXT("frac(0.31+float(Particles.UniqueID)*0.75487766)")},
		{Scalar,TEXT("Particles.Spread"),TEXT("frac(0.57+float(Particles.UniqueID)*0.56984029)")}
	})) return false;
	if (!Assign(Spawn,{
		{Vec,TEXT("Particles.Radial"),TEXT("float3(cos(Particles.Phase),sin(Particles.Phase),0.0)")}
	})) return false;
	if (Pass == EPass::Dust)
	{
		return Assign(Spawn,{
			{Scalar,TEXT("Particles.Lifetime"),TEXT("0.54+0.32*Particles.Spread")},
			{Vec,TEXT("Particles.Velocity"),TEXT("Particles.CueSize*(Particles.Radial*(128.0+135.0*Particles.Grain)+Particles.CueAxis*(37.0+77.0*Particles.Spread))")},
			{Pair,TEXT("Particles.SpriteSize"),TEXT("float2(28.0,21.0)*Particles.CueSize")},
			{Scalar,TEXT("Particles.SpriteRotation"),TEXT("Particles.Phase*71.0")}
		}) && Assign(Update,{
			{Pair,TEXT("Particles.SpriteSize"),TEXT("float2(1.14,0.91)*Particles.CueSize*(28.0+Particles.NormalizedAge*(50.0+65.0*Particles.Grain))")}
		});
	}

	const bool bBlood = Pass == EPass::Blood;
	const TCHAR* Launch = bBlood ?
		TEXT("Particles.CueSize*(Particles.CueAxis*(122.0+403.0*Particles.Grain)+Particles.Radial*(48.0+86.0*Particles.Spread)+float3(0,0,-54.0+274.0*Particles.Spread))") :
		TEXT("Particles.CueSize*(Particles.Radial*(132.0+178.0*Particles.Grain)+Particles.CueAxis*(118.0+209.0*Particles.Spread))");
	const TCHAR* Shape = bBlood ?
		TEXT("Particles.CueSize*float3(0.025+0.14*Particles.Grain*Particles.Grain,0.009+0.027*Particles.Spread,0.009+0.027*Particles.Spread)") :
		TEXT("Particles.CueSize*float3(0.026+0.061*Particles.Grain,0.011+0.03*Particles.Spread,0.019+0.022*Particles.Grain)");
	return Assign(Spawn,{
		{Scalar,TEXT("Particles.Lifetime"), bBlood ? TEXT("0.26+0.28*Particles.Spread") : TEXT("0.21+0.39*Particles.Spread")},
		{Vec,TEXT("Particles.Velocity"),Launch},
		{Vec,TEXT("Particles.Scale"),Shape}
	}) && Assign(Spawn,{
		{Vec,TEXT("Particles.Impulse"),TEXT("Particles.Velocity")}
	}) && Assign(Update,{
		{Vec,TEXT("Particles.Velocity"),TEXT("Particles.Impulse-float3(0,0,1040.0)*Particles.Age")}
	});
}

static bool ConfigureSpawn(FVersionedNiagaraEmitterData& Emitter, bool bTrail, int32 Amount)
{
	auto* Script = Emitter.EmitterUpdateScriptProps.Script.Get();
	if (!Script) return false;
	auto* Output = FNiagaraEditorUtilities::GetScriptOutputNode(*Script);
	if (!Output) return false;
	UNiagaraNodeFunctionCall* Source = nullptr;
	if (bTrail)
	{
		auto* Rate = LoadObject<UNiagaraScript>(nullptr,TEXT("/Niagara/Modules/Emitter/SpawnRate.SpawnRate"));
		if (!Rate) return false;
		Source = Stack::AddScriptModuleToStack(Rate,*Output);
	}
	else
	{
		for (UEdGraphNode* Node : Output->GetGraph()->Nodes)
		{
			auto* Call = Cast<UNiagaraNodeFunctionCall>(Node);
			if (Call && Call->FunctionScript && Call->FunctionScript->GetFName()==TEXT("SpawnBurst_Instantaneous"))
			{
				Source = Call;
				break;
			}
		}
	}
	if (!Source) return false;
	const auto Input = FNiagaraParameterHandle::CreateModuleParameterHandle(bTrail ? TEXT("SpawnRate") : TEXT("Spawn Count"));
	const auto Alias = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(Input,Source);
	const auto& Type = bTrail ? FType::GetFloatDef() : FType::GetIntDef();
	auto& Pin = Stack::GetOrCreateStackFunctionInputOverridePin(*Source,Alias,Type,{}, {});
	return Formula(Pin,Type,*FString::FromInt(Amount));
}

static UNiagaraRendererProperties* Renderer(UNiagaraEmitter* Owner, UMaterial* Material, EPass Pass)
{
	if (Pass==EPass::Edge)
	{
		auto* R = NewObject<UNiagaraRibbonRendererProperties>(Owner,NAME_None,RF_Transactional);
		R->Material = Material;
		R->FacingMode = ENiagaraRibbonFacingMode::CustomSideVector;
		R->TessellationMode = ENiagaraRibbonTessellationMode::Custom;
		R->bUseConstantFactor = true;
		R->TessellationFactor = 4;
		return R;
	}
	if (Pass==EPass::Shale || Pass==EPass::Blood)
	{
		const TCHAR* Path = Pass==EPass::Blood ? TEXT("/Engine/BasicShapes/Sphere.Sphere") : TEXT("/Engine/BasicShapes/Cube.Cube");
		auto* Mesh = LoadObject<UStaticMesh>(nullptr,Path);
		if (!Mesh) return nullptr;
		auto* R = NewObject<UNiagaraMeshRendererProperties>(Owner,NAME_None,RF_Transactional);
		R->FacingMode = ENiagaraMeshFacingMode::Velocity;
		R->Meshes.SetNum(1);
		R->Meshes[0].Mesh = Mesh;
		R->bOverrideMaterials = true;
		R->OverrideMaterials.SetNum(1);
		R->OverrideMaterials[0].ExplicitMat = Material;
		return R;
	}
	auto* R = NewObject<UNiagaraSpriteRendererProperties>(Owner,NAME_None,RF_Transactional);
	R->Material = Material;
	R->FacingMode = Pass==EPass::Ring ? ENiagaraSpriteFacingMode::CustomFacingVector : ENiagaraSpriteFacingMode::FaceCamera;
	return R;
}

struct FLayer
{
	EPass Pass;
	const TCHAR* Label;
	const TCHAR* Material;
	int32 Count;
};

static bool AddLayer(UNiagaraSystem& FX, const FLayer& Layer, UMaterial* Material)
{
	UE_LOG(LogTemp,Display,TEXT("Nocturne: authoring %s / %s"),*FX.GetName(),Layer.Label);
	const bool bTrail = Layer.Pass == EPass::Edge;
	const TCHAR* Path = bTrail ? TEXT("/Niagara/DefaultAssets/Templates/Emitters/Minimal.Minimal") :
		TEXT("/Niagara/DefaultAssets/Templates/Emitters/SimpleSpriteBurst.SimpleSpriteBurst");
	auto* Template = LoadObject<UNiagaraEmitter>(nullptr,Path);
	if (!Template) return false;
	const FGuid Id = FNiagaraEditorUtilities::AddEmitterToSystem(FX,*Template,Template->GetExposedVersion().VersionGuid);
	auto* Handle = FX.GetEmitterHandles().FindByPredicate([Id](const FNiagaraEmitterHandle& H){return H.GetId()==Id;});
	if (!Handle) return false;
	Handle->SetName(Layer.Label,FX);
	auto* Data = Handle->GetEmitterData();
	if (!Data) return false;
	Data->RemoveParent();
	Data->bLocalSpace = false;
	Data->SimTarget = ENiagaraSimTarget::CPUSim;
	if (bTrail)
	{
		Data->InterpolatedSpawnMode = ENiagaraInterpolatedSpawnMode::Interpolation;
		Data->SpawnScriptProps.Script->SetUsage(ENiagaraScriptUsage::ParticleSpawnScriptInterpolated);
	}
	const auto Instance = Handle->GetInstance();
	auto* Emitter = Instance.Emitter.Get();
	auto* Render = Renderer(Emitter,Material,Layer.Pass);
	if (!Render) return false;
	TArray<UNiagaraRendererProperties*> Old = Data->GetRenderers();
	for (auto* R : Old) Emitter->RemoveRenderer(R,Instance.Version);
	Emitter->AddRenderer(Render,Instance.Version);
	auto* Spawn = FNiagaraEditorUtilities::GetScriptOutputNode(*Data->SpawnScriptProps.Script);
	auto* Update = FNiagaraEditorUtilities::GetScriptOutputNode(*Data->UpdateScriptProps.Script);
	return Spawn && Update && ConfigureSpawn(*Data,bTrail,Layer.Count) && Motion(*Spawn,*Update,Layer.Pass);
}

static bool System(const TCHAR* Name, FLinearColor DefaultColor, std::initializer_list<FLayer> Layers)
{
	// As with the other combat systems, build an editable graph once. Later
	// material rebuilds must preserve hand-authored emitter stacks and links.
	TArray<UMaterial*, TInlineAllocator<3>> Materials;
	for (const FLayer& Layer : Layers)
	{
		auto* Material = Surface(Layer.Material,Layer.Pass);
		if (!Material) return false;
		Materials.Add(Material);
	}
	auto* FX = AssetAt<UNiagaraSystem>(TEXT("/Game/Combat/FX/Niagara/"),Name);
	if (!FX) return false;
	if (FPackageName::DoesPackageExist(FX->GetOutermost()->GetName()))
	{
		UE_LOG(LogTemp,Display,TEXT("Nocturne: preserving existing Niagara graph %s"),Name);
		return true;
	}
	UNiagaraSystemFactoryNew::InitializeSystem(FX,true);

	auto& Users = FX->GetExposedParameters();
	Users.SetParameterValue(DefaultColor,FNiagaraVariable(FType::GetColorDef(),TEXT("User.Color")),true);
	Users.SetParameterValue(1.f,FNiagaraVariable(FType::GetFloatDef(),TEXT("User.Size")),true);
	Users.SetParameterValue(FVector3f(0,0,1),FNiagaraVariable(FType::GetVec3Def(),TEXT("User.Direction")),true);
	Users.SetParameterValue(1.f,FNiagaraVariable(FType::GetFloatDef(),TEXT("User.Intensity")),true);

	int32 Index = 0;
	for (const FLayer& Layer : Layers)
	{
		if (!AddLayer(*FX,Layer,Materials[Index++]))
		{
			UE_LOG(LogTemp,Error,TEXT("Nocturne: could not author %s / %s"),Name,Layer.Label);
			return false;
		}
	}
	FX->PostEditChange();
	FX->RequestCompile(true);
	FX->WaitForCompilationComplete(false,false);
	for (auto& Handle : FX->GetEmitterHandles())
	{
		const auto* Data = Handle.GetEmitterData();
		for (auto* Script : {Data->SpawnScriptProps.Script.Get(),Data->UpdateScriptProps.Script.Get(),
			FX->GetSystemSpawnScript(), FX->GetSystemUpdateScript()})
		{
			if (Script->GetLastCompileStatus()==ENiagaraScriptCompileStatus::NCS_Error)
			{
				UE_LOG(LogTemp,Error,TEXT("Nocturne: Niagara compile failed in %s"),*Script->GetPathName());
				return false;
			}
		}
	}
	return Save(*FX);
}

bool Generate()
{
	return System(TEXT("NS_GroundShock"),FLinearColor(1.f,.09f,.025f),{
		{EPass::Ring,TEXT("ShockFront"),TEXT("M_ShockFront"),1},
		{EPass::Shale,TEXT("ShaleFragments"),TEXT("M_ShockShale"),36},
		{EPass::Dust,TEXT("DustWake"),TEXT("M_ShockDust"),27}}) &&
		System(TEXT("NS_BladeRibbon"),FLinearColor(.7f,.08f,.035f),{
			{EPass::Edge,TEXT("BladeAfterimage"),TEXT("M_BladeRibbon"),150}}) &&
		System(TEXT("NS_BloodSpray"),FLinearColor(.41f,.003f,.011f),{
			{EPass::Blood,TEXT("ArterialSpray"),TEXT("M_BloodBead"),53}});
}
}
