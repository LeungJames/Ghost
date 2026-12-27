#include "Training/GhostEncoreComponent.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "GlobalRenderResources.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"

namespace GhostEncoreHUD
{
using V = FVector2D;
using Color = FLinearColor;

const Color Ink(.003f,.004f,.014f,.91f);
const Color Gold(1.f,.71f,.25f);
const Color Pale(.75f,.86f,1.f);
const Color Palette[] = {
	Color(.19f,.83f,1.f), Color(1.f,.35f,.05f), Color(1.f,.035f,.11f),
	Color(1.f,.8f,.29f), Color(.78f,.36f,1.f), Color(.35f,.46f,1.f) };
const TCHAR* const Names[] = { TEXT("KAT"), TEXT("FIST"), TEXT("AXE"), TEXT("GUN"), TEXT("MAG"), TEXT("ORB") };
const TCHAR* const Titles[] = { TEXT("DUSK"), TEXT("CRESCENT"), TEXT("HALO"), TEXT("FLARE"),
	TEXT("CORONA"), TEXT("NOVA"), TEXT("ECLIPSE") };

static V Radial(double Turns)
{
	const double Angle = Turns*UE_TWO_PI;
	return V(FMath::Sin(Angle),-FMath::Cos(Angle));
}

// Batch the corona, dial, weapon sigils and the run's sixty-second trace together.
struct FPlate
{
	V Origin;
	float Unit;
	TArray<FCanvasUVTri> Tris;
	void Tri(V A,V B,V C, Color Face, Color Edge)
	{
		auto& T = Tris.AddDefaulted_GetRef();
		T.V0_Pos = (Origin+A)*Unit;
		T.V1_Pos = (Origin+B)*Unit;
		T.V2_Pos = (Origin+C)*Unit;
		T.V0_Color = Face;
		T.V1_Color = T.V2_Color = Edge;
	}
	void Quad(V A,V B,V C,V D,Color Tint)
	{
		Tri(A,B,C,Tint,Tint);
		Tri(C,D,A,Tint,Tint);
	}
	void Rect(double L,double T,double R,double B,Color Tint)
	{
		Quad(V(L,T),V(R,T),V(R,B),V(L,B),Tint);
	}
	void Glow(V Center, double Radius, Color Tint, Color Edge)
	{
		for (int32 I=0; I<48; ++I)
			Tri(Center,Center+Radius*Radial(I/48.),Center+Radius*Radial((I+1)/48.),Tint,Edge);
	}
};
}

