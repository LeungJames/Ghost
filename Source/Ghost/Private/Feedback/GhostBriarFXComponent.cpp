#include "Feedback/GhostBriarFXComponent.h"
#include "GhostSurfaceBatch.h"
#include "GhostBriarGarden.h"
#include "Camera/PlayerCameraManager.h"
#include "Combat/GhostBriarComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

namespace GhostBriarVisuals
{
static const FLinearColor Bark(.003f,.026f,.021f), Jade(.006f,.235f,.078f), Leaf(.04f,.66f,.19f);
static const FLinearColor Mint(.52f,1.f,.54f), Gold(1.f,.55f,.087f), Honey(1.f,.87f,.43f);
static const FVector X = FVector::ForwardVector, Y = FVector::RightVector, Z = FVector::UpVector;

static FVector Radial(float Angle)
{
	return X*FMath::Cos(Angle) + Y*FMath::Sin(Angle);
}

struct FLayers
{
	GhostSlash::FBatch Ink, Glow;

	// A folded, lanceolate blade. Its gold midrib follows the fold out of plane.
	void Petal(FVector P, FVector Length, FVector Span, float Alpha, bool bGilt = false)
	{
		const FVector Fold = Length.Cross(Span).GetSafeNormal()*Span.Size()*.44;
		const FVector Ridge = P+Length*.43+Fold;
		const int32 Start = Ink.V.Num();
		Ink.Point(P,Bark,Alpha);
		Ink.Point(P+Length*.34-Span,Jade,Alpha);
		Ink.Point(P+Length,bGilt ? Honey : Mint,Alpha);
		Ink.Point(P+Length*.50+Span*.82,bGilt ? Gold : Leaf,Alpha);
		Ink.Point(Ridge,bGilt ? FLinearColor(.42f,.19f,.019f) : Bark,Alpha);
		for (int32 I = 0; I < 4; ++I)
			Ink.Indices.Append({Start+I,Start+(I+1)%4,Start+4});
		Glow.Star(Ridge,Length*.49,Span*.27,bGilt ? Honey : Leaf,Alpha*.72f);
	}

	// A single uninterrupted strip per stem. Reuse the same tangent for the
	// gilded edge and the spines, including the turns of the snare.
	template<class TPath>
	void Vine(TPath Path, FVector Normal, int32 Steps, float Width, float Alpha, int32 Spacing = 0)
	{
		FVector Here = Path(0.f), Before = Here;
		for (int32 I = 0; I <= Steps; ++I)
		{
			const float U = float(I)/Steps;
			const FVector Next = I < Steps ? Path(float(I+1)/Steps) : Here;
			const FVector Travel = (Next-Before).GetSafeNormal();
			const FVector Side = Normal.Cross(Travel).GetSafeNormal(UE_SMALL_NUMBER,Y);
			const FVector W = Side*Width*(.26f+.74f*FMath::Sin(U*UE_PI));
			Ink.Point(Here-W,Bark,Alpha);
			Ink.Point(Here,Jade,Alpha);
			Ink.Point(Here+W,Bark,Alpha);
			Glow.Point(Here-W*.85,Leaf,0);
			Glow.Point(Here,Leaf,Alpha*.37f);
			Glow.Point(Here+W*.67,Gold,Alpha*.54f);
			Glow.Point(Here+W*1.49,Gold,0);
			if (I)
			{
				Ink.Bridge(3);
				Glow.Bridge(4);
			}
			Before = Here;
			Here = Next;
		}
		// Append thorns only after both strip index buffers are complete.
		if (Spacing <= 0) return;
		for (int32 I = Spacing/2; I < Steps; I += Spacing)
		{
			const FVector Base = Path(float(I)/Steps);
			const FVector T = (Path(float(I+1)/Steps) - Base).GetSafeNormal();
			const FVector N = Normal.Cross(T).GetSafeNormal() * (I/Spacing%2 ? -1. : 1.);
			Petal(Base,(N*3.7+T*2.2)*Width,T*Width*.77,Alpha,I/Spacing%3 == 0);
		}
	}

