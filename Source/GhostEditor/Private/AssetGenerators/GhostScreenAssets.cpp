#include "Engine/BlendableInterface.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionScreenPosition.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostScreenAssets
{
	// The material reads the main viewport only. HUD and arena reflection never
	// go through this pass. Convert each tap separately for scaled/editor views.
	static const TCHAR* Composite = TEXT(R"(
float2 uv = ScreenUV.xy;
float2 ray = uv - Focus.xy;
float2 radial = ray * float2(Focus.z,1);
float dist = length(radial);
bool parry = ParryFX.x > 0;
float3 color = Source.rgb;
// Keep the lens centre undistorted. Every tap stays inside the viewport,
// including off-axis contacts in the corners of a split or scaled view.
float rimWeight = smoothstep(.11,.81,dist);
float shear = sin(dot(ray,float2(19,13))) * cos(dot(ray,float2(-8,24)));
float wave = Fracture.y * smoothstep(-.45,.35,shear)
    * (1-smoothstep(.015,.19,abs(dist-Fracture.x+.035*shear)));
float bend = Lens.x*rimWeight + .048*wave;
[branch] if (bend > .0001)
{
    float2 p = uv - ray*bend;
    float2 tap = ViewportUVToSceneTextureUV(p,PPI_PostProcessInput0);
    color = SceneTextureLookup(Parameters,ClampSceneTextureUV(tap,PPI_PostProcessInput0),PPI_PostProcessInput0,true).rgb;
    [branch] if (wave > .001)
    {
        tap = ViewportUVToSceneTextureUV(p-ray*.013*wave,PPI_PostProcessInput0);
        color.b = SceneTextureLookup(Parameters,ClampSceneTextureUV(tap,PPI_PostProcessInput0),PPI_PostProcessInput0,true).b;
    }
}
float blur = Effect.y * smoothstep(parry ? .10 : .055,.50,dist);
[branch] if (blur > .001)
{
    float3 sum = color * .32;
    [unroll] for (int i=1; i<=4; ++i)
    {
        float2 p = uv - ray * (bend + i * .014 * blur);
        float2 tap = ViewportUVToSceneTextureUV(p, PPI_PostProcessInput0);
        tap = ClampSceneTextureUV(tap, PPI_PostProcessInput0);
        sum += SceneTextureLookup(Parameters,tap,PPI_PostProcessInput0,true).rgb * (.25-.032*i);
    }
    color = sum;
}
float luma = dot(color,float3(.2126,.7152,.0722));
[branch] if (parry)
{
    // A stable angular pattern follows the contact as the camera recoils.
    // Use the same torn edge for the white crest and its softer golden wake.
    float2 axis = radial / max(.0001,dist);
    float grain = sin(dot(axis,float2(29,13))) * cos(dot(axis,float2(-43,61)));
    float offset = .009*grain + .004*sin(dot(axis,float2(90,-107)));
    float delta = abs(dist - ParryFX.x + offset);
    float crest = (1-smoothstep(.001,.007,delta)) * (.64+.36*grain);
    float wake = 1-smoothstep(.002,.047,delta);

    // Preserve a hot contact and bright flecks inside the otherwise neutral
    // silhouette. Original colour returns from the point of impact outwards.
    float grey = saturate((luma-.20)*1.65+.20);
    float gold = (1-smoothstep(.06,.21,dist))*smoothstep(.46,.91,luma);
    float3 plate = lerp(grey.xxx, max(grey.xxx*Accent.rgb,color), gold);
    float front = smoothstep(Lens.y-.145,Lens.y+.145,dist+offset);
    color = lerp(color, plate, Effect.x*front);
    color *= 1 - Lens.z*rimWeight*front;
    color += ParryFX.y * (crest*float3(1,.96,.81) + .38*wake*wake*Accent.rgb);
    float flare = 1-smoothstep(.012,.15,dist);
    return color + ParryFX.z*flare*flare*float3(1.3,1.15,.91);
}
float value = lerp(luma, smoothstep(.12,.58,luma), .84);
float3 ink = float3(.012,.015,.021) + value * float3(.96,.97,.98);
float core = (1-smoothstep(.035,.155,dist)) * smoothstep(.10,.45,luma);
float3 accent = lerp(color, Accent.rgb * (.43+.87*luma), .65);
float recover = smoothstep(Lens.y-.19,Lens.y+.19,dist);
color = lerp(color, lerp(ink,accent,core), Effect.x*recover);
color *= 1 - Lens.z*(.28+.72*rimWeight);
color = lerp(color,float3(.81,.68,1),Fracture.z*(.39+.38*rimWeight+.16*shear));
float2 edge = (uv - .5) * 2;
float rim = smoothstep(.62,1.22,length(edge)) * Effect.z;
return lerp(color, color*float3(.48,.15,.16) + float3(.135,.006,.007),rim);
)");

	// Matches the release function in GhostWindEcho. The high frequency term
	// only roughens the tearing edge. The source pose never moves with the hero.
	static const TCHAR* Erosion = TEXT(R"(
float3 p = Offset.xyz;
float spread = saturate(length(p*float3(1,1,.66))*.016);
float rough = sin(dot(p,float3(.16,.21,.09))) * cos(dot(p,float3(-.17,.04,.23)));
float t = clamp(.71 + .0036*dot(p,Wind.xyz) - .36*spread + .092*rough,.14,.72);
float grain = sin(dot(p,float3(1.2,1.7,-.83))) * sin(dot(p,float3(-.89,.6,1.9)));
float delta = t - Progress + grain*.043;
float lip = 1-smoothstep(.002,.039,abs(delta));
float light = saturate(dot(SurfaceNormal.xyz,float3(.49,-.57,.66))*.52+.48);
float3 body = float3(.012,.017,.029)+Tint.rgb*(.038+.34*light*light+.055*rough);
float3 edge = lerp(Tint.rgb,float3(.83,.96,1),saturate(grain+.24))*(.34+1.46*light);
return float4(body + lip*edge, smoothstep(-.019,.018,delta)*(.68+.18*light+.09*lip));
)");

	template<class T> static T* Node(UMaterial* Material, int32 X, int32 Y)
	{
		auto* Result = NewObject<T>(Material);
		Result->MaterialExpressionEditorX = X;
		Result->MaterialExpressionEditorY = Y;
		Material->GetExpressionCollection().AddExpression(Result);
		return Result;
	}

	static UMaterial* Open(const TCHAR* Name, const TCHAR* Code)
	{
		const FString Path = FString(TEXT("/Game/Combat/FX/Materials/")) + Name;
		if (!FPackageName::DoesPackageExist(Path))
			return NewObject<UMaterial>(CreatePackage(*Path), Name, RF_Public | RF_Standalone | RF_Transactional);
		auto* M = LoadObject<UMaterial>(nullptr, *(Path + TEXT(".") + Name));
		if (!M) return nullptr;
		for (UMaterialExpression* Expression : M->GetExpressions())
			if (const auto* Fn = Cast<UMaterialExpressionCustom>(Expression); Fn && Fn->Code == Code) return M;
		M->PreEditChange(nullptr);
		M->GetExpressionCollection().Empty();
		return M;
	}

	static bool BuildErosion()
	{
		auto* M = Open(TEXT("M_GhostErosion"), Erosion);
		if (!M || M->GetExpressions().Num()) return M != nullptr;
		M->SetShadingModel(MSM_Unlit);
		M->BlendMode = BLEND_Translucent;
		M->SetMaterialUsage(MATUSAGE_SkeletalMesh);
		auto* Fn = Node<UMaterialExpressionCustom>(M,-410,0);
		Fn->Description = TEXT("Windward breakup");
		Fn->OutputType = CMOT_Float4;
		Fn->Code = Erosion;
		Fn->Inputs.Reset();
		auto Pin = [Fn](FName Name, UMaterialExpression* Value)
		{
			auto& Input = Fn->Inputs.AddDefaulted_GetRef();
			Input.InputName = Name;
			Input.Input.Connect(0,Value);
		};
		auto Vector = [M](FName Name, FLinearColor Default, int32 Y)
		{
			auto* V = Node<UMaterialExpressionVectorParameter>(M,-1030,Y);
			V->ParameterName = Name;
			V->DefaultValue = Default;
			return V;
		};
		auto* Offset = Node<UMaterialExpressionSubtract>(M,-690,-330);
		Offset->A.Connect(0, Node<UMaterialExpressionWorldPosition>(M,-1030,-540));
		Offset->B.Connect(0, Vector(TEXT("Anchor"),FLinearColor::Black,-365));
		Pin(TEXT("Offset"),Offset);
		Pin(TEXT("SurfaceNormal"),Node<UMaterialExpressionPixelNormalWS>(M,-930,-90));
		Pin(TEXT("Wind"),Vector(TEXT("Wind"),FLinearColor(0,1,0),115));
		Pin(TEXT("Tint"),Vector(TEXT("Tint"),FLinearColor(.17f,.57f,1.f),350));
		auto* Progress = Node<UMaterialExpressionScalarParameter>(M,-1030,620);
		Progress->ParameterName = TEXT("Progress");
		Pin(TEXT("Progress"),Progress);
		Fn->RebuildOutputs();
		auto* Alpha = Node<UMaterialExpressionComponentMask>(M,-170,220);
		Alpha->Input.Connect(0,Fn);
		Alpha->R = Alpha->G = Alpha->B = false;
		Alpha->A = true;
		M->GetEditorOnlyData()->EmissiveColor.Connect(0, Fn);
		M->GetEditorOnlyData()->Opacity.Connect(0, Alpha);
		M->PostEditChange();
		return GhostCombatAssets::Save(M);
	}
}

