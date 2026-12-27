#include "GhostGrappleVisuals.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

namespace GhostChain
{
	static const FLinearColor Iron(.005f,.012f,.031f), Steel(.068f,.13f,.175f), Silver(.76f,.89f,1.f);
	static const FLinearColor Deep(.012f,.062f,.24f), Azure(.008f,.29f,1.f), Ice(.043f,.89f,1.f);
	constexpr float Lifetime = .195f;
}

void FGhostGrappleVisuals::Begin(UProceduralMeshComponent* Surface)
{
	for (auto* Layer : {&Metal,&Prism,&Light})
	{
		Layer->V.Reset();
		Layer->C.Reset();
		Layer->Indices.Reset();
	}
	const auto* View = UGameplayStatics::GetPlayerCameraManager(Surface,0);
	const FQuat Rotation = View ? View->GetCameraRotation().Quaternion() : Surface->GetOwner()->GetActorQuat();
	Eye = -Rotation.GetForwardVector();
	Right = Rotation.GetRightVector();
	Up = Rotation.GetUpVector();
	Camera = View ? View->GetCameraLocation() : Surface->GetOwner()->GetActorLocation()+Eye*350.;
	bTrails = GhostFeedback::Trails();
	bFull = GhostFeedback::Full();
	Brilliance = bFull ? 1.f : .52f;
	Density = GhostFeedback::ParticleScale();
	Now = Surface->GetWorld()->GetAudioTimeSeconds();
	Samples.RemoveAll([this](const FSample& Sample){ return !bTrails || Now-Sample.Time >= GhostChain::Lifetime; });
}

void FGhostGrappleVisuals::Upload(UProceduralMeshComponent* Surface)
{
	Metal.Apply(Surface,0);
	Prism.Apply(Surface,1);
	Light.Apply(Surface,2);
}

void FGhostGrappleVisuals::Link(FVector P, FVector Axis, FVector Radial, float Power)
{
	using namespace GhostChain;
	// An oval tube with a bevel. Reflect the cold horizon into its outer faces,
	// keeping a black underside between links even in the middle of the pulse.
	const FVector B = Axis.Cross(Radial);
	const FVector V = (Camera-P).GetSafeNormal(UE_SMALL_NUMBER,Eye);
	const int32 Steps = bFull ? 16 : 12;
	const int32 Sides = bFull ? 7 : 4;
	for (int32 I = 0; I <= Steps; ++I)
	{
		const float A = UE_TWO_PI * I / Steps;
		const FVector Long = Axis*FMath::Cos(A);
		const FVector Wide = Radial*FMath::Sin(A);
		const FVector Path = P+Long*10.6+Wide*5.35;
		const FVector Out = (Long*.5+Wide).GetSafeNormal();
		for (int32 J = 0; J <= Sides; ++J)
		{
			const float Theta = UE_TWO_PI * J / Sides;
			const FVector N = Out*FMath::Cos(Theta)+B*FMath::Sin(Theta);
			const FVector Reflection = N*(2.*N.Dot(V))-V;
			const float Horizon = float(Reflection.Z);
			const float Sheen = FMath::Exp(-38.f*FMath::Square(Horizon-.39f));
			const auto Alloy = Iron + Steel*FMath::SmoothStep(-.25f,.6f,Horizon) + Silver*(.75f*Sheen);
			Metal.Point(Path+N*1.87,Alloy + Ice*(.55f*Power),1.f);
		}
		if (I) Metal.Bridge(Sides+1);
	}
	if (Power > .05f)
		Light.Star(P,Axis*24.,Radial*9.,Ice,.58f*Power);
}

