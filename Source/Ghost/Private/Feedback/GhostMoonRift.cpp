#include "GhostMoonVisuals.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Actor.h"

namespace GhostMoonVisuals
{
namespace RiftArt
{
	static const FLinearColor Void(.003f,.001f,.014f), Mist(.092f,.007f,.238f);
	static const FLinearColor Purple(.32f,.038f,.94f), Amethyst(.59f,.23f,1.f), Pearl(.91f,.81f,1.f);

	// Inclusive presentation frames. Live windup trims only the gaps between
	// rounds. A real confirmation preempts any pending cut and the four-frame hold.
	struct FRound
	{
		int32 Review, Live, Frames, Count;
		int32 Offsets[8];
		float Width, Strength;
	};
	constexpr FRound Rounds[] = {
		{ 78, 0,3,4,{0,2,4,6},          .88f,.86f},
		{150,19,3,5,{0,1,3,4,6},        .65f,.65f},
		{208,34,2,7,{0,1,2,3,4,5,6},   1.14f,.94f},
		{251,45,2,8,{0,1,2,3,4,5,6,7}, 1.38f,1.f}
	};
	constexpr int32 Peak = 264, FlashFrames = 3, Tail = 156;
	constexpr float CancelSeconds = .13f;

	// Unit is 1/1000 of the horizontal half-frustum at the blade's depth.
	// The first two strokes are supplied by the actual left/right blade poses.
	struct FComposition { float Angle, X, Y, Reach, HalfWidth, Bow, Depth; };
	constexpr FComposition Facets[] = {
		{-56, 310, -76, 794,21,-105,1.04f}, { 17, -41, 220, 913,17,  62, .88f},
		{ 63,-273, -27, 773,26, -83,1.14f}, {-16, -45, 217, 984,19, -67,1.05f},
		{151, 214,-159,1178,22,  31,1.19f}, {205,-191,-196, 983,33, -43, .91f},
		{ 45, 123, 188, 869,27, -51, .83f}, {-41,  88,-147,1116,37,  81, .71f},
		{ 11, -68, -52,1293,23, 126, .88f}, {102, 412, -10, 963,31, 156, .84f},
		{140,-400, -74, 998,42, -63, .63f}, { 20,-237,  86,1126,29,  88, .72f},
		{-23,  57, -18,1194,43,-112, .59f}, { 59,  18,  85,1033,21, -92, .66f},
		{ 55,-491,  76,1129,23,-102, .51f}, { -9, 247,-284,1421,34,  54, .42f},
		{-62, 241, 138,1064,42,  52, .58f}, {137, 481, -98,1247,49, 115, .46f},
		{ 41, -71,  67,1412,36,-143, .57f}, { 22,-261,-340,1400,33, 139, .39f},
		{174,-111, 227,1423,26,-105, .49f}, {-32,  81, -31,1426,49, -71, .34f}
	};
	static_assert(UE_ARRAY_COUNT(Facets)+2 == Rounds[0].Count+Rounds[1].Count+Rounds[2].Count+Rounds[3].Count);

