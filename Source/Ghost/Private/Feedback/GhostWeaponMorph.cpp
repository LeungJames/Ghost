#include "Combat/GhostEquipmentComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/PlayerController.h"
#include "GhostSurfaceBatch.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

namespace GhostMorph
{
	enum class EGrip : uint8 { Katana, Fists, Staff, Blades, Axe };
	struct FGrip
	{
		EGrip Kind = EGrip::Katana;
		FVector Base = FVector::ZeroVector;
		FVector Tip[2] = {};
	};
	struct FState
	{
		FGrip Previous, First;
		double Start = 0.;
		bool bReleased = false, bHidden = false;
	};

	static FGrip Sample(AGhostCharacter& Hero, const UGhostMoveSetDataAsset& Set, bool bSword)
	{
		FGrip G;
		auto* Mesh = Hero.GetMesh();
		G.Base = Mesh->GetSocketLocation(TEXT("hand_r"));
		if (bSword && Hero.GetSword())
		{
			const auto& T = Hero.GetSword()->GetComponentTransform();
			G.Base = T.TransformPosition(Set.BladeBase);
			G.Tip[0] = G.Tip[1] = T.TransformPosition(Set.BladeTip);
		}
		else if (const auto* Orbit = Hero.FindComponentByClass<UGhostOrbitBladeComponent>(); Set.OrbitProfile && Orbit)
		{
			G.Kind = EGrip::Blades;
			for (int32 I=0; I<2; ++I) G.Tip[I] = Orbit->Anchor(I);
		}
		else if (Set.DisplayName == TEXT("AXE"))
		{
			G.Kind = EGrip::Axe;
			const FTransform Grip = Set.Grip * Mesh->GetSocketTransform(TEXT("hand_r"));
			G.Base = Grip.TransformPosition(FVector(0,0,-32));
			G.Tip[0] = Grip.TransformPosition(Set.BladeTip);
			G.Tip[1] = Grip.TransformPosition(Set.BladeBase);
		}
		else if (Set.GroundLight == TEXT("Fist.JabL"))
		{
			G.Kind = EGrip::Fists;
			G.Tip[0] = Mesh->GetSocketLocation(TEXT("hand_l"));
			G.Tip[1] = G.Base;
		}
		else
		{
			G.Kind = EGrip::Staff;
			FVector End = G.Base;
			if (!Set.Parts.IsEmpty() && Set.Parts[0].Mesh)
			{
				const auto& Staff = Set.Parts[0];
				const FVector Tip(0,0,Staff.Mesh->GetBoundingBox().Max.Z*.95);
				End = Mesh->GetSocketTransform(Staff.Bone).TransformPosition(Staff.Offset.TransformPosition(Tip));
			}
			G.Tip[0] = G.Tip[1] = End;
		}
		return G;
	}

	static FLinearColor Color(EGrip Kind)
	{
		if (Kind == EGrip::Axe) return FLinearColor(1,.004f,.03f);
		return Kind == EGrip::Fists ? FLinearColor(1.f,.149f,.008f) : Kind == EGrip::Katana
			? FLinearColor(.18f,.69f,1.f) : FLinearColor(.51f,.15f,.94f);
	}