// A dark forged ridge above a second, translucent blade. The four heads
// spread in flight, then fold their barbs around the actual anchor.
void FGhostGrappleVisuals::Talon(FVector P, FVector Axis, FVector Radial, float Size, float Grip, float Flash)
{
	using namespace GhostChain;
	const FVector Across = Axis.Cross(Radial);
	const float Span = 73.f-31.f*Grip;
	const FVector Root = P+(-Axis*53.+Radial*4.)*Size;
	const FVector Shoulder = P+(-Axis*38.+Radial*Span)*Size;
	const FVector Knuckle = P+(Axis*(3.+25.*Grip)+Radial*(Span*1.1))*Size;
	const FVector Tip = P+(Axis*(5.+11.*Grip)+Radial*(43.-32.*Grip))*Size;
	for (int32 I = 0; I <= 18; ++I)
	{
		const float T = I/18.f, S = 1.f-T;
		const FVector Pos = Root*(S*S*S)+Shoulder*(3.f*T*S*S)+Knuckle*(3.f*T*T*S)+Tip*(T*T*T);
		const FVector D = ((Shoulder-Root)*(S*S)+(Knuckle-Shoulder)*(2.f*S*T)+(Tip-Knuckle)*(T*T)).GetSafeNormal();
		const FVector N = Across.Cross(D);
		const float Edge = FMath::Sin(UE_PI*T);
		const float Barb = FMath::Max(0.f,1.f-FMath::Abs(T-.33f)*8.f);
		const float Width = (Edge*(1.28f-T)+.35f*S)*Size;
		const FVector Crown = Pos + N*(Width*6.f) - D*(Barb*13.f*Size) + Radial*(Barb*8.f*Size);
		const FVector Razor = Pos - N*(Width*6.f);
		const FVector Bevel = Across*(Width*4.f);
		Metal.Point(Crown,Silver,.98f);
		Metal.Point(FMath::Lerp(Crown,Pos,.23),Steel,1.f);
		Metal.Point(Pos+Bevel,Iron,1.f);
		Metal.Point(Razor,Azure,.88f);
		Metal.Point(Pos-Bevel,Iron,1.f);
		Metal.Point(Crown,Silver,.88f);
		if (I) Metal.Bridge(6);

		if (bFull)
		{
			Prism.Point(Crown,Ice,.38f*Edge);
			Prism.Point(Crown + Radial*(Edge*8.f*Size)-Axis*(S*Edge*46.f*Size),Deep,.50f*Edge);
			Prism.Point(Crown + Radial*(Edge*14.f*Size)-Axis*(S*Edge*76.f*Size),Azure,0);
			if (I) Prism.Bridge(3);
		}
		const float Intensity = Brilliance*(.64f + Flash*.36f)*FMath::Sqrt(FMath::Max(0.f,Edge));
		Light.Point(Razor+N*(5.f*Size),Azure,0);
		Light.Point(Razor,Silver,Intensity);
		Light.Point(Razor-N*(1.6f*Size),Ice,.56f*Intensity);
		Light.Point(Razor-N*(9.f*Size),Azure,0);
		if (I) Light.Bridge(4);
	}
}

void FGhostGrappleVisuals::Snap(FVector At, FVector Axis, FVector Side, FVector Vertical, float Time, float Size)
{
	using namespace GhostChain;
	const float F = 1.f-FMath::SmoothStep(.013f,.097f,Time);
	if (F > 0.f)
	{
		const FVector East = (Right+Up*.28)*Size;
		const FVector North = (Up-Right*.28)*Size;
		Light.Star(At,East*114.,North*6.,Silver,F*Brilliance);
		Light.Star(At,North*74.,East*5.,Ice,F*Brilliance);
		Light.Halo(At,East*77.,North*77.,Azure,F*Brilliance*.56f);
	}
	FRandomStream Scatter(3511);
	const int32 Count = FMath::RoundToInt(42.f*Density);
	for (int32 I = 0; I < Count; ++I)
	{
		const float U = Time/Scatter.FRandRange(.11f,.245f);
		const float A = I*2.39996f;
		const FVector Ray = Side*FMath::Cos(A)+Vertical*FMath::Sin(A)-Axis*Scatter.FRandRange(.16f,1.5f);
		const float Distance = Scatter.FRandRange(48.f,140.f);
		if (U >= 1.f) continue;
		const FVector P = At+Ray*(Size*(15.f+Distance*(2.f-U)*U))-FVector::UpVector*(35.f*U*U);
		const FVector Along = Ray*(Size*(15.f-11.f*U));
		const FVector Width = Eye.Cross(Ray).GetSafeNormal()*Size*(I%3 ? 1.7 : 3.2);
		const float Alpha = Brilliance*(1.f-U);
		if (I%3==0)
		{
			Prism.Point(P-Along,Deep,0);
			Prism.Point(P-Width,Azure,Alpha);
			Prism.Point(P+Width,Ice,Alpha);
			Prism.Point(P+Along,Silver,Alpha);
			Prism.Bridge(2);
		}
		Light.Star(P,Along,Width,I%3 ? Ice : Silver,.84f*Alpha);
	}
}