	void Upload(UProceduralMeshComponent* Mesh)
	{
		Ink.Apply(Mesh,0);
		Glow.Apply(Mesh,1);
		for (auto* Batch : {&Ink,&Glow})
		{
			Batch->V.Reset();
			Batch->C.Reset();
			Batch->Indices.Reset();
		}
	}
};

// The weapon is built once in local YZ. Two woven stems pass alternately
// in front of one another. A floating seed hangs inside the open center.
static void Forge(FLayers& Model)
{
	for (float Side : {-1.f,1.f})
	{
		Model.Vine([Side](float U)
		{
			const float A = UE_TWO_PI*U;
			const FVector D = Y*FMath::Cos(A)+Z*FMath::Sin(A);
			return D*(19.f+Side*1.85f*FMath::Sin(A*4.f))+X*(Side*1.55f*FMath::Cos(A*4.f));
		},X,80,1.95f,1.f);
	}
	for (int32 I = 0; I < 8; ++I)
	{
		const float A = I*UE_PI*.25f;
		const FVector D = Y*FMath::Cos(A)+Z*FMath::Sin(A);
		const FVector Side = X.Cross(D);
		const float Height = I%2 ? 8.f : 14.f;
		Model.Petal(D*18.,D*Height+Side*7.,Side*3.32,1.f,I%2 != 0);
		Model.Petal(D*19.-Side*3.,D*5.-Side*7.-X*1.3,Side*2.45,1.f);
		Model.Petal(D*17.,Side*5.-D*(I%2 ? 2. : 6.),Side*1.3,1.f,true);
	}
	for (int32 I = 0; I < 4; ++I)
	{
		const float A = I*UE_PI*.5f;
		Model.Petal(-Z*8.,Z*16.,(Y*FMath::Cos(A)+X*FMath::Sin(A))*4.3,1.f);
	}
	Model.Glow.Ring(FVector::ZeroVector,Y,Z,13.9f,.72f,Jade,Gold,.23f);
}

struct FSeed
{
	FVector Point;
	float Age = 0.f;
};

enum class ESpell : uint8 { Bolt, Bind, Bloom, Nova, Recall };
struct FSpell
{
	ESpell Kind;
	FVector Center;
	float Life;
	float Size;
	FVector Source = FVector::ZeroVector;
	float Age = 0.f;
};

struct FState : FLayers
{
	TArray<FSeed,TInlineAllocator<2>> Seeds;
	TArray<FSpell> Spells;
	FLayers Model;
	TArray<FColor> Tint;
	FVector Eye, Right, Up;
	float Time = 0.f;
	float Reveal = 0.f;
	float Kick = 0.f;
	float Spin = 0.f;
	float Density = 1.f;
	float Brightness = 0.f;
	FVector Heart = FVector::ZeroVector;
	bool bRing = false;
	bool bDetail = true;

	void Illuminate(FVector Point, float Power)
	{
		if (Power > Brightness)
		{
			Heart = Point;
			Brightness = Power;
		}
	}

	// Unfurl from the suspended seed to the gilded tips. The topology is
	// immutable, so only vertex colors change during the short equip animation.
	void Form(UProceduralMeshComponent* Mesh, float Delta)
	{
		if (Reveal >= 1.f) return;
		if (Model.Ink.V.IsEmpty())
		{
			Forge(Model);
			Model.Ink.Apply(Mesh,0);
			Model.Glow.Apply(Mesh,1);
		}
		Reveal = FMath::Min(1.f,Reveal+Delta/.23f);
		int32 Layer = 0;
		for (const auto* Batch : {&Model.Ink,&Model.Glow})
		{
			Tint = Batch->C;
			for (int32 I = 0; I < Tint.Num(); ++I)
			{
				const float Start = FMath::Min(.64f,float(Batch->V[I].Size())*.019f);
				Tint[I].A = uint8(Tint[I].A*FMath::SmoothStep(Start,Start+.36f,Reveal));
			}
			Mesh->UpdateMeshSection(Layer++,Batch->V,{},{},Tint,{});
		}
	}