	static void Flow(GhostSlash::FBatch& Ink, GhostSlash::FBatch& Glow, const FGrip& To,
		FVector Feet, FVector Right, FVector Back, FVector Eye, float T, float Alpha)
	{
		const bool bFire = To.Kind == EGrip::Fists;
		const bool bIce = To.Kind == EGrip::Katana;
		const FLinearColor Hue = Color(To.Kind);
		const FLinearColor Shadow = bFire ? FLinearColor(.31f,.025f,.001f) : Hue*(bIce ? .26f : .046f);
		const int32 Count = bIce ? 4 : 6+FMath::RoundToInt(6*GhostFeedback::ParticleScale());
		for (int32 I=0; I<Count; ++I)
		{
			const float S = I%2 ? 1.f : -1.f;
			const float Phase = I*3.83f;
			const float Head = FMath::Clamp((bFire ? .38f : .21f)+T*1.82f-(I%4)*.061f,0.f,1.f);
			const float Tail = FMath::Clamp((T-.24f)*1.43f,0.f,1.f);
			if (Head <= Tail) continue;
			const FVector End = bIce ? To.Base : To.Tip[I%2];
			FVector Previous = Feet;
			struct FTongue { FVector P, Tip, Span; float Bend, Fade; };
			TArray<FTongue,TInlineAllocator<8>> Flames;
			for (int32 J=0; J<=21; ++J)
			{
				const float U = J/21.f;
				const float F = FMath::Lerp(Tail,Head,U);
				// A rising half-turn on each side passes behind and then in
				// front of the waist. The final third splits at the live grip.
				const float Radius = (41.f+I*1.7f) + 9.f*FMath::Sin(Phase+F*8.f-T*12.f);
				const float Angle = .31f+F*3.13f+.31f*FMath::Sin(Phase+11.f*F-T*9.f);
				const FVector D = Back*FMath::Cos(Angle) + Right*(S*FMath::Sin(Angle));
				const FVector Arc = Feet + D*Radius + FVector::UpVector*(7.f+F*137.f+8.f*FMath::Sin(F*11.f+Phase-T*7.f));
				const FVector P = FMath::Lerp(Arc,End,FMath::SmoothStep(.48f,1.f,F));
				const FVector Normal = (P-Previous).Cross(Eye).GetSafeNormal(UE_SMALL_NUMBER,Right);
				Previous = P;
				const float Wave = .72f+.28f*FMath::Sin(Phase+17.f*F-T*22.f);
				const float Edge = FMath::Sin(UE_PI*U);
				const float W = ((I%3 == 0) ? 13.f : 6.f)*Wave*Edge;
				const float A = FMath::Max(0.f,Edge)*Alpha;
				Ink.Point(P-Normal*W*1.6,Shadow,0);
				Ink.Point(P,Shadow,A*.93f);
				Ink.Point(P+Normal*W,Hue,0);
				if (J) Ink.Bridge(3);
				const float Bright = bFire ? .72f : bIce ? .36f : .29f;
				Glow.Point(P-Normal*W*.63,Hue,0);
				Glow.Point(P,Hue,A*Bright);
				Glow.Point(P+Normal*W*.41,Hue,0);
				if (J) Glow.Bridge(3);
				// Break up the hot surface into flickering tips along the
				// travelling streams, with a few wisps left in their wake.
				if (bFire && J%3 == I%3)
				{
					const float Curl = Phase+J*2.1f-T*22.f;
					const float Length = (16.f+14.f*Wave+10.f*FMath::Sin(Curl))*(1.f-.35f*F);
					const FVector Tip = FVector::UpVector*Length + D*FMath::Sin(Curl)*12.;
					const FVector Span = Right*(2.f+.73f*W) + Back*(2.6f*FMath::Cos(Curl));
					const FVector P0 = P + D*W*FMath::Cos(Curl);
					Flames.Add({P0,Tip,Span,5.f*FMath::Sin(Curl),A});
				}
			}
			for (const auto& Flame : Flames)
			{
				Glow.Star(Flame.P+Flame.Tip*.36,Flame.Tip*.62,Flame.Span,FLinearColor(1,.32f,.03f),Flame.Fade*.39f);
				Glow.Star(Flame.P+Flame.Tip*.84,Flame.Tip*.46+Right*Flame.Bend,Flame.Span*.37,Hue,Flame.Fade*.23f);
			}
		}
	}
}

void UGhostEquipmentComponent::SaveOldGrip()
{
	if (!Morph) Morph = MakeShared<GhostMorph::FState>();
	Morph->Previous = GhostMorph::Sample(*CastChecked<AGhostCharacter>(GetOwner()),*Displayed,Displayed == Primary);
}