void FGhostGrappleVisuals::Wake()
{
	using namespace GhostChain;
	if (Samples.Num() < 2) return;
	const FSample& Head = Samples.Last();
	const float Released = float(Now-Head.Time)/Lifetime;
	const float Travel = float(FVector::Dist(Head.At,Samples[0].At));
	const float Spread = FMath::SmoothStep(5.f,145.f,Travel);
	const float FadeOut = 1.f-FMath::SmoothStep(0.f,.76f,Released);
	const int32 Strands = bFull ? 4 : 2;
	for (float Sign : {-1.f,1.f})
	{
		// Resample each wisp along the captured motion. Both ends are always
		// pointed, even at the start of a pull with only two recorded samples.
		for (int32 J = 0; J < Strands; ++J)
		{
			const float Seed = J*2.71f+Sign*1.33f;
			const float Length = .94f-J*.137f+.06f*FMath::Sin(Seed);
			const double History = (Head.Time-Samples[0].Time)*Length;
			int32 K = Samples.Num()-1;
			for (int32 I = 0; I <= 26; ++I)
			{
				const float U = I/26.f;
				const double Time = Head.Time-History*U;
				while (K > 1 && Samples[K-1].Time > Time) --K;
				const auto& A = Samples[K-1];
				const auto& B = Samples[K];
				const double T = FMath::Clamp((Time-A.Time)/FMath::Max(1.e-6,B.Time-A.Time),0.,1.);
				const FVector Out = FMath::Lerp(A.Right,B.Right,T)*Sign;
				const FVector Along = (B.At-A.At).GetSafeNormal();
				const FVector Cross = Eye.Cross(Along).GetSafeNormal(UE_SMALL_NUMBER,Up);
				const float Peel = Spread*(U+Released*.4f);
				const float Wave = FMath::Sin(Seed+U*7.f+float(Now-Time)*19.f);
				const FVector P = FMath::Lerp(A.At,B.At,T) + Out*(15.f+Peel*(31.f+J*4.f+12.f*Wave))
					+ FVector::UpVector*(Sign*(14.f+J*3.f)+Peel*(17.f*Wave-20.f+J*10.f));
				const float NearFade = FMath::SmoothStep(72.f,170.f,float((Camera-P).Dot(Eye)));
				const float Taper = (1.f-U)*FMath::SmoothStep(0.f,.12f,U);
				const float Power = NearFade*Brilliance*FadeOut*Taper*Spread*(J ? .48f : .78f);
				const FVector W = Cross*(Taper*(1.2f-U*.7f)*(J ? 1.3f : 3.6f)*FadeOut);
				Light.Point(P-W*3.,Deep,0);
				Light.Point(P-W*.58,Azure,.32f*Power);
				Light.Point(P,J ? Ice : Silver,Power);
				Light.Point(P+W*.42,Ice,.24f*Power);
				Light.Point(P+W*2.,Azure,0);
				if (I) Light.Bridge(5);
			}
		}

		// Broken-off splinters keep their source position when the fighter stops.
		for (int32 I = 1; I < Samples.Num(); ++I)
		{
			const FSample& S = Samples[I];
			const float T = float(Now-S.Time)/Lifetime;
			const float Seed = float(FMath::Fmod(S.Time*173.,double(UE_TWO_PI)))+Sign*2.5f;
			const float Spin = FMath::Sin(Seed);
			if (Density <= 0.f || FMath::Abs(Spin) > Density) continue;
			const FVector Along = (S.At-Samples[I-1].At).GetSafeNormal();
			const FVector Lift = FVector::UpVector*(Spin*43.f-12.f*T)+S.Right*(Sign*(32.f+Spin*17.f));
			const FVector P = S.At + S.Right*(Sign*17.f) + FVector::UpVector*(Sign*14.f) + Lift*T;
			const float Alpha = FMath::SmoothStep(72.f,170.f,float((Camera-P).Dot(Eye)))
				*Brilliance*FMath::Sin(T*UE_PI)*(.75f-.45f*T);
			const FVector Sweep = Along*(13.f-11.f*T)+Lift*(.11f*T);
			Light.Star(P,Sweep,Eye.Cross(Sweep).GetSafeNormal()*(1.35f+.8f*Spin),Spin>0.f ? Silver : Ice,Alpha);
		}
	}
}

bool FGhostGrappleVisuals::Fade(UProceduralMeshComponent* Surface)
{
	Begin(Surface);
	if (Samples.Num() < 2 || Now-Samples.Last().Time >= GhostChain::Lifetime*.91f) return false;
	Wake();
	Upload(Surface);
	return true;
}

