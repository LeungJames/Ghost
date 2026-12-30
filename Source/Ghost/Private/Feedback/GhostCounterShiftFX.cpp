#include "Feedback/GhostCounterShiftFX.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "GhostSurfaceBatch.h"
#include "Misc/App.h"
#include "TimerManager.h"

namespace GhostCounterShiftFX
{
using GhostSlash::FBatch;

namespace
{
	constexpr float TailSeconds = .18f;

	FName Tag(const ACharacter& Hero)
	{
		return FName(TEXT("GhostCounterShift"), int32(Hero.GetUniqueID()) + 1);
	}

	struct FShard
	{
		FVector Offset, Scatter;
		float Phase, Size, Delay;
	};

	struct FShift
	{
		TWeakObjectPtr<ACharacter> Hero;
		FVector Start, End, Control;
		FQuat InitialFacing, FinalFacing;
		FLinearColor Edge, Core;
		double Began;
		float Duration;
		bool bRed;
		TArray<FShard> Shards;

		FVector Path(float T) const
		{
			return FMath::Lerp(FMath::Lerp(Start,Control,T),FMath::Lerp(Control,End,T),T);
		}

		FVector Tangent(float T) const
		{
			return FMath::Lerp(Control-Start,End-Control,T).GetSafeNormal(UE_SMALL_NUMBER,FVector::ForwardVector);
		}

