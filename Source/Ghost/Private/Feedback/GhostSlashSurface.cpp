#include "Feedback/GhostWeaponFXComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostBladeHeatComponent.h"
#include "Characters/GhostCharacter.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Character.h"
#include "Components/SkeletalMeshComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInterface.h"
#include "Kismet/GameplayStatics.h"
#include "GhostWeaponVisuals.h"

namespace GhostWeaponVisuals
{
// Only the committed chase enters Rise. A failed launcher must not leave a suspended column.
static void Updraft(const FView& View, const ACharacter& Hero, FName Move, float Clock)
{
	const bool bIce = Move == TEXT("Katana.Air.Rise");
	const bool bFire = Move == TEXT("Fist.Rise");
	if (!bIce && !bFire && Move != TEXT("Mage.Rise")) return;
	const FVector Origin = Hero.GetActorLocation();
	const FVector Forward = Hero.GetActorForwardVector();
	const FVector Z = FVector::UpVector;
	const FLinearColor Color = Hue(bIce ? EWeapon::Katana : bFire ? EWeapon::Fist : EWeapon::Mage);
	if (!bIce && !bFire) View.Runes(Origin-Z*57,Z,72.f,Clock*2.f,.77f,9);
	for (int32 I=0; I<View.Count(39.f); ++I)
	{
		const float T = FMath::Frac(Clock*2.17f+I*.618f);
		const FVector D = Forward.RotateAngleAxis(I*137.f+T*167.f,Z);
		const FVector P = Origin + D*(37+46*T) + Z*(T*163-116);
		const FVector Flow = Z+D.Cross(Z)*-.71;
		const float A = FMath::Sin(T*UE_PI);
		if (bFire && I%4 == 0) View.Flame(P,Flow*37,10,Clock*15+I,A*.62f);
		else View.Fragment(P,Flow*(I%3 ? 7 : 12),I%4 ? 1.5f : 3.f,Color,A*.71f,true);
	}
}
}