void UGhostEquipmentComponent::Reveal()
{
	using namespace GhostMorph;
	auto* Hero = CastChecked<AGhostCharacter>(GetOwner());
	Morph->Start = GetWorld()->GetAudioTimeSeconds();
	// A manual cycle can arrive during the few frames in which the party
	// displays its entrance snapshot instead of the pawn's actual grip.
	Morph->bHidden = Hero->GetMesh()->bHiddenInGame;
	if (Morph->bHidden)
	{
		SetComponentTickEnabled(true);
		return;
	}
	Morph->First = Sample(*Hero,*Displayed,Displayed == Primary);
	Morph->bReleased = false;
	const auto Kind = Morph->First.Kind;
	const FVector Center = (Morph->First.Tip[0]+Morph->First.Tip[1])*.5;
	if (auto* Camera = Hero->FindComponentByClass<UGhostCombatFeedbackComponent>())
		Camera->Transition(Center,false);
	GhostFeedback::Sound(Hero,Kind == EGrip::Fists || Kind == EGrip::Axe ? TEXT("MorphFire") : Kind == EGrip::Katana
		? TEXT("MorphIce") : TEXT("MorphVoid"),Center,.55f,Kind == EGrip::Blades ? 1.11f : 1.f);
	if (!FApp::CanEverRender())
	{
		StopMorph();
		return;
	}
	if (!MorphSurface)
	{
		MorphSurface = NewObject<UProceduralMeshComponent>(Hero,NAME_None,RF_Transient);
		MorphSurface->SetCastShadow(false);
		MorphSurface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		MorphSurface->SetGenerateOverlapEvents(false);
		MorphSurface->SetCanEverAffectNavigation(false);
		MorphSurface->SetTranslucentSortPriority(3);
		MorphSurface->RegisterComponent();
	}
	MorphSurface->SetMaterial(0,Primary->Style.Slash);
	MorphSurface->SetMaterial(1,Primary->Style.Glow);
	DrawMorph(0.f);
	SetComponentTickEnabled(true);
}