void FGhostGrappleVisuals::Draw(UProceduralMeshComponent* Surface, const FCast& Cast)
{
	using namespace GhostChain;
	Begin(Surface);
	const FVector Line = Cast.Point-Cast.Hand;
	const FVector Axis = Line.GetSafeNormal(UE_SMALL_NUMBER,-Eye);
	const FVector Vertical = Axis.Cross(Cast.Right).GetSafeNormal(UE_SMALL_NUMBER,Up);
	const FVector Side = Vertical.Cross(Axis).GetSafeNormal(UE_SMALL_NUMBER,Right);
	const float Length = float(Line.Size());
	const float Grip = FMath::SmoothStep(0.f,.092f,Cast.Held);
	const float SnapTime = FMath::Clamp(Cast.Held/.157f,0.f,1.f);
	const bool bContact = Cast.bCaught && GhostFeedback::Contact();
	const float Flash = bContact ? 1.f-Grip : 0.f;
	const float Return = bContact ? Brilliance*(1.f-FMath::SmoothStep(.103f,.188f,Cast.Held)) : 0.f;
	const float Size = (Cast.bVault ? 1.35f : 1.f)*FMath::SmoothStep(0.f,92.f,Length)
		*(1.f-.83f*FMath::SmoothStep(.65f,1.f,Cast.Drag));
	const float Pulse = Cast.Charge*(1.f-Cast.Reach+.5f+Flash);
	Light.Halo(Cast.Hand,Right*26.,Up*26.,Azure,.38f*Pulse*Brilliance);
	Light.Star(Cast.Hand,Right*33.,Up*6.,Ice,Pulse*Brilliance*.67f);
	if (Size > .001f)
	{
		for (int32 I = 0; I < 4; ++I)
		{
			const float A = UE_HALF_PI*I+.31f+Cast.Reach*.88f+Grip*.68f;
			const FVector R = Side*FMath::Cos(A)+Vertical*FMath::Sin(A);
			Talon(Cast.Point,Axis,R,Size,Grip,Flash);
		}
		const FVector Core = Cast.Point-Axis*(34.f*Size);
		Light.Halo(Core,Right*(Size*23.f),Up*(Size*23.f),Azure,.55f*Brilliance);
		Light.Star(Core,Axis*(Size*38.f),Right*(Size*9.f),Silver,.84f*Brilliance);
	}

	// Anchor pitch and parity at the hook. The wrist pays out and reels in
	// individual links without scaling the rest of the chain every frame.
	const FVector Root = Cast.Point-Axis*(49.f*Size);
	const float Span = float((Root-Cast.Hand).Size());
	const float Slack = FMath::Min(44.f,Span*.11f)*(1.f-.91f*FMath::SmoothStep(.38f,1.f,Cast.Reach));
	const FVector Bow = -Vertical*Slack + Side*(Slack*.71f*FMath::Sin(Cast.Reach*5.f));
	constexpr float Pitch = 17.6f;
	for (float Along = Pitch*.45f; Along < Span; Along += Pitch)
	{
		const float T = Along/Span;
		const FVector At = FMath::Lerp(Root,Cast.Hand,T)+Bow*FMath::Sin(T*UE_PI);
		const FVector Tangent = (Axis*Span-Bow*(UE_PI*FMath::Cos(T*UE_PI))).GetSafeNormal();
		const FVector N = Tangent.Cross(Side).GetSafeNormal(UE_SMALL_NUMBER,Vertical);
		const float Spin = .43f+Along/Pitch*UE_HALF_PI+.29f*FMath::Sin(.034f*Along+9.f*Cast.Held);
		const FVector R = N*FMath::Cos(Spin)+N.Cross(Tangent)*FMath::Sin(Spin);
		const float Power = Return*FMath::Exp(-100.f*FMath::Square(T-SnapTime));
		Link(At,Tangent,R,Power);
	}
	// Only the barbs travel with the captive. The initial shower stays at contact.
	if (Cast.bCaught && !bSnapped)
	{
		bSnapped = true;
		Impact = Cast.Point-Axis*(19.f*Size);
		ImpactAxis = Axis;
		ImpactSide = Side;
		ImpactUp = Vertical;
	}
	if (bContact && Cast.Held < .25f)
		Snap(Impact,ImpactAxis,ImpactSide,ImpactUp,Cast.Held,Cast.bVault ? 1.24f : 1.f);
	if (bTrails && Cast.bCaught)
	{
		if (Samples.IsEmpty() || FVector::DistSquared(Samples.Last().At,Cast.Mover) > 4.)
		{
			if (Samples.Num() == 32) Samples.RemoveAt(0,1,EAllowShrinking::No);
			Samples.Add({Cast.Mover,Cast.Right,Now});
		}
		Wake();
	}
	Upload(Surface);
}