void UGhostWeaponFXComponent::DrawSurface()
{
	const auto* Equipment = OwnerCharacter->FindComponentByClass<UGhostEquipmentComponent>();
	const auto* Set = Equipment && Equipment->PresentedSet() ? Equipment->PresentedSet() : Combat->CurrentSet();
	const auto& Style = Set->Style;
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
		auto* Glass = GhostFeedback::Glass();
		Surface->SetMaterial(2, Glass ? Glass : Style.Slash.Get());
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
	ClearBatch(State.Glass);
	const auto* Cam = UGameplayStatics::GetPlayerCameraManager(this, 0);
	const FQuat Eye = Cam ? Cam->GetCameraRotation().Quaternion() : OwnerCharacter->GetActorQuat();
	GhostWeaponVisuals::FView DrawFX{State.Ink, State.Light, State.Glass, -Eye.GetForwardVector(),
		Eye.GetRightVector(), Eye.GetUpVector(), GhostFeedback::ParticleScale()};
	const auto* Hero = Cast<AGhostCharacter>(OwnerCharacter);
	if (Hero && Hero->GetSword() && Hero->GetSword()->IsVisible() && !Set->WaveCharge.IsNone() && GhostFeedback::Attached())
	{
		const auto* Heat = OwnerCharacter->FindComponentByClass<UGhostBladeHeatComponent>();
		const auto* M = Set->Find(Combat->CurrentMove());
		const bool bCharge = M && M->ID==Set->WaveCharge;
		if (Heat && (Heat->ActiveLevel() || Heat->Cells() || bCharge || Heat->Pulse()>0))
		{
			const auto Blade = Hero->GetSword()->GetComponentTransform();
			const FVector From = Blade.TransformPosition(Set->BladeBase);
			const FVector To = Blade.TransformPosition(Set->BladeTip);
			const float Power = bCharge ? FMath::Clamp(Combat->GetFrame()/M->EndFrame,0.f,1.f) : 0.f;
			const bool bBurn = Heat->ActiveLevel() || Heat->Cells();
			const FLinearColor Hue = bBurn ? FLinearColor(1.f,.096f,.002f) : FLinearColor(.12f,.51f,1.f);
			const float Fill = Heat->ActiveLevel() || bCharge ? 1.f : Heat->Cells()/3.f;
			for (int I=0; I<=14; ++I)
			{
				const float U = I/14.f;
				if (U>Fill && !Heat->Pulse()) break;
				const FVector P = FMath::Lerp(From,To,U);
				const float H = 5.f+Heat->Pulse()*13.f+Power*15.f;
				State.Light.Halo(P,DrawFX.Right*H,DrawFX.Up*H,Hue,.23f+.36f*Power);
				if (bBurn && GhostFeedback::Trails())
					DrawFX.Flame(P, FVector::UpVector*(11+13*Power)+DrawFX.Right*(4*FMath::Cos(I+State.Clock*10)),4.f, I+State.Clock*16.f,.63f);
			}
		}
	}
	FVector AxeEye = FVector::ZeroVector;
	const bool bAxe = Set->DisplayName == TEXT("AXE") && GhostFeedback::Attached();
	if (bAxe)
	{
		const auto* M = Set->Find(Combat->CurrentMove());
		const bool bCharge = M && M->Action == EGhostAction::Charge;
		const float Heat = bCharge ? FMath::Clamp((Combat->GetFrame()-M->StartFrame)/FMath::Max(1,M->EndFrame-M->StartFrame),0.f,1.f) :
			(M && !M->Hits.IsEmpty() && Combat->GetFrame()<M->Hits[0].Start ?
				(M->ID == TEXT("Axe.Breaker") ? 1.f : .39f) : 0.f);
		const FTransform Grip = Set->Grip * OwnerCharacter->GetMesh()->GetSocketTransform(TEXT("hand_r"));
		AxeEye = Grip.TransformPosition(FVector(12,0,91));
		DrawFX.AxeHead(Grip,State.Clock,Heat);
	}
	if (GhostFeedback::Ground())
	{
		for (const auto& Event : State.Fields) DrawFX.Field(Event);
		for (const auto& Event : State.Crowns) DrawFX.Crown(Event, bAxe ? &AxeEye : nullptr);
	}
	if (GhostFeedback::Trails())
	{
		DrawFX.Ribbon(State.Path);
		GhostWeaponVisuals::Updraft(DrawFX,*OwnerCharacter,Combat->CurrentMove(),State.Clock);
		for (const auto& Cut : State.Cuts) DrawFX.Slash(Cut);
		for (const auto& Ray : State.Rounds) DrawFX.Tracer(Ray);
	}
	DrawFX.Windup(State);
	for (const auto& Burst : State.Bursts)
	{
		if (Burst.bGround && GhostFeedback::Ground()) DrawFX.Shock(Burst);
		if (!Burst.bGround && GhostFeedback::Contact())
		{
			const int32 First = State.Light.V.Num();
			DrawFX.Impact(Burst);
			const float Gain = Burst.bBreak ? 11.f : Burst.bHeavy ? 4.f : 3.25f;
			State.Light.SparkGain(First,Burst.bCluster ? FMath::Min(Gain,5.f) : Gain);
		}
	}
	if (GhostFeedback::Ground()) for (const auto& Skid : State.Skids) DrawFX.Skid(Skid);
	State.Ink.Apply(Surface, 0, 3);
	State.Light.Apply(Surface, 1, 4);
	State.Glass.Apply(Surface, 2, 5);
	bHasGeometry = !State.Ink.Indices.IsEmpty() || !State.Light.Indices.IsEmpty() || !State.Glass.Indices.IsEmpty();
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
		const FLinearColor Rim = E.Weapon == EWeapon::Axe ? FLinearColor(.86f,.69f,.75f) : bCold ? FLinearColor(.87f,.99f,1.f) : FLinearColor(1.f,.094f,.012f);
		const float A = FMath::Square(1.f - E.Age/E.Life);
		if (bLimb)
		{
			const float T = E.Age/E.Life;
			const FVector P = (E.Base+E.Tip)*.5;
			if (!bJoin) continue;
			const FVector Drag = Path[I-1].Tip-E.Tip;
			const float Distance = float(Drag.Size());
			const FVector Side = ToEye.Cross(Drag).GetSafeNormal(UE_SMALL_NUMBER,Right);
			const float Radius = float(E.Tip.Z-E.Base.Z)*.57f;
			const int32 Steps = FMath::Clamp(FMath::CeilToInt(Distance/13.f),1,10);
			for (int32 J=0; J<=Steps; ++J)
			{
				const float U = J/float(Steps);
				const FVector At = P + Drag*U + FVector::UpVector*(11*T);
				const float Heat = 1.f-FMath::Lerp(E.Age,Path[I-1].Age,U)/E.Life;
				const FVector W = Side*(Radius*Heat*1.55);
				Light.Point(At-W,Glow,0);
				Light.Point(At,Glow,Heat*Heat*.41f);
				Light.Point(At+W,Glow,0);
				if (J) Light.Bridge(3);
			}
			// A line of tongues sampled by distance keeps fast kicks continuous at 30 Hz.
			for (int32 J=0; J<Steps; ++J)
			{
				const FVector At = P+Drag*(J/float(Steps));
				const FVector Flow = Drag.GetSafeNormal()*21+FVector::UpVector*(21+31*T);
				Flame(At,Flow,Radius*(1.f-T),E.Age*26+float(At.X+At.Y)*.065f,A*FMath::Min(.64f,Distance/(Steps*16.f)));
			}
			continue;
		}
		Ink.Point(FMath::Lerp(E.Base, E.Tip, .22), Base, 0);
		Ink.Point(FMath::Lerp(E.Base, E.Tip, .63), Base, A * (bCold ? .24f : .92f));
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
	const bool bAxe = Cut.Weapon == EWeapon::Axe;
	const float Age = Cut.Age/Cut.Life;
	const float Alpha = 1.f - FMath::SmoothStep(.26f, 1.f, Age);
	const float Head = FMath::Min(1.f, .29f + Age*2.35f);
	const float Tail = FMath::Max(0.f, Age*1.39f - .43f);
	const FLinearColor Tint = Hue(Cut.Weapon);
	const FLinearColor Shadow = bCold ? FLinearColor(.004f,.058f,.31f) : FLinearColor(.003f,0,0);
	const FLinearColor Body = bCold ? FLinearColor(.07f,.49f,.86f) : FLinearColor(.144f,0,.002f);
	const FLinearColor Rim = bAxe ? FLinearColor(.91f,.54f,.67f) : bCold ? FLinearColor(.71f,.96f,1.f) : FLinearColor(1.f,.09f,.008f);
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
		Ink.Point(P - Out*(Width*(bAxe ? .76f+.21f*Noise : .61f)), Shadow, A * (bCold ? .36f : .87f));
		Ink.Point(P - Out*(Width*(bAxe ? .24f+.10f*Noise : .32f)), bAxe ? Shadow : Body, A * (bAxe ? .98f : .74f));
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
	if (bAxe)
	{
		// Teeth trail the cutting edge. Each curl peels back from the same point on the swing.
		const FVector Normal = Cut.Forward.Cross(Cut.Side);
		for (int32 I=0; I<Count(19*Cut.Density); ++I)
		{
			const float Start = Rng.FRandRange(.09f,.99f);
			const float Reach = Cut.Width*Rng.FRandRange(.33f,1.26f);
			const float Lift = Rng.FRandRange(-.42f,.42f);
			const float Reveal = FMath::SmoothStep(Start-.07f,Start,Head)*(1.f-FMath::SmoothStep(Start-.15f,Start,Tail));
			if (Reveal <= 0.f) continue;
			const float Wide = FMath::Sin(Start*UE_PI)*Reach;
			for (int32 J=0; J<=7; ++J)
			{
				const float T = J/7.f;
				const FVector Out = Direction(Start-T*(.048f+.091f*Age));
				const FVector P = Cut.Origin+Out*(Radius(Start)-Wide*(.17f+T*T)) + Normal*(Lift*Wide*T);
				const FVector W = Out*(Wide*(1.f-T)*.13f);
				const float A = Alpha*Reveal*(1.f-T*T);
				Ink.Point(P-W,Shadow,.78f*A);
				Ink.Point(P,Shadow,A);
				Ink.Point(P+W,Tint,A*.73f);
				Light.Point(P+W*1.08,Tint,A*.48f);
				Light.Point(P+W*.62,Tint,0);
				if (J) { Ink.Bridge(3); Light.Bridge(2); }
			}
		}
	}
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
	const int32 Shards = Count((bBoss || Cut.Weapon == EWeapon::Axe ? 25.f : bCold ? 17.f : 10.f)*Cut.Density);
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
	if (State.Signal.Type != EGhostThreatType::Normal) Threat(State.Signal);
	if (State.Warning > 0.f)
	{
		const FVector D = State.BladeTip - State.BladeBase;
		const FVector Side = FVector::CrossProduct(ToEye, D).GetSafeNormal(UE_SMALL_NUMBER, Right);
		const float A = State.Warning*(State.bPhaseTwo ? .37f : .29f);
		const FLinearColor Red(.88f,.28f,.045f);
		Light.Star(State.BladeBase + D*.55, D*.56, Side*23, Red, A*.47f);
		Light.Star(State.BladeBase + D*.55, D*.47, Side*4, FLinearColor(1,.21f,.015f), A*.58f);
		const FVector Gleam = State.BladeBase + D*(.13 + .85*State.Warning);
		Light.Star(Gleam, Side*54, D*.06, Red, A*.72f);
		Light.Halo(Gleam, Right*32, Up*32, Red, A*.33f);
	}
	if (!GhostFeedback::Trails()) return;
	if (State.Pull > 0.f)
	{
		for (int32 I=0; I<Count(36); ++I)
		{
			const float T = FMath::Frac(State.Clock*2.1f+I*.7281f);
			const FVector D = FVector::ForwardVector.RotateAngleAxis(I*137.f+T*38.f,FVector::UpVector);
			const FVector P = State.PullAt + D*(143*(1-T)) + FVector::UpVector*(6+22*T);
			const float A = FMath::Sin(UE_PI*T)*State.Pull;
			Fragment(P, D*7, 1.6f, Hue(EWeapon::Katana), A, true);
			if (I%4 == 0) Ink.Star(P, Right*57, Up*17, FLinearColor(.2f,.54f,.81f), A*.26f);
		}
	}
	if (State.Heat.Strength > 0.f)
	{
		const auto& Heat = State.Heat;
		const float A = Heat.Strength*(1.f-FMath::SmoothStep(.02f,.24f,State.Clock-float(Heat.LastSample)));
		for (int32 I=0; I<5; ++I)
		{
			const float Angle = State.Clock*14.f + I*1.2566f;
			const FVector D = Right*FMath::Sin(Angle)+Up*FMath::Cos(Angle);
			Flame(Heat.Point+D*6, Heat.Drift+D*(13*A)+FVector::UpVector*(24*A), 9*A, Angle, .81f*A);
		}
		Light.Halo(Heat.Point, Right*(16*A), Up*(16*A), FLinearColor(1,.49f,.077f), A*.8f);
	}
	if (State.Charge <= 0.f) return;
	const FLinearColor Tint = Hue(EWeapon::Fist);
	const float Charge = State.Charge;
	Light.Halo(State.Fist, Right*27, Up*27, Tint, Charge*.38f);
	const int32 Puffs = Count(21);
	for (int32 I = 0; I < Puffs; ++I)
	{
		const float T = FMath::Frac(I*.618f + State.Clock*2.4f);
		const float Angle = UE_TWO_PI*(T*.56f + I*.376f);
		const FVector Radial = Right*FMath::Cos(Angle) + Up*FMath::Sin(Angle);
		const FVector P = State.Fist + Radial*(7.f + 56.f*(1.f-T));
		const FVector Motion = FVector::CrossProduct(ToEye, Radial)*6.f - Radial*3.f;
		Fragment(P, Motion, 2.7f, FLinearColor(.013f,0,0), FMath::Sin(T*UE_PI), false);
		Light.Star(P + Radial*2., Motion*1.4, Radial*1.5, Tint, Charge*(1.f - T));
	}
}
}
