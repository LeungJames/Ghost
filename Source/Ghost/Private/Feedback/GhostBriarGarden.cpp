#include "GhostBriarGarden.h"

namespace GhostBriarVisuals
{
namespace Garden
{
static const FVector Vertical = FVector::UpVector;
static const FLinearColor Deep(.002f,.012f,.038f), Malachite(.003f,.128f,.091f), Turquoise(.018f,.64f,.43f);
static const FLinearColor Aureate(1.f,.515f,.065f), Silk(1.f,.87f,.42f), Snow(.58f,1.f,.76f);
static const FLinearColor Indigo(.055f,.009f,.17f), Iris(.46f,.115f,1.f), Mist(.74f,.51f,1.f);

static FVector Compass(float Bearing)
{
	return FVector(FMath::Cos(Bearing),FMath::Sin(Bearing),0.);
}

static void Filament(GhostSlash::FBatch& Surface, FVector Center, FVector Width, FLinearColor Color, float Alpha, int32 Step)
{
	Surface.Point(Center-Width,Color,0);
	Surface.Point(Center,Color,Alpha);
	Surface.Point(Center+Width,Color,0);
	if (Step) Surface.Bridge(3);
}

// Lobes open from the inside out. Curl the outer rim in the direction of
// growth, so even when seen edge-on the lip lifts above the midrib.
static void Tepal(const FGarden& G, FVector Base, float Length, float Angle, float Tilt, float Curl,
	float Width, float Alpha, float Sweep, bool bInner)
{
	const FVector Out = Compass(Angle);
	const FVector Lateral = Vertical.Cross(Out);
	const float C = FMath::Cos(Tilt), S = FMath::Sin(Tilt);
	const FVector Along = Out*C+Vertical*S;
	const FVector Normal = Vertical*C-Out*S;
	const int32 Steps = G.bDetail ? 15 : 8;
	const FLinearColor Moss = bInner ? FLinearColor(.19f,.38f,.021f) : Malachite;
	const FLinearColor Tip = bInner ? Silk : FLinearColor(.057f,.93f,.49f);
	const FVector Root = Base+Out*(Length*.054);
	for (int32 K=0; K<=Steps; ++K)
	{
		const float U = float(K)/Steps;
		const float Bow = FMath::Sin(U*UE_PI);
		const FVector Mid = Root+(Along*U+Normal*(Curl*(U*U-.65f*U)) + Lateral*(.084f*Bow))*Length;
		const float Half = Width*FMath::Pow(FMath::Max(0.f,Bow),.76f)*(.68f+.54f*U);
		const float Band = FMath::Max(0.f,1.f-FMath::Abs(U-Sweep)*5.5f);
		const FLinearColor Rib = FMath::Lerp(Moss,Tip,U*U);
		const FLinearColor Rim = FMath::Lerp(Malachite,Tip,U*U*.78f);
		for (int32 J=-3; J<=3; ++J)
		{
			const float V = J/3.f;
			const float Fold = V*V*.55f+FMath::Max(0.f,1.f-3.f*FMath::Abs(V))*.135f;
			const FVector P = Mid+(Lateral*V+Normal*Fold)*Half;
			const FLinearColor Tint = J==0 ? Rib : FMath::Abs(J)==3 ? Rim :
				FMath::Lerp(Deep,Moss,(J<0 ? .72f : .39f)+U*.23f);
			G.Ink.Point(P,Tint,Alpha*(J==0 ? .94f : .79f));
		}
		if (K) G.Ink.Bridge(7);
		const float Spark = (.052f+.38f*Band+.115f*U)*Alpha;
		G.Glow.Point(Mid-Lateral*Half*.33,Rib,0);
		G.Glow.Point(Mid+Normal*Half*.135,bInner ? Silk : Snow,Spark);
		G.Glow.Point(Mid+Lateral*Half*.33,Rib,0);
		for (int32 Side : {-1,1})
		{
			const FVector Edge = Mid+(Lateral*Side+Normal*.55)*Half;
			const FVector W = Lateral*(Length*(.006+.012*Band));
			G.Glow.Point(Edge-W,Tip,0);
			G.Glow.Point(Edge,Side>0 ? Snow : Aureate,Spark*(Side>0 ? .82f : .46f));
			G.Glow.Point(Edge+W,Tip,0);
		}
		if (K) G.Glow.Bridge(9);
	}
	if (G.bDetail && Sweep<1.25f)
	{
		const FVector Point = Root+(Along+Normal*(Curl*.35f))*Length;
		const float Shine = Alpha*FMath::Max(0.f,1.f-4.f*FMath::Abs(1.f-Sweep));
		G.Glow.Star(Point,G.Up*Length*.12,G.Right*Length*.028,Tip,Shine);
	}
}
}

void FGarden::Flower(FVector Root, float Radius, float Age) const
{
	using namespace Garden;
	const bool bSmall = Radius<125.f;
	const int32 Rows = bSmall ? 2 : 3;
	const float Spin = FMath::Fmod(float(Root.X*.017+Root.Y*.019),UE_TWO_PI);
	const float Opening = FMath::SmoothStep(0.f,.31f,Age);
	const float Strength = GhostFeedback::Full() ? 1.f : .63f;
	const float Fade = Strength*(1.f-FMath::SmoothStep(.34f,.91f,Age));
	const float Kick = 1.f-FMath::SmoothStep(.012f,.22f,Age);
	const FVector Core = Root+Vertical*Radius*(.11+.34*Kick);
	if (Fade>0.f)
	{
		const float Germ = .32f+.68f*FMath::SmoothStep(0.f,.094f,Age);
		for (int32 Row=0; Row<Rows; ++Row)
		{
			const int32 Count = (bSmall ? 7 : 10)-2*Row;
			for (int32 I=0; I<Count; ++I)
			{
				const float Start = .047f*Row+.012f*((I*7)%4);
				const float Local = Age-Start;
				if (Local<=0.f) continue;
				const float Unfold = FMath::SmoothStep(0.f,.27f,Local);
				const float Bearing = Spin+I*UE_TWO_PI/Count+.47f*Row+.24f*Unfold;
				const float Tilt = 1.31f-(1.14f-.24f*Row)*Unfold+.035f*FMath::Sin(4.f*I+Age*9.f);
				const float Scale = Radius*Germ*(1.f-.135f*Row)*(.91f+.09f*FMath::Cos(I*7.f));
				const float Decay = 1.f-FMath::SmoothStep(.32f+.04f*Row,.84f+.03f*Row,Age);
				const float Visibility = Fade*Decay*FMath::SmoothStep(0.f,.052f,Local);
				Tepal(*this,Root+Vertical*(Row*3.),Scale,Bearing,Tilt,.58f-.29f*Row,
					Scale*(.273f+.021f*Row),Visibility,Local*3.57f,Row==Rows-1);
			}
		}
		// Dew drops on thin curved anthers, with a second wave of pollen above.
		const int32 Anthers = bDetail ? 15 : 8;
		for (int32 I=0; I<Anthers; ++I)
		{
			const FVector D = Compass(Spin+I*2.4f+.53f*Opening);
			const float H = Radius*(.42f+.11f*(I%4))*Germ;
			FVector Tip;
			for (int32 J=0; J<=8; ++J)
			{
				const float U = J*.125f;
				Tip = Root+Vertical*(U*H)+D*(H*U*U*(.16f+.37f*Opening));
				Filament(Glow,Tip,Right*1.25,Aureate,Fade*.42f,J);
			}
			Glow.Halo(Tip,Right*5.,Up*5.,Silk,Fade*.82f);
			Glow.Star(Tip,Up*8.,Right*1.7,Snow,Fade*.7f);
		}

		if (GhostFeedback::Ground())
		{
			// Shards of light spread outward between petals and fade on the floor.
			for (int32 I=0; I<13; ++I)
			{
				const FVector D = Compass(Spin+I*2.4f);
				const float Length = Radius*(.57f+.095f*(I%6))*Opening;
				Glow.Star(Root+D*Length*.67,D*Length*.58,Vertical.Cross(D)*(.15f*Length),
					I%3 ? Turquoise : Aureate,Fade*.27f);
			}
		}
		Glow.Halo(Core,Right*Radius*.63,Up*Radius*.91,Turquoise,Kick*.31f);
		Glow.Star(Core,Right*Radius*1.47,Up*9.,Silk,Kick*.82f);
		Glow.Star(Core,Up*Radius,Right*15.,Snow,Kick*.64f);
	}

	const int32 Bits = FMath::RoundToInt((bSmall ? 23.f : 64.f)*Density);
	for (int32 I=0; I<Bits; ++I)
	{
		const float T = (Age-.006f*(I%23))/(.79f+.073f*(I%7));
		if (T<=0.f || T>=1.f) continue;
		const float Burst = 1.f-FMath::Pow(1.f-T,3.f);
		const float Alpha = FMath::SmoothStep(0.f,.11f,T)*(1.f-FMath::SmoothStep(.43f,1.f,T));
		const FVector D = Compass(Spin+I*2.4f+T*(.43f+.12f*(I%5)));
		const FVector Side = Vertical.Cross(D);
		const float H = (.31f+.15f*(I%9))*Burst-.7f*T*T;
		if (H<0.f) continue;
		const FVector At = Root+(D*(Burst*(.55f+.13f*(I%7)))+Vertical*H)*Radius;
		if (I%9==0)
		{
			Flutter(At+Vertical*Radius*T, D+Vertical*1.4,Radius*.061f,I*8.f+Age*31.f,Alpha);
			continue;
		}
		const FVector Tilt = (D+Vertical*(1.f-2.f*T)).GetSafeNormal();
		const FLinearColor Color = I%4 ? Snow : Aureate;
		if (I%3==0)
		{
			const FVector Span = (Side*FMath::Cos(I+T*14.f)+Vertical*FMath::Sin(I+T*14.f))*5.;
			const int32 A = Ink.V.Num();
			Ink.Point(At-Tilt*11.,Malachite,Alpha);
			Ink.Point(At-Span,Turquoise,Alpha);
			Ink.Point(At+Tilt*15.,Color,Alpha);
			Ink.Point(At+Span,Deep,Alpha);
			Ink.Indices.Append({A,A+1,A+2,A,A+2,A+3});
		}
		Glow.Star(At,Tilt*(4.+16.*(1.f-Burst)),Eye.Cross(Tilt)*2.7,Color,Alpha*.77f);
	}
}

void FGarden::Flutter(FVector P, FVector Direction, float Size, float Phase, float Alpha) const
{
	using namespace Garden;
	const FVector Along = Direction.GetSafeNormal(UE_SMALL_NUMBER,Vertical);
	const FVector Across = Along.Cross(Eye).GetSafeNormal(UE_SMALL_NUMBER,Right);
	const FVector Fold = Across.Cross(Along);
	const float Beat = 1.29f*FMath::Sin(Phase);
	for (float Side : {-1.f,1.f})
	{
		const FVector D = (Across*(Side*FMath::Cos(Beat))+Fold*FMath::Sin(Beat))*Size;
		const FVector H = Along*Size;
		const int32 A = Ink.V.Num();
		Ink.Point(P-H*.23,Aureate,Alpha);
		Ink.Point(P+H*.61+D*.51,Turquoise,Alpha);
		Ink.Point(P+H*.75+D,Silk,Alpha);
		Ink.Point(P+H*.08+D*.76,Snow,Alpha);
		Ink.Point(P-H*.35+D*.58,Turquoise,Alpha);
		Ink.Point(P-H*.64+D*.23,Silk,Alpha);
		Ink.Indices.Append({A,A+1,A+2,A,A+2,A+3,A,A+3,A+4,A,A+4,A+5});
		Glow.Star(P+D*.53+H*.31,D*.51+H*.35,H*.27,Silk,Alpha*.56f);
	}
	Glow.Star(P,Along*Size*.63,Across*Size*.18,Snow,Alpha);
}

namespace Garden
{
// Each pair of landmarks bounds a wing cell. The membranes move on the
// thorax hinge; tips flex behind the leading edge and the lower fans lag.
static const FVector2D Fore[] = {
	{.04,.14},{.17,.38},{.39,.59},{.68,.73},{1.03,.84},
	{.99,.64},{.94,.48},{.89,.33},{.82,.19},{.72,.085},
	{.61,.01},{.43,-.03},{.13,-.086}
};
static const FVector2D Hind[] = {
	{.1,.014},{.48,.065},{.69,.055},{.72,-.095},{.674,-.245},
	{.6,-.355},{.51,-.46},{.435,-.64},{.32,-.48},{.222,-.41},
	{.135,-.32},{.06,-.20}
};

static void Wing(const FGarden& G, FVector Shoulder, FVector Span, FVector Axis, FVector Face,
	float Phase, float Light, float Alpha, bool bFore)
{
	const FVector2D* Rim = bFore ? Fore : Hind;
	const int32 Count = (bFore ? UE_ARRAY_COUNT(Fore) : UE_ARRAY_COUNT(Hind))-1;
	const int32 Divisions = G.bDetail ? 6 : 3;
	const float Beat = .52f*FMath::Sin(Phase)+.16f;
	auto Skin = [&](FVector2D UV)
	{
		const float Flex = Beat+.19f*FMath::Cos(Phase-.82f)*float(UV.X)+.14f*float(UV.Y);
		return Shoulder+Span*(UV.X*FMath::Cos(Flex))+Axis*UV.Y
			+Face*(UV.X*FMath::Sin(Flex)+.095f*FMath::Sin(UV.X*UE_PI));
	};
	constexpr float Rings[] = { .016f,.103f,.24f,.46f,.63f,.705f,.755f,.81f,.86f,.925f,.985f,1.f };
	const FLinearColor Colors[] = {Silk,Turquoise,Malachite,Deep,Indigo,Iris,Mist,Turquoise,Deep,Deep,Aureate,Silk};
	constexpr int32 Rows = UE_ARRAY_COUNT(Rings);
	static_assert(Rows == UE_ARRAY_COUNT(Colors));
	const float Scale = float(Span.Size());
	for (int32 I=0; I<=Count*Divisions; ++I)
	{
		const int32 Cell = FMath::Min(I/Divisions,Count-1);
		const float U = float(I-Cell*Divisions)/Divisions;
		const float Arc = FMath::Sin(UE_PI*U);
		const float Notch = bFore && Cell<4 ? 1.f+.018f*Arc : 1.f-.048f*Arc;
		const FVector2D Tip = FMath::Lerp(Rim[Cell],Rim[Cell+1],double(U))*Notch;
		for (int32 J=0; J<Rows; ++J)
		{
			const float R = Rings[J];
			const float Bulge = .026f*Arc*FMath::Sin(R*UE_PI);
			const FVector P = Skin(Tip*R)+Face*Bulge;
			const float Vein = 1.f-FMath::SmoothStep(0.f,.45f,Arc);
			const float Shine = FMath::Max(0.f,1.f-FMath::Abs(R-Light)*7.f);
			const FLinearColor Base = FMath::Lerp(Colors[J],J>=Rows-2 ? Silk : Deep,Vein*.85f);
			G.Ink.Point(P,Base,Alpha*(.56f+.38f*R));
			const float Edge = J>=Rows-2 ? .31f : J==9 ? .012f : .025f;
			const FLinearColor Tint = J>=Rows-2 ? Silk : J==7 ? Snow : J<5 ? Turquoise : Iris;
			G.Glow.Point(P,Tint,(Edge+.21f*Shine+.09f*Vein)*Alpha);
		}
		if (I) { G.Ink.Bridge(Rows); G.Glow.Bridge(Rows); }
	}
	for (int32 I=1; I<Count; ++I)
	{
		const FVector2D UV = Rim[I];
		const FVector Node = Skin(UV);
		const FVector Across = (Skin(Rim[I+1])-Skin(Rim[I-1])).GetSafeNormal();
		for (int32 J=0; J<=12; ++J)
		{
			const float R = .09f+.91f*J/12.f;
			Filament(G.Glow,Skin(UV*R),Across*Scale*.0055,Silk,Alpha*(.17f+.46f*R),J);
		}
		const FVector2D Spot = (UV+Rim[I+1])*.445;
		G.Glow.Halo(Skin(Spot),Span*.022,Axis*.021,Silk,Alpha*.83f);
		G.Glow.Star(Node,Axis*.055,Span*.012,Snow,Alpha*.72f);
	}

	// Iridescent ocelli follow the same surface as the scales and wing veins.
	const FVector2D Center = bFore ? FVector2D(.49,.241) : FVector2D(.321,-.151);
	const float Radius = bFore ? .091f : .088f;
	const FLinearColor Bands[] = {Silk,Deep,Deep,Snow,Indigo,Iris,Aureate,Deep};
	const float Stops[] = {0,.16f,.44f,.5f,.57f,.79f,.91f,1.f};
	constexpr int32 BandsN = UE_ARRAY_COUNT(Bands);
	for (int32 I=0; I<=32; ++I)
	{
		const float A = UE_TWO_PI*I/32.f;
		const FVector2D Offset(FMath::Cos(A)*Radius,FMath::Sin(A)*Radius*.93f);
		for (int32 J=0; J<BandsN; ++J)
		{
			const FVector P = Skin(Center+Offset*Stops[J])+Face*.021;
			G.Ink.Point(P,Bands[J],Alpha*.97f);
			G.Glow.Point(P,Bands[J],Alpha*(J==6 ? .76f : J==3 ? .5f : .037f));
		}
		if (I) { G.Ink.Bridge(BandsN); G.Glow.Bridge(BandsN); }
	}
	if (!bFore)
	{
		const FVector Base = Skin(Rim[7]);
		for (int32 I=0; I<=29; ++I)
		{
			const float T = float(I)/29;
			const FVector At = Base-Axis*T*.46+Span*(.18f*FMath::Sin(5.f*T-Phase*.42f)*T)+Face*T*.19;
			const FVector Width = Span*(.032f*(1.f-T)+.017f*FMath::Sin(UE_PI*T));
			G.Ink.Point(At-Width,Iris,Alpha);
			G.Ink.Point(At,Deep,Alpha);
			G.Ink.Point(At+Width,Turquoise,Alpha);
			if (I) G.Ink.Bridge(3);
			Filament(G.Glow,At+Width,Span*.013,Silk,Alpha*(1.f-T),I);
		}
	}
}
}

void FGarden::Emergence(FVector Root, FVector Facing, float Age) const
{
	using namespace Garden;
	const float T = Age-.085f;
	if (T<0.f) return;
	const float Release = FMath::SmoothStep(0.f,.26f,T);
	const float Drift = FMath::SmoothStep(.58f,1.34f,T);
	const float Time = T*12.67f+.39f;
	const float Alpha = FMath::SmoothStep(0.f,.135f,T)*(1.f-FMath::SmoothStep(.65f,1.14f,T));
	const float Scale = (.135f+.865f*Release)*(GhostFeedback::Full() ? 180.f : 137.f);
	const FVector Side = Facing.Cross(Vertical);
	const FVector Axis = (Vertical+Facing*(-.09+.36*Drift)+Side*(.09f*FMath::Sin(T*5.f))).GetSafeNormal();
	const FVector Lateral = Axis.Cross(Facing).GetSafeNormal();
	const FVector P = Root+Vertical*(57.+114.*Release+92.*Drift+8.*FMath::Sin(T*9.f))
		-Facing*(52.+32.*Release)+Lateral*Drift*73.;
	if (Alpha>0.f)
	{
		const float Light = FMath::Frac(T*2.2f)*1.38f;
		for (float Sign : {-1.f,1.f})
		{
			const FVector Span = Lateral*(Sign*Scale);
			Wing(*this,P,Span,Axis*Scale,Facing*Scale,Time-.51f,Light,Alpha,false);
			Wing(*this,P+Facing*2.,Span,Axis*Scale,Facing*Scale,Time,Light,Alpha,true);
			for (int32 I=0; I<=15; ++I)
			{
				const float U = I/15.f;
				const FVector Node = P+Axis*Scale*(.14f+.25f*U-.075f*U*U)
					+Span*(U*U*.158f)+Facing*U*14.;
				Filament(Glow,Node,Lateral*Scale*.007,Silk,Alpha*.74f,I);
				if (I==15) Glow.Halo(Node,Right*5.,Up*6.,Snow,Alpha);
			}
		}
		for (int32 I=0; I<=14; ++I)
		{
			const float U = I/14.f;
			const FVector At = P+Axis*Scale*(.185-.496*U)+Facing*8.;
			const FVector W = Lateral*Scale*(.011f+.028f*FMath::Sin(UE_PI*FMath::Pow(U,.53f)));
			Ink.Point(At-W,Aureate,Alpha);
			Ink.Point(At,Deep,Alpha);
			Ink.Point(At+W,Aureate,Alpha);
			if (I) Ink.Bridge(3);
			Glow.Star(At,W,Axis*Scale*.022,I%2 ? Silk : Turquoise,Alpha*.68f);
		}
		Glow.Halo(P,Right*Scale*.3,Up*Scale*.28,Iris,Alpha*.32f);
		Glow.Star(P,Right*Scale*.23,Up*3.,Snow,Alpha);
	}
	const int32 Bits = FMath::RoundToInt(Density*88.f);
	for (int32 I=0; I<Bits; ++I)
	{
		const float U = (T-.18f-(I%19)*.026f)/.93f;
		if (U<=0.f || U>=1.f) continue;
		const FVector D = Compass(I*2.4f+1.2f*U);
		const float Spread = 91.f+I%9*15.f;
		const FVector At = Root+D*(Spread+U*119.f)+Vertical*(135.+77.*FMath::Cos(I*5.f)+U*(92.+I%7*31.));
		const float Power = FMath::Sin(UE_PI*U);
		if (I%4==0) Flutter(At,D+Vertical*1.55,7.f+I%9,Time*2.+I,Power);
		else Glow.Star(At,Up*8.,Right*2.,I%3 ? Mist : Silk,Power);
	}
}
}
