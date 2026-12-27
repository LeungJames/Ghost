#include "Feedback/GhostWeaponFXComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "GameFramework/Character.h"
#include "Components/SkeletalMeshComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInterface.h"
#include "Kismet/GameplayStatics.h"
#include "GhostWeaponVisuals.h"

void UGhostWeaponFXComponent::DrawSurface()
{
	const auto& Style = Combat->CurrentSet()->Style;
	if (!Style.Slash || !Style.Glow)
	{
		if (Surface && bHasGeometry) Surface->ClearAllMeshSections();
		bHasGeometry = false;
		return;
	}
	if (!Surface)
	{
		Surface = NewObject<UProceduralMeshComponent>(GetOwner(), NAME_None, RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetGenerateOverlapEvents(false);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0, Style.Slash);
		Surface->SetMaterial(1, Style.Glow);
		Surface->SetTranslucentSortPriority(2);
		Surface->RegisterComponent();
	}
	else
	{
		if (Surface->GetMaterial(0) != Style.Slash) Surface->SetMaterial(0, Style.Slash);
		if (Surface->GetMaterial(1) != Style.Glow) Surface->SetMaterial(1, Style.Glow);
	}
	auto& State = *Visuals;
	auto ClearBatch = [](GhostSlash::FBatch& Batch)
	{
		Batch.V.Reset();
		Batch.C.Reset();
		Batch.Indices.Reset();
	};
	ClearBatch(State.Ink);
	ClearBatch(State.Light);
	const auto* Cam = UGameplayStatics::GetPlayerCameraManager(this, 0);
	const FQuat Eye = Cam ? Cam->GetCameraRotation().Quaternion() : OwnerCharacter->GetActorQuat();
	GhostWeaponVisuals::FView DrawFX{State.Ink, State.Light, -Eye.GetForwardVector(),
		Eye.GetRightVector(), Eye.GetUpVector(), GhostFeedback::ParticleScale()};
	DrawFX.Ribbon(State.Path);
	for (const auto& Cut : State.Cuts) DrawFX.Slash(Cut);
	DrawFX.Windup(State);
	for (const auto& Burst : State.Bursts)
	{
		if (Burst.bGround) DrawFX.Shock(Burst);
		else DrawFX.Impact(Burst);
	}
	for (const auto& Ray : State.Rounds) DrawFX.Tracer(Ray);
	for (const auto& Skid : State.Skids) DrawFX.Skid(Skid);
	State.Ink.Apply(Surface, 0);
	State.Light.Apply(Surface, 1);
	bHasGeometry = !State.Ink.Indices.IsEmpty() || !State.Light.Indices.IsEmpty();
}