	static FRift Capture(const FView& View, const FBlade* Blades, FVector Center, int32 Index)
	{
		const float Range = FMath::Clamp(float((View.Camera-Center).Dot(View.Eye)),120.f,1700.f);
		const float Half = Range*View.TanHalfFOV;
		if (Index < 2)
		{
			const auto& Blade = Blades[Index];
			const FVector Tip = Blade.Pose.TransformPosition(FVector(Index ? 40. : -40.,-13.84,0));
			const FVector Approach = (Center-Tip).GetSafeNormal();
			const FVector Motion = Blade.Sweep.GetSafeNormal(UE_SMALL_NUMBER,Approach);
			const FVector Bevel = Blade.Pose.GetUnitAxis(EAxis::X);
			const double Side = Index ? -1. : 1.;
			// Keep the crescent readable on a head-on return by using the bevel
			// of that blade and the direction to the other tip.
			const FVector Crossing = (Blades[1-Index].Pose.GetLocation()-Tip).GetSafeNormal();
			const FVector Tangent = Motion + Bevel*.45 + Crossing*.43 + Approach*.45;
			const FVector Along = (Tangent - View.Eye*View.Eye.Dot(Tangent)*.74)
				.GetSafeNormal(UE_SMALL_NUMBER,View.Right*Side);
			const FVector Across = Along.Cross(View.Eye).GetSafeNormal(UE_SMALL_NUMBER,View.Up);
			const float Span = FMath::Clamp(Half*.65f,110.f,560.f);
			const float Bend = Span*(Index ? -.36f : .31f);
			const FVector Middle = FMath::Lerp(Tip,Center,.48) + Across*(Bend*.46);
			return {Middle,Along,Across,Span,-Bend,Span*(Index ? .052f : .038f)};
		}
		const auto& Spec = Facets[Index-2];
		const float Unit = Half*Spec.Depth*.001f;
		const FVector D = View.Right.RotateAngleAxis(Spec.Angle,View.Eye);
		const FVector Across = D.Cross(View.Eye).GetSafeNormal();
		// Advance along the actual sight line. Translating parallel to the view
		// axis would send near cuts offscreen on a peripheral target.
		const FVector Mid = FMath::Lerp(View.Camera,Center,double(Spec.Depth))
			+ (View.Right*Spec.X+View.Up*Spec.Y)*Unit;
		const FVector Along = (D+View.Eye*(.087*FMath::Sin(Index*47.f))).GetSafeNormal();
		return {Mid,Along,Across,Spec.Reach*Unit,Spec.Bow*Unit,Spec.HalfWidth*Unit};
	}
}

void FSequence::Begin(double Now, FVector Point, AActor* Aim)
{
	Start = Now;
	Burst = Cancelled = -1.;
	Center = Point;
	Target = Aim;
	bReview = false;
	Extent = 0.f;
	Cuts.Reset(UE_ARRAY_COUNT(RiftArt::Facets)+2);
}

void FSequence::Cancel(double Now)
{
	if (Active() && Cancelled < 0. && Burst < 0.) Cancelled = Now;
}

void FSequence::Shatter(AActor* Owner, double Now, FVector Point)
{
	if (!Active() || Cancelled >= 0. || Burst >= 0.) Begin(Now,Point,nullptr);
	Center = Point;
	Burst = Now;
	if (auto* Feedback = Owner->FindComponentByClass<UGhostCombatFeedbackComponent>())
		Feedback->VoidBurst(Center);
	GhostFeedback::Sound(Owner,TEXT("RiftBurst"),Center,.78f);
}

void FView::Rift(const FRift& Cut, int32 Seed, float Length, float Width, float Strength, float Flare) const
{
	using namespace RiftArt;
	if (Strength <= .004f || Length <= 0.f || Width <= .001f) return;
	const int32 Steps = Density < .75f ? 16 : 28;
	const FVector Face = Cut.Across.Cross(Cut.Along).GetSafeNormal();
	const float Phase = float(Now*8.)+Seed*3.34f;
	const float Glint = FMath::Frac(float(Now*1.48)+Seed*.247f);
	for (int32 I=0; I<=Steps; ++I)
	{
		const float U = float(I)/Steps;
		const float T = U*Length*2.f-1.f;
		const FVector P = Cut.At(T);
		const float Edge = FMath::Sqrt(FMath::Max(0.f,FMath::Sin(UE_PI*U)));
		const float W = Width*Cut.Width*Edge*(.94f+.06f*FMath::Sin(Seed+17.f*T));
		const float Gleam = FMath::Max(0.f,1.f-FMath::Abs(U-Glint)*8.f);
		const float Pulse = .5f+.5f*FMath::Cos(Phase-17.f*T);
		const FVector Side = Cut.Across;
		const FVector Rim = Side*W;
		const float A = Strength*FMath::Min(1.f,Edge*2.f);
		const FVector Line = Side*(FMath::Clamp(.068f*W,.35f,1.37f)*Edge*(1.f+Flare*.37f));
		// Opposite slopes on the two lips split the refracted background. Keep the
		// dark interior opaque from the very first partial-length sample.
		Glass.Point(P-Rim*1.42,Mist,0.f);
		Glass.Point(P-Rim,Amethyst,A*.71f);
		Glass.Point(P-Rim*.8+Face*(W*.09),Void,A*.96f);
		Glass.Point(P+Rim*(.45+.083*Pulse)-Face*(W*.14),Void,A);
		Glass.Point(P+Rim*.91+Face*(W*.09),Mist,A*.98f);
		Glass.Point(P+Rim,Pearl,A*.82f);
		Glass.Point(P+Rim+Line,Amethyst,A*.37f);
		Glass.Point(P+Rim*1.37+Line,Mist,0.f);
		if (I) Glass.Bridge(8);
		const float Shine = A*(.36f+Flare*.34f+Gleam*.27f);
		Light.Point(P-Rim*1.72-Line,Purple,0.f);
		Light.Point(P-Rim-Line,Purple,A*.067f);
		Light.Point(P-Rim,Amethyst,Shine*.77f);
		Light.Point(P-Rim+Line,Amethyst,0.f);
		Light.Point(P+Rim*.69,Purple,0.f);
		Light.Point(P+Rim-Line,Purple,A*(.11f+.06f*Pulse));
		Light.Point(P+Rim,Pearl,Shine);
		Light.Point(P+Rim+Line,Amethyst,Shine*.48f);
		Light.Point(P+Rim*1.76+Line,Purple,0.f);
		if (I) Light.Bridge(9);
	}
	if (Length < 1.f)
	{
		const FVector Tip = Cut.At(Length*2.f-1.f);
		const float Scale = FMath::Clamp(Cut.Width*.55f,3.f,12.f);
		Light.Star(Tip,Cut.Along*(Scale*4.2f),Cut.Across*(Scale*.22f),Pearl,Strength*.8f);
		Light.Halo(Tip,Right*(Scale*1.72f),Up*(Scale*1.72f),Amethyst,Strength*.32f);
	}
	const int32 Count = FMath::RoundToInt(11.f*Density);
	for (int32 I=0; I<Count; ++I)
	{
		const float U = FMath::Frac(I*.618034f+Seed*.17f);
		const float T = U*2.f*Length-1.f;
		const float Travel = FMath::Frac(float(Now*3.1)+I*.314f+Seed*.58f);
		const float Side = (I%3 ? 1.f : -1.f) * Width*Cut.Width*FMath::Sqrt(FMath::Sin(UE_PI*U));
		const FVector At = Cut.At(T)+Cut.Across*(Side*(1.f+2.8f*Travel*Travel));
		const FVector D = Cut.Along*FMath::Clamp(Cut.Span*.036f,4.f,24.f);
		Light.Star(At,D-Cut.Across*(Side*.35f),Cut.Across*1.2,Amethyst,
			Strength*FMath::Sin(UE_PI*Travel)*.45f);
	}
}

void FView::Prism(FVector At, FVector Ray, float Size, float Roll, float Alpha) const
{
	using namespace RiftArt;
	const FVector Side = Ray.Cross(FVector::UpVector).GetSafeNormal(UE_SMALL_NUMBER,Right);
	const FVector D = Ray.RotateAngleAxis(Roll*.72f,Side);
	const FVector N = Side.RotateAngleAxis(Roll,D);
	const FVector A = At+D*Size, B = At-D*(Size*.71f);
	const FVector C = At + (N*.42-D*.09)*Size, E = At - (N*.29-D*.28)*Size;
	const FVector Keel = At+(D.Cross(N)*.39-D*.28)*Size;
	const float Lightness = FMath::Abs(float(N.Dot(Eye)));
	const float Shine = FMath::Pow(Lightness,7.f);
	// Do not weld unlike faces. Each triangle has its own normal for refraction.
	auto Face = [&](FVector X, FVector Y, FVector Z, FLinearColor Tint, float Opacity)
	{
		const int32 Base = Glass.V.Num();
		Glass.Point(X,Tint,Alpha*Opacity);
		Glass.Point(Y,Tint*.62f,Alpha*Opacity);
		Glass.Point(Z,Tint*.34f,Alpha*Opacity);
		Glass.Indices.Append({Base,Base+1,Base+2});
	};
	Face(A,C,Keel,Mist+Pearl*(Shine*.93f),.88f);
	Face(C,B,Keel,Void,.94f);
	Face(B,E,Keel,Mist,.87f);
	Face(A,Keel,E,Amethyst,.49f);
	Face(A,E,C,Purple,.65f);
	Face(C,E,B,Void,.88f);
	Light.Star((A+C)*.5,(A-C)*.61,N*FMath::Min(Size*.24f,1.8f),Pearl,Alpha*(.31f+Shine*.69f));
	if (Size > 13.f)
	{
		Light.Star((Keel+B)*.5,(Keel-B)*.53,N*2.5,Amethyst,Alpha*(.7f-.42f*Shine));
		Light.Star((A+E)*.5,(A-E)*.56,N*1.8,Pearl,Alpha*.6f);
	}
}

static void Shock(const FView& V, const FSequence& Seq, float Age, float Power)
{
	using namespace RiftArt;
	const FVector H = Seq.Horizontal, Z = Seq.Vertical, E = Z.Cross(H);
	const float Size = Seq.Extent;
	const float Crest = Power*(1.f-FMath::SmoothStep(float(FlashFrames-1),float(FlashFrames+2),Age));
	if (Crest > 0.f)
	{
		const FVector P = Seq.Center + E*(Size*.22f);
		V.Light.Star(P,H*(Size*1.25f),Z*(Size*.016f),Pearl,Crest);
		V.Light.Star(P,(Z-H*.35)*(Size*.92f),H*(Size*.011f),Amethyst,Crest*.78f);
		V.Light.Halo(P,H*(Size*.83f),Z*(Size*.61f),Amethyst,Crest*.14f);
	}
	if (Age >= 27.f) return;
	// Separate pressure fronts. Adjacent waves have different depth, eccentricity
	// and velocity so a closed, equally bright circumference cannot form.
	for (int32 I=0; I<7; ++I)
	{
		const float T = (Age-I%3)/25.f;
		if (T < 0.f || T >= 1.f) continue;
		const float Radius = (.04f + (1.f-FMath::Exp(-4.f*T))*(.75f+.13f*(I%5))) * Size;
		for (int32 J=0; J<=14; ++J)
		{
			const float U = float(J)/14.f;
			const float A = I*2.39996f + U*(.38f+.065f*I) - T*.15f;
			const FVector D = H*FMath::Cos(A)+Z*(FMath::Sin(A)*(.43f+.17f*(I%3)));
			const FVector P = Seq.Center+D*(Radius*(1.f+.041f*FMath::Sin(A*13.f+Age*.41f)))+E*(Size*(I*.053f+.06f));
			const float Opacity = FMath::Sin(UE_PI*U)*(1.f-T)*Power;
			V.Glass.Point(P-D*23,Purple,0.f);
			V.Glass.Point(P+E*4,Mist,Opacity*.59f);
			V.Glass.Point(P+D*17,Purple,0.f);
			V.Light.Point(P-D*14,Amethyst,0.f);
			V.Light.Point(P,Pearl,Opacity*.41f);
			V.Light.Point(P+D*5,Purple,0.f);
			if (J) { V.Glass.Bridge(3); V.Light.Bridge(3); }
		}
	}
}

static void Shards(const FView& V, const FSequence& Seq, float Age, float Power)
{
	using namespace RiftArt;
	const float Time = Age/60.f;
	FRandomStream Random(87831);
	// The pieces inherit the actual surface they broke away from. Near planes
	// split faster and shed the largest prisms first.
	if (Age < 85.f)
	{
		const int32 Count = FMath::Clamp(FMath::RoundToInt(7.f*V.Density),2,10);
		for (int32 K=0; K<Seq.Cuts.Num(); ++K)
		{
			const FRift& Cut = Seq.Cuts[K];
			Random.Initialize(8245+K);
			const float Speed = K < 9 ? .76f : K < 16 ? 1.1f : 1.54f;
			for (int32 I=0; I<Count; ++I)
			{
				const bool bLarge = !I && K%3;
				const float Position = Random.FRandRange(-1.f,1.f)*(bLarge ? .48f : .92f);
				const FVector Source = Cut.At(Position);
				const FVector Plane = (Source-Seq.Center).GetSafeNormal();
				const FVector Ray = (Plane+Random.VRand()*(bLarge ? .89 : .58)).GetSafeNormal();
				const float SpeedCM = Speed*Random.FRandRange(127.f,386.f);
				const float Spin = Random.FRandRange(193.f,853.f)*(I%2 ? -1.f : 1.f);
				const float Size = bLarge ? Cut.Span*Random.FRandRange(.085f,.159f) : Cut.Width*Random.FRandRange(.56f,2.24f);
				const float T = Age/(bLarge ? Random.FRandRange(48.f,85.f) : Random.FRandRange(24.f,69.f));
				if (T >= 1.f) continue;
				// The broad plates catch the airflow and coast. Small, sharp
				// splinters retain enough speed to pass through the near plane.
				const float Travel = bLarge ? .37f*(1.f-FMath::Exp(-3.f*Time)) : Time;
				const FVector At = Source+Ray*(SpeedCM*Travel)-FVector::UpVector*(Time*Time*(bLarge ? 107.f : 219.f));
				const float Scatter = 1.f-FMath::SmoothStep(.32f,1.f,T);
				const float Reveal = bLarge ? FMath::SmoothStep(1.f,8.f,Age) : 1.f;
				if (Reveal > 0.f)
					V.Prism(At,Ray,Size*Scatter*Reveal,K*34.f+Spin*Time,Power*Scatter);
			}
		}
	}
	Random.Initialize(63904);
	const int32 Dust = FMath::RoundToInt(840.f*V.Density);
	for (int32 I=0; I<Dust; ++I)
	{
		const FVector D = Random.VRand();
		const float Birth = Random.FRandRange(0.f,18.f);
		const float T = (Age-Birth)/(Random.FRandRange(67.f,float(Tail))-Birth);
		const float Radius = Seq.Extent*Random.FRandRange(.21f,1.23f);
		const float Scale = Random.FRandRange(.5f,2.7f);
		if (T <= 0.f || T >= 1.f) continue;
		const FVector Drift = FVector::UpVector.Cross(D)*FMath::Sin(7.f*T+I);
		const FVector At = Seq.Center + D*(Radius*(1.f-FMath::Exp(-6.9f*T))) + Drift*(T*54.f)
			- FVector::UpVector*(169.f*T*T-44.f*T);
		const float Bright = Power*(1.f-FMath::SmoothStep(.18f,1.f,T))*(.6f+.29f*FMath::Sin(I+19.f*T));
		const FVector L = (D+Drift*T)*(Scale*(1.f+14.f*FMath::Exp(-18.f*T)));
		V.Light.Star(At,L,V.Eye.Cross(D)*Scale,I%4 ? Pearl : Amethyst,Bright);
		if (!(I%8)) V.Light.Star(At,V.Right*(Scale*4.),V.Up*(Scale*6.),Purple,Bright*.21f);
	}
}

static void Infall(const FView& V, FVector Center, float Frame, float Power)
{
	using namespace RiftArt;
	// A filament runs from each lifting piece towards the field centre. Drive
	// both from the same spiral so the stones accelerate into their own wakes.
	const int32 Streams = FMath::RoundToInt(21.f*V.Density);
	FRandomStream Random(361004);
	for (int32 I=0; I<Streams; ++I)
	{
		const float Start = Random.FRandRange(-12.f,26.f);
		const float T = (Frame-Start)/Random.FRandRange(49.f,68.f);
		const float Radius = Random.FRandRange(155.f,346.f);
		const float Lift = Random.FRandRange(45.f,119.f);
		const float Size = Random.FRandRange(4.f,16.f);
		const float Angle = I*2.39996f;
		if (T < 0.f || T >= 1.f) continue;
		const float Opacity = Power*FMath::SmoothStep(0.f,.21f,T)*(1.f-FMath::SmoothStep(.8f,1.f,T));
		const float Progress = T*T;
		const FVector D(FMath::Cos(Angle+Progress*2.1f),FMath::Sin(Angle+Progress*2.1f),0.);
		const FVector At = Center+D*(Radius*(1.f-Progress))
			+FVector::UpVector*(FMath::Sin(T*UE_PI)*Lift-112.f*(1.f-Progress));
		V.Prism(At,D,Size*(1.f-.58f*Progress),Angle*93.f+T*271.f,Opacity);
		for (int32 J=0; J<=14; ++J)
		{
			const float U = float(J)/14.f;
			const float A = Progress+U*(1.f-Progress);
			const FVector Axis(FMath::Cos(Angle+A*2.1f),FMath::Sin(Angle+A*2.1f),0.);
			const FVector P = Center+Axis*(Radius*(1.f-A))
				+FVector::UpVector*(FMath::Sin(FMath::Sqrt(A)*UE_PI)*Lift-112.f*(1.f-A));
			const float Weight = Opacity*FMath::Sin(U*UE_PI);
			const float Pulse = FMath::Max(0.f,1.f-7.f*FMath::Abs(FMath::Frac(T*2.1f)-U));
			V.Light.Point(P-Axis*12.,Purple,0);
			V.Light.Point(P-Axis*2.,Amethyst,Weight*.12f);
			V.Light.Point(P,Pearl,Weight*(.16f+.42f*Pulse));
			V.Light.Point(P+Axis*3.,Purple,0);
			if (J) V.Light.Bridge(4);
		}
	}
}

float FView::Weave(AActor* Owner, FSequence& Seq, const FBlade* Blades) const
{
	using namespace RiftArt;
	const float Frame = float((Now-Seq.Start)*60.);
	if (!Seq.bReview && Seq.Burst < 0. && !Seq.Target.IsValid()) Seq.Cancel(Now);
	// Audio time is undilated and pause-aware. Tolerate rounding in tick
	// deltas when an update lands on a presentation frame boundary.
	constexpr float Epsilon = .001f;
#if !UE_BUILD_SHIPPING
	if (Seq.bReview && Seq.Cancelled < 0. && Seq.Burst < 0. && Frame + Epsilon >= Peak)
		Seq.Shatter(Owner,Seq.Start+Peak/60.,Seq.Center);
#endif
	const bool bBurst = Seq.Burst >= 0.;
	const bool bCancelled = Seq.Cancelled >= 0.;
	const float Age = bBurst ? FMath::Max(0.f,float((Now-Seq.Burst)*60.)) : 0.f;
	const float Fade = bCancelled ? 1.f-FMath::SmoothStep(0.f,CancelSeconds,float(Now-Seq.Cancelled)) : 1.f;
	if (Age + Epsilon >= Tail || Fade <= 0.f)
	{
		Seq = {};
		return 0.f;
	}
	const float Power = (GhostFeedback::Full() ? 1.f : .46f)*Fade;
	const float Limit = Seq.bReview ? float(Peak-4) : 54.f;
	const float Tension = bBurst ? 1.f : FMath::SmoothStep(0.f,Limit,Frame);
	if (bBurst && Seq.Extent == 0.f)
	{
		Seq.Extent = FMath::Clamp(float((Camera-Seq.Center).Dot(Eye))*TanHalfFOV,96.f,1600.f);
		Seq.Horizontal = Right;
		Seq.Vertical = Up;
	}
	if (!bBurst && !bCancelled)
		if (auto* Feedback = Owner->FindComponentByClass<UGhostCombatFeedbackComponent>())
			Feedback->VoidTension(Seq.Center,Tension);
	if (!bBurst && !GhostFeedback::Trails()) return 0.f;
	if (bBurst && !GhostFeedback::Contact()) return 0.f;

	// Iterate in order rather than comparing tick indices. At 30 Hz several
	// cuts can be reached together. Confirmation materializes all remaining
	// slits immediately without replaying four sounds on the same tick.
	int32 Index = 0;
	bool bCutSound = false;
	for (const FRound& Round : Rounds)
	{
		const float Local = Frame - (Seq.bReview ? Round.Review : Round.Live);
		for (int32 I=0; I<Round.Count; ++I,++Index)
		{
			const float Travel = Local-Round.Offsets[I];
			if (Index >= Seq.Cuts.Num())
			{
				if (bCancelled || (!bBurst && Travel+Epsilon < 0.f)) continue;
				Seq.Cuts.Add(Capture(*this,Blades,Seq.Center,Index));
				if (!bBurst && !I) bCutSound = true;
			}
			const float Decay = 1.f-FMath::SmoothStep(3.f,14.f+float(Index%6)*3.f,Age);
			if (Decay <= .001f) continue;
			FRift Cut = Seq.Cuts[Index];
			const float Release = Age*Age*.00083f;
			Cut.Center += Cut.Across*(Cut.Span*(Index%2 ? Release : -Release));
			Cut.Span *= 1.f+Release;
			const float Length = bBurst ? 1.f : FMath::Clamp((Travel+1.f+Epsilon)/Round.Frames,0.f,1.f);
			const float Crest = bBurst ? 1.f-FMath::SmoothStep(float(FlashFrames-1),float(FlashFrames+2),Age)
				: .25f*FMath::Exp(-Travel*.29f)+.23f*FMath::SmoothStep(Limit-10.f,Limit,Frame);
			const float Width = Round.Width*(.64f+Tension*.36f)*(1.f+Crest*.19f)*Fade*Decay;
			const float Strength = Power*Round.Strength*Decay*(bBurst || Seq.bReview ? 1.f : .71f);
			Rift(Cut,Index+1,Length,Width,Strength,Crest);
		}
	}
	if (bCutSound) GhostFeedback::Sound(Owner,TEXT("RiftCut"),Seq.Center,.34f+.18f*Tension,.93f+.24f*Tension);
	if (bBurst)
	{
		Shock(*this,Seq,Age,Power);
		Shards(*this,Seq,Age,Power);
		return Power*(.19f*FMath::Exp(-Age*.06f) + .81f*(1.f-FMath::SmoothStep(2.f,10.f,Age)));
	}
	if (Seq.bReview && Frame < 95.f) Infall(*this,Seq.Center,Frame,Power);
	const int32 Dust = FMath::RoundToInt(114.f*Density);
	for (int32 I=0; I<Dust; ++I)
	{
		const float U = 1.f-FMath::Frac(Frame*.018f+I*.617f);
		const float Azimuth = I*2.39996f+U*1.62f;
		const FVector D(FMath::Cos(Azimuth),FMath::Sin(Azimuth),FMath::Sin(I*36.f)*.51f);
		const FVector P = Seq.Center+D*(U*(180.f+I%9*17.f)) + FVector::UpVector*(U*44.f);
		const float Alpha = Power*FMath::Sin(UE_PI*U);
		if (I%7) Light.Star(P,D*(14.f-9.f*U),Eye.Cross(D)*1.2,Amethyst,Alpha*.62f);
		else Prism(P,D.GetSafeNormal(),6.f+I%5,Frame*2.71f+I,Alpha);
	}
	return Power*(.032f+.112f*Tension);
}
}
