#include "Engine/BlendableInterface.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionScreenPosition.h"
#include "Materials/MaterialExpressionVectorParameter.h"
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
float dist = length(ray * float2(Focus.z,1));
float3 color = Source.rgb;
float blur = Effect.y * smoothstep(.055,.50,dist);
[branch] if (blur > .001)
{
    float3 sum = color * .32;
    [unroll] for (int i=1; i<=4; ++i)
    {
        float2 p = saturate(uv - ray * (i * .014 * blur));
        float2 tap = ViewportUVToSceneTextureUV(p, PPI_PostProcessInput0);
        tap = ClampSceneTextureUV(tap, PPI_PostProcessInput0);
        sum += SceneTextureLookup(Parameters,tap,PPI_PostProcessInput0,true).rgb * (.25-.032*i);
    }
    color = sum;
}
float luma = dot(color,float3(.2126,.7152,.0722));
float value = lerp(luma, smoothstep(.12,.58,luma), .84);
float3 ink = float3(.012,.015,.021) + value * float3(.96,.97,.98);
float core = (1-smoothstep(.035,.155,dist)) * smoothstep(.10,.45,luma);
float3 accent = lerp(color, Accent.rgb * (.43+.87*luma), .65);
color = lerp(color, lerp(ink,accent,core), Effect.x);
float2 edge = (uv - .5) * 2;
float rim = smoothstep(.62,1.22,length(edge)) * Effect.z;
return lerp(color, color*float3(.48,.15,.16) + float3(.135,.006,.007),rim);
)");

	template<class T> static T* Node(UMaterial* Material, int32 X, int32 Y)
	{
		auto* Result = NewObject<T>(Material);
		Result->MaterialExpressionEditorX = X;
		Result->MaterialExpressionEditorY = Y;
		Material->GetExpressionCollection().AddExpression(Result);
		return Result;
	}
}

bool GhostBuildScreenFX()
{
	using namespace GhostScreenAssets;
	const FString Path(TEXT("/Game/Combat/FX/Materials/M_GhostImpactFrame"));
	if (FPackageName::DoesPackageExist(Path))
	{
		auto* Existing = LoadObject<UMaterial>(nullptr, *(Path + TEXT(".M_GhostImpactFrame")));
		return Existing && Existing->MaterialDomain == MD_PostProcess;
	}
	auto* Material = NewObject<UMaterial>(CreatePackage(*Path), TEXT("M_GhostImpactFrame"),
		RF_Public | RF_Standalone | RF_Transactional);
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
	Fn->RebuildOutputs();
	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Fn);
	Material->PostEditChange();
	return GhostCombatAssets::Save(Material);
}
