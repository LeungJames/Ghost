#include "Feedback/GhostClashFeedbackComponent.h"

#include "Engine/World.h"
#include "Feedback/GhostClashProfile.h"
#include "GhostSurfaceBatch.h"

namespace GhostGuardFX
{
using GhostSlash::FBatch;
using Style = EGhostGuardStyle;
using Outcome = EGhostGuardOutcome;
static const FLinearColor Silver(.61f,.8f,1.f);
static const FLinearColor Gold(1.f,.57f,.085f);
static const FLinearColor Fracture(1.f,.034f,.013f);

static FLinearColor Tint(Style Weapon)
{
	switch (Weapon)
	{
	case Style::Ember: return {1.f,.085f,.01f};
	case Style::Fist: return {1.f,.31f,.024f};
	case Style::Axe: return {.94f,.008f,.027f};
	case Style::Staff: return {.45f,.087f,1.f};
	case Style::Orbit: return {.65f,.35f,1.f};
	case Style::Briar: return {.06f,1.f,.285f};
	default: return {.032f,.61f,1.f};
	}
}

// Tapered arc, with independently fading ends. Flipping its minor axis gives a second crescent.
static void Arc(FBatch& Batch,FVector P,FVector X,FVector Y,float From,float Sweep,float Width,
	FLinearColor Color,float Alpha)
{
	if (Alpha <= 0.f) return;
	for (int32 I=0; I<=18; ++I)
	{
		const float T = float(I)/18.f;
		const float A = From + Sweep*T;
		const float W = 4*T*(1-T);
		const FVector D = X*FMath::Cos(A) + Y*FMath::Sin(A);
		const FVector Edge = D.GetSafeNormal()*Width*W;
		Batch.Point(P+D-Edge,Color,0);
		Batch.Point(P+D,Color,W*Alpha);
		Batch.Point(P+D+Edge*.29,Color,0);
		if (I) Batch.Bridge(3);
	}
}

static void Pulse(FBatch& Light,FBatch& Prism,FVector P,FVector X,FVector Y,float Age,float Radius)
{
	const float Life = FMath::Clamp(Age/.24f,0.f,1.f);
	if (Life >= 1.f) return;
	const float Fade = 1.f-FMath::SmoothStep(.17f,1.f,Life);
	const float R = Radius*(1.f-.86f*FMath::Square(1.f-Life));
	for (int32 I=0; I<7; ++I)
	{
		const float Start = I*UE_TWO_PI/7.f + .21f*Life;
		const float Sweep = .98f-Life*(I%2 ? .62f : .32f);
		const float Offset = R*(1.f + .042f*Life*FMath::Sin(I*2.7f));
		Arc(Light,P,X*Offset,Y*Offset,Start,Sweep,7.f,Gold,Fade*.52f);
		Arc(Light,P,X*Offset,Y*Offset,Start,Sweep,2.1f,FLinearColor::White,Fade);
		if (GhostFeedback::Full() && GhostFeedback::ScreenFX())
			Arc(Prism,P,X*Offset,Y*Offset,Start,Sweep,13.f,Silver,Fade*.19f);
	}
}

static void Signature(FBatch& Ink,FBatch& Light,Style Weapon,FVector P,FVector X,FVector Y,
	float Age,bool bParry)
{
	const float T = Age/(bParry ? .225f : .148f);
	if (T >= 1.f) return;
	const float Fade = (1.f-FMath::SmoothStep(.14f,1.f,T))*(bParry ? 1.f : .68f);
	const float R = (bParry ? 53.f : 29.f)*(.58f+T);
	const FLinearColor Color = Tint(Weapon);
	switch (Weapon)
	{
	case Style::Staff:
	{
		FRandomStream Noise(108 + FMath::FloorToInt(Age*39));
		for (int32 J=0; J<(bParry ? 5 : 3); ++J)
		{
			const float A = J*2.39f;
			const FVector D = X*FMath::Cos(A)+Y*FMath::Sin(A);
			const FVector Side = Y*FMath::Cos(A)-X*FMath::Sin(A);
			for (int32 I=0; I<=8; ++I)
			{
				const FVector At = P + D*(R*I*.18f) + Side*Noise.FRandRange(-R*.13f,R*.13f);
				Light.Point(At-Side*3,Color,0);
				Light.Point(At,I%2 ? Silver : Color,Fade*(1.f-I*.125f));
				Light.Point(At+Side*2,Color,0);
				if (I) Light.Bridge(3);
			}
		}
		break;
	}
	case Style::Briar:
		Light.Ring(P,X,Y,R,4.f,Color,Color,Fade*.77f);
		for (int32 I=0; I<8; ++I)
		{
			const float A = I*UE_PI/4.f+T;
			const FVector D = X*FMath::Cos(A)+Y*FMath::Sin(A);
			const FVector Stem = Y*FMath::Cos(A)-X*FMath::Sin(A);
			Light.Star(P+D*R,(D+Stem*.42)*R*.28,Stem*3,Color,Fade);
			Arc(Light,P,X*R,Y*R*.72,A,.77f,3.f,Color,Fade);
		}
		break;
	case Style::Orbit:
		for (int32 I : {-1,1})
			Arc(Light,P-X*R*.42,(X+Y*I)*R*.64,(Y-X*I)*R*.52,-1.36f,2.72f,10.f,Color,Fade);
		break;
	case Style::Fist:
		for (int32 I : {0,1})
			Arc(Light,P,X*R,Y*R*.8,I*UE_PI-.99f,2.3f,12.f,Color,Fade);
		break;
	case Style::Axe:
		Ink.Halo(P,X*R*1.4,Y*R,FLinearColor::Black,Fade*.83f);
		for (int32 I=0; I<3; ++I)
			Light.Star(P+Y*((I-1)*8),X*R*(1.21-.2*I)+Y*(I*3),Y*3.2,Color,Fade);
		break;
	default:
		Light.Star(P,X*R*1.75,Y*5,Color,Fade);
		Light.Star(P,X*R*1.33,Y*1.5,FLinearColor::White,Fade);
		Arc(Light,P-Y*R*1.3,X*R*1.5,Y*R*1.28,.25f,2.62f,6.f,Color,Fade*.82f);
		break;
	}
}

// The random draws for each spark are independent of its age. Expired neighbours
// cannot change the trajectory of a later particle in the batch.
static void Spray(FBatch& Ink,FBatch& Light,FVector P,FVector Axis,FVector View,Style Weapon,
	Outcome Kind,bool bHeavy,float Age,int32 Seed,int32 Count)
{
	const bool bParry = Kind == Outcome::Parry, bBreak = Kind == Outcome::Break;
	const FLinearColor Accent = Tint(Weapon);
	FRandomStream Random(Seed);
	for (int32 I=0; I<Count+Count/2; ++I)
	{
		const bool bChip = I>=Count;
		const float Angle = (bParry || bBreak) ? Random.FRandRange(-180,180)
			: Random.FRandRange(-63,63)+(I%4 ? 0.f : 180.f);
		const FVector Dir = Axis.RotateAngleAxis(Angle,View) + View*Random.FRandRange(-.42f,.46f);
		const float Speed = Random.FRandRange(.45f,1.f)*(bChip ? 318.f : bParry ? 1230.f : bHeavy ? 765.f : 554.f);
		const float Life = Age / (Random.FRandRange(.52f,1.f)*(bChip ? .45f : bParry ? .32f : bHeavy ? .26f : .18f));
		const float Spin = Random.FRandRange(-720,720);
		if (Life >= 1.f) continue;
		const float Fade = 1.f-FMath::SmoothStep(.21f,1.f,Life);
		const FVector At = P + Dir*Speed*(Age+.022f) - FVector::UpVector*(Age*Age*(bChip ? 739 : 390));
		const FLinearColor Color = bBreak ? Fracture : I%5==0 ? Accent : bParry ? Gold : I%4 ? Silver : FLinearColor(1,.37f,.08f);
		if (bChip)
		{
			const FVector Tip = Dir.RotateAngleAxis(Spin*Age,View)*(bBreak ? 11.f : bParry ? 5.f : 3.f);
			const FVector Edge = View.Cross(Tip)*.39;
			const int32 Start = Ink.V.Num();
			Ink.Point(At+Tip,Color,Fade);
			Ink.Point(At-Tip-Edge,FLinearColor::Black,Fade);
			Ink.Point(At+Edge,Color,Fade*.5f);
			Ink.Indices.Append({Start,Start+1,Start+2});
			Light.Star(At,Tip,Edge,Color,Fade*.68f);
		}
		else
		{
			const FVector Tail = Dir*((Speed*.037f+2.f)*(1.f-Life));
			const FVector Side = View.Cross(Dir)*(bParry || bHeavy ? 1.8 : 1.15);
			Light.Star(At,Tail,Side,Color,Fade);
			Light.Star(At+Tail*.38,Tail*.58,Side*.48,bBreak ? Fracture : FLinearColor::White,Fade);
		}
	}
}

static void Scuff(FBatch& Ink,FBatch& Light,FVector Foot,FVector Push,float Travel,
	float Age,bool bHeavy,bool bBraced,int32 Seed)
{
	const float Fade = (1.f-FMath::SmoothStep(.055f,.31f,Age))*(bBraced ? 1.f : bHeavy ? .74f : .4f);
	if (Fade <= 0.f) return;
	const FVector Side = Push.Cross(FVector::UpVector);
	FRandomStream Noise(Seed);
	for (int32 Sign : {-1,1})
	{
		const FVector Base = Foot + Side*(Sign*15) + Push*(Sign*9);
		const FVector End = Base+Push*Travel;
		Ink.Star((End+Base)*.5,Push*(Travel*.6),Side*4,FLinearColor::Black,Fade);
		Light.Star((End+Base)*.5,Push*(Travel*.52),Side*1.2,Silver,Fade*.35f);
		const int32 Count = FMath::RoundToInt((bBraced ? 7 : bHeavy ? 5 : 2)*GhostFeedback::ParticleScale());
		for (int32 I=0; I<Count; ++I)
		{
			const FVector At = FMath::Lerp(Base,End,Noise.FRand()) + Side*Sign*(Age*Noise.FRandRange(53,146)) +
				FVector::UpVector*(Age*Noise.FRandRange(25,88));
			const float Size = 8.f+Age*64.f;
			Ink.Halo(At,Side*Size,FVector::UpVector*Size,FLinearColor(.31f,.28f,.24f),Fade*.49f);
			Light.Star(At,Side*4,FVector::UpVector,Silver,Fade*.41f);
		}
	}
}
}

