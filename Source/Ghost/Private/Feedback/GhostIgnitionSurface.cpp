#include "Combat/GhostBladeHeatComponent.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "GhostWeaponVisuals.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"

namespace GhostKatanaWaveFX
{
using GhostWeaponVisuals::FView;
using GhostSlash::FBatch;

struct FPalette
{
	FLinearColor Shadow, Edge, Barb, Heart;
};
static const FPalette Frost{{.002f,.015f,.145f},{.014f,.29f,1.f},{.042f,.88f,1.f},{.85f,1.f,1.f}};
static const FVector Z = FVector::UpVector;

static void DrawCharge(const FView& V, const FPalette& P, FVector A, FVector B, float Time, float Charge)
{
	const FVector Axis = (B-A).GetSafeNormal(UE_SMALL_NUMBER,Z);
	const FVector Normal = Axis.Cross(V.ToEye).GetSafeNormal(UE_SMALL_NUMBER,V.Right);
	// Filaments crawl up the actual blade, tightening while charge is held.
	for (int32 Side : {-1,1})
	{
		for (int32 I=0; I<=32; ++I)
		{
			const float U = I/32.f;
			const float T = FMath::Sin(U*UE_PI);
			const float Phase = U*8.f-Time*22.f;
			const FVector R = Normal.RotateAngleAxis(Phase*57.3f,Axis)*Side;
			const FVector At = FMath::Lerp(A,B,U)+R*((4+11*T)*Charge);
			const float W = (1.f+2.f*T)*Charge;
			V.Light.Point(At-Normal*W,P.Edge,0);
			V.Light.Point(At,P.Barb,Charge*T*.74f);
			V.Light.Point(At+Normal*W,P.Heart,0);
			if (I) V.Light.Bridge(3);
		}
	}
	if (!GhostFeedback::Trails()) return;
	FRandomStream RNG(313);
	for (int32 I=0; I<V.Count(44); ++I)
	{
		const float U = RNG.FRand(), Speed = RNG.FRandRange(.65f,1.24f);
		const FVector Out = Normal.RotateAngleAxis(I*137.5f,Axis);
		const float T = FMath::Frac(Time*2.4f+I*.382f);
		const float Weight = Charge*FMath::Sin(UE_PI*T);
		if (Weight <= .001f) continue;
		const float R = FMath::Square(1.f-T)*148.f;
		const FVector At = FMath::Lerp(A,B,U)+Out*(R*Speed);
		V.Fragment(At,Out*(5+9*Weight),1.37f,I%3 ? P.Barb : P.Heart,Weight*.8f,true);
	}
}

// Each feather has a raised rachis and two uneven vanes.
static void Feather(const FView& V, const FPalette& P, FVector Root, FVector Tip, FVector Bend,
	FVector Normal, float Width, float Phase, float Opacity)
{
	const FVector Along = (Tip-Root).GetSafeNormal();
	const FVector Span = Normal.Cross(Along).GetSafeNormal();
	constexpr int32 Steps = 5;
	FBatch& Body = V.Glass;
	const float Glint = .5f+.5f*FMath::Cos(Phase);
	for (int32 I=0; I<=Steps; ++I)
	{
		const float U = I/float(Steps);
		const float Arch = 4.f*U*(1.f-U);
		const FVector At = FMath::Lerp(Root,Tip,U) + Bend*Arch;
		const float W = Width*(.15f*(1.f-U) + Arch*(1.29f-.71f*U));
		const float Shine = Arch*(.28f+.57f*Glint)+U*.13f;
		const FVector Edge = At+Span*(W*.61f);
		const FVector Ridge = At+Normal*(W*.42f);
		const FLinearColor Rim = FMath::Lerp(P.Barb,P.Heart,Shine);
		const float A = Opacity*(.57f+.43f*Arch);
		Body.Point(At-Span*W,P.Edge,.34f*A);
		Body.Point(At-Span*(W*.70f),P.Shadow,.93f*A);
		Body.Point(Ridge,FMath::Lerp(P.Shadow,P.Edge,.34f+.39f*U),.96f*A);
		Body.Point(Edge,Rim,.94f*A);
		Body.Point(Edge+Span*(W*.23f),P.Edge,0);
		if (I) Body.Bridge(5);
		V.Light.Point(Ridge,P.Edge,0);
		V.Light.Point(Edge-Span*(W*.11f),P.Barb,.25f*A);
		V.Light.Point(Edge,Rim,A*(.47f+Shine*.31f));
		V.Light.Point(Edge+Span*(W*.83f),P.Edge,0);
		if (I) V.Light.Bridge(4);
	}
}

// Keep the cutting crescent on the swept width. The silhouette above it
// unfolds with distance travelled so even point-blank releases read clearly.
static void Crescent(const FView& V, const FPalette& P, FVector At, FVector X, FVector Y,
	float Width, float Time, float Fade)
{
	const FVector Span = (Y+Z*.30).GetSafeNormal();
	const FVector Cross = X.Cross(Span);
	for (int32 I=0; I<=72; ++I)
	{
		const float U = I/36.f-1.f;
		const float T = 1.f-U*U;
		const FVector Tip = At+Span*(Width*U)-X*(Width*.53f*U*U);
		const float Depth = (41+13*FMath::Sin(U*28-Time*34)+8*FMath::Cos(U*47+Time*17))*T;
		const FVector Back = -(X+Cross*.55);
		const float A = FMath::Min(1.f,T*2.2f)*Fade;
		V.Ink.Point(Tip+Back*(Depth*2),P.Edge,0);
		V.Ink.Point(Tip+Back*Depth,P.Shadow,A*.83f);
		V.Ink.Point(Tip+Back*(Depth*.3f),P.Edge,A*.85f);
		V.Ink.Point(Tip,P.Heart,A);
		V.Light.Point(Tip+Back*(Depth*1.45f),P.Edge,0);
		V.Light.Point(Tip+Back*(Depth*.26f),P.Edge,A*.37f);
		V.Light.Point(Tip+Back*4,P.Barb,A*.77f);
		V.Light.Point(Tip,P.Heart,A);
		V.Light.Point(Tip-Back*8,P.Edge,0);
		if (I) { V.Ink.Bridge(4); V.Light.Bridge(5); }
		if (I%4==0 && V.Scale>.35f)
			V.Fragment(Tip+Back*Depth,X*Depth*.4,3.7f,P.Barb,.73f*A,true);
	}
}

static void Wings(const FView& V, const FPalette& P, FVector Center, FVector X, FVector Y,
	float Scale, float Time, float Fade, float Scatter)
{
	const float Sweep = FMath::Sin(12.f*Time-.34f);
	const FVector Origin = Center-X*(40*Scale)+Z*(52*Scale);
	for (int32 Side : {-1,1})
	{
		const FVector R = Y*Side;
		const FVector Normal = (-X+Z*.37).GetSafeNormal();
		auto Joint = [&](float Reach, float Lift, float Drag)
		{
			return Origin+(R*Reach+Z*Lift-X*Drag)*Scale;
		};
		const FVector Wrist = Joint(157,53+32*Sweep,14);
		const FVector Elbow = Joint(91,82+22*Sweep,33);
		const FVector Palm = Joint(220,106+56*Sweep,39);
		// Long outer primaries rake backwards, leaving negative space
		// between their tips. The small coverts follow with a lag.
		for (int32 I=0; I<12; ++I)
		{
			const float U = I/11.f;
			const float Phase = Time*16.f - I*1.22f;
			const FVector Root = FMath::Lerp(Palm,Wrist,U);
			const float Arc = FMath::Sin(UE_PI*U);
			const float Rise = 80*FMath::Sin(12.f*Time-.34f-U*.8f);
			const float Lift = 219-238*U+Rise+Arc*23+8*FMath::Cos(Phase);
			const FVector Tip = Joint(357+Arc*79-U*143,Lift,105+149*U+11*FMath::Sin(Phase));
			const FVector Breakaway = (R*(120+I*6)+Z*(132-11*I)-X*68)*Scatter;
			const FVector Bend = (R*13-Z*22+X*18)*Scale;
			Feather(V,P,Root+Breakaway,Tip+Breakaway,Bend,Normal*Side,
				(14.f+5.f*Arc)*Scale,Phase,Fade);
		}
		for (int32 I=0; I<12; ++I)
		{
			const float U = I/11.f;
			const FVector Shoulder = FMath::Lerp(Origin,Wrist,U)+Z*(Scale*38.f*FMath::Sin(U*UE_PI));
			const FVector Tip = Joint(53+171*U,-38+27*U+Sweep*39*U,83+89*U);
			const FVector Offset = (R*I*12.f+Z*I*4.f)*Scatter;
			Feather(V,P,Shoulder+Offset,Tip+Offset,(R*18+X*17)*Scale,Normal*Side,
				16.f*Scale,Time*17-I*1.4f,.86f*Fade);
		}
		Feather(V,P,Origin,Elbow,(Z*22-X*14)*Scale,Normal*Side,20*Scale,Time*11,Fade);
		Feather(V,P,Elbow,Wrist,(Z*9+X*7)*Scale,Normal*Side,19*Scale,Time*12,Fade);
		Feather(V,P,Wrist,Palm,(R*8+X*7)*Scale,Normal*Side,19*Scale,Time*14,Fade);
		// Two long tail streamers and a short diadem above the shoulders.
		Feather(V,P,Origin,Joint(51+26*Sweep,-12,284),(R*27+Z*34)*Scale,Normal*Side,
			11*Scale,Time*16,Fade*.81f);
		Feather(V,P,Origin,Joint(37,87+8*Sweep,26),(Z*14-R*11)*Scale,Normal*Side,
			10*Scale,Time*19,Fade);
	}
	Feather(V,P,Origin-Z*(38*Scale),Origin+Z*(100*Scale)+X*26,X*Scale*8,-X,
		23*Scale,Time*11,Fade);
	V.Light.Halo(Origin,Y*(87*Scale),Z*(71*Scale),P.Edge,Fade*.26f);
	V.Light.Star(Origin+Z*(30*Scale),Y*(12*Scale),Z*(27*Scale),P.Heart,Fade*.88f);
}

static float WingScale(float Travel)
{
	// Spread the long primaries after they clear the near shoulder. Keep
	// the independent damaging edge at its authored width throughout.
	const float Rise = FMath::SmoothStep(8.f,375.f,Travel);
	const float Spread = FMath::SmoothStep(285.f,1280.f,Travel);
	return .73f*(.28f+.48f*Rise+.55f*Spread);
}

// Sample each fragment from its release point along the path. Its position
// remains continuous on the exact frame the sweep terminates at a wall.
static void Wake(const FView& V, const FPalette& P, FVector At, FVector X, FVector Y,
	float Width, float Travel, float Age, bool bFull)
{
	FRandomStream RNG(159);
	const int32 Count = V.Count(bFull ? 215.f : 74.f);
	for (int32 I=0; I<Count; ++I)
	{
		const float Side = (I%2 ? 1.f : -1.f);
		const float Phase = RNG.FRand();
		const float Order = RNG.FRand();
		const float Span = RNG.FRand();
		const float Lift = RNG.FRand();
		const float Path = FMath::Frac(Travel/765.f+Phase)*765.f;
		if (Path>Travel) continue;
		const float T = Path/765.f+Age*2.8f;
		if (T>1.f) continue;
		const bool bPlume = bFull && I%3;
		const float Size = WingScale(Travel-Path);
		const float Spread = bPlume ? Size*(83+243*Span) : Width*Span;
		const float Height = bPlume ? Size*(54+115*Lift) : Lift*68-49;
		const float H = Height+T*63.f-T*T*125.f;
		const FVector Pos = At-X*Path+Y*(Side*(Spread+T*Order*136))+Z*H;
		const float Alpha = FMath::Sin(T*UE_PI)*(.41f+.52f*Order);
		const float W = 1.f+Order*1.3f;
		if (I%9==0)
		{
			const FVector Axis = Y.RotateAngleAxis(Phase*360+T*248,X);
			Feather(V,P,Pos,Pos+Axis*29-X*34,Z*5,-X,5,Phase*8+T*7,Alpha);
		}
		else V.Fragment(Pos,(X+Y*(Side*T*.6f)-Z*.16)*(W*(8-6*T)),W,
			I%3 ? P.Barb : P.Heart,Alpha,true);
	}
}

static void Flight(const FView& V, FVector At, FVector Dir, float Travel, float Width,
	bool bFull, float Age)
{
	const FPalette& P = Frost;
	const FVector Side = Z.Cross(Dir);
	const float Time = Travel*.0004f+Age;
	const float Fade = 1.f-FMath::SmoothStep(.0f,.205f,Age);
	const float Rise = FMath::SmoothStep(8.f,271.f,Travel);
	const float Size = WingScale(Travel);
	if (Fade>.001f)
	{
		Crescent(V,P,At,Dir,Side,Width,Time,1.f-FMath::SmoothStep(0.f,.095f,Age));
		if (bFull && Rise>.01f)
			Wings(V,P,At,Dir,Side,Size,Time,Fade*Rise,FMath::SmoothStep(0.f,.23f,Age));
		else if (!bFull)
		{
			// At half charge the feathers stay folded against the cutting edge.
			const FVector Span = (Side+Z*.30).GetSafeNormal();
			const FVector Lift = Dir.Cross(Span);
			const float Open = FMath::SmoothStep(0.f,148.f,Travel);
			for (int32 Sign : {-1,1})
			{
				const FVector Outer = Span*Sign;
				for (int32 I=0; I<5; ++I)
				{
					const float U = I*.25f, Phase = Time*18.f+I;
					const FVector Root = At+Outer*(Width*(.72f-U*.47f))-Dir*24;
					const float Length = Width*Open*(1.3f+U*.44f);
					const FVector Tip = Root+(Outer*(.84-.39*U)-Dir*.84+
						Lift*(.66-.77*U+.095*FMath::Sin(Phase)))*Length;
					Feather(V,P,Root,Tip,(Outer-Lift)*(Length*.12f),-Dir*Sign,
						Width*.13f*Open,Phase,Fade*Open);
				}
			}
		}
	}
	if (GhostFeedback::Trails()) Wake(V,P,At,Dir,Side,Width,Travel,Age,bFull);
}
}