	FTransform RingPose(const ACharacter& Hero) const
	{
		const FVector Hand = Hero.GetMesh()->GetSocketLocation(TEXT("hand_r"));
		const FVector Center = Hand + Hero.GetActorRightVector()*29. + Hero.GetActorForwardVector()*(5.f+Kick*7.f)
			+ Z*(13.f+FMath::Sin(3.f*Time)*3.f);
		const FRotator Tilt(12.f*FMath::Cos(Time*1.6f),-20.f+12.f*FMath::Sin(Time*1.8f),Spin);
		const float Scale = .41f+.59f*FMath::SmoothStep(0.f,.91f,Reveal)+.22f*Kick;
		return FTransform(Hero.GetActorQuat()*Tilt.Quaternion(),Center,FVector::OneVector*Scale);
	}

	void HandLight(const FTransform& Pose)
	{
		const FVector Center = Pose.GetLocation();
		const float Size = 12.f+Kick*25.f;
		Glow.Halo(Center,Right*Size,Up*Size,Leaf,.45f);
		Glow.Star(Center,Right*Size*1.6,Up*2.,Honey,.86f);
		Glow.Star(Center,Up*Size,Right*3.,Mint,.73f);
		if (!GhostFeedback::Trails()) return;
		if (Reveal < 1.f)
		{
			const float Strength = FMath::Sin(UE_PI*Reveal);
			Glow.Ring(Center,Pose.GetUnitAxis(EAxis::Y),Pose.GetUnitAxis(EAxis::Z),Reveal*39.f,8.f,Leaf,Honey,.56f*Strength);
		}
		const int32 Count = FMath::RoundToInt(9.f*Density);
		for (int32 I = 0; I < Count; ++I)
		{
			const float T = FMath::Frac(Time*.82f+I*.618f);
			const FVector Drift = Radial(Time*2.3f+I*5.f)*(11.+18.*T)+Z*(T*46.-23.);
			Glow.Star(Center+Drift,Up*3.6,Right*1.22,I%2 ? Gold : Leaf,FMath::Sin(UE_PI*T)*.59f);
		}
	}

	void Windup(const FTransform& Pose, const UGhostCombatComponent& Combat)
	{
		if (!GhostFeedback::Trails()) return;
		const auto* Set = Combat.CurrentSet();
		const auto* Move = Set && Set->bBriar ? Set->Find(Combat.CurrentMove()) : nullptr;
		if (!Move) return;
		const bool bCharge = Move->Action == EGhostAction::Charge;
		const float Frame = Combat.GetFrame();
		float Start = Move->StartFrame, End = Move->EndFrame;
		if (!bCharge)
		{
			// Each bolt in a volley gathers light only up to its own release.
			End = Start;
			for (const auto& Hit : Move->Hits)
			{
				if (Hit.Shape != EGhostHitShape::Spell) continue;
				if (Hit.Start > Frame) { End = Hit.Start; break; }
				Start = Hit.Start;
			}
		}
		if (End <= Start) return;
		const float T = FMath::SmoothStep(Start,End,Frame);
		const FVector P = Pose.GetLocation();
		const FVector A = Pose.GetUnitAxis(EAxis::Y), B = Pose.GetUnitAxis(EAxis::Z);
		const float Radius = (bCharge ? 56.f : 32.f)*(.41f+.59f*T);
		Glow.Halo(P,Right*Radius,Up*Radius,Leaf,T*.57f);
		Glow.Ring(P,A,B,Radius*.73f,6.f,Jade,bCharge ? Gold : Leaf,T*.54f);
		if (!bCharge) return;
		Glow.Star(P,Right*Radius,Up*5.,Honey,T*.63f);
		const int32 Count = FMath::RoundToInt(17.f*Density);
		for (int32 I = 0; I < Count; ++I)
		{
			const float U = FMath::Frac(T*1.69f+I*.618f);
			const float Phase = I*2.4f+U*1.8f;
			const FVector D = A*FMath::Cos(Phase)+B*FMath::Sin(Phase);
			Glow.Star(P+D*(74.f-U*64.f),D*11.,Eye.Cross(D)*2.7,I%3 ? Leaf : Honey,FMath::Sin(UE_PI*U)*T*.84f);
		}
	}