void UGhostEncoreComponent::Draw(UCanvas& Canvas,float Unit) const
{
	if (State==EPhase::Off) return;
	using namespace GhostEncoreHUD;
	const bool bResult = State==EPhase::Results;
	const bool bReady = IsArmed();
	const bool bComplete = Run.Lit==(1<<Voices)-1;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const double Elapsed = bResult ? Seconds : bReady ? 0. : FMath::Clamp(Now-Run.Start,0.,Seconds);
	const float Pulse = IsRunning() ? 1.f-FMath::SmoothStep(.0f,.32f,float(Now-Run.Last)) : 0.f;
	const float Rise = IsRunning() ? 1.f-FMath::SmoothStep(.04f,.55f,float(Now-Run.Rise)) : 0.f;
	const int32 Level = bResult ? Run.Peak : Run.Tier;
	const Color Tone = bComplete ? Gold : FMath::Lerp(Pale,Color(1.f,.105f,.06f),Level/6.f);
	const float X = Canvas.SizeX/Unit-155.f;
	FPlate P{V(X,Canvas.SizeY/Unit*.32),Unit,{}};
	P.Tris.Reserve(580);
	const V Sun(58,3);
	const double R = 30.+Pulse*2.;
	P.Rect(-106,-61,106,-38,Ink);
	P.Rect(-106,-61,-103,-38,Tone);
	P.Quad(V(-106,-33),V(13,-33),V(1,31),V(-106,31),Ink);
	P.Rect(-106,44,106,68,Ink);
	P.Rect(-106,72,106,bResult ? 175 : bReady ? 144 : 108,Ink);
	P.Glow(Sun,R+16.,Tone,Tone.CopyWithNewOpacity(0.f));
	P.Glow(Sun,R,Color(.004f,.006f,.013f),Color(.018f,.012f,.04f));
	const double Link = Run.Momentum && IsRunning() ? FMath::Clamp(1.-(Now-Run.Last)/LinkTime,0.,1.) : 1.;
	for (int32 I=0; I<60; ++I)
	{
		const V A = Radial(I/60.), B = Radial((I+.84)/60.);
		const double Len = I%5 ? 2. : 4.;
		const Color Ring = I<Link*60 ? Tone : Ink;
		P.Quad(Sun+R*A,Sun+(R+Len)*A,Sun+(R+Len)*B,Sun+R*B,Ring);
		if (I%2==0 && Rise>0.f)
		{
			const double Wave = FMath::Square(FMath::Cos(Now*2.3+I*.76));
			P.Tri(Sun+(R+Len+(4.+15.*Rise)*Wave)*A,Sun+R*A,Sun+R*B,Tone.CopyWithNewOpacity(0.f),Tone);
		}
	}
	P.Glow(Sun+(R+1.)*Radial(Link),4.+3.*Pulse,Color::White,Color(1.f,1.f,1.f,0.f));

	const int32 Stage = FMath::Min(Level,Tiers-2);
	const float Progress = bResult || Level==Tiers-1 ? 1.f :
		float(Run.Momentum-Thresholds[Stage])/(Thresholds[Stage+1]-Thresholds[Stage]);
	P.Rect(-106,32,1,35,Ink);
	P.Rect(-106,32,-106.+107.*Progress,35,Tone);
	for (int32 I=0; I<Voices; ++I)
	{
		const double L = -104.+I*35.;
		const bool bLit = (Run.Lit & (1<<I))!=0;
		const Color C = bLit ? Palette[I] : bReady ? Palette[I]*.54f : Color(.08f,.095f,.14f);
		P.Quad(V(L,82),V(L+3,75),V(L+32,75),V(L+29,82),C);
		if (bLit && Run.Previous==I) P.Rect(L,84,L+29,85,Color::White);
	}
	if (bResult)
	{
		for (int32 I=0; I<60; ++I)
		{
			const double L = -102.+I*3.4;
			P.Rect(L,138,L+2.5,139,Pale);
			for (int32 J=0; J<Voices; ++J)
				if (Run.Trace[I] & (1<<J)) P.Rect(L,112+J*4,L+2.8,116+J*4,Palette[J]);
		}
	}
	FCanvasTriangleItem Plate(FCanvasUVTri(),GWhiteTexture);
	Plate.BlendMode = SE_BLEND_Translucent;
	Plate.TriangleList = MoveTemp(P.Tris);
	Canvas.DrawItem(Plate);

	auto Text = [&](const FString& S,float OffsetX,float Y,float Height,Color Tint,float Align=.5f)
	{
		const FSlateFontInfo Font(UEngine::GetMediumFont(),Height*Unit*.72f,Height>=15 ? TEXT("Bold") : TEXT("Regular"));
		FCanvasTextItem Item((P.Origin+V(OffsetX,Y))*Unit,FText::FromString(S),Font,Tint);
		Item.bCentreX = Align>.0f;
		Item.bCentreY = true;
		Canvas.DrawItem(Item);
	};
	Text(bResult ? TEXT("ENCORE  /  FINAL") : TEXT("E N C O R E"),-96,-50,15,Tone,0.f);
	Text(FString::Printf(TEXT("%04.1f s"),Seconds-Elapsed),71,-50,16,Elapsed>53 ? Gold : Color::White);
	Text(Titles[Level],-97,-22,15,Tone,0.f);
	Text(FString::Printf(TEXT("%06d"),Run.Score),-97,-2,24,Color::White,0.f);
	const int32 N = Run.Splits.Num()-1;
	const bool bSplit = IsRunning() && Record->Splits.IsValidIndex(N);
	Text(bSplit ? FString::Printf(TEXT("PACE  %+d"),Run.Splits[N]-Record->Splits[N]) :
		FString::Printf(TEXT("BEST  %d"),Best()),-97,19,13,bSplit ? Gold : Pale,0.f);
	Text(FString::FromInt(bResult ? Run.Longest : Run.Streak),58,-4,31+3*Pulse,Color::White);
	Text(bResult ? TEXT("MAX") : TEXT("CHAIN"),58,16,12,Tone);
	if (bReady) Text(TEXT("LAND A HIT TO START"),0,56,14,Gold);
	else if (bResult) Text(Run.bRecord ? TEXT("NEW RECORD") : TEXT("TIME UP"),0,56,16,Gold);
	else if (Now-Run.Alignment<1.6) Text(TEXT("TOTAL ECLIPSE   +1200"),0,56,15,Gold);
	else if (!Run.Momentum) Text(TEXT("RELINK"),0,56,14,Pale);
	else Text(FString::Printf(TEXT("%s   +%d"),*Run.Callout,Run.Gain),0,56,15+Pulse,Gold);
	for (int32 I=0; I<Voices; ++I)
		Text(Names[I],-88+I*35,96,12,Run.Lit&(1<<I) ? Palette[I] : Pale);
	if (bReady)
	{
		Text(TEXT("LIGHT ALL SIX    +1200"),0,116,14,Gold);
		Text(TEXT("F6   /   CANCEL"),0,134,12,Pale);
	}
	if (bResult)
	{
		Text(FString::Printf(TEXT("%d HITS    %d PERFECT    %d HURT"),Run.Hits,Run.Defenses,Run.DamageTaken),0,149,13,Pale);
		Text(bComplete ? TEXT("TOTAL ECLIPSE    /    F6 RETRY") : TEXT("F6   /   RETRY"),0,165,12,Gold);
	}
}