bool UGhostBladeHeatComponent::Draw(const UGhostCombatComponent& Combat)
{
	using namespace GhostKatanaWaveFX;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	Afterglows.RemoveAll([Now](const FAfterglow& A){ return Now-A.Start >= .36; });
	const auto* Set = Combat.CurrentSet();
	const bool bCharge = Set && !Set->WaveCharge.IsNone() && Combat.CurrentMove()==Set->WaveCharge;
	if (!bCharge && Waves.IsEmpty() && Afterglows.IsEmpty())
	{
		if (Surface) Surface->ClearAllMeshSections();
		if (Radiance) Radiance->SetVisibility(false);
		return false;
	}
	if (!Surface)
	{
		auto* Katana = LoadObject<UGhostMoveSetDataAsset>(nullptr,TEXT("/Game/Combat/Data/DA_KatanaMoveSet.DA_KatanaMoveSet"));
		if (!Katana) return false;
		Surface = NewObject<UProceduralMeshComponent>(GetOwner(),NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetGenerateOverlapEvents(false);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0,Katana->Style.Slash);
		Surface->SetMaterial(1,Katana->Style.Glow);
		auto* Prism = GhostFeedback::Glass();
		Surface->SetMaterial(2,Prism ? Prism : Katana->Style.Slash.Get());
		Surface->SetTranslucentSortPriority(2);
		Surface->RegisterComponent();
	}
	FBatch Ink, Light, Glass;
	const auto* Cam = UGameplayStatics::GetPlayerCameraManager(this,0);
	const FQuat View = Cam ? Cam->GetCameraRotation().Quaternion() : GetOwner()->GetActorQuat();
	const GhostWeaponVisuals::FView V{Ink,Light,Glass,-View.GetForwardVector(),View.GetRightVector(),View.GetUpVector(),GhostFeedback::ParticleScale()};
	FVector Location = FVector::ZeroVector;
	FLinearColor Tint = Frost.Barb;
	float Power = 0.f;
	const auto* Hero = Cast<AGhostCharacter>(GetOwner());
	if (bCharge && Hero && Hero->GetSword() &&
		Hero->GetSword()->IsVisible() && GhostFeedback::Attached())
	{
		const auto& Pose = Hero->GetSword()->GetComponentTransform();
		const FVector A = Pose.TransformPosition(Set->BladeBase);
		const FVector B = Pose.TransformPosition(Set->BladeTip);
		const float Charge = FMath::Clamp(Combat.GetFrame()/FMath::Max(1,Combat.Active->EndFrame),0.f,1.f);
		DrawCharge(V,Frost,A,B,float(Now),Charge);
		Location = FMath::Lerp(A,B,.65);
		Power = Charge*3.f;
	}
	for (const auto& Echo : Afterglows)
		Flight(V,Echo.At,Echo.Direction,Echo.Travel,Echo.Width,Echo.bFull,float(Now-Echo.Start));
	for (const auto& Wave : Waves)
	{
		const bool bFull = Wave.ID == TEXT("Katana.FullWave");
		Flight(V,Wave.Pos,Wave.Direction,Wave.Travel,Wave.Width,bFull,0.f);
		Location = Wave.Pos;
		Tint = Frost.Edge;
		Power = bFull ? 14.f : 7.f;
	}
	Ink.Apply(Surface,0);
	Light.Apply(Surface,1);
	Glass.Apply(Surface,2);

	if (Power>.05f && GhostFeedback::Lights())
	{
		if (!Radiance)
		{
			Radiance = NewObject<UPointLightComponent>(GetOwner(),NAME_None,RF_Transient);
			Radiance->SetMobility(EComponentMobility::Movable);
			Radiance->SetCastShadows(false);
			Radiance->SetIntensityUnits(ELightUnits::Candelas);
			Radiance->RegisterComponent();
		}
		Radiance->SetWorldLocation(Location);
		Radiance->SetLightColor(Tint);
		Radiance->SetAttenuationRadius(Waves.IsEmpty() ? 218.f : 359.f);
		Radiance->SetIntensity(Power*(GhostFeedback::Full() ? 1.f : .46f));
		Radiance->SetVisibility(true);
	}
	else if (Radiance) Radiance->SetVisibility(false);
	return true;
}