	void Seal(const FSeed& Seed)
	{
		const FVector Base = Seed.Point+Z;
		constexpr float Radius = UGhostBriarComponent::SeedRadius;
		const float Flash = 1.f-FMath::SmoothStep(0.f,.31f,Seed.Age);
		const float Pulse = .5f+.5f*FMath::Sin(Time*3.6f);
		// The thin outer edge is the live boundary, independent of density.
		Glow.Ring(Base,X,Y,Radius,9.f,Leaf,Leaf,.26f+.25f*Flash);
		Glow.Ring(Base,X,Y,39.f,4.f,Jade,Gold,.41f+.11f*Pulse);
		for (int32 I = 0; I < 6; ++I)
		{
			const FVector D = Radial(UE_TWO_PI*I/6.f+Time*.28f);
			const FVector Across = Z.Cross(D);
			Petal(Base+D*(Radius-6.f),-D*17.,Across*4.3,.85f,true);
			if (bDetail && GhostFeedback::Ground())
			{
				// The openwork rosette keeps floor markings and silhouettes visible.
				Vine([&](float T)
				{
					const float Sweep = UE_TWO_PI*T;
					return Base+D*(60.-41.*FMath::Cos(Sweep))+Across*(18.*FMath::Sin(Sweep));
				},Z,18,2.6f,.54f);
			}
			Petal(Base+D*7.,D*21.+Z*(13.+Pulse*6.),Across*6.,.85f,I%2 != 0);
		}
		const FVector Core = Base+Z*(24.+Pulse*6.);
		if (bDetail && GhostFeedback::Ground())
		{
			FGarden Garden{Ink,Glow,Eye,Right,Up,Density,bDetail};
			for (int32 I=0; I<3; ++I)
			{
				const float Azimuth = Seed.Age*(1.8f+I*.33f)+I*2.4f;
				const FVector D = Radial(Azimuth);
				const FVector At = Core+D*(45.f+I*18.f)+Z*(23.f+19.f*FMath::Cos(2.5f*Azimuth));
				Garden.Flutter(At,Z.Cross(D)+Z*.55,7.f+I,Time*23.f+I,.85f);
			}
		}
		Petal(Core-Z*14.,Z*31.,Right*6.4,.94f,true);
		Glow.Star(Core,Up*34.,Right*7.,Mint,.82f);
		if (Flash > 0.f && GhostFeedback::Ground())
		{
			Glow.Ring(Base,X,Y,Radius*(1.f-Flash),18.f,Leaf,Mint,Flash*.63f);
			Glow.Halo(Core,Right*67.,Up*89.,Leaf,Flash*.51f);
		}
	}

	void Link()
	{
		const FVector A = Seeds[0].Point+Z, B = Seeds[1].Point+Z;
		const FVector Axis = (B-A).GetSafeNormal2D();
		if (Axis.IsNearlyZero()) return;
		const FVector Side = Z.Cross(Axis);
		for (float Sign : {-1.f,1.f})
		{
			const FVector Edge = Side*UGhostBriarComponent::LinkHalfWidth*Sign;
			Glow.Star((A+B)*.5+Edge,(B-A)*.5,Side*4.,Leaf,.42f);
			Vine([&](float U)
			{
				const float S = FMath::Sin(UE_PI*U);
				const float Phase = 6.f*UE_PI*U-Time*3.f;
				return FMath::Lerp(A,B,U)+Side*(Sign*S*21.f*FMath::Sin(Phase))+Z*(S*(11.f+8.f*Sign*FMath::Cos(Phase)));
			},Z,32,4.1f,.89f,bDetail ? 4 : 0);
			const float T = FMath::Frac(Time*.88f);
			Glow.Star(FMath::Lerp(A,B,Sign > 0.f ? T : 1.f-T)+Z*9.,Axis*29.,Up*6.,Honey,FMath::Sin(T*UE_PI)*.85f);
		}
	}

