#include "GhostWeaponVisuals.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace GhostWeaponVisuals
{
namespace Garnet
{
static const FLinearColor Black(.005f,.001f,.009f), Wine(.13f,.001f,.025f), Ruby(.91f,.004f,.049f);
static const FLinearColor Rose(1.f,.082f,.208f), Silver(1.f,.74f,.83f);

// A broken diamond cross section, with separate vertices on the two refracting faces.
static void Chip(const FView& V, FVector P, FVector Spine, FVector Side, float Alpha, float Angle)
{
	const FVector D = Side.RotateAngleAxis(Angle,Spine.GetSafeNormal());
	const FVector N = Spine.GetSafeNormal().Cross(D);
	const FVector A = P-Spine, B = P+Spine*.82;
	const FVector C = P+D, E = P-D*.82, Ridge = P+N*.54;
	const int32 Base = V.Ink.V.Num();
	V.Ink.Point(A,Black,Alpha);
	V.Ink.Point(C,Wine,Alpha);
	V.Ink.Point(B,Silver,Alpha);
	V.Ink.Point(E,Black,Alpha);
	V.Ink.Indices.Append({Base,Base+1,Base+2,Base,Base+2,Base+3});
	const float Flash = .33f+.61f*FMath::Pow(FMath::Abs(float(N.GetSafeNormal().Dot(V.ToEye))),6.f);
	for (const FVector& Corner : {C,E})
	{
		const int32 First = V.Glass.V.Num();
		V.Glass.Point(Corner,Black,Alpha*.86f);
		V.Glass.Point(Ridge,Ruby,Alpha*.86f);
		V.Glass.Point(B,Rose,Alpha*.66f);
		V.Glass.Indices.Append({First,First+1,First+2});
	}
	V.Light.Star(P+Spine*.38,Spine*.61,Side*.27,Rose,Flash*Alpha);
}

// Each section is a separate shard when the crown breaks. Moving the segments
// along their own trajectories keeps the outline intact until the fracture.
static void Fang(const FView& V, const FAxeTooth& Tooth, float Time, int32 Index, float Strength)
{
	const float Age = Time-Tooth.Delay;
	if (Age <= 0.f || Age > .81f) return;
	const float Extension = 1.f-FMath::Pow(1.f-FMath::Min(1.f,Age/.147f),3.f);
	const float Hold = .29f+.047f*(Index%4);
	const FVector Axis = Tooth.Rise.GetSafeNormal();
	const FVector Edge = Tooth.Edge;
	const FVector Face = Axis.Cross(Edge);
	const FVector Root = Tooth.Root;
	const float Width = Tooth.Width*Extension;
	const float Shine = Strength*(.145f+.69f*FMath::Exp(-Age*11.f));
	const float Opaque = FMath::SmoothStep(0.f,.049f,Age);
	// Notches in the bevel turn inward near the tip like the axe's hooked heel.
	constexpr float Profile[][2] = {{0,.41f},{.21f,.72f},{.39f,.95f},{.58f,.61f},{.68f,1.07f},{.72f,.69f},{.89f,.34f},{1,0}};
	for (int32 J=1; J<UE_ARRAY_COUNT(Profile); ++J)
	{
		const float Break = Age-Hold+.013f*J;
		const float Dissolve = 1.f-FMath::SmoothStep(.024f,.29f,Break);
		if (Dissolve <= 0.f) continue;
		const float Drift = FMath::Max(0.f,Break);
		const float Alpha = Opaque*Dissolve;
		const float Pulse = Shine+.53f*Strength*FMath::Exp(-FMath::Abs(Break)*31.f);
		const float H = (Profile[J-1][0]+Profile[J][0])*.5f;
		const FVector Pivot = Root+Tooth.Rise*(H*Extension);
		const float Phase = float(Index*5+J*13);
		const FVector Velocity = Axis*(71+93*H)+Edge*(139*FMath::Sin(Phase))+Face*(105*FMath::Cos(Phase));
		const FVector Offset = Velocity*Drift-FVector::UpVector*(592*Drift*Drift);
		const FQuat Spin((Face+Edge*.65).GetSafeNormal(),Drift*FMath::Sin(Phase)*7.8f);
		const float Burn = FMath::Exp(-FMath::Abs(Age*3.72f-H)*7.6f);
		const float Glint = Alpha*(Pulse+.33f*Burn);
		const float Specular = FMath::Pow(float(FMath::Abs(Spin.RotateVector(Face).Dot(V.ToEye))),9.f);
		for (int32 K=J-1; K<=J; ++K)
		{
			const float U = Profile[K][0];
			const FVector P = Root+Tooth.Rise*(U*Extension)+Edge*(Width*(U*2.2f-3.2f*U*U));
			const FVector Drifted = Pivot+Offset+Spin.RotateVector(P-Pivot)*Dissolve;
			const FVector R = Spin.RotateVector(Edge)*(Profile[K][1]*Width*Dissolve);
			const FVector Bevel = Spin.RotateVector(Face)*(Profile[K][1]*Width*.64*Dissolve);
			const FVector A = Drifted-R*.82, B = Drifted+R;
			const FVector Ridge = Drifted+R*(K%2 ? .30 : -.12)+Bevel;
			const FLinearColor Hot = FMath::Lerp(Ruby,Silver,Burn*.74f);
			const FLinearColor Plane = FMath::Lerp(Wine,Rose,.07f+.39f*Specular);
			V.Ink.Point(A,Ruby,Alpha);
			V.Ink.Point(A+R*.09,J%2 ? Plane : Black,Alpha);
			V.Ink.Point(Ridge,J%2 ? Black : Plane,Alpha);
			V.Ink.Point(B-R*.09,Black,Alpha);
			V.Ink.Point(B,Hot,Alpha);
			V.Glass.Point(A+R*.14,Black,Alpha*.82f);
			V.Glass.Point(Ridge,J%2 ? Wine : Plane,Alpha*.54f);
			V.Glass.Point(B-R*.14,Black,Alpha*.91f);
			V.Light.Point(A-R*.52,Ruby,0);
			V.Light.Point(A,Hot,Glint);
			V.Light.Point(A+R*.14,Ruby,0);
			V.Light.Point(Ridge-R*.042,Hot,0);
			V.Light.Point(Ridge,Hot,Glint*.52f);
			V.Light.Point(Ridge+R*.042,Hot,0);
			V.Light.Point(B-R*.13,Ruby,0);
			V.Light.Point(B,FMath::Lerp(Rose,Silver,Burn),Glint*.85f);
			V.Light.Point(B+R*.27,Rose,0);
		}
		V.Ink.Bridge(5);
		V.Glass.Bridge(3);
		V.Light.Bridge(9);
	}
	const float Glint = Strength*Opaque*(1.f-FMath::SmoothStep(.12f,Hold-.09f,Age));
	const FVector Tip = Root + Tooth.Rise*Extension-Edge*Width;
	V.Light.Star(Tip,Axis*42,V.ToEye.Cross(Axis)*4,Silver,Glint);
	V.Light.Star(Tip,V.Right*44,V.Up*2,Rose,Glint);
}
}

void Reap(UWorld& World, FState& State, const FGhostResolvedHit& Hit)
{
	if (!GhostFeedback::Ground()) return;
	const int32 Stacks = Hit.WoundStacks;
	FAxeCrown* Current = State.Crowns.FindByPredicate([&Hit](const FAxeCrown& C){ return C.Serial == Hit.AttackSerial; });
	// Keep the first impact point fixed. A later contact in the same sweep can
	// unlock extra pairs of blades without resetting the age or replaying the burst.
	if (Current && Current->Stacks >= Stacks) return;
	if (!Current)
	{
		const FVector Impact = Hit.Contact.ImpactPoint;
		const FVector Z = FVector::UpVector;
		FHitResult Floor;
		if (!World.LineTraceSingleByObjectType(Floor,Impact+Z*20,Impact-Z*275,FCollisionObjectQueryParams(ECC_WorldStatic))
			|| Floor.ImpactNormal.Z < .72) return;
		Current = &Push<3>(State.Crowns);
		Current->Center = Floor.ImpactPoint+Floor.ImpactNormal*3;
		Current->Up = Floor.ImpactNormal;
		const FVector Facing = Hit.Contact.Attacker ? Hit.Contact.Attacker->GetActorForwardVector() : FVector::ForwardVector;
		const FVector Direction = Hit.Contact.AttackDirection.GetSafeNormal2D(UE_SMALL_NUMBER,Facing);
		Current->Forward = FVector::VectorPlaneProject(Direction,Current->Up).GetSafeNormal();
		Current->Serial = Hit.AttackSerial;
		Current->Seed = ++State.Seed;
	}
	auto& Event = *Current;
	Event.Stacks = Stacks;
	Event.Teeth.Reset();
	const FVector Right = Event.Up.Cross(Event.Forward);
	const float Scale = .61f+.13f*Stacks;
	const FCollisionObjectQueryParams Walls(ECC_WorldStatic);
	// Taller ribs stand behind the victim. The front stays open toward the fighter.
	for (int32 I=0; I<=2*(Stacks+1); ++I)
	{
		const int32 Tier = (I+1)/2;
		const float Sign = I%2 ? -1.f : 1.f;
		const FVector Out = Right*Sign;
		const FVector At = Event.Center+(Event.Forward*(124-Tier*25)+Out*(Tier*37))*Scale;
		FHitResult Floor;
		if (!World.LineTraceSingleByObjectType(Floor,At+Event.Up*26,At-Event.Up*25,Walls)
			|| Floor.ImpactNormal.Z < .72) continue;
		const FVector Root = Floor.ImpactPoint+Floor.ImpactNormal*2;
		if (World.LineTraceTestByObjectType(Event.Center+Event.Up*14,Root+Event.Up*14,Walls)) continue;
		constexpr float Height[] = {345,208,280,167,79};
		const FVector Rise = (Event.Up*(Height[Tier]+11*FMath::Sin(I*1.21f))
			+ Out*(Tier*41)+Event.Forward*(Tier*4+11))*Scale;
		if (World.LineTraceTestByObjectType(Root,Root+Rise,Walls)) continue;
		const FVector Edge = FVector::VectorPlaneProject(Out+Event.Forward*.21,Rise.GetSafeNormal()).GetSafeNormal();
		Event.Teeth.Add({Root,Rise,Edge,(40.f-4.5f*Tier)*Scale,.02f+.025f*Tier});
	}
}

void FView::AxeHead(const FTransform& Grip, float Clock, float Charge) const
{
	using namespace Garnet;
	const FVector Eye = Grip.TransformPosition(FVector(12,0,91));
	const FVector Out = Grip.GetUnitAxis(EAxis::X);
	const FVector Along = Grip.GetUnitAxis(EAxis::Z);
	const float Pulse = .16f+.06f*FMath::Sin(Clock*4)+Charge*.56f;
	Light.Halo(Eye,Right*(17+Charge*35),Up*(25+Charge*31),Ruby,Pulse);
	// Authored edge profile of SM_Axe in local centimetres, from heel to toe.
	constexpr float Edge[][2] = {{25.8f,51.6f},{35.7f,62},{38,66},{41.5f,74.4f},{43.62f,89.1f},{43,99},{40.57f,109.8f},{36.4f,119}};
	for (int32 I=0; I<UE_ARRAY_COUNT(Edge); ++I)
	{
		const FVector P = Grip.TransformPosition(FVector(Edge[I][0],0,Edge[I][1]));
		const float W = FMath::Sin(I*UE_PI/(UE_ARRAY_COUNT(Edge)-1));
		const FVector D = Out*(1+Charge*9*W);
		Light.Point(P-D*2,Ruby,0);
		Light.Point(P+Out*.4,Rose,Pulse);
		Light.Point(P+D*1.8,Ruby,0);
		if (I) Light.Bridge(3);
	}
	if (Charge <= 0.f) return;
	const FQuat Axis = Grip.GetRotation();
	for (int32 I=0; I<Count(47*Charge); ++I)
	{
		const float T = FMath::Frac(Clock*1.77f+I*.382f);
		const float R = (1.f-T)*(65+Charge*83);
		const FVector D = Axis.RotateVector(FVector::ForwardVector.RotateAngleAxis(I*137.f+T*147.f,FVector::UpVector));
		const FVector At = Eye+D*R+Along*(R*FMath::Sin(I*3.93f));
		const FVector V = (-D+Along.Cross(D)*1.17).GetSafeNormal();
		const float A = FMath::Sin(T*UE_PI);
		Fragment(At,V*(6+11*Charge),1.9f,I%3 ? Ruby : Silver,A,true);
	}
}

void FView::Crown(const FAxeCrown& Event, const FVector* Axe) const
{
	using namespace Garnet;
	const float Age = Event.Age;
	const float Power = (.61f+.13f*Event.Stacks)*(GhostFeedback::Full() ? 1.f : .64f);
	const FVector N = Event.Up, X = Event.Forward, Y = N.Cross(X);
	const FVector Origin = Event.Center;
	const float Flash = Power*(1.f-FMath::SmoothStep(.041f,.23f,Age));
	const float Fade = 1.f-FMath::SmoothStep(.28f,1.f,Age);
	if (Flash > 0.f)
	{
		const FVector Flame = Origin+N*(63+Age*278);
		Light.Star(Flame,N*289,Right*28,Rose,Flash);
		Light.Star(Flame,N*169,Right*6,Silver,Flash);
		Light.Star(Origin+N*8,Y*(167+Age*456),N*27,Ruby,Flash*.83f);
		Light.Halo(Flame,Right*103,Up*132,Ruby,Flash*.58f);
	}
	for (int32 I=0; I<Event.Teeth.Num(); ++I)
	{
		const auto& Tooth = Event.Teeth[I];
		const float Open = FMath::SmoothStep(0.f,Tooth.Delay,Age);
		const FVector Across = N.Cross(Tooth.Root-Origin).GetSafeNormal();
		// Branching floor cuts propagate to the confirmed roots before the blades rise.
		for (int32 J=0; J<=9 && Fade>0.f; ++J)
		{
			const float U = J/9.f;
			const FVector At = FMath::Lerp(Origin,Tooth.Root,U)+Across*(9*FMath::Sin(UE_PI*U)*FMath::Cos(J*7.4f+I));
			const FVector W = Across*(3+6*FMath::Square(FMath::Sin(18*U+I)));
			const float Alpha = Fade*FMath::SmoothStep(U-.15f,U,Open);
			Ink.Point(At-W*2,Black,0);
			Ink.Point(At,Black,Alpha);
			Ink.Point(At+W*2,Black,0);
			Light.Point(At-W,Ruby,0);
			Light.Point(At,U<.28f ? Ruby : Rose,Alpha*Power*.64f);
			Light.Point(At+W,Ruby,0);
			if (J) { Ink.Bridge(3); Light.Bridge(3); }
		}
		Ink.Star(Tooth.Root,X*52,Y*47,Black,Fade*Open);
		Light.Halo(Tooth.Root+N*11,Right*64,Up*40,Ruby,Fade*Open*Power*.51f);
		Fang(*this,Tooth,Age,I,Power);
	}
	// Burst at the roots, then shed reflective splinters as the blades come apart.
	FRandomStream Rng(Event.Seed);
	for (int32 I=0; I<Count(143*Power); ++I)
	{
		const bool bBreak = (I%3 == 0) && !Event.Teeth.IsEmpty();
		const float Angle = Rng.FRandRange(-2.43f,2.43f);
		const FVector D = X*FMath::Cos(Angle)+Y*FMath::Sin(Angle);
		const float Range = Rng.FRandRange(92.f,354.f)*Power;
		const float Lift = Rng.FRandRange(48.f,312.f)*Power;
		const float Size = Rng.FRandRange(2.f,14.f)*Power;
		const float Spin = Rng.FRandRange(-530.f,530.f);
		const float Life = Rng.FRandRange(.39f,.78f);
		const float T = (Age-Rng.FRandRange(0.f,.095f)-(bBreak ? .28f : 0.f))/Life;
		if (T <= 0.f || T >= 1.f) continue;
		FVector Start = Origin, Base = Start;
		if (bBreak)
		{
			const FAxeTooth& Tooth = Event.Teeth[I%Event.Teeth.Num()];
			Base = Tooth.Root;
			Start = Base+Tooth.Rise*(.23f+.63f*FMath::Frac(I*.618f));
		}
		const float Rise = 4*T*(1-T);
		const FVector P = FMath::Lerp(Start,Base,T*T)+D*(T*Range)+N*(Rise*Lift*(bBreak ? .36f : 1.f));
		const FVector Side = N.Cross(D);
		const FVector Tangent = (D*Range+N*(4*(1-2*T)*Lift)).GetSafeNormal();
		const float Alpha = FMath::SmoothStep(0.f,.12f,T)*(1.f-FMath::SmoothStep(.59f,1.f,T));
		if (I%2)
		{
			const FVector Axis = Tangent.RotateAngleAxis(Spin*T,Side);
			Chip(*this,P,Axis*Size,Side*(Size*.42),Alpha,Spin*T*.84f);
		}
		else
		{
			Light.Star(P,Tangent*(Size*1.74),ToEye.Cross(Tangent)*1.78,I%8 ? Ruby : Silver,Alpha);
		}
	}
	// One soul per consumed mark returns to the moving garnet inset in the axe.
	if (!Axe || !GhostFeedback::Trails() || FVector::DistSquared(*Axe,Origin)>FMath::Square(885.)) return;
	for (int32 I=0; I<Event.Stacks; ++I)
	{
		const float Head = (Age-.24f-I*.082f)/.54f;
		if (Head <= 0.f || Head >= 1.3f) continue;
		const float FadeTail = 1.f-FMath::SmoothStep(1.f,1.3f,Head);
		for (int32 J=0; J<=21; ++J)
		{
			const float T = J/21.f;
			const float U = FMath::Clamp(Head-(1.f-T)*.3f,0.f,1.f);
			const float Phi = U*4.2f+I*2.0944f;
			const float Spread = FMath::Sin(UE_PI*U)*Power;
			const FVector P = FMath::Lerp(Origin+N*98,*Axe,U)
				+ (Y*(132*FMath::Cos(Phi))+N*(109+86*FMath::Sin(Phi)))*Spread;
			const float Alpha = FadeTail*T;
			const FVector W = (Right*FMath::Sin(Phi)+Up*FMath::Cos(Phi))*(1+11*T);
			Ink.Point(P-W,Black,0);
			Ink.Point(P,Black,Alpha);
			Ink.Point(P+W,Black,0);
			Light.Point(P-W*.46,Ruby,0);
			Light.Point(P,T>.9f ? Silver : Rose,Alpha*Power);
			Light.Point(P+W*.46,Ruby,0);
			if (J) { Ink.Bridge(3); Light.Bridge(3); }
			if (J==21) Light.Halo(P,Right*18,Up*18,Rose,Alpha*.67f);
		}
	}
}
}