		// Capture posed limbs once. This works with cooked meshes that have no
		// CPU skin buffer and never moves the original mesh or its materials.
		void Capture(const USkeletalMeshComponent& Mesh, float Density)
		{
			FRandomStream Random(5729);
			Shards.Reserve(FMath::CeilToInt(830.f*Density));
			auto Limb = [&](FName From, FName To, float Radius, int32 Count, float Extend = 0.f)
			{
				if (Mesh.GetBoneIndex(From) == INDEX_NONE || Mesh.GetBoneIndex(To) == INDEX_NONE) return;
				const FVector A = Mesh.GetSocketLocation(From)-Start;
				const FVector B = Mesh.GetSocketLocation(To)-Start;
				const FVector Axis = (B-A).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
				FVector X,Y;
				Axis.FindBestAxisVectors(X,Y);
				const int32 N = FMath::RoundToInt(Count*Density);
				for (int32 I=0; I<N; ++I)
				{
					auto& S = Shards.AddDefaulted_GetRef();
					S.Phase = Random.FRand()*UE_TWO_PI;
					const FVector Rim = X*FMath::Cos(S.Phase)+Y*FMath::Sin(S.Phase);
					S.Offset = FMath::Lerp(A,B+Axis*Extend,Random.FRand()) + Rim*(Radius*Random.FRandRange(.45f,1.1f));
					S.Scatter = Rim*Random.FRandRange(9.f,34.f) + Random.VRand()*21.f;
					S.Size = Random.FRandRange(.8f,2.45f);
					S.Delay = Random.FRandRange(-.12f,.12f) - .0006f*float(S.Offset.Z);
				}
			};
			Limb(TEXT("pelvis"),TEXT("spine_04"),16.f,210);
			Limb(TEXT("spine_04"),TEXT("neck_01"),10.f,40);
			Limb(TEXT("neck_01"),TEXT("head"),10.f,92,13.f);
			for (bool bLeft : {false,true})
			{
				const FName Arm(bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r"));
				const FName Elbow(bLeft ? TEXT("lowerarm_l") : TEXT("lowerarm_r"));
				const FName Thigh(bLeft ? TEXT("thigh_l") : TEXT("thigh_r"));
				const FName Knee(bLeft ? TEXT("calf_l") : TEXT("calf_r"));
				const FName Foot(bLeft ? TEXT("foot_l") : TEXT("foot_r"));
				Limb(TEXT("spine_04"),Arm,9.f,24);
				Limb(Arm,Elbow,6.5f,40);
				Limb(Elbow,bLeft ? TEXT("hand_l") : TEXT("hand_r"),5.f,45,8.f);
				Limb(Thigh,Knee,9.f,60);
				Limb(Knee,Foot,7.f,52);
				Limb(Foot,bLeft ? TEXT("ball_l") : TEXT("ball_r"),5.f,21);
			}
		}

		void Arc(FBatch& Glow, const FVector& View, float T) const
		{
			const float Head = FMath::SmoothStep(.10f,.78f,T);
			const float Tail = FMath::SmoothStep(.46f,1.24f,T);
			if (Head-Tail < .005f) return;
			const int32 Bands = GhostFeedback::Full() ? 3 : 1;
			const float Fade = 1.f-FMath::SmoothStep(.75f,1.22f,T);
			for (int32 J=0; J<Bands; ++J)
			{
				const float Offset = J == 0 ? 0.f : J == 1 ? 1.f : -1.f;
				for (int32 I=0; I<=36; ++I)
				{
					const float U = I/36.f;
					const float F = FMath::Lerp(Tail,Head,U);
					const FVector Along = Tangent(F);
					const FVector Across = Along.Cross(View).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
					const float Shape = FMath::Sin(UE_PI*U);
					const float Twist = F*(bRed ? -5.f : 4.f) + T*2.f;
					const FVector Bow = FVector::UpVector*FMath::Cos(Twist)+Along.Cross(FVector::UpVector)*FMath::Sin(Twist);
					const FVector P = Path(F)+Bow*(Offset*26.f*FMath::Sin(UE_PI*F));
					const FVector W = Across*((J ? 3.f : 13.f)*Shape);
					const float A = (J ? .53f : .92f)*Fade*Shape;
					Glow.Point(P-W,Edge,0.f);
					Glow.Point(P-W*.16,Edge,A*.64f);
					Glow.Point(P,Core,A);
					Glow.Point(P+W*.16,Edge,A*.64f);
					Glow.Point(P+W,Edge,0.f);
					if (I) Glow.Bridge(5);
				}
			}
		}

		void Draw(UProceduralMeshComponent& Surface, float Age)
		{
			const auto* PC = Surface.GetWorld()->GetFirstPlayerController();
			const FQuat Camera = PC && PC->PlayerCameraManager ?
				PC->PlayerCameraManager->GetCameraRotation().Quaternion() : InitialFacing;
			const FVector View = Camera.GetForwardVector(), Right = Camera.GetRightVector(), Up = Camera.GetUpVector();
			const float T = Age/Duration;
			// Acquire the actual destination heading after the teleport. The
			// cloud is narrow here, so the change of facing is hidden in transit.
			if (T >= .46f && T <= .76f && Hero->GetActorLocation().Equals(End,8.))
				FinalFacing = Hero->GetActorQuat();
			const FQuat Turn = FQuat::Slerp(InitialFacing,FinalFacing,FMath::SmoothStep(.48f,.72f,T))*InitialFacing.Inverse();
			FBatch Ink, Glow;
			if (GhostFeedback::Trails()) Arc(Glow,View,T);
			if (GhostFeedback::Contact())
			{
				const float Gather = FMath::SmoothStep(.015f,.20f,T);
				const float Fade = 1.f-FMath::SmoothStep(.72f,1.02f,T);
				const float Tail = FMath::Clamp((Age-Duration*.80f)/(Duration*.20f+TailSeconds),0.f,1.f);
				const float Flare = FMath::Max(0.f,1.f-FMath::Abs(T-.73f)*6.f);
				if (Flare > 0.f)
				{
					Glow.Halo(End,Right*47,Up*76,Edge,.14f*Flare);
					Glow.Star(End,Right*52,Up*4,Core,.78f*Flare);
				}
				const int32 First = Glow.V.Num();
				Glow.V.Reserve(First+Shards.Num()*4);
				// Hold two faint, thinning pose echoes in world space while the
				// bright shards travel. No duplicate character or animation ticks.
				if (GhostFeedback::Trails() && GhostFeedback::Full() && T < .94f)
				{
					for (float F : {0.f,.42f})
					{
						const float AgeHere = (T-(F == 0.f ? .16f : .43f))/.51f;
						if (AgeHere <= 0.f || AgeHere >= 1.f) continue;
						const FVector Anchor = Path(F);
						const FVector Sweep = Tangent(F)*(4.f+AgeHere*7.f);
						const float A = FMath::SmoothStep(0.f,.14f,AgeHere)*(1.f-AgeHere)*.36f;
						for (int32 I=0; I<Shards.Num(); I+=3)
						{
							const auto& S = Shards[I];
							const FVector Echo = Anchor+S.Offset+S.Scatter*(AgeHere*AgeHere);
							Glow.Star(Echo,Sweep+Right*S.Size,Up*S.Size,Edge,A);
						}
					}
				}
				for (int32 I=0; I<Shards.Num(); ++I)
				{
					const auto& S = Shards[I];
					const bool bSpark = I%5 == 0;
					if (!bSpark && Fade <= 0.f) continue;
					const float F = FMath::SmoothStep(.20f+S.Delay,.73f+S.Delay*.58f,T);
					const float Mid = 4.f*F*(1.f-F);
					const FVector Drift = S.Scatter + FVector::UpVector*(bRed ? 22. : -11.);
					const FVector P = Path(F)+Turn.RotateVector(S.Offset)*(1.f-.73f*Mid)+Drift*Mid;
					const float A = Gather*(bSpark ? 1.f-Tail : Fade);
					const FVector Axis = (Right*FMath::Cos(S.Phase)+Up*FMath::Sin(S.Phase))*S.Size;
					const FVector Along = FVector::VectorPlaneProject(Tangent(F),View);
					if (bSpark || (I%3 == 0 && Fade > 0.f))
					{
						const FVector Launch = S.Scatter*1.7+FVector::UpVector*36;
						const FVector At = P+Launch*Tail-FVector::UpVector*(32.f*Tail*Tail);
						const FVector Ray = Axis+Along*(Mid*10.f)+FVector::VectorPlaneProject(Launch,View)*(Tail*.10f);
						const FVector Cross = Ray.Cross(View).GetSafeNormal(UE_SMALL_NUMBER,Up);
						Glow.Star(At,Ray,Cross*S.Size*.8,I%7 ? Edge : Core,A*.83f);
					}
					else
					{
						const FVector Side = Axis.Cross(View);
						const int32 At = Ink.V.Num();
						Ink.Point(P+Axis,Core,.92f*A);
						Ink.Point(P+Side-Axis*.6,Edge,.86f*A);
						Ink.Point(P-Side-Along*(Mid*13.f),Edge,.30f*A);
						Ink.Indices.Append({At,At+1,At+2});
					}
				}
				Glow.SparkGain(First,5.5f);
			}
			Ink.Apply(&Surface,0);
			Glow.Apply(&Surface,1);
		}
	};