	void Lash(const FSpell& Spell)
	{
		const FVector Axis = Spell.Center-Spell.Source;
		const FVector Side = Eye.Cross(Axis).GetSafeNormal(UE_SMALL_NUMBER,Right);
		const float Bow = FMath::Min(56.f,float(Axis.Size())*.11f);
		const float Travel = FMath::SmoothStep(0.f,.105f,Spell.Age);
		const float Fade = 1.f-FMath::SmoothStep(.085f,Spell.Life,Spell.Age);
		const float Tail = 1.f-Fade;
		auto Path = [&](float U)
		{
			const float T = FMath::Lerp(Tail,Travel,U);
			const float A = UE_PI*T;
			return Spell.Source+Axis*T+(Side*FMath::Sin(A*3.f)+Z*.84)*Bow*FMath::Sin(A);
		};
		Vine(Path,Eye,bDetail ? 25 : 14,Spell.Size,Fade,bDetail ? 5 : 0);
		const FVector Tip = Path(1.f);
		const FVector Forward = (Tip-Path(.92f)).GetSafeNormal();
		if (!Forward.IsNearlyZero()) Petal(Tip-Forward*23.,Forward*28.,Side*Spell.Size*1.5,Fade,true);
		Glow.Star(Tip,Right*45.,Up*7.,Mint,Fade*.83f);
		Glow.Halo(Tip,Right*34.,Up*34.,Leaf,Fade*.35f);
	}

	void Snare(const FSpell& Spell)
	{
		const float Grow = FMath::SmoothStep(0.f,.15f,Spell.Age);
		const float Fade = 1.f-FMath::SmoothStep(Spell.Life-.15f,Spell.Life,Spell.Age);
		for (float Sign : {-1.f,1.f})
		{
			auto Path = [&](float U)
			{
				const float T = U*Grow;
				const float Turn = Sign*(UE_TWO_PI*1.28f*T+.65f+Spell.Age*2.f);
				return Spell.Center+Z*(161.f*T-86.f)+Radial(Turn)*(54.f-T*19.f+9.f*(1.f-Fade));
			};
			Vine(Path,Eye,bDetail ? 38 : 21,5.3f,Fade,bDetail ? 5 : 0);
			Glow.Star(Path(1.f),Up*24.,Right*7.,Gold,Fade*.82f);
		}
		Glow.Ring(Spell.Center-Z*62.,X,Y,65.f-Grow*21.f,8.f,Jade,Leaf,Fade*.41f);
	}

	// A self-cast spirals out at chest height. It can also occur in mid-air.
	void Nova(const FSpell& Spell)
	{
		const float T = Spell.Age/Spell.Life;
		const float R = Spell.Size*(.22f+.78f*FMath::SmoothStep(0.f,.52f,T));
		const float Fade = 1.f-FMath::SmoothStep(.35f,1.f,T);
		const FVector Base = Spell.Center-Z*24.;
		Glow.Ring(Base,X,Y,R,26.f,Leaf,Gold,Fade*.51f);
		for (int32 I = 0; I < 4; ++I)
		{
			auto Path = [&](float U)
			{
				const float Turn = I*UE_PI*.5f+T*2.6f+U*1.72f;
				return Base+Radial(Turn)*(R*(.41f+.59f*U))+Z*(FMath::Sin(UE_PI*U)*64.f);
			};
			Vine(Path,Eye,17,5.2f,Fade,bDetail ? 4 : 0);
			Glow.Star(Path(1.f),Up*26.,Right*8.,Mint,Fade*.83f);
		}
	}

	void Draw(float Delta)
	{
		Brightness = 0.f;
		Density = GhostFeedback::ParticleScale();
		bDetail = GhostFeedback::Full() && Density >= .6f;
		for (auto& Seed : Seeds)
		{
			Seal(Seed);
			Seed.Age += Delta;
		}
		if (Seeds.Num() == 2) Link();
		const FGarden Garden{Ink,Glow,Eye,Right,Up,Density,bDetail};
		for (auto& Spell : Spells)
		{
			Spell.Age += Delta;
			if (Spell.Age >= Spell.Life) continue;
			switch (Spell.Kind)
			{
			case ESpell::Bolt: if (GhostFeedback::Trails()) Lash(Spell); break;
			case ESpell::Bind: if (GhostFeedback::Attached()) Snare(Spell); break;
			case ESpell::Bloom:
				if (GhostFeedback::Contact())
				{
					Garden.Flower(Spell.Center+Z*3.,Spell.Size,Spell.Age);
					Illuminate(Spell.Center+Z*75.,Spell.Size*.34f*(1.f-FMath::SmoothStep(.085f,.67f,Spell.Age)));
				}
				break;
			case ESpell::Recall:
				if (GhostFeedback::Contact())
				{
					Garden.Emergence(Spell.Center,Spell.Source,Spell.Age);
					Illuminate(Spell.Center+Z*143.,51.f*(1.f-FMath::SmoothStep(.31f,1.04f,Spell.Age)));
				}
				break;
			case ESpell::Nova: if (GhostFeedback::Trails()) Nova(Spell); break;
			}
		}
		Spells.RemoveAllSwap([](const FSpell& S){ return S.Age >= S.Life; },EAllowShrinking::No);
	}

