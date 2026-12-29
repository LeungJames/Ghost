#include "GhostWeaponVisuals.h"
#include "Components/SkeletalMeshComponent.h"

namespace GhostWeaponVisuals
{
void FView::Fragment(FVector At, FVector Ray, float Width, FLinearColor Tint, float Fade, bool bHot) const
{
	const FVector Cross = FVector::CrossProduct(ToEye, Ray).GetSafeNormal(UE_SMALL_NUMBER, Up)*Width;
	const int32 Base = Ink.V.Num();
	Ink.Point(At - Ray, Tint*.24f, Fade*.42f);
	Ink.Point(At + Cross, Tint, Fade);
	Ink.Point(At + Ray*.7, Tint, Fade);
	Ink.Point(At - Cross, Tint*.35f, Fade*.86f);
	Ink.Indices.Append({Base,Base+1,Base+2, Base,Base+2,Base+3});
	if (bHot) Light.Star(At, Ray*1.25, Cross*1.35, Tint, Fade*.61f);
}

void FView::Smoke(FVector P, float Size, float Alpha) const
{
	if (Alpha <= 0.f || Scale <= 0.f) return;
	const FLinearColor Ash(.13f,.12f,.114f);
	const int32 Center = Ink.V.Num();
	Ink.Point(P, Ash, Alpha);
	for (int32 I = 0; I <= 9; ++I)
	{
		const float Angle = UE_TWO_PI*I/9;
		const FVector D = Right*FMath::Cos(Angle) + Up*(FMath::Sin(Angle)*.81f);
		Ink.Point(P + D*Size, Ash, 0);
		if (I) Ink.Indices.Append({Center, Center+I, Center+I+1});
	}
}

void FView::Impact(const FBurst& Hit) const
{
	const bool bSword = Hit.Weapon == EWeapon::Katana;
	const bool bFist = Hit.Weapon == EWeapon::Fist;
	const bool bMage = Hit.Weapon == EWeapon::Mage;
	const bool bGun = Hit.Weapon == EWeapon::Gun;
	const bool bBlocked = Hit.bArmor && !Hit.bBreak;
	const FLinearColor Gold(1.f,.42f,.04f);
	const FLinearColor Tint = bGun ? Gold : Hue(Hit.Weapon);
	const bool bPolish = GhostFeedback::SpatialImpacts();
	const FLinearColor Core = FMath::Lerp(Tint, FLinearColor::White, Hit.bCluster ? .32f :
		bPolish && (bGun || bFist || Hit.Weapon == EWeapon::Axe) ? .50f : .72f);
	const float T = Hit.Age/Hit.Life;
	const float Size = Hit.Size * (bBlocked ? .68f : 1.f);
	const auto* AirMesh = Hit.AirMesh.Get();
	const float Flash = Hit.bCluster ? 1.f - FMath::SmoothStep(.018f,.074f,Hit.Age)
		: bPolish && bGun ? 1.f - FMath::SmoothStep(.016f,.060f,Hit.Age)
		: AirMesh ? 1.f - FMath::SmoothStep(.033f, .115f, Hit.Age)
		: 1.f - FMath::SmoothStep(.02f, Hit.bBreak ? .23f : Hit.bHeavy ? .28f : .21f, T);
	const float Glow = FMath::Square(1.f-T);
	// Skeletal contacts may lie just inside armor. Bias the glint toward the eye.
	const FVector P = AirMesh && Flash > 0.f
		? AirMesh->GetSocketTransform(Hit.AirBone).TransformPosition(Hit.AirOffset) + ToEye*30.
		: Hit.Origin + ToEye*(Hit.bWall ? 3. : Hit.bArmor || Hit.bBreak ? 24. : 13.) + Hit.Normal*(Hit.bWall ? 2 : 0);
	const FVector Cut = Hit.bCluster && bMage ? FVector::UpVector : Hit.Axis;
	const FVector Aim = FVector::VectorPlaneProject(Cut, ToEye).GetSafeNormal(UE_SMALL_NUMBER, Right);
	const FVector Across = FVector::CrossProduct(ToEye, Aim);
	if (Flash > 0.f)
	{
		if (AirMesh)
		{
			const float Spread = FMath::Clamp(Hit.Age / .115f, 0.f, 1.f);
			Light.Halo(P, Right*(21.*Size), Up*(21.*Size), Core, .68f*Flash);
			// Short outward rays stay legible against the continuous weapon trail.
			for (int32 I = 0; I < 7; ++I)
			{
				const FVector Ray = Aim.RotateAngleAxis(I*(360.f/7.f) + Hit.Seed%41, ToEye);
				const FVector Width = FVector::CrossProduct(ToEye, Ray);
				const double Reach = Size*(I%2 ? 22. : 30.)*(.62 + .65*Spread);
				Light.Star(P + Ray*Reach, Ray*(Reach*.86), Width*(3.4*Size*Flash), I%2 ? Core : Tint, Flash);
			}
		}
		const float Reach = (bGun ? 46.f : bSword ? 92.f : bPolish && Hit.Weapon == EWeapon::Axe ? 78.f : 55.f)*Size*(Hit.bHeavy ? 1.f : .62f);
		const float L = Reach * (.7f + .3f*Flash);
		Light.Star(P, Aim*L, Across*((bPolish && bSword ? 3.8f : 6.f)*Size), Core, Flash*.94f);
		if (Hit.bHeavy || bGun) Light.Star(P, Across*(L*.43f), Aim*(3.f*Size), Tint, Flash*.7f);
		Light.Halo(P, Aim*(L*.39f), Across*(L*.24f), Tint, Flash*.37f);
		if (bSword && !bBlocked)
		{
			const FVector Slash = Aim.RotateAngleAxis(29.f, ToEye);
			const FVector Side = FVector::CrossProduct(ToEye, Slash);
			Light.Star(P + Side*5., Slash*(L*.76f), Side*2., Tint, Flash*.41f);
			Light.Star(P - Side*6., Slash*(L*.55f), Side*1.3, Core, Flash*.6f);
		}
	}
	if (bFist && Hit.bHeavy && !bBlocked)
	{
		// Compression is expelled along the strike, with an opening behind the active fist.
		for (int32 I=0; I<7; ++I)
		{
			const FVector Ray = (Hit.Axis + Across.RotateAngleAxis(I*137,Hit.Axis)*(bPolish ? .62 : .83)).GetSafeNormal();
			const FVector At = P + Ray*((1-Glow)*96*Size);
			Flame(At,Ray*65+FVector::UpVector*(71*T),24.f*Glow,T*15+I,Glow*.86f);
			Smoke(At,27+48*T,Glow*.47f);
		}
	}

	FRandomStream Rng(Hit.Seed);
	const FVector Normal = Hit.Normal.GetSafeNormal(UE_SMALL_NUMBER, ToEye);
	const int32 CountChips = Count((Hit.bBreak ? 48.f : bBlocked ? 10.f : bGun ? 14.f : 25.f)*Hit.Density);
	for (int32 I = 0; I < CountChips; ++I)
	{
		const float A = Rng.FRandRange(0.f, UE_TWO_PI);
		const float Radius = Rng.FRandRange(.3f, 1.f);
		const float Speed = Rng.FRandRange(48.f, Hit.bBreak ? 198.f : 151.f)*Size;
		const float Lift = Rng.FRandRange(-.32f, .85f);
		const float RandomSize = Rng.FRandRange(.6f, 1.5f)*Size;
		const float Time = T*Rng.FRandRange(1.f, 1.6f);
		if (Time >= 1.f) continue;
		const float Fade = 1.f - Time;
		const float Distance = Speed*Time*(1.54f - .54f*Time);
		const FVector Scatter = FVector(FMath::Cos(A),FMath::Sin(A),Lift).GetSafeNormal();
		FVector Dir = (Scatter*Radius+Normal*(1.f-Radius)).GetSafeNormal();
		if (bGun || bBlocked)
		{
			// Ricochets leave the visible side of the collision instead of disappearing behind cover.
			Dir = (Normal + Scatter*1.48).GetSafeNormal();
			if (Hit.bWall) Dir = (Dir + Hit.Axis*.62).GetSafeNormal();
		}
		else if (bFist && !Hit.bBreak && I%4 != 0)
		{
			Dir = (Hit.Axis + Scatter*.83).GetSafeNormal();
		}
		else if (bSword) Dir = (Hit.Axis*.87 + Scatter + Normal*.22).GetSafeNormal();
		if (Hit.bCluster) Dir = (Dir + Hit.Outward*.78).GetSafeNormal(UE_SMALL_NUMBER,Dir);
		const FVector At = Hit.Origin + Dir*(bMage && !Hit.bCluster ? Speed*Fade*.64f : Distance)
			+ FVector::UpVector*(bMage ? 0.f : Size*Time*(Lift*53.f - (bSword ? 89.f : 52.f)*Time));
		const FVector Travel = (Dir + FVector::UpVector*(Lift*.38f - .74f*Time)).GetSafeNormal();
		if (Hit.bBreak && I%3 != 0)
		{
			const FVector Spin = Travel.RotateAngleAxis(A*46.f + T*298.f, ToEye);
			const FLinearColor Armor = I%2 ? FLinearColor(.023f,.006f,.007f) : FLinearColor(.26f,.008f,.004f);
			Fragment(At, Spin*(8.f*RandomSize), RandomSize*3.1f, Armor, Fade, false);
			Light.Star(At + Spin*4., Spin*(4.f*RandomSize), Right*1.6, Gold, Fade*.49f);
		}
		else if (bFist && !bBlocked && !Hit.bBreak && I%3 != 0)
		{
			const FVector Streak = Travel*(RandomSize*23.f*Fade);
			Fragment(At, Streak, RandomSize*5.f*Fade, FLinearColor(.018f,.001f,.001f), Fade, false);
			Light.Star(At + Up*2, Streak, Across*(3.f*RandomSize), Tint, Fade*.52f);
		}
		else
		{
			const FLinearColor Spark = bBlocked && I%2 ? Gold : I%4 ? Tint : Core;
			Fragment(At, Travel*((bSword ? 8.f : 14.f)*RandomSize*Fade), RandomSize*(bSword ? 1.68f : 1.1f),
				Spark, Fade, true);
		}
	}
	if (Hit.Weapon == EWeapon::Axe)
	{
		FRandomStream Blood(Hit.Seed);
		for (int32 I=0; I<Count(Hit.bHeavy ? 17.f : 7.f); ++I)
		{
			const FVector D = (Blood.VRand()+Normal*.33).GetSafeNormal();
			const FVector At = P+D*((1.-FMath::Square(1.-T))*Blood.FRandRange(43,110)*Hit.Size) - FVector::UpVector*(T*T*52.);
			Ink.Halo(At,Right*25,Up*26,FLinearColor(.007f,0,.002f),.43f*(1-T));
			Fragment(At,D*12,2.5f,Tint,1-T,I%3==0);
		}
	}
	if (bGun) Smoke(P + Normal*(T*18) + Up*(T*21), 16 + 27*T, Glow*.43f);
}

void FView::Shock(const FBurst& Hit) const
{
	const float T = Hit.Age/Hit.Life;
	const float Fade = 1.f - T;
	const float Spread = 1.f - FMath::Pow(Fade, 3.f);
	const float Radius = FMath::Clamp(Hit.Radius, 86.f, 375.f);
	const FVector X = FVector::ForwardVector, Y = FVector::RightVector, Z = FVector::UpVector;
	const FLinearColor Tint = Hue(Hit.Weapon);
	const FLinearColor Bright = FMath::Lerp(Tint, FLinearColor::White, .4f);
	const FVector P = Hit.Origin;
	if (Hit.Weapon == EWeapon::Boss || Hit.Weapon == EWeapon::Enemy)
		Light.Ring(P, X, Y, Radius*Spread, Hit.Size*23.f, Tint, Bright, Fade*Fade*.47f);
	FRandomStream Rng(Hit.Seed);
	const int32 Cracks = (Hit.Weapon == EWeapon::Katana || Hit.Weapon == EWeapon::Fist) ? 0 : Count(10*Hit.Density);
	for (int32 I = 0; I < Cracks; ++I)
	{
		const float A = (I + Rng.FRandRange(-.32f,.32f))*UE_TWO_PI/Cracks;
		const FVector Radial = X*FMath::Cos(A) + Y*FMath::Sin(A);
		const FVector Across = FVector::CrossProduct(Z, Radial);
		const float Stretch = Hit.Weapon == EWeapon::Axe ? .63f+.93f*FMath::Abs(Hit.Axis.Dot(Radial)) : 1.f;
		const float Reach = Radius*Stretch*Rng.FRandRange(.45f,1.f);
		for (int32 J = 0; J < 8; ++J)
		{
			const float F = J/7.f;
			const float Reveal = FMath::Clamp((Spread*1.8f - F)*6.f, 0.f, 1.f);
			const FVector Point = P + Radial*(Reach*F) + Across*(Reach*Rng.FRandRange(-.07f,.07f)*F);
			const float W = (1.f-F)*Hit.Size*Rng.FRandRange(2.5f,6.5f);
			const FLinearColor Char(0.f,.002f,.003f);
			Ink.Point(Point - Across*W, Char, 0);
			Ink.Point(Point, Char, Reveal*Fade);
			Ink.Point(Point + Across*W, Char, 0);
			Light.Point(Point - Across*(W*.4f), Tint, 0);
			Light.Point(Point, Tint, Reveal*Fade*Fade*.89f);
			Light.Point(Point + Across*(W*.4f), Tint, 0);
			if (J)
			{
				Ink.Bridge(3);
				Light.Bridge(3);
			}
		}
	}
	const int32 Debris = Count(26.f*Hit.Density);
	for (int32 I = 0; I < Debris; ++I)
	{
		const float Angle = Rng.FRandRange(0, UE_TWO_PI);
		const FVector Axis = X*FMath::Cos(Angle) + Y*FMath::Sin(Angle);
		const float Range = Radius*Rng.FRandRange(.26f,1.f);
		const float Height = Hit.Size*Rng.FRandRange(14.f,92.f);
		const float Stone = Rng.FRandRange(2.5f,9.f)*Hit.Size;
		const float Travel = T*Rng.FRandRange(1.f,1.59f);
		if (I%2 == 0)
			Smoke(P + Axis*(Spread*Range) + Z*(Height*T*.56f + 12), Hit.Size*(26 + 57*T), Fade*.62f);
		if (Travel >= 1.f) continue;
		const FVector At = P + Axis*(Range*Travel) + Z*(Height*4.f*Travel*(1.f - Travel));
		const FVector Spin = Axis.RotateAngleAxis(290*Travel, ToEye);
		Fragment(At, Spin*Stone, Stone*.54f, FLinearColor(.075f,.058f,.055f), Fade, false);
		Light.Star(At + Spin*Stone, Spin*Stone, Up*2.4, Tint, Fade*Fade*.46f);
	}
}
}
