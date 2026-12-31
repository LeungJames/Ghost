#include "GhostGrappleVisuals.h"

#include "Feedback/GhostHandShape.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

namespace GhostChain
{
	static const FLinearColor Silver(.76f,.89f,1.f);
	static const FLinearColor Deep(.002f,.014f,.31f), Azure(.002f,.092f,1.f), Ice(.078f,.43f,1.f);
	constexpr float Lifetime = .195f;
}

void FGhostGrappleVisuals::Begin(UProceduralMeshComponent* Surface)
{
	for (auto* Layer : {&Silk,&Prism,&Light})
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
	Silk.Apply(Surface,0);
	Prism.Apply(Surface,1);
	Light.Apply(Surface,2);
}

// Three samples from one rig keep the fingertips travelling around the ribs
// instead of taking a straight chord through the torso. No collision or skinning
// component is required, and the translucent hand shares the trail's draw call.
void FGhostGrappleVisuals::Grasp(const FCast& Cast, FVector Center, FVector Axis, FVector Side, FVector Vertical,
	float Scale, float Grip, float Opacity)
{
	const auto* Pose = Cast.Shape;
	if (!Pose || Pose->Grip.IsEmpty()) return;
	const auto& A = Grip < .5f ? Pose->Open : Pose->Curl;
	const auto& B = Grip < .5f ? Pose->Curl : Pose->Grip;
	const float Weight = Grip < .5f ? Grip*2.f : Grip*2.f-1.f;
	const int32 Count = A.Num();
	Silk.V.SetNumUninitialized(Count);
	Silk.C.SetNumUninitialized(Count);
	Normals.Reset();
	Normals.AddZeroed(Count);
	for (int32 I=0; I<Count; ++I)
	{
		const FVector3f P = FMath::Lerp(A[I],B[I],Weight);
		Silk.V[I] = Center + (Axis*P.X + Side*P.Y + Vertical*P.Z)*Scale;
	}
	const auto& Faces = Pose->Indices;
	Silk.Indices.Append(Faces);
	for (int32 I=0; I<Faces.Num(); I+=3)
	{
		const int32 U=Faces[I], V=Faces[I+1], W=Faces[I+2];
		const FVector N=(Silk.V[V]-Silk.V[U]).Cross(Silk.V[W]-Silk.V[U]);
		Normals[U]+=N;
		Normals[V]+=N;
		Normals[W]+=N;
	}
	for (int32 I=0; I<Count; ++I)
	{
		const FVector N=Normals[I].GetSafeNormal();
		const FVector V=(Camera-Silk.V[I]).GetSafeNormal(UE_SMALL_NUMBER,Eye);
		const float Rim=FMath::Pow(1.f-FMath::Min(1.f,float(FMath::Abs(V.Dot(N)))),3.f);
		const float X=Pose->Grip[I].X;
		const float Wave=.5f+.5f*FMath::Cos(.19f*X+.24f*Pose->Grip[I].Z+Cast.Held*18.f);
		const float Flow=.055f*Wave+.076f*float(FMath::Max(0.,Vertical.Dot(N)));
		FLinearColor Tint(.001f+Rim*Rim*.09f,.011f+Flow*.4f+Rim*.40f,.33f+Flow+Rim*.93f);
		Tint.A=Opacity*FMath::SmoothStep(-59.f,-35.f,X)*(.61f+.36f*Rim);
		Silk.C[I]=Tint.ToFColor(false);
	}
}