void UGhostEquipmentComponent::DrawMorph(float Age)
{
	using namespace GhostMorph;
	auto* Hero = CastChecked<AGhostCharacter>(GetOwner());
	const auto* Combat = Hero->FindComponentByClass<UGhostCombatComponent>();
	const auto* PC = Cast<APlayerController>(Hero->GetController());
	const FQuat View = PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation().Quaternion() : Hero->GetActorQuat();
	const FVector Back = View.GetForwardVector().GetSafeNormal2D(UE_SMALL_NUMBER,Hero->GetActorForwardVector());
	const FVector Right = FVector::UpVector.Cross(Back);
	const FVector Up = View.GetUpVector();
	const FVector Center = Hero->GetActorLocation();
	const FVector Feet = Center - FVector::UpVector*Hero->GetSimpleCollisionHalfHeight();
	const FGrip Live = Sample(*Hero,*Displayed,Displayed == Primary);
	const bool bFists = Live.Kind == EGrip::Fists, bIce = Live.Kind == EGrip::Katana;
	const FLinearColor Hue = Color(Live.Kind);
	const float Hold = (bFists ? 6.f : 3.5f)/60.f;
	// Hold only the visual anchors of the new weapon. A follow-up attack
	// immediately hands the streams back to the actual animation.
	if (Combat && !Combat->CurrentMove().IsNone()) Morph->bReleased = true;
	const FGrip& At = !Morph->bReleased && Age < Hold ? Morph->First : Live;
	const float T = Age/.46f;
	const float Fade = 1.f-FMath::SmoothStep(.42f,1.f,T);
	const float Flash = 1.f-FMath::SmoothStep(Hold*.42f,Hold+.061f,Age);
	const FVector Target = (Live.Tip[0]+Live.Tip[1])*.5;
	if (GhostFeedback::Lights() && Fade > .001f)
	{
		if (!MorphLight)
		{
			MorphLight = NewObject<UPointLightComponent>(Hero,NAME_None,RF_Transient);
			MorphLight->SetMobility(EComponentMobility::Movable);
			MorphLight->SetCastShadows(false);
			MorphLight->SetAttenuationRadius(186.f);
			MorphLight->SetIntensityUnits(ELightUnits::Candelas);
			MorphLight->RegisterComponent();
		}
		MorphLight->SetLightColor(Hue);
		MorphLight->SetWorldLocation(Target + FVector::UpVector*12.);
		MorphLight->SetIntensity((2.2f*Fade+9.f*Flash)*(GhostFeedback::Full() ? 1.f : .52f));
		MorphLight->SetVisibility(true);
	}
	else if (MorphLight) MorphLight->SetVisibility(false);
	GhostSlash::FBatch Ink, Glow;
	if (GhostFeedback::Trails())
	{
		Flow(Ink,Glow,At,Feet,Right,Back,View.GetForwardVector(),T,Fade);
		if (bIce || Live.Kind == EGrip::Axe)
		{
			const FVector Blade = Live.Tip[0]-Live.Base;
			const FVector Side = View.GetForwardVector().Cross(Blade).GetSafeNormal(UE_SMALL_NUMBER,Right);
			const float Reach = FMath::Clamp(.04f+Age*5.6f,0.f,1.f);
			Glow.Star(Live.Base+Blade*(Reach*.5f),Blade*(Reach*.57f),Side*5,Hue,Fade);
			Glow.Star(Live.Base+Blade*Reach,Side*15,Blade*.035,FLinearColor::White,Fade);
		}
		FRandomStream Rng(391);
		const auto& Old = Morph->Previous;
		const float Scale = GhostFeedback::ParticleScale();
		for (int32 I=0; I<FMath::RoundToInt(180.f*Scale); ++I)
		{
			const float Phase = Rng.FRand()*UE_TWO_PI;
			const float U = FMath::Clamp(T*1.57f - Rng.FRandRange(0.f,.57f),0.f,1.f);
			const FVector Axis = Right*FMath::Cos(Phase)+Back*FMath::Sin(Phase);
			const FVector Scatter = Rng.VRand();
			const float Size = Rng.FRandRange(.67f,2.36f);
			const bool bShed = I%3 == 0;
			FVector P;
			FLinearColor Tint;
			if (bShed)
			{
				const FVector From = FMath::Lerp(Old.Base,Old.Tip[I%2],Rng.FRand());
				P = From + Scatter*(U*41) - FVector::UpVector*(U*U*42);
				Tint = Color(Old.Kind);
			}
			else
			{
				const FVector From = Feet + Axis * Rng.FRandRange(50.f,117.f) + FVector::UpVector*Rng.FRandRange(6.f,118.f);
				P = FMath::Lerp(From,At.Tip[I%2],FMath::SmoothStep(0.f,1.f,U)) + Scatter*(17*FMath::Sin(U*UE_PI));
				Tint = Hue;
			}
			const FVector Tip = (Right*FMath::Cos(Phase+T*8)+Up*FMath::Sin(Phase+T*8))*Size;
			auto& Layer = I%4 ? Glow : Ink;
			const int32 A = Layer.V.Num();
			const float Alpha = Fade*(1.f-U)*(bShed ? 1.f : FMath::Min(1.f,U*5));
			Layer.Point(P+Tip*1.9,Tint,Alpha);
			Layer.Point(P-Tip,Tint*.29f,Alpha*.53f);
			Layer.Point(P+Up*Size+Right*(Size*.53f),I%4 ? FLinearColor::White : FLinearColor::Black,Alpha);
			Layer.Indices.Append({A,A+1,A+2});
		}
	}
	if (GhostFeedback::Contact())
	{
		const int32 Count = bFists || Live.Kind == EGrip::Blades ? 2 : 1;
		for (int32 I=0; I<Count; ++I)
		{
			const FVector P = (bIce ? Live.Base : Live.Tip[I])-View.GetForwardVector()*4.;
			Glow.Star(P,Right*(32*Flash+9),Up*3.1,FLinearColor::White,Flash);
			Glow.Star(P,Up*(18*Flash+7),Right*2,Hue,Flash);
			if (bFists)
				for (int32 J=0; J<7; ++J)
				{
					const float A = Age*24.f + J*1.4f;
					const FVector Flame = Up*(13+6*FMath::Cos(A))+Right*(8*FMath::Sin(A));
					Glow.Star(P+Flame*.7,Flame,Right*5,Hue,Fade*.51f);
				}
		}
	}
	Ink.Apply(MorphSurface,0);
	Glow.Apply(MorphSurface,1);
}

void UGhostEquipmentComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	const auto* Hero = CastChecked<AGhostCharacter>(GetOwner());
	const auto* HP = Hero->FindComponentByClass<UGhostHealthComponent>();
	const float Age = Morph ? float(GetWorld()->GetAudioTimeSeconds()-Morph->Start) : -1.f;
	if (Age < 0.f || Age >= .46f || !Displayed || !Primary || !Hero->IsLocallyControlled() ||
		(HP && HP->IsDead()) || UGhostExecutionComponent::Occupied(Hero)) StopMorph();
	else if (Morph->bHidden)
	{
		if (!Hero->GetMesh()->bHiddenInGame) Reveal();
	}
	else DrawMorph(Age);
}

void UGhostEquipmentComponent::StopMorph()
{
	SetComponentTickEnabled(false);
	if (IsValid(MorphSurface)) MorphSurface->ClearAllMeshSections();
	if (IsValid(MorphLight)) MorphLight->SetVisibility(false);
}

void UGhostEquipmentComponent::EndPlay(EEndPlayReason::Type Reason)
{
	StopMorph();
	Super::EndPlay(Reason);
}