namespace GhostWeaponVisuals
{
void FView::Ribbon(const TArray<FEdge>& Path) const
{
	// The trailing edge follows the evaluated weapon, including reversals and recovery.
	for (int32 I = 0; I < Path.Num(); ++I)
	{
		const FEdge& E = Path[I];
		const bool bJoin = I > 0 && Path[I-1].Stroke == E.Stroke;
		const bool bCold = E.Weapon == EWeapon::Katana;
		const bool bLimb = E.Weapon == EWeapon::Fist;
		const FLinearColor Glow = Hue(E.Weapon);
		const FLinearColor Base = bCold ? FLinearColor(.003f,.052f,.27f) : FLinearColor(.014f,0,0);
		const FLinearColor Rim = bCold ? FLinearColor(.87f,.99f,1.f) : FLinearColor(1.f,.094f,.012f);
		const float A = FMath::Square(1.f - E.Age/E.Life);
		Ink.Point(FMath::Lerp(E.Base, E.Tip, bLimb ? 0. : .22), Base, 0);
		Ink.Point(FMath::Lerp(E.Base, E.Tip, bLimb ? .4 : .63), Base, A * (bCold ? .42f : .92f));
		Ink.Point(FMath::Lerp(E.Base, E.Tip, .92), Glow, A * .65f);
		Ink.Point(E.Tip, Rim, A);
		const FVector D = (E.Tip-E.Base).GetSafeNormal();
		Light.Point(E.Tip - D*6., Glow, 0);
		Light.Point(E.Tip - D, Rim, A * .66f);
		Light.Point(E.Tip + D, Glow, 0);
		if (bJoin)
		{
			Ink.Bridge(4);
			Light.Bridge(3);
		}
	}
}

void FView::Slash(const FCut& Cut) const
{
	const bool bCold = Cut.Weapon == EWeapon::Katana;
	const bool bBoss = Cut.Weapon == EWeapon::Boss;
	const float Age = Cut.Age/Cut.Life;
	const float Alpha = 1.f - FMath::SmoothStep(.26f, 1.f, Age);
	const float Head = FMath::Min(1.f, .29f + Age*2.35f);
	const float Tail = FMath::Max(0.f, Age*1.39f - .43f);
	const FLinearColor Tint = Hue(Cut.Weapon);
	const FLinearColor Shadow = bCold ? FLinearColor(.004f,.058f,.31f) : FLinearColor(.003f,0,0);
	const FLinearColor Body = bCold ? FLinearColor(.02f,.29f,.92f) : FLinearColor(.144f,0,.002f);
	const FLinearColor Rim = bCold ? FLinearColor(.71f,.96f,1.f) : FLinearColor(1.f,.09f,.008f);
	auto Direction = [&Cut](float U)
	{
		const float Angle = (U-.5f)*Cut.Spread;
		return Cut.Forward * FMath::Cos(Angle) + Cut.Side * FMath::Sin(Angle);
	};
	auto Radius = [&Cut, Age](float T)
	{
		return Cut.Radius*(.895f + .11f*FMath::Sin(UE_PI*T) + .075f*Age);
	};

	// Non-additive ink supplies the dark, ragged body. The additive section only carries the cutting edge.
	for (int32 I = 0; I <= 56; ++I)
	{
		const float T = I/56.f;
		const float U = FMath::Lerp(Tail, Head, T);
		const FVector Out = Direction(U);
		const FVector P = Cut.Origin + Out*Radius(T);
		const float Weight = FMath::Sin(UE_PI*T);
		const float Width = Cut.Width*Weight*(.48f + .68f*T);
		const float A = Alpha * FMath::Min(1.f, Weight*6.f);
		const float Noise = FMath::Sin(87*U + Cut.Seed) * FMath::Cos(127*U + Age*5);
		const float Fray = 1.1f + Noise*(bCold ? .12f : .48f);
		Ink.Point(P - Out*(Width*Fray), Shadow, 0);
		Ink.Point(P - Out*(Width*.61f), Shadow, A * (bCold ? .36f : .87f));
		Ink.Point(P - Out*(Width*.32f), Body, A * .74f);
		Ink.Point(P - Out*(Width*.14f), Tint, A * .7f);
		Ink.Point(P, Rim, A * .96f);
		Ink.Point(P + Out*(Width*.06f), Shadow, bCold ? A*.15f : A);
		Ink.Point(P + Out*(Width*.18f), Shadow, 0);
		Light.Point(P - Out*(Width*.42f), Tint, 0);
		Light.Point(P - Out*(Width*.06f), Tint, A*(bCold ? .19f : .12f));
		Light.Point(P - Out*1.1, Rim, A*(bCold ? .66f : .42f));
		Light.Point(P + Out*(bCold ? 3.6 : 1.2), Tint, 0);
		if (I)
		{
			Ink.Bridge(7);
			Light.Bridge(4);
		}
	}

	// A fixed random stream per stroke keeps disconnected filaments and chips coherent across frames.
	FRandomStream Rng(Cut.Seed);
	for (int32 I = 0; I < Count(7*Cut.Density); ++I)
	{
		const float Length = Rng.FRandRange(.09f,.42f);
		const float Start = Rng.FRandRange(0, 1.f-Length);
		const float Offset = (I%3 == 0 ? -.57f : .24f)*Cut.Width*Rng.FRandRange(.37f,1.5f);
		const float Thick = Rng.FRandRange(.52f, bCold ? 1.3f : 3.7f);
		const bool bInk = !bCold && (I % 2 == 0);
		auto& Batch = bInk ? Ink : Light;
		for (int32 J = 0; J <= 16; ++J)
		{
			const float V = J/16.f, T = Start + V*Length;
			const FVector Radial = Direction(FMath::Lerp(Tail, Head, T));
			const FVector Point = Cut.Origin + Radial*(Radius(T) + Offset*(.65f + V + Age));
			const float W = Thick*FMath::Sin(V*UE_PI);
			Batch.Point(Point - Radial*W*2, Tint, 0);
			Batch.Point(Point, bInk ? Shadow : Tint, Alpha * (bInk ? .9f : .41f));
			Batch.Point(Point + Radial*W, Tint, 0);
			if (J) Batch.Bridge(3);
		}
	}
	const int32 Shards = Count((bBoss ? 25.f : bCold ? 17.f : 10.f)*Cut.Density);
	for (int32 I = 0; I < Shards; ++I)
	{
		const float Birth = Rng.FRandRange(.06f,.42f);
		const float Time = (Age - Birth)*1.74f;
		const float U = FMath::Min(.99f,.23f + Birth*1.8f);
		const FVector Out = Direction(U);
		const FVector Along = (Direction(U+.02f) - Out).GetSafeNormal();
		const float Speed = Rng.FRandRange(18,78);
		const float Rise = Rng.FRandRange(-37,57);
		const float Size = Rng.FRandRange(1.5f, bBoss ? 11.f : 8.f);
		if (Time <= 0.f || Time >= 1.f) continue;
		const FVector At = Cut.Origin + Out*(Cut.Radius + Time*Speed*.36f) + Along*(Time*Speed)
			+ FVector::UpVector*(Rise*Time - 22*Time*Time);
		Fragment(At, Along*Size, Size*.23f, Tint, 1.f-Time, true);
	}
}

void FView::Windup(const FState& State) const
{
	if (State.Warning > 0.f)
	{
		const FVector D = State.BladeTip - State.BladeBase;
		const FVector Side = FVector::CrossProduct(ToEye, D).GetSafeNormal(UE_SMALL_NUMBER, Right);
		const float A = State.Warning*(State.bPhaseTwo ? 1.f : .76f);
		const FLinearColor Red = Hue(EWeapon::Boss);
		Light.Star(State.BladeBase + D*.55, D*.56, Side*23, Red, A*.47f);
		Light.Star(State.BladeBase + D*.55, D*.47, Side*4, FLinearColor(1,.21f,.015f), A*.58f);
		const FVector Gleam = State.BladeBase + D*(.13 + .85*State.Warning);
		Light.Star(Gleam, Side*54, D*.06, Red, A*.72f);
		Light.Halo(Gleam, Right*32, Up*32, Red, A*.33f);
	}
	if (State.Charge <= 0.f) return;
	const FLinearColor Tint = Hue(EWeapon::Fist);
	const float Charge = State.Charge;
	Light.Halo(State.Fist, Right*27, Up*27, Tint, Charge*.38f);
	const int32 Puffs = Count(21);
	for (int32 I = 0; I < Puffs; ++I)
	{
		const float T = FMath::Frac(I*.618f + Charge*2.f);
		const float Angle = UE_TWO_PI*(T*.56f + I*.376f);
		const FVector Radial = Right*FMath::Cos(Angle) + Up*FMath::Sin(Angle);
		const FVector P = State.Fist + Radial*(7.f + 56.f*(1.f-T));
		const FVector Motion = FVector::CrossProduct(ToEye, Radial)*6.f - Radial*3.f;
		Fragment(P, Motion, 2.7f, FLinearColor(.013f,0,0), FMath::Sin(T*UE_PI), false);
		Light.Star(P + Radial*2., Motion*1.4, Radial*1.5, Tint, Charge*(1.f - T));
	}
}
}
