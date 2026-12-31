#include "Feedback/GhostCounterShiftFX.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCounterShiftSettings.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostWindEcho.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "GhostSurfaceBatch.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "TimerManager.h"

namespace GhostCounterShiftFX
{
using GhostSlash::FBatch;
using Timing = FGhostCounterShiftSettings;

namespace
{
	constexpr float TailSeconds = .18f;

	FName Tag(const ACharacter& Hero)
	{
		return FName(TEXT("GhostCounterShift"), int32(Hero.GetUniqueID()) + 1);
	}

	void Destroy(UProceduralMeshComponent* Surface)
	{
		TArray<USceneComponent*> Parts;
		Surface->GetChildrenComponents(true,Parts);
		for (int32 I=Parts.Num()-1; I>=0; --I)
			if (IsValid(Parts[I])) Parts[I]->DestroyComponent();
		Surface->DestroyComponent();
	}

	struct FShard
	{
		FVector From, To;
		float Phase, Size, Delay, Leave, Land;
	};

	// Mirror the erosion material's world-space front. Every sample leaves
	// its source bone at the edge and joins the newly selected grip on return.
	static float Threshold(const FVector& P, const FVector& Wind)
	{
		const float Spread = FMath::Min(1.f,float((P*FVector(1,1,.66)).Size()*.016));
		const float Rough = FMath::Sin(P.Dot(FVector(.16,.21,.09))) * FMath::Cos(P.Dot(FVector(-.17,.04,.23)));
		return FMath::Clamp(.71f+.0036f*float(P.Dot(Wind))-.36f*Spread+.092f*Rough,.14f,.72f);
	}

	struct FShift
	{
		TWeakObjectPtr<AGhostCharacter> Hero;
		FGhostShiftPath Path;
		FGhostSwitchPose Pose;
		TWeakObjectPtr<UMaterialInstanceDynamic> Skin;
		TWeakObjectPtr<UProceduralMeshComponent> RingCopy;
		FVector Contact;
		FLinearColor Edge, Core, InkColor;
		double Began;
		bool bRed, bAssembled = false;
		float Density;
		TArray<FShard> Shards;

