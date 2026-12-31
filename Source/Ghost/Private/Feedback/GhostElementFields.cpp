#include "Feedback/GhostWeaponFXComponent.h"
#include "GhostWeaponVisuals.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace GhostWeaponVisuals
{
static TAutoConsoleVariable<float> FrostTravel(TEXT("Ghost.Feedback.IceTravel"), .225f,
	TEXT("Seconds from impact to the far spires."));
static TAutoConsoleVariable<float> FrostFracture(TEXT("Ghost.Feedback.IceBreak"), 1.f,
	TEXT("Scale the delay of individual ice fractures."));

static bool Project(const UWorld& World, FVector From, float Depth, FRiftNode& Out)
{
	FHitResult Hit;
	if (!World.LineTraceSingleByObjectType(Hit, From + FVector::UpVector*24, From - FVector::UpVector*Depth,
		FCollisionObjectQueryParams(ECC_WorldStatic)) || Hit.ImpactNormal.Z < .72) return false;
	Out = {Hit.ImpactPoint + Hit.ImpactNormal*2.5, Hit.ImpactNormal, 0.f, 1.f};
	return true;
}

// Terrain queries happen once per event, never in the per-frame mesh builder. Test both
// the support surface and the path to it so a continuing floor behind a wall is rejected.
static FElementField* Plant(const UWorld& World, FState& State, EField Kind, FVector At, FVector Dir,
	float Radius, float Life, bool bHeavy)
{
	FRiftNode Base;
	if (!Project(World, At, 1000.f, Base)) return nullptr;
	auto& Field = Push<5>(State.Fields);
	Field.Kind = Kind;
	Field.Origin = At;
	Field.Floor = Base.At;
	Field.Normal = Base.Up;
	Field.Forward = FVector::VectorPlaneProject(Dir, Base.Up).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	Field.Started = World.GetAudioTimeSeconds();
	Field.Radius = Radius;
	Field.Life = Life;
	Field.Seed = ++State.Seed;
	Field.bHeavy = bHeavy;
	const bool bIce = Kind == EField::Frost;
	const int32 Arms = bIce ? (bHeavy ? 8 : 6) : Kind == EField::Thunder ? 6 : 15;
	const int32 Steps = bIce ? 8 : 6;
	const float Propagation = FMath::Clamp(FrostTravel.GetValueOnGameThread(), .1f, .4f);
	const float Hold = FMath::Clamp(FrostFracture.GetValueOnGameThread(), .65f, 1.3f);
	Field.Fissures.Reserve(Arms);
	if (bIce) Field.Spires.Reserve(Arms*4);
	for (int32 I = 0; I < Arms; ++I)
	{
		FRandomStream Random(Field.Seed*91 + I);
		auto& Rift = Field.Fissures.AddDefaulted_GetRef();
		Rift.Speed = Random.FRandRange(.68f, 1.35f);
		Rift.Nodes.Add(Base);
		const float Angle = bIce ? FMath::Lerp(-43.f,43.f,I/float(Arms-1)) + Random.FRandRange(-2.f,2.f)
			: 360.f*(I+Random.FRandRange(-.3f,.3f))/Arms;
		const FVector Forward = Field.Forward.RotateAngleAxis(Angle, Base.Up);
		const FVector Across = Base.Up.Cross(Forward);
		const float Reach = Radius*Random.FRandRange(bIce ? .83f : .53f, 1.f);
		for (int32 J = 1; J <= Steps; ++J)
		{
			const FRiftNode& Last = Rift.Nodes.Last();
			const float D = (J - Random.FRandRange(0,.47f))*Reach/Steps;
			const FVector Offset = Forward*D + Across*(Random.FRandRange(-.08f,.08f)*FMath::Min(D,325.f));
			const FVector Next = Base.At + Offset;
			const FVector Search = Last.At + FVector::VectorPlaneProject(Next-Last.At, Last.Up);
			FRiftNode Point;
			if (!Project(World, Search, 21.f, Point) || FMath::Abs((Point.At-Last.At).Dot(Last.Up)) > 12. ||
				World.LineTraceTestByObjectType(Last.At + Last.Up*10, Point.At + Point.Up*10 + Forward*(bIce ? 30 : 6),
					FCollisionObjectQueryParams(ECC_WorldStatic))) break;
			Point.Distance = D/Radius;
			Point.Width = Random.FRandRange(3.f, 10.f)*(1.35f - Point.Distance);
			Rift.Nodes.Add(Point);
			if (!bIce || (J&1)) continue;

			const float Height = (I+J)%7 == 0 && J >= 6 ? 202.f : Random.FRandRange(67.f, 165.f)*(.67f+.4f*Point.Distance);
			const float Birth = .028f + (Propagation-.028f)*Point.Distance + Random.FRandRange(-.013f,.018f);
			const float Break = Birth + Hold*Random.FRandRange(.65f,1.04f);
			const FVector Lean = Forward*Random.FRandRange(.12f,.56f) + Across*Random.FRandRange(-.29f,.29f);
			// A leaning tip can penetrate even when its root fits. Stop this branch at the obstacle.
			if (World.LineTraceTestByObjectType(Point.At, Point.At + (Point.Up + Lean)*Height,
				FCollisionObjectQueryParams(ECC_WorldStatic))) break;
			Field.Spires.Add({Point.At, Point.Up, Lean, Height, float(Random.FRandRange(19.f,34.f)), Birth, Break});
			Field.Life = FMath::Max(Field.Life, Break+.48f);
		}
	}
	return &Field;
}
}