bool GhostBuildScreenFX()
{
	using namespace GhostScreenAssets;
	if (!BuildErosion()) return false;
	auto* Material = Open(TEXT("M_GhostImpactFrame"), Composite);
	if (!Material || Material->GetExpressions().Num()) return Material != nullptr;
	Material->MaterialDomain = MD_PostProcess;
	Material->BlendableLocation = BL_SceneColorAfterTonemapping;
	Material->bIsBlendable = false;
	auto* Fn = Node<UMaterialExpressionCustom>(Material, -340, 0);
	Fn->Description = TEXT("Contact focus and peripheral response");
	Fn->OutputType = CMOT_Float3;
	Fn->Code = Composite;
	Fn->Inputs.Reset();
	auto Pin = [Fn](FName Name, UMaterialExpression* Expression)
	{
		auto& Input = Fn->Inputs.AddDefaulted_GetRef();
		Input.InputName = Name;
		Input.Input.Connect(0, Expression);
	};
	auto* Scene = Node<UMaterialExpressionSceneTexture>(Material, -910, -340);
	Scene->SceneTextureId = PPI_PostProcessInput0;
	Pin(TEXT("Source"), Scene);
	Pin(TEXT("ScreenUV"), Node<UMaterialExpressionScreenPosition>(Material, -910, -130));
	auto Parameter = [&](FName Name, FLinearColor Default, int32 Y)
	{
		auto* Value = Node<UMaterialExpressionVectorParameter>(Material, -910, Y);
		Value->ParameterName = Name;
		Value->DefaultValue = Default;
		Pin(Name, Value);
	};
	Parameter(TEXT("Focus"), FLinearColor(.5f,.5f,16.f/9.f), 90);
	Parameter(TEXT("Effect"), FLinearColor::Black, 320);
	Parameter(TEXT("Accent"), FLinearColor(.08f,.72f,1.f), 550);
	Parameter(TEXT("Lens"), FLinearColor(0.f,-1.f,0.f), 780);
	Parameter(TEXT("Fracture"), FLinearColor::Black, 1010);
	Parameter(TEXT("ParryFX"), FLinearColor::Black, 1240);
	Fn->RebuildOutputs();
	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Fn);
	Material->PostEditChange();
	return GhostCombatAssets::Save(Material);
}

static FAutoConsoleCommand BuildGhostScreenFX(TEXT("Ghost.BuildScreenFX"),
	TEXT("Upgrade impact lens and character erosion materials."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (GhostBuildScreenFX())
		{
			UE_LOG(LogTemp,Display,TEXT("Ghost screen FX installed"));
		}
		else
		{
			UE_LOG(LogTemp,Error,TEXT("Ghost screen FX failed"));
		}
	}));
