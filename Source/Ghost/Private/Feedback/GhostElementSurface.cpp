#include "GhostWeaponVisuals.h"
#include "HAL/IConsoleManager.h"

namespace GhostWeaponVisuals
{
namespace Elements
{
static TAutoConsoleVariable<float> FireDensity(TEXT("Ghost.Feedback.FireDensity"), 1.f, TEXT("Flame column optical density."));
static TAutoConsoleVariable<float> FireRise(TEXT("Ghost.Feedback.FireRise"), 1.f, TEXT("Convection speed inside the column."));
const FLinearColor Ember(1.f,.085f,.003f), Hot(1.f,.49f,.035f), Char(.023f,.004f,.002f);
const FLinearColor Frost(.16f,.65f,1.f), Snow(.81f,.97f,1.f), Shadow(.017f,.08f,.17f);
const FLinearColor Plasma(.39f,.042f,1.f), Silver(.79f,.63f,1.f);

static void Edge(FBatch& Batch, FVector A, FVector B, FVector Side, FLinearColor Tint, float Alpha)
{
	Batch.Point(A-Side,Tint,Alpha);
	Batch.Point(A+Side,Tint,Alpha);
	Batch.Point(B-Side*.21,Tint,Alpha*.51f);
	Batch.Point(B+Side*.21,Tint,Alpha*.51f);
	Batch.Bridge(2);
}

static void Crystal(const FView& View, const FSpire& S, float Time, int32 Index, bool bHeavy)
{
	const float Age = Time-S.Birth;
	if (Age < 0.f) return;
	const float T = Time-S.Break;
	const int32 Type = Index%3;
	const float Rise = 1.f-FMath::Pow(1.f-FMath::Clamp(Age/.114f,0.f,1.f),3.f);
	const float Snap = FMath::SmoothStep(0.f,.22f,T);
	const float Split = FMath::SmoothStep(-.12f,.06f,T);
	const float Fade = Rise*(1.f-FMath::SmoothStep(.07f,.24f,T));
	const FVector N = S.Up;
	const FVector X = S.Tilt.GetSafeNormal();
	const FVector Y = N.Cross(X);
	const FVector Fall = Type == 2 ? X*(Snap*.66) : FVector::ZeroVector;
	const float Crush = Type == 1 ? Snap : Type == 2 ? .84f*Snap : .21f*Snap;
	const FVector Top = (N*(1.f-Crush) + S.Tilt + Fall)*(S.Height*Rise);
	const FVector Root = S.Root + X*(Type == 0 ? Snap*52.f : 0.f);
	if (Fade > .01f)
	{
		View.Ink.Star(S.Root, X*79, Y*52, Shadow*.22f, Fade*.91f);
		const float Width = S.Radius*(1.f-Snap*.42f);
		const float Glint = Fade*(.37f+.49f*Split+.39f*(1.f-FMath::SmoothStep(.08f,.29f,Age)));
		const FLinearColor Ice = FMath::Lerp(FLinearColor(.019f,.27f,.88f),FLinearColor(.13f,.77f,.93f),
			.5f+.46f*FMath::Sin(Index*2.347f));
		const FVector Tip = Root + Top;
		const FVector Knee = Root + Top*.57 + Y*(Width*.14);
		// Separate face vertices preserve hard normals at the facet boundaries of the refractive layer.
		auto Corner = [&](int32 I)
		{
			const float Angle = (I%5)*UE_TWO_PI*.2f + Index*2.11f;
			return (X*FMath::Cos(Angle)+Y*FMath::Sin(Angle))*Width*(.85f+.16f*FMath::Cos(Angle*3.f));
		};
		for (int32 I=0; I<5; ++I)
		{
			const FVector D = Corner(I), Next = Corner(I+1);
			const FVector A = Root + D*.78, B = Root + Next*.78;
			const FVector C = Knee + D, E = Knee + Next;
			const float Facing = float(FMath::Abs((D+Next).GetSafeNormal().Dot(View.ToEye)));
			const float Shade = FMath::Clamp(.27f+.24f*FMath::Sin(I*41.f+Index) + .52f*(1.f-Facing),0.f,1.f);
			const FLinearColor Color = FMath::Lerp(Ice*.53f, Snow, Shade*Shade);
			FBatch& Face = View.Glass;
			const float Opacity = Fade*(bHeavy ? .66f : .53f);
			const int32 First = Face.V.Num();
			Face.Point(A, Shadow, Opacity);
			Face.Point(B, Ice*.58f, Opacity);
			Face.Point(C, Color*.77f, Opacity);
			Face.Point(E, FMath::Lerp(Ice,Color,.67f), Opacity);
			Face.Bridge(2);
			Face.Point(Tip, FMath::Lerp(Ice,Snow,Shade), Fade*.84f);
			Face.Indices.Append({First+2,First+3,First+4});
			const FVector Side = (E-C).GetSafeNormal()*(.66f+.68f*Shade);
			Edge(View.Light, Tip, C, Side, Snow, Glint*(.26f+.47f*Shade));
			Edge(View.Ink, C, E, N*.64, Ice, Fade*.49f);
			if (I%2 == 0)
			{
				Edge(View.Light, C, A, Side*.63, Frost, Glint*.27f);
				const float Depth = Type == 0 ? .2f : .73f;
				const FVector Crack = FMath::Lerp(A,C,Depth) + Next*.13;
				Edge(View.Ink, Crack, FMath::Lerp(B,E,Depth+.15f), N*1.24, Shadow, Fade*.71f);
				Edge(View.Light, Crack, C, Side, Snow, Split*Fade*.56f);
			}
		}
		// Clusters at the root share the main crystal's birth time but lean away from it.
		const FVector Spur = Root + (N*.48 - Y*.36 + S.Tilt*.24)*S.Height*Rise;
		const int32 J = View.Glass.V.Num();
		View.Glass.Point(Root-X*Width, Shadow, Fade*.75f);
		View.Glass.Point(Root-Y*Width, Frost, Fade*.66f);
		View.Glass.Point(Root+X*Width, Frost*.38f, Fade*.82f);
		View.Glass.Point(Spur, Snow, Fade*.95f);
		View.Glass.Indices.Append({J,J+1,J+3,J+1,J+2,J+3,J,J+2,J+3});
		Edge(View.Light, Spur, Root-Y*Width, X, Snow, Glint*.36f);
	}
	// Two releases with different mass and origin. Gravity always acts in world space.
	FRandomStream Random(717+Index);
	for (int32 I=0; I<View.Count(bHeavy ? 10 : 8); ++I)
	{
		const bool bLate = I%2 != 0;
		const float Dt = (bLate ? T : Age) - Random.FRandRange(0.f,.064f);
		const float Size = Random.FRandRange(2.f,bLate ? 14.f : 7.f);
		const FVector Velocity = Random.VRand()*142 + X*77 + N*(bLate ? 86 : 242);
		const float H = bLate ? (Type == 1 ? .89f : Random.FRandRange(.1f,.76f)) : .12f;
		if (Dt <= 0.f || Dt > .41f) continue;
		const FVector P = S.Root + (N+S.Tilt)*(S.Height*H) + Velocity*Dt - FVector::UpVector*(610*Dt*Dt);
		if ((P-S.Root).Dot(N)<0.) continue;
		View.Fragment(P, X.RotateAngleAxis(530.f*Dt+I*98.f,Y)*Size, Size*.42f, I%3 ? Frost : Snow,
			1.f-Dt/.41f, I%4 == 0);
	}
	if (View.Scale > .15f)
	{
		const FVector Mist = S.Root + X*(Age*49) + N*(9+Age*15);
		View.Ink.Star(Mist, View.Right*92, View.Up*29, Frost*.8f, Rise*(1.f-FMath::SmoothStep(.08f,.44f,T))*.19f);
	}
}

static void Vortex(const FView& View, const FElementField& F)
{
	const float Age = F.Age;
	const float Power = FMath::Clamp(FireDensity.GetValueOnGameThread(),.5f,1.35f);
	const float Time = Age*FMath::Clamp(FireRise.GetValueOnGameThread(),.2f,2.1f);
	const float Progress = FMath::SmoothStep(0.f,.21f,Age);
	const float Fade = 1.f-FMath::SmoothStep(.81f,1.53f,Age);
	if (Fade <= 0.f) return;
	const FVector Z = FVector::UpVector, X = F.Forward.GetSafeNormal2D(), Y = Z.Cross(X);
	const float Height = (95+330*Progress)*(1.f-.26f*FMath::SmoothStep(1.f,1.52f,Age));
	auto Axis = [&](float H)
	{
		return F.Floor + Z*(Height*H) + X*(H*(49+22*FMath::Sin(Time*9+H*6)))
			+ Y*(H*31*FMath::Sin(H*7-Time*6));
	};
	auto Radius = [&](float H)
	{
		return (55+H*H*42+8*FMath::Sin(H*17-Time*13))*(.52f+.48f*Progress)*(.48f+.52f*Fade);
	};

	// Closed, noncircular cross sections provide thickness from the sides and through the reflection.
	constexpr int32 Sides = 17;
	for (int32 J=0; J<=27; ++J)
	{
		const float H = J/27.f;
		const FVector P = Axis(H);
		const float W = Radius(H);
		for (int32 I=0; I<=Sides; ++I)
		{
			const float Angle = (I%Sides)*UE_TWO_PI/Sides + H*4.6f - Time*3.7f;
			const FVector D = X*FMath::Cos(Angle)+Y*FMath::Sin(Angle);
			const float Noise = FMath::Sin(Angle*5+H*14+Time*6)*FMath::Cos(Angle*3-H*33+Time*20);
			const float Core = .5f+.44f*Noise;
			const float A = Power*Fade*(1.f-FMath::SmoothStep(.62f+.19f*Noise,1.f,H));
			const FVector At = P + D*(W*(.65f+.16f*Noise));
			View.Ink.Point(At, FMath::Lerp(Char,Hot,Core), A*.82f);
			View.Light.Point(At, FMath::Lerp(Ember,Hot,Core), (.065f+.23f*Core*Core)*A);
		}
		if (J) { View.Ink.Bridge(Sides+1); View.Light.Bridge(Sides+1); }
	}
	// Short, overlapping streams travel at different angular velocities along the bent axis.
	for (int32 I=0; I<10; ++I)
	{
		const float Spin = (I%4 ? 1.f : -.71f)*(4.6f+I*.47f);
		const float Phase = Time*(6.2f+(I%3)*1.84f)+I*4.53f;
		for (int32 J=0; J<=53; ++J)
		{
			const float H = J/53.f;
			const float Noise = FMath::Sin(H*24-Phase*1.6f)*FMath::Cos(H*38-Phase*.84f);
			const float Angle = I*2.4f+Spin*(H*1.68f-Time)+Noise*.13f;
			const FVector D = X*FMath::Cos(Angle)+Y*FMath::Sin(Angle);
			const FVector Side = Z.Cross(D);
			const float W = Radius(H);
			const FVector At = Axis(H) + D*(W*(.82f+.14f*Noise+.1f*FMath::Sin(Phase+I*5)));
			const float Heat = .5f+.43f*FMath::Sin(Phase-H*27+I)+.14f*Noise;
			const float A = FMath::Clamp(Heat+.27f,0.f,1.f)*Fade*Power*(1.f-FMath::SmoothStep(.65f+.17f*Noise,1.f,H));
			const FVector Across = (Side*.77 + D*.61)*W*(.23f+.23f*Heat+.13f*(I%2));
			const FLinearColor Color = FMath::Lerp(Ember,Hot,Heat*Heat);
			const bool bSmoke = I%4 == 0;
			View.Ink.Point(At-Across, Char, 0);
			View.Ink.Point(At, bSmoke ? Char : Ember, (bSmoke ? .73f : .34f)*A);
			View.Ink.Point(At+Across, Ember, 0);
			View.Light.Point(At-Across*1.5, Ember, 0);
			View.Light.Point(At, Color, A*(bSmoke ? .046f : .29f));
			View.Light.Point(At+Across, Ember, 0);
			if (J) { View.Ink.Bridge(3); View.Light.Bridge(3); }
		}
	}
	const int32 Num = View.Count(162);
	for (int32 I=0; I<Num; ++I)
	{
		const float H = FMath::Frac(Time*(.86f+.17f*(I%4))+I*.618f);
		const float Angle = I*137.f + Time*332.f + H*183;
		const FVector D = X.RotateAngleAxis(Angle,Z);
		const FVector Flow = Z*28 + Z.Cross(D)*37+D*H*23;
		const FVector P = Axis(H)+D*(Radius(H)*(.71f+.13f*(I%6)+.53f*H));
		const float A = FMath::Sin(UE_PI*H)*Fade;
		if (I%5 == 0) View.Flame(P,Flow*1.33,14.f,Time*19+I,A*.46f);
		else if (I%7 == 0)
		{
			View.Ink.Halo(P,View.Right*86,View.Up*63,Char,A*.66f);
			View.Light.Star(P,View.Right*85,View.Up*65,Ember,A*.084f);
		}
		else
		{
			View.Fragment(P,Flow*(I%8 ? .17 : .27),I%8 ? 1.9f : 4.6f,I%8 ? Hot : Char,A,I%8!=0);
			if (I%8 == 0) View.Light.Star(P+Z*3,D*8,Z*3,Ember,A*.63f);
		}
	}
}
}

void FView::Flame(FVector P, FVector Flow, float Width, float Phase, float Alpha) const
{
	using namespace Elements;
	if (Width < .1f || Alpha < .01f) return;
	const FVector Side = ToEye.Cross(Flow).GetSafeNormal(UE_SMALL_NUMBER,Right);
	for (int32 J=0; J<=10; ++J)
	{
		const float U = J/10.f;
		const float Wave = FMath::Sin(U*7-Phase)*FMath::Cos(U*4-Phase*.62f);
		const FVector At = P + Flow*U + Side*(U*Width*Wave*1.15f);
		const FVector W = Side*(Width*(1.f-U)*(.93f+.3f*Wave));
		const float A = Alpha*(1.f-U*U)*FMath::SmoothStep(-.04f,.18f,U);
		const FLinearColor Color = FMath::Lerp(Hot,Ember,FMath::Sqrt(U));
		Ink.Point(At-W,Char,0);
		Ink.Point(At+W*.38,Ember,A*.51f);
		Ink.Point(At+W,Char,0);
		Light.Point(At-W*1.65,Ember,0);
		Light.Point(At,Color,A*.57f);
		Light.Point(At+W*1.55,Ember,0);
		if (J) { Ink.Bridge(3); Light.Bridge(3); }
	}
}

void FView::Field(const FElementField& F) const
{
	using namespace Elements;
	const bool bIce = F.Kind == EField::Frost;
	const bool bFire = F.Kind == EField::Lava || F.Kind == EField::Tornado;
	const bool bGravity = F.Kind == EField::Gravity;
	const bool bStorm = F.Kind == EField::Storm;
	const FLinearColor Energy = bIce ? Frost : bFire ? Ember : Plasma;
	const FLinearColor Core = bIce ? Snow : bFire ? Hot : Silver;
	const float T = F.Age, Fade = 1.f - FMath::SmoothStep(.43f,1.f,T/F.Life);
	const FVector Z = FVector::UpVector;
	for (int32 I=0; I<F.Fissures.Num(); ++I)
	{
		const FFissure& Rift = F.Fissures[I];
		for (int32 J=1; J<Rift.Nodes.Num(); ++J)
		{
			const auto& Start = Rift.Nodes[J-1];
			const auto& End = Rift.Nodes[J];
			const float D = End.Distance;
			const float Age = T - D*(bIce ? .153f : bFire ? .2f/Rift.Speed : 0.f);
			if (Age <= 0.f && (bFire || bIce)) continue;
			const float Intensity = Fade*(bFire || bIce ? 1.f-FMath::SmoothStep(.13f,1.47f,Age)
				: .52f+.41f*FMath::Sin((D+T*Rift.Speed)*18));
			const float Glow = Intensity*(bFire ? .45f+.39f*FMath::Sin(7.f*T+I*4.61f+J*.73f) : 1.f);
			const FVector Side = End.Up.Cross(End.At-Start.At).GetSafeNormal();
			const FVector W = Side*End.Width;
			Edge(Ink,Start.At,End.At,W*1.24,bIce ? Shadow : Char,Fade*.92f);
			Edge(Light,Start.At,End.At,W*.58,Energy,Glow*.48f);
			Edge(Light,Start.At,End.At,Side*1.1,Core,Glow*.67f);
			if (J%3 == 1)
				Edge(Light,End.At,End.At + W*4-(End.At-Start.At)*.44,Side*1.3,Energy,Glow*.55f);
			if (bFire)
			{
				const float Front = Age - .044f;
				if (Front <= 0.f) continue;
				const float Phase = 21*T+I*117.f+J*71.f;
				const float Heat = 1.f-FMath::SmoothStep(.08f,.39f,Front);
				const bool bColumn = F.Kind == EField::Tornado;
				const float A = Fade*FMath::SmoothStep(0.f,.046f,Front)*(.42f+.58f*Heat);
				const FVector Out = (End.At-Start.At).GetSafeNormal();
				if ((I+J)%4 || (Heat > .61f && J<3))
				{
					const float Height = (23.f+(bColumn ? 42.f : 114.f)*Heat)*(.82f+.32f*FMath::Sin(Phase*.8f));
					const FVector Flow = Z*Height+Out*(Height*.39)+Side*(Height*.18*FMath::Cos(Phase));
					const float Width = (18.f+(bColumn ? 11.f : 19.f)*Heat)*A;
					Flame(End.At,Flow,Width,Phase,A*(bColumn ? .46f : .68f));
					if (!bColumn && Heat > .12f && Scale>.25f)
					{
						const FVector At = End.At + Flow*(.31f+.13f*FMath::Cos(Phase));
						Light.Halo(At,Right*Width*1.82,Up*Height*.61,Ember,A*.19f);
						Ink.Star(At+Flow*.35,Right*Width*2.31,Up*Height*.78,Char,A*.54f);
					}
					if (Heat>.16f && Scale>.45f) Glass.Star(End.At+Z*Height,Right*34,Up*55,Ember,.12f*Heat);
				}
				if (Scale>.2f && Front<.54f)
				{
					Smoke(End.At + Out*(Front*207) + Z*(Front*235),34+Front*124,Heat*.43f);
					const float Speed = 624.f+239.f*FMath::Sin(I*147.f+J*89.f);
					const FVector P = End.At+Out*(Front*183)+Z*(Front*(Speed-730*Front));
					const float GlowAge = 1.f - FMath::SmoothStep(.28f,.54f,Front);
					Fragment(P,Side.RotateAngleAxis(Front*630,Out)*8,3.4f,Char,GlowAge,false);
					Light.Star(P+Z*3,Side*8,Up*4,Hot,GlowAge);
					if (Scale>.55f)
						Light.Star(P+Side*25+Z*34,Out*5+Z*11,Side*2.7,Ember,GlowAge*.86f);
				}
			}
		}
	}
	for (int32 I=0; I<F.Spires.Num(); ++I) Crystal(*this,F.Spires[I],T,I,F.bHeavy);
	if (F.Kind == EField::Tornado) Vortex(*this,F);
	if (bIce || bFire) return;
	if (bGravity)
	{
		const float Pull = FMath::SmoothStep(.03f,.84f,T);
		const FVector Center = F.Origin;
		const float Interior = F.bAssist ? 1.f-FMath::SmoothStep(.17f,.46f,T) : 1.f;
		const float Bloom = Fade*Interior;
		if (Bloom > 0.f)
		{
			Glass.Halo(Center,Right*111,Up*116,Plasma,.18f*Bloom);
			Ink.Halo(Center,Right*86,Up*93,FLinearColor(.011f,.002f,.021f),Bloom*.78f);
			Runes(Center,F.Normal,F.Radius*(.61f-.44f*Pull),T,Bloom*.73f,12);
		}
		for (int32 I=0; I<Count(144); ++I)
		{
			const float Q = FMath::Frac(I*.606f+T*1.27f);
			const FVector D = F.Forward.RotateAngleAxis(I*137.f+T*92+Pull*231,F.Normal);
			const bool bRock = I%5 == 0;
			const float R = (.45f+.09f*(I%6))*F.Radius*(bRock ? 1.f-Pull : 1.f-Q);
			const FVector P = FMath::Lerp(F.Floor,Center,bRock ? FMath::SmoothStep(0.f,.36f,T) : Q)
				+ D*R + Z*(37.f*FMath::Sin(I+T*9));
			const FVector Spin = F.Normal.Cross(D);
			if (bRock) Fragment(P,D.RotateAngleAxis(T*323,Spin)*12,7,FLinearColor(.064f,.027f,.098f),Fade,false);
			const float Strength = F.bAssist ? FMath::Lerp(Interior,1.f,FMath::Clamp(2.f*R/F.Radius,0.f,1.f)) : 1.f;
			Light.Star(P,(Spin*.46-D)*19,Up*2,I%3 ? Plasma : Silver,Fade*Strength*(bRock ? .48f : .73f));
		}
		return;
	}
	const float Pulse = FMath::Exp(-T*8.f)+.46f*(1.f-FMath::SmoothStep(0.f,.095f,FMath::Abs(T-.164f)));
	if (bStorm) Cloud(F.Floor,1.f-.54f*FMath::SmoothStep(.23f,.95f,T),T,Fade,false);
	const FVector Sky = bStorm ? F.Floor+Z*413 : F.Origin+Z*650;
	const int32 Phase = FMath::FloorToInt(T*17);
	for (int32 I=0; I<(bStorm ? 5 : 1); ++I)
	{
		const FVector D = F.Forward.RotateAngleAxis(137.f*I,Z);
		Lightning(Sky+D*(I*37),F.Origin,I ? 3.8f : 9.f,Pulse*Fade,Phase+F.Seed+I*933);
		Lightning(F.Origin,F.Floor+D*(I*14),I ? 2.7f : 7.f,Pulse*Fade,Phase+I*259);
	}
	Light.Halo(F.Origin,Right*(bStorm ? 161 : 79),Up*182,Plasma,Pulse*.62f*Fade);
	if (bStorm)
		for (int32 I=0; I<13; ++I)
		{
			const FVector Ray = F.Forward.RotateAngleAxis(I*137.f,Z);
			const FVector From = F.Origin+Z*(27*(I%8));
			Lightning(From,From+Ray*(345+I*18)+Z*(42*(I%5)-72),2.6f,Pulse*Fade,Phase*17+I);
		}
}
}