void UGhostWeaponFXComponent::IceFan(FVector Origin, FVector Direction, bool bHeavy)
{
	using namespace GhostWeaponVisuals;
	if (!Visuals) return;
	if (Plant(*GetWorld(), *Visuals, EField::Frost, Origin, Direction, bHeavy ? 650.f : 585.f, 1.59f, bHeavy))
		GhostFeedback::Sound(GetOwner(), TEXT("IceFan"), Origin, bHeavy ? .58f : .42f);
}

void UGhostWeaponFXComponent::FractureIceAlong(FVector From, FVector To)
{
	using namespace GhostWeaponVisuals;
	if (!Visuals) return;
	// A katana heavy can leave a wall of ice between the fighters. Let the
	// approaching hand break just those spires. Keep the floor and outer fan.
	const double Now = GetWorld()->GetAudioTimeSeconds();
	From.Z = To.Z = 0.;
	for (FElementField& Field : Visuals->Fields)
	{
		if (Field.Kind != EField::Frost) continue;
		const float Age = float(Now - Field.Started);
		for (FSpire& Spire : Field.Spires)
		{
			const FVector Root(Spire.Root.X,Spire.Root.Y,0.);
			const double Distance = FMath::PointDistToSegment(Root,From,To);
			if (Distance < 220.)
				Spire.Break = FMath::Min(Spire.Break,FMath::Max(Spire.Birth, Age + .00016f*float(Distance)));
		}
	}
}

void UGhostWeaponFXComponent::Burn(FVector Origin, FVector Direction, bool bTornado)
{
	using namespace GhostWeaponVisuals;
	if (!Visuals) return;
	if (Plant(*GetWorld(), *Visuals, bTornado ? EField::Tornado : EField::Lava, Origin, Direction,
		bTornado ? 275.f : 415.f, 1.88f, bTornado))
		GhostFeedback::Sound(GetOwner(), bTornado ? TEXT("Tornado") : TEXT("Land"), Origin, .52f);
}

void UGhostWeaponFXComponent::Storm(FVector Origin, bool bFull)
{
	using namespace GhostWeaponVisuals;
	if (!Visuals) return;
	Plant(*GetWorld(), *Visuals, bFull ? EField::Storm : EField::Thunder, Origin,
		OwnerCharacter->GetActorForwardVector(), bFull ? 485.f : 157.f, bFull ? 1.04f : .45f, bFull);
	if (bFull) GhostFeedback::Sound(GetOwner(), TEXT("Storm"), Origin, .59f);
}

void UGhostWeaponFXComponent::GravityField(FVector Origin, float Radius, bool bAssist)
{
	using namespace GhostWeaponVisuals;
	if (Visuals && Radius > 0.f)
		if (auto* Field = Plant(*GetWorld(), *Visuals, EField::Gravity, Origin, OwnerCharacter->GetActorForwardVector(), Radius, .95f, false))
			Field->bAssist = bAssist && GhostFeedback::SpatialImpacts();
}

void UGhostWeaponFXComponent::ClearElements()
{
	if (Visuals) Visuals->Fields.Reset();
	if (ElementLight) ElementLight->SetVisibility(false);
}