	void Add(FSpell Spell)
	{
		// One mesh handles the whole encounter. Keep transient geometry bounded
		// even when the same field touches an entire wave on a single frame.
		if (Spells.Num() >= 16) Spells.RemoveAt(0,1,EAllowShrinking::No);
		Spells.Add(Spell);
	}
};
}

UGhostBriarFXComponent::UGhostBriarFXComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostBriarFXComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!FApp::CanEverRender() || GetOwner()->GetNetMode() == NM_DedicatedServer) return;
	auto* Ink = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_KatanaSlash.M_KatanaSlash"));
	auto* Glow = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_ImpactGlow.M_ImpactGlow"));
	if (!Ink || !Glow) return;
	auto Layer = [this,Ink,Glow]()
	{
		auto* Mesh = NewObject<UProceduralMeshComponent>(GetOwner(),NAME_None,RF_Transient);
		Mesh->SetCastShadow(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetMaterial(0,Ink);
		Mesh->SetMaterial(1,Glow);
		Mesh->SetTranslucentSortPriority(4);
		Mesh->RegisterComponent();
		return Mesh;
	};
	Visuals = MakeShared<GhostBriarVisuals::FState>();
	Ring = Layer();
	Ring->SetVisibility(false);
	Surface = Layer();
}

void UGhostBriarFXComponent::ShowRing(bool bShow)
{
	if (!Visuals || Visuals->bRing == bShow) return;
	Visuals->bRing = bShow;
	Visuals->Kick = 0.f;
	if (bShow)
	{
		Visuals->Reveal = 0.f;
		Visuals->Form(Ring,0.f);
		SetComponentTickEnabled(true);
	}
	else Ring->SetVisibility(false);
}

void UGhostBriarFXComponent::SetSeeds(const TArray<FVector>& Points)
{
	if (!Visuals) return;
	auto& Seeds = Visuals->Seeds;
	const int32 Count = FMath::Min(2,Points.Num());
	if (!Count && Seeds.IsEmpty()) return;
	const auto Previous = Seeds;
	Seeds.Reset();
	for (int32 I = 0; I < Count; ++I)
	{
		const auto* Existing = Previous.FindByPredicate([&](const auto& S){ return S.Point.Equals(Points[I],.5); });
		Seeds.Add({Points[I],Existing ? Existing->Age : 0.f});
	}
	if (Count) SetComponentTickEnabled(true);
}

void UGhostBriarFXComponent::Cast(FVector Target, bool bHeavy)
{
	if (!Visuals) return;
	const auto* Hero = ::Cast<ACharacter>(GetOwner());
	if (!Hero || !Hero->GetMesh()) return;
	Visuals->Kick = bHeavy ? 1.f : .6f;
	if (Target.Equals(Hero->GetActorLocation(),1.))
		Visuals->Add({GhostBriarVisuals::ESpell::Nova,Target,.43f,250.f});
	else
		Visuals->Add({GhostBriarVisuals::ESpell::Bolt,Target,bHeavy ? .36f : .26f,bHeavy ? 6.f : 3.8f,
			Visuals->RingPose(*Hero).GetLocation()});
	SetComponentTickEnabled(true);
}

void UGhostBriarFXComponent::Bind(FVector Center)
{
	if (!Visuals) return;
	Visuals->Add({GhostBriarVisuals::ESpell::Bind,Center,UGhostBriarComponent::BindTime,0.f});
	SetComponentTickEnabled(true);
}

void UGhostBriarFXComponent::Bloom(FVector Center, float Radius)
{
	if (!Visuals || Radius <= 0.f) return;
	Visuals->Add({GhostBriarVisuals::ESpell::Bloom,Center,1.39f,Radius});
	SetComponentTickEnabled(true);
}

