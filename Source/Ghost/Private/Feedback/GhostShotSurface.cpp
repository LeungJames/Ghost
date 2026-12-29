#include "GhostWeaponVisuals.h"

namespace GhostWeaponVisuals
{
void FView::Tracer(const FRound& Shot) const
{
	const FVector Ray = Shot.End - Shot.Start;
	const FVector Dir = Ray.GetSafeNormal(UE_SMALL_NUMBER, -ToEye);
	const FVector Across = FVector::CrossProduct(Dir, ToEye).GetSafeNormal(UE_SMALL_NUMBER, Right);
	const FVector Other = FVector::CrossProduct(Dir, Across);
	const FLinearColor Ice(.061f,.42f,1.f);
	const FLinearColor Core(.72f,.94f,1.f);
	const FLinearColor Flame(1.f,.22f,.008f);
	const FLinearColor Gold(1.f,.75f,.23f);
	const float Beam = 1.f - FMath::SmoothStep(.006f,.095f,Shot.Age);
	const bool bVolley = Shot.bVolley && GhostFeedback::SpatialImpacts();
	const float Flash = 1.f - FMath::SmoothStep(.012f,bVolley ? .052f : .072f,Shot.Age);
	const float T = Shot.Age/Shot.Life;
	if (Beam > 0.f && !Ray.IsNearlyZero())
	{
		// Preserve a bright center over the whole segment, even at short range.
		for (int32 I = 0; I <= 3; ++I)
		{
			const float Offset = I == 0 ? 0.f : I == 1 ? .07f : I == 2 ? .94f : 1.f;
			const float A = I == 0 || I == 3 ? Beam*.41f : Beam;
			const FVector P = Shot.Start + Ray*Offset;
			Light.Point(P - Across*5., Ice, 0);
			Light.Point(P - Across*1.2, Ice, A*.15f);
			Light.Point(P, Core, A*.74f);
			Light.Point(P + Across*1.2, Ice, A*.15f);
			Light.Point(P + Across*5., Ice, 0);
			if (I) Light.Bridge(5);
		}
	}
	const FVector Muzzle = Shot.Start;
	if (Flash > 0.f)
	{
		Light.Halo(Muzzle, Right*31, Up*31, Flame, Flash*(bVolley ? .40f : .53f));
		Light.Star(Muzzle + Dir*17, Dir*26, Across*9, Flame, Flash*.77f);
		Light.Star(Muzzle + Dir*11, Dir*14, Across*5, Gold, Flash*.99f);
		Light.Star(Muzzle, Across*22, Dir*7, Flame, Flash*.72f);
	}
	if (Shot.bVolley)
	{
		const float Ring = 1.f - FMath::SmoothStep(.01f,.145f,Shot.Age);
		Light.Ring(Muzzle + Dir*(8 + 36*T), Across, Other, 6 + T*51, 5, Flame, Gold, Ring*.54f);
	}
	FRandomStream Rng(Shot.Seed);
	const int32 Sparks = Count(6);
	for (int32 I = 0; I < Sparks; ++I)
	{
		const float Angle = Rng.FRandRange(0.f, UE_TWO_PI);
		const FVector Forward = Dir*Rng.FRandRange(.5f,1.4f) + Across*FMath::Sin(Angle) + Other*FMath::Cos(Angle);
		const FVector At = Muzzle + Forward*(T*Rng.FRandRange(25.f,65.f)) + FVector::UpVector*(T*6);
		Fragment(At, Forward*3.8, .85f, I%2 ? Gold : Flame, FMath::Square(1.f-T), true);
	}
	Smoke(Muzzle + Dir*(8 + T*31) + Up*(T*23), 10 + 21*T, (1.f-T)*.53f);
	Smoke(Muzzle + Dir*(4 + T*20) + Up*(T*35), 8 + 14*T, (1.f-T)*.36f);
}

void FView::Skid(const FSkid& Dust) const
{
	const FVector UpAxis = FVector::UpVector;
	const FVector Across = FVector::CrossProduct(UpAxis, Dust.Along).GetSafeNormal();
	const float T = Dust.Age/Dust.Life;
	const float Fade = 1.f - T;
	const float R = Dust.Width;
	const FLinearColor Mark(.022f,.022f,.027f);
	FRandomStream Rng(Dust.Seed);
	for (int32 I = 0; I < 2; ++I)
	{
		const FVector Foot = Dust.Origin + Across*(R*(I ? .36f : -.36f));
		const FVector Center = Foot - Dust.Along*.51;
		Ink.Star(Center, Dust.Along*.86, Across*(R*.16f), Mark, Fade*.69f);
		Ink.Star(Center - Across*3, Dust.Along*.64, Across*1.7, FLinearColor(.34f,.29f,.22f), Fade*.48f);
	}
	const int32 Clouds = Count(3);
	for (int32 I = 0; I < Clouds; ++I)
	{
		const float Side = Rng.FRandRange(-1.f,1.f);
		const FVector Drift = Across*(R*Side*(T+.37f)) + UpAxis*(R*(T*.65f + .17f)) - Dust.Along*T;
		Smoke(Dust.Origin + Drift, R*(.45f + T*.98f), Fade*Rng.FRandRange(.28f,.57f));
	}
}
}