void UGhostClashFeedbackComponent::DrawGuards(GhostSlash::FBatch& Ink,GhostSlash::FBatch& Light,
	GhostSlash::FBatch& Prism,const FVector& ToView,const FVector& Right,const FVector& Up)
{
	using namespace GhostGuardFX;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	for (const auto& B : Bursts)
	{
		const float Age = float(Now-B.Start);
		const bool bParry = B.Outcome == Outcome::Parry, bBreak = B.Outcome == Outcome::Break;
		if (B.bGrounded && !bParry && GhostFeedback::Ground())
			Scuff(Ink,Light,B.Foot,B.Push,B.Slide,Age,B.bHeavy || bBreak,B.bBraced,B.Seed);
		if (!GhostFeedback::Contact()) continue;
		const int32 First = Light.V.Num();
		const FVector X = FVector::VectorPlaneProject(B.Reflected,ToView).GetSafeNormal(UE_SMALL_NUMBER,Right);
		const FVector Y = ToView.Cross(X);
		const FVector P = B.Center+ToView*4;
		const float Flash = 1.f-FMath::SmoothStep(.018f,bParry ? .119f : .079f,Age);
		const float R = bParry ? (B.bIntermediate ? 38.f : 123.f) : bBreak ? 58.f : B.bHeavy ? 46.f : 29.f;
		const FLinearColor Color = bParry ? Gold : bBreak ? Fracture : Silver;
		if (Flash > 0.f)
		{
			Light.Halo(P,X*R*.57,Y*R*.34,Color,Flash*.68f);
			Light.Star(P,X*R,Y*(R*.074),bBreak ? Color : FLinearColor::White,Flash);
			Light.Star(P,Y*R*.68,X*(R*.044),Color,Flash);
		}
		if (bParry && !B.bIntermediate)
		{
			const FVector Plane = B.Normal.Dot(ToView)<0 ? -B.Normal : B.Normal;
			const FVector N = (Plane+ToView*.48).GetSafeNormal();
			const FVector Across = N.Cross(Up).GetSafeNormal(UE_SMALL_NUMBER,Right);
			Pulse(Light,Prism,P,Across,N.Cross(Across),Age,Profile->RingRadius);
		}
		if (!bBreak && !B.bIntermediate && B.Outcome != Outcome::None) Signature(Ink,Light,B.Style,P,X,Y,Age,bParry);
		Spray(Ink,Light,P,X,ToView,B.Style,B.Outcome,B.bHeavy,Age,B.Seed,
			FMath::RoundToInt(B.Sparks*GhostFeedback::ParticleScale()));
		Light.SparkGain(First,bBreak ? 12.f : B.bIntermediate ? 3.1f : bParry ? 8.5f : B.bHeavy ? 4.f : 2.85f);
	}
}
