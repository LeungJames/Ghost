#include "GhostMoonVisuals.h"

namespace GhostMoonVisuals
{
static const FLinearColor Shadow(.005f,.001f,.023f);
static const FLinearColor Violet(.325f,.058f,1.f);
static const FLinearColor Lilac(.64f,.34f,1.f);
static const FLinearColor Silver(.895f,.88f,1.f);

void FView::Trail(const FBlade& Blade) const
{
	const auto& Path = Blade.Samples;
	if (Path.Num() < 2) return;
	// Each tip leaves a separate wake. Both strands stay attached to the actual cutting edge
	// when the blade spins or turns edge-on. The darker band keeps the silver core legible.
	for (int32 End = 0; End < 2; ++End)
	{
		for (int32 I = 0; I < Path.Num(); ++I)
		{
			const auto& S = Path[I];
			const float T = float(Now-S.Start)/S.Life();
			const float Alpha = (1.f-T*T)*(S.bRecall ? 1.f : .81f);
			const FVector P = S.Tip[End];
			const FVector D = (P - S.Center).GetSafeNormal();
			const float Width = (S.bRecall ? 22.f : 15.f)*(1.f-.78f*T);
			Ink.Point(P-D*Width,Violet,0);
			Ink.Point(P-D*(.62f*Width),Shadow,Alpha*.91f);
			Ink.Point(P-D*2.,Shadow,Alpha);
			Ink.Point(P+D*4.,Violet,0);
			Light.Point(P-D*(S.bRecall ? 7. : 4.),Violet,0);
			Light.Point(P-D*2.,Violet,Alpha*.35f);
			Light.Point(P,Silver,Alpha*.68f);
			Light.Point(P+D*1.8,Lilac,0);
			Light.Point(P+D*4.,Violet,Alpha*.10f);
			Light.Point(P+D*11.,Lilac,0);
			if (I && Path[I-1].Stroke == S.Stroke)
			{
				Ink.Bridge(4);
				Light.Bridge(6);
			}
		}
	}
	// A slim, camera-facing return cut stays readable when the interval between the
	// two blades is almost entirely along the view axis.
	for (int32 I = 0; I < Path.Num(); ++I)
	{
		const auto& S = Path[I];
		if (!S.bRecall) continue;
		const bool bPrev = I && Path[I-1].Stroke == S.Stroke;
		const bool bNext = I+1 < Path.Num() && Path[I+1].Stroke == S.Stroke;
		const FVector A = bPrev ? Path[I-1].Center : S.Center;
		const FVector B = bNext ? Path[I+1].Center : S.Center;
		const FVector Side = Eye.Cross(B-A).GetSafeNormal(UE_SMALL_NUMBER,Up);
		const float Fade = 1.f-float(Now-S.Start)/S.Life();
		Ink.Point(S.Center-Side*13.,Violet,0);
		Ink.Point(S.Center-Side*8.,Shadow,Fade*.88f);
		Ink.Point(S.Center,Shadow,Fade);
		if (bPrev) Ink.Bridge(3);
		Light.Point(S.Center-Side*9.,Violet,0);
		Light.Point(S.Center-Side*2.,Violet,Fade*.35f);
		Light.Point(S.Center,Silver,Fade*.65f);
		Light.Point(S.Center+Side*3.,Lilac,0);
		if (bPrev) Light.Bridge(4);
	}
	const int32 Count = FMath::RoundToInt(9.f*Density);
	for (int32 I = 0; I < Count; ++I)
	{
		const float T = FMath::Frac(float(Now*5.8)+I*.618034f);
		const int32 Index = FMath::RoundToInt((Path.Num()-1)*(1.f-T));
		const auto& S = Path[Index];
		const FVector K = (S.Tip[I%2]-S.Center).GetSafeNormal();
		const FVector Travel = K*(9.+I%4*5.) + Eye.Cross(K)*(I%3 ? 14. : -17.);
		const FVector At = S.Tip[I%2] + Travel*T - FVector::UpVector*(T*T*8.);
		const float Fade = FMath::Sin(T*UE_PI)*(1.f-float(Now-S.Start)/S.Life());
		Light.Star(At,Travel*.33,Eye.Cross(Travel).GetSafeNormal()*1.8,
			I%3 ? Lilac : Silver,Fade*.74f);
	}
}

void FView::Edge(const FTransform& Pose, bool bCut, bool bRecall, double ExpiringSince) const
{
	const bool bWarning = ExpiringSince >= 0.;
	if (!bWarning && !bCut) return;
	const float Pulse = bWarning ? .18f+.82f*FMath::Square(FMath::Cos(float(Now-ExpiringSince)*UE_PI*5.f)) : 1.f;
	const float Strength = Pulse*(bRecall || bWarning ? .81f : .60f);
	const FVector Core = Pose.TransformPosition(FVector(0,2,0)) + Eye*4.;
	const float Size = bWarning ? 10.f+Pulse*17.f : 16.f;
	Light.Halo(Core,Right*Size,Up*Size,Violet,Strength*.6f);
	Light.Star(Core,Right*Size,Up*2.5,Silver,Strength);
	Light.Star(Core,Up*Size*.77,Right*2.,Lilac,Strength);
	const FVector Across = Pose.GetUnitAxis(EAxis::Y);
	// Match the FBX's curved bevel rather than drawing a straight line between the tips.
	const int32 Steps = Density < .75f ? 14 : 24;
	for (int32 I = 0; I <= Steps; ++I)
	{
		const double T = double(I)*2./Steps - 1.;
		const double Y = 14.-27.68*FMath::Pow(FMath::Abs(T),2.42);
		const FVector P = Pose.TransformPosition(FVector(T*40.,Y,0.)) + Eye*.63;
		Light.Point(P-Across*2.6,Violet,0);
		Light.Point(P,Silver,Strength);
		Light.Point(P+Across*(bWarning ? 8. : 4.),Violet,0);
		if (I) Light.Bridge(3);
	}
}

void FView::Tether(FVector Origin, FVector Tip, int32 Side, bool bRecall) const
{
	const FVector Axis = Tip-Origin;
	const float Span = float(Axis.Size());
	const float Strength = FMath::SmoothStep(36.f,146.f,Span)*(bRecall ? .65f : .45f);
	if (Strength <= 0.f) return;
	const FVector Lateral = Eye.Cross(Axis).GetSafeNormal(UE_SMALL_NUMBER,Right);
	const int32 N = Density >= .75f ? 16 : 9;
	const float Phase = float(Now*26.) + Side*21.f;
	const float Drift = FMath::Min(Span*.063f,14.f);
	for (int32 I = 0; I <= N; ++I)
	{
		const float U = float(I)/N;
		const float K = FMath::Sin(UE_PI*U);
		const float Noise = FMath::Sin(Phase+I*43.f)*FMath::Cos(Phase*.72f+I*17.f);
		const float Wave = (Side ? .86f : -.86f) + Noise*.55f;
		const FVector P = Origin+Axis*U + Lateral*(Drift*K*Wave);
		const float Pulse = FMath::Square(.5f+.5f*FMath::Cos((bRecall ? -1.f : 1.f)*U*10.f-Phase*.55f));
		const float Alpha = Strength*(.48f+.52f*Pulse);
		Light.Point(P-Lateral*4.5,Violet,0);
		Light.Point(P-Lateral*.74,Violet,Alpha*.44f);
		Light.Point(P,bRecall ? Silver : Lilac,Alpha*.78f);
		Light.Point(P+Lateral*1.4,Violet,0);
		if (I) Light.Bridge(4);
	}
}

void FView::Contact(const FContact& Hit) const
{
	const float Age = float(Now-Hit.Start);
	const float T = Age/Hit.Life();
	const float Fade = 1.f-FMath::SmoothStep(.07f,1.f,T);
	const float Wave = 1.f-FMath::Square(1.f-T);
	const float Flash = 1.f-FMath::SmoothStep(0.f,.081f,Age);
	const FVector P = Hit.Point+Hit.Normal*(Hit.bGround ? .5 : 5.);
	const FVector Projected = FVector::VectorPlaneProject(Hit.Along,Hit.Normal);
	const FVector Along = Projected.SizeSquared() > .04 ? (Projected+Hit.Along*.34).GetSafeNormal()
		: Right.RotateAngleAxis(Hit.Seed%2 ? 31.f : -37.f,Hit.Normal);
	const FVector Across = Along.Cross(Hit.Normal).GetSafeNormal(UE_SMALL_NUMBER,Up);
	const float Span = Hit.bGround ? 172.f : Hit.bHeavy ? 129.f : 79.f;
	const float Size = Hit.bHeavy ? 1.41f : 1.f;
	// A small, rapidly closing shear follows the resolved sweep direction. A
	// cross-cut on landing lies on the actual floor even when no enemy was hit.
	for (int32 I=0; I<(Hit.bHeavy ? 2 : 1); ++I)
	{
		const float Tilt = Hit.bGround ? (I ? -37.f : 45.f) : I ? -66.f : 0.f;
		const FVector A = Along.RotateAngleAxis(Tilt,Hit.Normal);
		const FVector N = Across.RotateAngleAxis(Tilt,Hit.Normal);
		const FVector Mid = P + (Hit.bGround ? Along*26. : N*(I ? -5. : 5.));
		const float Bend = Hit.bGround ? 5.f : I ? -24.f : 18.f;
		const FRift Cut{Mid,A,N,Span*(I ? .89f : 1.f),Bend,Size*(I ? 3.6f : 5.2f)};
		Rift(Cut,Hit.Seed+I,FMath::Min(1.f,.55f+Age*18.f),Fade,Fade,Flash);
	}
	if (Flash > 0.f)
	{
		Light.Star(P,Along*(Span*.83),Across*6.,Silver,Flash*.89f);
		Light.Star(P,Across*(32.f*Size),Along*3.,Lilac,Flash*.74f);
	}
	const int32 Count = FMath::RoundToInt(Density*(Hit.bHeavy ? 32.f : 11.f));
	FRandomStream Random(Hit.Seed);
	for (int32 I=0; I<Count; ++I)
	{
		const FVector Direction = Random.VRand();
		const FVector D = (Direction+(Hit.bGround ? Hit.Normal*.83 : Along*.62)).GetSafeNormal();
		const FVector N = Eye.Cross(D).GetSafeNormal(UE_SMALL_NUMBER,Up);
		const FVector Point = P+D*((.06f+Wave)*Size*Random.FRandRange(26.f,93.f))
			-FVector::UpVector*(T*T*(Hit.bGround ? 67. : 33.));
		const float Length = Random.FRandRange(5.f,17.f)*Size*(1.f-T);
		if (Hit.bHeavy && I%3 == 1)
			Prism(Point,D,Length*.75f,T*470.f+I,Fade);
		else
			Light.Star(Point,D*Length,N*FMath::Min(Length*.33f,3.1f),I%3 ? Lilac : Silver,Fade*.85f);
	}
}
}