void UGhostWeaponFXComponent::UpdateElements()
{
	using namespace GhostWeaponVisuals;
	auto& V = *Visuals;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	V.Clock = float(Now);
	auto& Heat = V.Heat;
	const float Hold = 1.f - FMath::SmoothStep(.02f,.24f,float(Now-Heat.LastSample));
	if (Heat.Strength > 0.f)
	{
		if (Hold > 0.f && GhostFeedback::Trails())
			Heat.Point = OwnerCharacter->GetMesh()->GetSocketLocation(Heat.Bone);
		else Heat.Strength = 0.f;
	}
	V.Fields.RemoveAll([Now](FElementField& F){ F.Age = float(Now-F.Started); return F.Age >= F.Life; });

	float Power = (Heat.Strength*Hold*3.f + V.Charge*6.f);
	FVector Point = V.Charge > 0 ? V.Fist : Heat.Point;
	FLinearColor Tint(1,.18f,.018f);
	float Reach = 170.f;
	for (FElementField& F : V.Fields)
	{
		const bool bIce = F.Kind == EField::Frost;
		const bool bFire = F.Kind == EField::Tornado || F.Kind == EField::Lava;
		const bool bStorm = F.Kind == EField::Storm;
		// Two spatialized cracks on the actual near and far breaks, even when a tick crosses both.
		if (bIce && !F.Spires.IsEmpty())
		{
			const FSpire* Ends[2] = {&F.Spires[0], &F.Spires[0]};
			for (const FSpire& S : F.Spires)
			{
				if (S.Break < Ends[0]->Break) Ends[0] = &S;
				if (S.Break > Ends[1]->Break) Ends[1] = &S;
			}
			while (F.BreakSounds < 2 && F.Age >= Ends[F.BreakSounds]->Break)
			{
				const int32 I = F.BreakSounds++;
				if (I == 0 || Ends[1]->Break-Ends[0]->Break > .08f)
					GhostFeedback::Sound(GetOwner(), TEXT("IceBreak"), Ends[I]->Root, .24f, I ? 1.12f : .91f);
			}
		}
		const float A = 1.f - FMath::SmoothStep(.13f, .92f, F.Age/F.Life);
		const float Flicker = .88f + .08f*FMath::Sin(27*F.Age) + .04f*FMath::Sin(51*F.Age);
		const float Peak = bStorm ? 205.f : F.Kind == EField::Thunder ? 71.f : bIce ? 33.f : bFire ? 64.f : 19.f;
		const float Intensity = Peak*A*(bFire ? Flicker : bIce ? 1.f : .48f + .52f*FMath::Exp(-F.Age*10));
		if (Intensity <= Power) continue;
		Power = Intensity;
		Reach = bStorm ? 1450.f : 515.f;
		Point = F.Floor + F.Normal*(bStorm ? 210.f : bFire ? 110.f : 82.f);
		if (bIce) Point += F.Forward*FMath::Min(240.f,F.Age*1130.f);
		Tint = bIce ? FLinearColor(.13f,.64f,1) : bFire ? FLinearColor(1,.16f,.008f) : FLinearColor(.44f,.09f,1);
	}
	if (GhostFeedback::Ground())
	{
		for (const auto& Crown : V.Crowns)
		{
			const float Intensity = (28.f + Crown.Stacks*19.f) *
				(1.f-FMath::SmoothStep(.09f,.58f,Crown.Age)) * (.79f+.21f*FMath::Sin(39*Crown.Age));
			if (Intensity <= Power) continue;
			Power = Intensity;
			Point = Crown.Center + Crown.Up*(38.f+69.f*FMath::SmoothStep(0.f,.18f,Crown.Age));
			Tint = FLinearColor(1.f,.012f,.066f);
			Reach = 485.f;
		}
	}
	// Share one unshadowed emitter. Bounded by fighter count, independent of fragment density.
	if (Power <= .04f || !GhostFeedback::Lights())
	{
		if (ElementLight) ElementLight->SetVisibility(false);
		return;
	}
	if (!ElementLight)
	{
		ElementLight = NewObject<UPointLightComponent>(GetOwner(),NAME_None,RF_Transient);
		ElementLight->SetMobility(EComponentMobility::Movable);
		ElementLight->SetCastShadows(false);
		ElementLight->SetIntensityUnits(ELightUnits::Candelas);
		ElementLight->RegisterComponent();
	}
	ElementLight->SetWorldLocation(Point);
	ElementLight->SetLightColor(Tint);
	ElementLight->SetAttenuationRadius(Reach);
	ElementLight->SetIntensity(Power*(GhostFeedback::Full() ? 1.f : .55f));
	ElementLight->SetVisibility(true);
}