	void Advance(UProceduralMeshComponent* Surface, TSharedRef<FShift> Shift)
	{
		auto* World = Surface->GetWorld();
		const double Age = World ? World->GetAudioTimeSeconds()-Shift->Began : -1.;
		if (!Shift->Hero.IsValid() || Age < 0. || Age >= Shift->Duration+TailSeconds ||
			GhostFeedback::ParticleScale() <= 0.f || (!GhostFeedback::Contact() && !GhostFeedback::Trails()))
		{
			Surface->DestroyComponent();
			return;
		}
		Shift->Draw(*Surface,float(Age));
		// The next frame owns the only continuation. Destroying the surface
		// cancels it, including on a map change or immediate second shift.
		World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(Surface,
			[Surface,Shift] { Advance(Surface,Shift); }));
	}
}

void Cancel(ACharacter& Hero)
{
	auto* World = Hero.GetWorld();
	auto* Owner = World ? World->GetWorldSettings(false,false) : nullptr;
	if (!Owner) return;
	const FName Key = Tag(Hero);
	TInlineComponentArray<UProceduralMeshComponent*> Surfaces(Owner);
	for (auto* Surface : Surfaces)
		if (IsValid(Surface) && Surface->ComponentHasTag(Key)) Surface->DestroyComponent();
}

void Play(ACharacter& Hero, const FVector& Start, const FVector& End, const FVector& Control, bool bRed, float Seconds)
{
	if (!FApp::CanEverRender()) return;
	auto* World = Hero.GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer || !World->GetWorldSettings()) return;
	Cancel(Hero);
	const float Density = GhostFeedback::ParticleScale();
	if (Seconds <= UE_KINDA_SMALL_NUMBER || Density <= 0.f ||
		(!GhostFeedback::Contact() && !GhostFeedback::Trails())) return;
	auto* Ink = GhostFeedback::Material(TEXT("M_KatanaSlash"));
	auto* Glow = GhostFeedback::Material(TEXT("M_ImpactGlow"));
	if (!Ink || !Glow) return;
	// World ownership keeps the arc visible while combat hides or moves the hero.
	auto* Surface = NewObject<UProceduralMeshComponent>(World->GetWorldSettings(),NAME_None,RF_Transient);
	Surface->ComponentTags.Add(Tag(Hero));
	Surface->SetCastShadow(false);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetTranslucentSortPriority(2);
	Surface->SetMaterial(0,Ink);
	Surface->SetMaterial(1,Glow);
	Surface->RegisterComponentWithWorld(World);
	auto Shift = MakeShared<FShift>();
	Shift->Hero = &Hero;
	Shift->Start = Start;
	Shift->End = End;
	Shift->Control = Control;
	Shift->InitialFacing = Shift->FinalFacing = Hero.GetActorQuat();
	Shift->Began = World->GetAudioTimeSeconds();
	Shift->Duration = Seconds;
	Shift->bRed = bRed;
	Shift->Edge = bRed ? FLinearColor(1.f,.035f,.012f) : FLinearColor(.014f,.35f,1.f);
	Shift->Core = bRed ? FLinearColor(1.f,.72f,.28f) : FLinearColor(.46f,1.f,1.f);
	if (GhostFeedback::Contact() && Hero.GetMesh()) Shift->Capture(*Hero.GetMesh(),Density);
	Advance(Surface,Shift);
}
}