void UGhostBriarFXComponent::RecallBloom(FVector Center)
{
	if (!Visuals) return;
	// Capture one orientation for the whole release. Turning afterwards cannot
	// drag the wings along with the hand, target, or current camera.
	const FVector ToCaster = (GetOwner()->GetActorLocation()-Center).GetSafeNormal2D(
		UE_SMALL_NUMBER,-GetOwner()->GetActorForwardVector());
	const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this,0);
	const FVector ToView = Camera ? (Camera->GetCameraLocation()-Center).GetSafeNormal2D() : ToCaster;
	const FVector Facing = (ToView+ToCaster*.22).GetSafeNormal2D(UE_SMALL_NUMBER,ToCaster);
	Visuals->Add({GhostBriarVisuals::ESpell::Recall,Center,1.68f,0.f,Facing});
	SetComponentTickEnabled(true);
}

void UGhostBriarFXComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (!Visuals) return;
	auto& V = *Visuals;
	const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this,0);
	const FQuat View = Camera ? Camera->GetCameraRotation().Quaternion() : GetOwner()->GetActorQuat();
	V.Eye = -View.GetForwardVector();
	V.Right = View.GetRightVector();
	V.Up = View.GetUpVector();
	V.Time += Delta;
	V.Spin = FMath::Fmod(V.Spin+Delta*(26.f+306.f*V.Kick+450.f*(1.f-V.Reveal)),360.f);
	V.Kick = FMath::Max(0.f,V.Kick-Delta*3.3f);
	V.Draw(Delta);
	if (V.bRing)
	{
		const auto* Hero = ::Cast<ACharacter>(GetOwner());
		// During a handoff the visible fighter is the entrance snapshot.
		// Keep the independent weapon hidden until the real hand is visible.
		const bool bVisible = Hero && Hero->GetMesh() && !Hero->GetMesh()->bHiddenInGame;
		if (Ring->IsVisible() != bVisible) Ring->SetVisibility(bVisible);
		if (bVisible)
		{
			V.Form(Ring,Delta);
			const FTransform Pose = V.RingPose(*Hero);
			Ring->SetWorldTransform(Pose);
			V.HandLight(Pose);
			if (const auto* Combat = Hero->FindComponentByClass<UGhostCombatComponent>()) V.Windup(Pose,*Combat);
		}
	}
	V.Upload(Surface);
	if (V.Brightness>.03f && GhostFeedback::Lights())
	{
		if (!HeartLight)
		{
			HeartLight = NewObject<UPointLightComponent>(GetOwner(),NAME_None,RF_Transient);
			HeartLight->SetMobility(EComponentMobility::Movable);
			HeartLight->SetCastShadows(false);
			HeartLight->SetIntensityUnits(ELightUnits::Candelas);
			HeartLight->SetAttenuationRadius(566.f);
			HeartLight->SetLightColor(FLinearColor(.13f,1.f,.55f));
			HeartLight->RegisterComponent();
		}
		HeartLight->SetWorldLocation(V.Heart);
		HeartLight->SetIntensity(V.Brightness*(GhostFeedback::Full() ? 1.f : .42f));
		HeartLight->SetVisibility(true);
	}
	else if (HeartLight) HeartLight->SetVisibility(false);
	if (!V.bRing && V.Seeds.IsEmpty() && V.Spells.IsEmpty()) SetComponentTickEnabled(false);
}

void UGhostBriarFXComponent::Reset()
{
	SetComponentTickEnabled(false);
	if (HeartLight) HeartLight->SetVisibility(false);
	if (Ring) Ring->SetVisibility(false);
	if (Surface) Surface->ClearAllMeshSections();
	if (Visuals) *Visuals = GhostBriarVisuals::FState();
}

void UGhostBriarFXComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Reset();
	Visuals.Reset();
	if (IsValid(HeartLight)) HeartLight->DestroyComponent();
	HeartLight = nullptr;
	for (auto* Mesh : {Ring.Get(),Surface.Get()})
		if (IsValid(Mesh)) Mesh->DestroyComponent();
	Ring = nullptr;
	Surface = nullptr;
	Super::EndPlay(Reason);
}