void FGhostGrappleVisuals::Stream(const FCast& Cast, FVector Wrist, FVector Side, FVector Vertical, float Scale, float Opacity)
{
	using namespace GhostChain;
	const FVector Path=Wrist-Cast.Hand;
	const FVector Cross=Eye.Cross(Path).GetSafeNormal(UE_SMALL_NUMBER,Up);
	const float Span=float(Path.Size());
	const float Slack=FMath::Min(32.f,.076f*Span)*(1.f-.86f*FMath::SmoothStep(.48f,1.f,Cast.Reach));
	const float Phase=Cast.Reach*2.f+Cast.Held*9.f;
	const float Pull=FMath::Clamp(Cast.Held/.145f,0.f,1.f);
	const float Pulse=Cast.bChase ? Pull : 1.f-Pull;
	const int32 Strands=bFull ? 5 : 2;
	// Bridge connects consecutive rows. Emit loose motes only after all strips.
	struct FMote { FVector At; float Glow; };
	TArray<FMote,TInlineAllocator<16>> Motes;
	for (int32 J=0; J<Strands; ++J)
	{
		const float Seed=J*2.4f;
		for (int32 I=0; I<=28; ++I)
		{
			const float T=I/28.f;
			const float Curve=FMath::Sin(UE_PI*T);
			const float Theta=Seed+T*4.6f-Phase;
			const float Radius=Scale*(1.6f+11.f*T*T+Curve*4.f);
			const float Pinch=FMath::SmoothStep(0.f,.1f,T)*(1.f-FMath::SmoothStep(.84f,1.f,T));
			const float Front=FMath::Max(0.f,1.f-6.f*FMath::Abs(T-Pulse));
			const FVector Twist=Side*FMath::Sin(Theta)+Vertical*FMath::Cos(Theta);
			const FVector P=Cast.Hand+Path*T+Vertical*(Curve*Slack)+Twist*(J ? Radius*.84f : 0.f);
			const FVector W=Cross*(Radius*(J ? .15f+.08f*FMath::Sin(T*9.f+Seed) : 1.35f));
			const float Power=Opacity*Pinch;
			if (!J)
			{
				Silk.Point(P-W,Deep,0);
				Silk.Point(P-W*.44,Azure,.29f*Power);
				Silk.Point(P,Deep,.55f*Power);
				Silk.Point(P+W*.46,Azure,.27f*Power);
				Silk.Point(P+W,Deep,0);
				if (I) Silk.Bridge(5);
			}
			else
			{
				const float Glow=Brilliance*Power*(.32f+.18f*FMath::Cos(Theta)+Front*.33f);
				Light.Point(P-W*3.,Deep,0);
				Light.Point(P-W*.36,Azure,Glow*.42f);
				Light.Point(P,J==1 ? Ice : Azure,Glow);
				Light.Point(P+W*2.,Azure,0);
				if (I) Light.Bridge(4);
				if (bTrails && Density>0.f && (I+J*3)%8==0)
				{
					const FVector Spark=P+Twist*(Radius*(1.5f+FMath::Sin(Theta)));
					Motes.Add({Spark,Glow*Density});
				}
			}
		}
	}
	for (const FMote& Mote : Motes)
		Light.Star(Mote.At,Right*2.1,Up*1.1,Ice,Mote.Glow);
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
	const bool bContact=GhostFeedback::Contact() && (Cast.bCaught || Cast.bDeflected);
	const float Recoil=Cast.bDeflected ? FMath::SmoothStep(0.f,.13f,Cast.Held) : 0.f;
	const float Closing=FMath::SmoothStep(.81f,1.f,Cast.Reach)*.23f;
	const float Grip=Cast.bDeflected ? Closing*(1.f-Recoil) :
		Closing+.77f*FMath::SmoothStep(0.f,.054f,Cast.Held);
	const float Release=FMath::SmoothStep(.63f,1.f,Cast.Drag);
	const float Opacity=Cast.bDeflected ? 1.f-Recoil : 1.f-Release;
	const float Flash=bContact ? 1.f-FMath::SmoothStep(.012f,.091f,Cast.Held) : 0.f;
	const float Size=(Cast.bLarge ? 1.78f : 1.48f)*FMath::SmoothStep(0.f,84.f,Length)*
		(.32f+.68f*Cast.Reach)*(1.f+.08f*Flash-.29f*Release);
	const FVector Center=Cast.Point-Axis*((Cast.bDeflected ? 43.f+Recoil*65.f : 7.f)+Size*(1.f-Cast.Reach)*42.f);
	const float Pulse=Cast.Charge*Opacity*(1.43f-Cast.Reach+Flash);
	Light.Halo(Cast.Hand,Right*28.,Up*28.,Azure,.39f*Pulse*Brilliance);
	Light.Star(Cast.Hand,Right*24.,Up*5.,Ice,Pulse*Brilliance*.55f);
	if (Size>.001f && Opacity>.001f)
	{
		Grasp(Cast,Center,Axis,Side,Vertical,Size,Grip,Opacity);
		// The wrist is part of the baked mesh. Let the sleeve retract into it
		// when the distance collapses rather than flipping behind the caster.
		const FVector Wrist=Center-(Axis*44.+Side*16.+Vertical*4.)*Size;
		if ((Wrist-Cast.Hand).Dot(Axis)>0.)
			Stream(Cast,Wrist,Side,Vertical,Size,Opacity);
		Light.Halo(Wrist,Right*(Size*24.),Up*(Size*25.),Azure,.21f*Opacity*Brilliance);
	}
	if ((Cast.bCaught || Cast.bDeflected) && !bSnapped)
	{
		bSnapped=true;
		Impact=Cast.Point-Axis*(Cast.bDeflected ? 40.f : 17.f);
		ImpactAxis=Axis;
		ImpactSide=Side;
		ImpactUp=Vertical;
	}
	if (bContact && Cast.Held<.25f)
	{
		Snap(Impact,ImpactAxis,ImpactSide,ImpactUp,Cast.Held,Cast.bDeflected ? 1.08f : .61f);
		if (Cast.bDeflected)
		{
			const FVector Slash=(Up+Right*.68).GetSafeNormal();
			Light.Star(Impact,Slash*115.,(Right-Up*.68)*5.,FLinearColor(1.f,.65f,.24f),Flash*Brilliance);
		}
	}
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