		void Capture(UProceduralMeshComponent& Surface, bool bArrival)
		{
			auto& Actor = *Hero.Get();
			auto& Mesh = *Actor.GetMesh();
			const FVector Origin = bArrival ? Path.End : Path.Start;
			const FVector Wind = bArrival ? FVector::DownVector*1.5 :
				bRed ? -Path.Tangent(0.f) : (Origin-Contact).GetSafeNormal(UE_SMALL_NUMBER,-Path.Tangent(0.f))*1.6;
			Pose.Capture(Actor,&Surface);
			if (auto* MID = Skin.Get())
			{
				Pose.Paint(MID);
				MID->SetVectorParameterValue(TEXT("Anchor"),FLinearColor(Origin.X,Origin.Y,Origin.Z));
				MID->SetVectorParameterValue(TEXT("Wind"),FLinearColor(Wind.X,Wind.Y,Wind.Z));
				MID->SetVectorParameterValue(TEXT("Tint"),Edge);
			}

			// Identical bone sample order at both ends, including when a weapon
			// was changed. No render thread readback or CPU skin buffer needed.
			FRandomStream Random(5729);
			int32 Index = 0;
			auto Seed = [&](FVector Offset)
			{
				auto& S = bArrival ? Shards[Index++] : Shards.AddDefaulted_GetRef();
				const float Front = Threshold(Offset,Wind)/.82f;
				if (bArrival)
				{
					S.To = Offset;
					S.Land = FMath::Lerp(Timing::Reveal,Timing::Gather,Front);
				}
				else
				{
					S.From = S.To = Offset;
					S.Leave = FMath::Lerp(Timing::Dissolve,Timing::Dispersed,Front);
					S.Land = .365f;
				}
				S.Phase = Random.FRand()*UE_TWO_PI;
				S.Size = Random.FRandRange(.68f,2.2f);
				S.Delay = Random.FRandRange(-.31f,.31f);
			};
			auto Limb = [&](FName From, FName To, float Radius, int32 Count, float Extend = 0.f)
			{
				const FVector A = Mesh.GetSocketLocation(From)-Origin;
				const FVector B = Mesh.GetSocketLocation(To)-Origin;
				const FVector Axis = (B-A).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
				FVector X,Y;
				Axis.FindBestAxisVectors(X,Y);
				for (int32 I=0, N=FMath::RoundToInt(Count*Density); I<N; ++I)
				{
					const float Angle = Random.FRand()*UE_TWO_PI;
					const FVector Rim = X*FMath::Cos(Angle)+Y*FMath::Sin(Angle);
					Seed(FMath::Lerp(A,B+Axis*Extend,Random.FRand()) + Rim*(Radius*Random.FRandRange(.45f,1.1f)));
				}
			};
			Limb(TEXT("pelvis"),TEXT("spine_04"),16.f,250);
			Limb(TEXT("spine_04"),TEXT("neck_01"),10.f,62);
			Limb(TEXT("neck_01"),TEXT("head"),10.f,108,13.f);
			for (bool bLeft : {false,true})
			{
				const FName Arm(bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r"));
				const FName Elbow(bLeft ? TEXT("lowerarm_l") : TEXT("lowerarm_r"));
				const FName Thigh(bLeft ? TEXT("thigh_l") : TEXT("thigh_r"));
				const FName Knee(bLeft ? TEXT("calf_l") : TEXT("calf_r"));
				const FName Foot(bLeft ? TEXT("foot_l") : TEXT("foot_r"));
				Limb(TEXT("spine_04"),Arm,9.f,30);
				Limb(Arm,Elbow,6.5f,50);
				Limb(Elbow,bLeft ? TEXT("hand_l") : TEXT("hand_r"),5.f,55,8.f);
				Limb(Thigh,Knee,9.f,73);
				Limb(Knee,Foot,7.f,66);
				Limb(Foot,bLeft ? TEXT("ball_l") : TEXT("ball_r"),5.f,26);
			}
			TArray<UMeshComponent*,TInlineAllocator<8>> Weapons;
			for (auto& Source : Pose.Sources)
				if (auto* Weapon = Source.Get()) Weapons.Add(Weapon);
			TInlineComponentArray<UProceduralMeshComponent*> Layers(&Actor);
			// The thorn ring is procedural, unlike the staff and orbit blades.
			// Mirror its local sections only at handoff, never its independent spells.
			if (RingCopy.IsValid()) RingCopy->SetVisibility(false);
			for (auto* Layer : Layers)
			{
				if (!Layer->IsVisible() || !Layer->ComponentHasTag(TEXT("GhostFloatingGrip"))) continue;
				Weapons.Add(Layer);
				if (!RingCopy.IsValid())
				{
					auto* Copy = NewObject<UProceduralMeshComponent>(Surface.GetOwner(),NAME_None,RF_Transient);
					Copy->SetupAttachment(&Surface);
					Copy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					Copy->SetCanEverAffectNavigation(false);
					Copy->SetGenerateOverlapEvents(false);
					Copy->SetCastShadow(false);
					Copy->RegisterComponent();
					RingCopy = Copy;
				}
				for (int32 I=0; I<Layer->GetNumSections(); ++I)
				{
					if (const auto* Section = Layer->GetProcMeshSection(I))
					{
						RingCopy->SetProcMeshSection(I,*Section);
						RingCopy->SetMaterial(I,Skin.Get());
					}
				}
				RingCopy->SetWorldTransform(Layer->GetComponentTransform());
				RingCopy->SetVisibility(true);
			}
			// Keep the same number of grip particles even across a two-to-one swap.
			for (int32 I=0,N=FMath::RoundToInt(180.f*Density); I<N; ++I)
			{
				auto* Part = Weapons.IsEmpty() ? nullptr : Weapons[I%Weapons.Num()];
				FVector P = Mesh.GetSocketLocation(TEXT("hand_r"));
				if (const auto* Grip = Cast<UStaticMeshComponent>(Part))
				{
					const FBox Box = Grip->GetStaticMesh()->GetBoundingBox();
					P = Grip->GetComponentTransform().TransformPosition(Box.GetCenter()+Random.VRand()*Box.GetExtent());
				}
				else if (auto* Ring = Cast<UProceduralMeshComponent>(Part))
				{
					if (const auto* Section = Ring->GetProcMeshSection(0); Section && !Section->ProcVertexBuffer.IsEmpty())
						P = Ring->GetComponentTransform().TransformPosition(Section->ProcVertexBuffer[Random.RandHelper(Section->ProcVertexBuffer.Num())].Position);
				}
				Seed(P-Origin);
			}
		}

		void Arc(FBatch& Ink, FBatch& Glow, const FVector& View, float Age) const
		{
			// Separate the leading edge from the lagging wake. At the crossing
			// the whole bend should read as a single brush stroke.
			const float Head = FMath::SmoothStep(Timing::Dissolve,Timing::Cross+.034f,Age);
			const float Tail = FMath::SmoothStep(Timing::Cross-.029f,Timing::Reveal+.04f,Age);
			if (Head-Tail < .005f) return;
			const int32 Bands = GhostFeedback::Full() ? (bRed ? 5 : 4) : 3;
			const float Fade = 1.f-FMath::SmoothStep(Timing::Gather,Timing::Reveal+.04f,Age);
			for (int32 J=0; J<=Bands; ++J)
			{
				for (int32 I=0; I<=48; ++I)
				{
					const float U = I/48.f;
					const float F = FMath::Lerp(Tail,Head,U);
					const float T = Path.Parameter(F);
					const FVector Along = Path.Tangent(T);
					const FVector Across = Along.Cross(View).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
					const float Shape = FMath::Sin(UE_PI*U);
					const float Twist = F*(bRed ? -11.f : 9.f) + Age*12.f + J*UE_TWO_PI/Bands;
					const FVector Bow = FVector::UpVector*FMath::Cos(Twist)+Along.Cross(FVector::UpVector)*FMath::Sin(Twist);
					const float Ribbon = Path.Width * FMath::Sqrt(FMath::Max(0.f,Shape)) * (1.f+.14f*FMath::Sin(21.f*F+Twist));
					const FVector P = Path.At(T) + Bow*(Ribbon*(J ? 12.f+J*3.5f : 5.f));
					const FVector W = Across*(Ribbon*(J ? (J==1 ? 7.f : 3.3f) : bRed ? 47.f : 39.f));
					const float A = Fade*Shape;
					if (!J)
					{
						Ink.Point(P-W,InkColor,0.f);
						Ink.Point(P-W*.72,InkColor,.78f*A);
						Ink.Point(P,InkColor,A);
						Ink.Point(P+W*.76,InkColor,.89f*A);
						Ink.Point(P+W,InkColor,0.f);
						if (I) Ink.Bridge(5);
						continue;
					}
					// Thin, pigmented eddies on the outside of the ink sheet leave a
					// dark separation between the bright filaments under bloom.
					const FVector Curl = Bow*(Ribbon*(18.f+J*2.f));
					Ink.Point(P+Curl-W*2.,InkColor,0.f);
					Ink.Point(P+Curl,InkColor,A*.87f);
					Ink.Point(P+Curl+W*1.2,Edge*.15f,A*.38f);
					if (I) Ink.Bridge(3);
					Glow.Point(P-W,Edge,0.f);
					Glow.Point(P-W*.24,Edge,A*.53f);
					Glow.Point(P,Core,A*.78f);
					Glow.Point(P+W*.24,Edge,A*.58f);
					Glow.Point(P+W,Edge,0.f);
					if (I) Glow.Bridge(5);
				}
			}
		}

		void Draw(UProceduralMeshComponent& Surface, float Age)
		{
			const auto* PC = Surface.GetWorld()->GetFirstPlayerController();
			const FQuat Camera = PC && PC->PlayerCameraManager ?
				PC->PlayerCameraManager->GetCameraRotation().Quaternion() : Hero->GetActorQuat();
			const FVector View = Camera.GetForwardVector(), Right = Camera.GetRightVector(), Up = Camera.GetUpVector();
			const bool bReturn = Age >= Timing::Gather;
			if (bReturn && !bAssembled)
			{
				GhostFeedback::Sound(Hero.Get(),bRed ? TEXT("Wind") : TEXT("MorphIce"),Path.End,.42f,bRed ? 1.16f : .98f);
				bAssembled = true;
			}
			if (bReturn && Age < Timing::Reveal) Capture(Surface,true);
			if (auto* MID = Skin.Get())
			{
				const float Progress = bReturn ? (Timing::Reveal-Age)/(Timing::Reveal-Timing::Gather)
					: (Age-Timing::Dissolve)/(Timing::Dispersed-Timing::Dissolve);
				MID->SetScalarParameterValue(TEXT("Progress"),.82f*FMath::Clamp(Progress,0.f,1.f));
			}
			const bool bBody = Hero->IsHidden() && (Age < Timing::Dispersed || (bReturn && Age < Timing::Reveal));
			if (!bBody)
			{
				Pose.Hide();
				if (RingCopy.IsValid()) RingCopy->SetVisibility(false);
			}
			else if (!bReturn && Pose.Sources.IsEmpty()) Capture(Surface,false);

			FBatch Ink, Glow;
			if (GhostFeedback::Trails()) Arc(Ink,Glow,View,Age);
			if (GhostFeedback::Contact())
			{
				const float After = FMath::SmoothStep(Timing::Reveal,Timing::Duration+TailSeconds,Age);
				const float Flare = FMath::Max(0.f,1.f-FMath::Abs(Age-.404f)*18.f);
				if (Flare > 0.f)
				{
					Glow.Halo(Path.End,Right*56,Up*93,Edge,.27f*Flare);
					Glow.Star(Path.End,Right*71,Up*6,Core,.84f*Flare);
				}
				const int32 First = Glow.V.Num();
				Glow.V.Reserve(First+Shards.Num()*5);
				for (int32 I=0; I<Shards.Num(); ++I)
				{
					const auto& S = Shards[I];
					const bool bDrop = I%7 == 0;
					const float Life = Age-S.Leave;
					if (Life < -.025f || (!bDrop && Age >= S.Land+.045f)) continue;
					const float U = FMath::SmoothStep(S.Leave,S.Land,Age);
					const float Mid = 4.f*U*(1.f-U);
					const float T = Path.Parameter(U+Mid*S.Delay*(.84f+.16f*Mid));
					const FVector Along = Path.Tangent(T);
					const float Theta = S.Phase + U*(bRed ? -8.f : 6.f);
					const FVector Vortex = Along.Cross(FVector::UpVector)*FMath::Sin(Theta) + FVector::UpVector*FMath::Cos(Theta);
					const float Radius = Path.Width*(bDrop ? (bRed ? 64.f : 48.f)*(1.f+S.Delay) : 17.f+I%23);
					FVector P = Path.At(T) + FMath::Lerp(S.From,S.To,U)*FMath::Square(1.f-Mid) + Vortex*(Radius*Mid);
					if (bDrop)
						P += Along*(Mid*S.Delay*120.f) + (Vortex*64.+FVector::UpVector*(38.-59.*After))*After;
					const float A = FMath::SmoothStep(-.025f,.012f,Life) *
						(bDrop ? 1.f-After : 1.f-FMath::SmoothStep(S.Land-.012f,S.Land+.045f,Age));
					const float Size = S.Size*(1.f-.62f*Mid);
					const FVector Axis = (Right*FMath::Cos(S.Phase)+Up*FMath::Sin(S.Phase))*Size;
					const FVector Ray = Axis+FVector::VectorPlaneProject(Along,View)*(Mid*(bDrop ? 5.f : 3.f));
					const FVector Cross = Ray.Cross(View).GetSafeNormal(UE_SMALL_NUMBER,Up)*Size;
					if (bDrop || I%5 == 0)
						Glow.Star(P,Ray,Cross,I%4 ? Edge : Core,A*(.74f-.45f*Mid));
					else
					{
						const int32 At = Ink.V.Num();
						Ink.Point(P+Ray,I%4 ? InkColor : Core*(1.f-.85f*Mid),A);
						Ink.Point(P+Cross,Edge*(1.f-.9f*Mid),.67f*A);
						Ink.Point(P-Cross-Ray,InkColor,.54f*A);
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
		if (!Shift->Hero.IsValid() || Age < 0. || Age >= Timing::Duration+TailSeconds ||
			GhostFeedback::ParticleScale() <= 0.f || (!GhostFeedback::Contact() && !GhostFeedback::Trails()))
		{
			Destroy(Surface);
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
		if (IsValid(Surface) && Surface->ComponentHasTag(Key)) Destroy(Surface);
}

bool Play(ACharacter& Hero, const FGhostShiftPath& Path, bool bRed, FVector Contact)
{
	if (!FApp::CanEverRender()) return false;
	auto* World = Hero.GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer || !World->GetWorldSettings()) return false;
	Cancel(Hero);
	const float Density = GhostFeedback::ParticleScale();
	if (Density <= 0.f ||
		(!GhostFeedback::Contact() && !GhostFeedback::Trails())) return false;
	auto* Ink = GhostFeedback::Material(TEXT("M_KatanaSlash"));
	auto* Glow = GhostFeedback::Material(TEXT("M_ImpactGlow"));
	auto* Body = Cast<AGhostCharacter>(&Hero);
	auto* Erosion = GhostFeedback::Material(TEXT("M_GhostErosion"));
	if (!Ink || !Glow || !Body || !Erosion) return false;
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
	Shift->Hero = Body;
	Shift->Path = Path;
	Shift->Contact = Contact;
	Shift->Began = World->GetAudioTimeSeconds();
	Shift->Density = FMath::Min(Density,1.5f)*(GhostFeedback::Full() ? 1.f : .42f);
	Shift->Skin = UMaterialInstanceDynamic::Create(Erosion,Surface);
	Shift->bRed = bRed;
	Shift->InkColor = bRed ? FLinearColor(.025f,0.f,.004f) : FLinearColor(0.f,.008f,.033f);
	Shift->Edge = bRed ? FLinearColor(1.f,.035f,.012f) : FLinearColor(.014f,.35f,1.f);
	Shift->Core = bRed ? FLinearColor(1.f,.72f,.28f) : FLinearColor(.46f,1.f,1.f);
	Shift->Capture(*Surface,false);
	GhostFeedback::Sound(&Hero,bRed ? TEXT("Wind") : TEXT("IceBreak"),Path.Start,.46f,bRed ? .69f : 1.16f);
	Advance(Surface,Shift);
	return true;
}
}
