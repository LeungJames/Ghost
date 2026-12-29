#include "GhostExecutionWeapons.h"

#include "Animation/AnimSequence.h"
#include "BonePose.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"
#include "GhostBriarGarden.h"
#include "Misc/MemStack.h"
#include "MotionWarpingComponent.h"

namespace GhostJudgment
{
using W = EGhostExecutionWeapon;
static const FLinearColor Jade(.03f,.95f,.36f);
static const FLinearColor Pollen(1.f,.76f,.14f);
static const FLinearColor Mint(.76f,1.f,.89f);
static const FVector Vertical = FVector::UpVector;

const UGhostMoveSetDataAsset* VisibleWeapon(const ACharacter& Hero)
{
	const auto* Gear = Hero.FindComponentByClass<UGhostEquipmentComponent>();
	return Gear ? Gear->PresentedSet() : nullptr;
}

const FGhostHitWindow* Barrel(const ACharacter& Hero, bool bLeft)
{
	const auto* Set = VisibleWeapon(Hero);
	const auto* Dual = Set ? Set->Find(TEXT("Gun.Ground.Dual")) : nullptr;
	const FName Hand = bLeft ? TEXT("hand_l") : TEXT("hand_r");
	return Dual ? Dual->Hits.FindByPredicate([Hand](const auto& H)
		{ return H.Shape == EGhostHitShape::Shot && H.Bone == Hand; }) : nullptr;
}

FLinearColor WeaponTint(EGhostExecutionWeapon Weapon)
{
	using E = EGhostWeaponFeel;
	switch (Weapon)
	{
	case W::Axe: return GhostWeaponVisuals::Hue(E::Axe);
	case W::Fist: return GhostWeaponVisuals::Hue(E::Fist);
	case W::Guns: return GhostWeaponVisuals::Hue(E::Gun);
	case W::Briar: return Jade;
	case W::Orbit: return FLinearColor(.72f,.37f,1.f);
	case W::Staff: return FLinearColor(.91f,.19f,1.f);
	default: return FLinearColor(.038f,.53f,1.f);
	}
}

// The natural orbit is the start and end pose. A return stroke never travels
// through the live hit sampler, even if the weapon had a planted anchor.
void PoseBlades(ACharacter& Hero, const FGhostExecutionScene& Shot, float Frame, FVector Contact)
{
	auto* Blades = Hero.FindComponentByClass<UGhostOrbitBladeComponent>();
	if (!Blades) return;
	const FVector F = Hero.GetActorForwardVector(), R = Hero.GetActorRightVector();
	const float First = Shot.Beats.IsValidIndex(0) ? float(Shot.Beats[0]) : Shot.KillFrame*.36f;
	const float Second = Shot.Beats.IsValidIndex(1) ? float(Shot.Beats[1]) : First;
	const float Kill = float(Shot.KillFrame);
	const float Arrive = FMath::SmoothStep(0.f,First,Frame);
	const float Close = FMath::SmoothStep(Second,Kill,Frame);
	const float Back = FMath::SmoothStep(Kill,float(Shot.LastFrame)-1.f,Frame);
	const float Weight = Arrive*(1.f-Back);
	FTransform Pair[2];
	for (int32 I=0; I<2; ++I)
	{
		const float Sign = I ? 1.f : -1.f;
		FVector P;
		if (Shot.bComplex)
		{
			// First blade lifts from underneath. Its partner cuts across on
			// the next beat and ends up below the suspended victim.
			const float Cut = FMath::SmoothStep(First,Second,Frame);
			const float Split = FMath::SmoothStep(First,Second+4.f,Frame);
			const FVector Lift = Vertical*(-87.f*(1.f-Arrive) + 82.f*Split) - R*(41.f*FMath::Sin(Cut*UE_PI));
			const FVector Cross = R*(125.f*(1.f-Cut) - 43.f*FMath::Sin(Close*UE_PI)) - Vertical*(85.f*FMath::Sin(Close*UE_PI));
			P = Contact + (I ? Cross : Lift)*(1.f-Close) + F*(Sign*7);
			P += Vertical*(Sign*48*Back);
		}
		else
		{
			const float Spread = 48.f*(1.f-Close) + 65.f*FMath::Sin(Close*UE_PI);
			P = Contact + F*(42.f*FMath::Sin(Close*UE_PI)) + (R*Spread+Vertical*(18.f*(1.f-Close)))*Sign;
		}
		P -= R*(Sign*137.f*FMath::Sin(Back*UE_PI));
		const float Roll = Shot.bComplex ? 75.f*Close : 28.f;
		const FRotator Rotation(Sign*22.f,F.Rotation().Yaw + Sign*(80.f+Frame*17.f),Sign*Roll);
		Pair[I] = FTransform(Rotation,P);
	}
	Blades->PoseExecution(Pair[0],Pair[1],Weight,Frame>=Second);
}

// The montage is positioned in PrePhysics, before this frame's mesh evaluation.
// Sample the shot key itself so the muzzle flash stays at the firing position
// during recovery, particularly when alternating hands on the spinning shot.
static FVector Muzzle(const USkeletalMeshComponent& Mesh, const FGhostExecutionTrack& Track, int32 Beat,
	const FGhostHitWindow& Shot)
{
	const auto* S = Track.Segment(Beat);
	auto* Asset = Mesh.GetSkeletalMeshAsset();
	const int32 Id = Asset ? Asset->GetRefSkeleton().FindBoneIndex(Shot.Bone) : INDEX_NONE;
	if (Id == INDEX_NONE || !S || !S->Clip || !S->Clip->GetSkeleton() || S->End<=S->Begin)
		return Mesh.GetSocketTransform(Shot.Bone).TransformPosition(Shot.OriginOffset);
	FMemMark Mark(FMemStack::Get());
	TArray<FBoneIndexType> Chain{static_cast<FBoneIndexType>(Id)};
	Asset->GetRefSkeleton().EnsureParentsExistAndSort(Chain);
	const FBoneContainer Bones(Chain, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Asset);
	const auto Hand = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Id));
	const float Key = FMath::Lerp(float(S->FirstKey),float(S->LastKey),float(Beat-S->Begin)/(S->End-S->Begin));
	FCSPose<FCompactPose> Pose;
	UMotionWarpingUtilities::ExtractComponentSpacePose(S->Clip.Get(),Bones,Key/float(S->Clip->GetSamplingFrameRate().AsDecimal()),false,Pose);
	return (Pose.GetComponentSpaceTransform(Hand)*Mesh.GetComponentTransform()).TransformPosition(Shot.OriginOffset);
}

void FWeaponView::Rounds() const
{
	if (!GhostFeedback::Trails()) return;
	for (int32 I=0; I<=Shot.Beats.Num(); ++I)
	{
		const bool bFinal = I==Shot.Beats.Num(), bVolley = bFinal && !Shot.bComplex;
		const int32 Beat = bFinal ? Shot.KillFrame : Shot.Beats[I];
		GhostWeaponVisuals::FRound Ray;
		Ray.Age = (Frame-Beat)/(30.f*Shot.PlayRate);
		if (Ray.Age<0.f || Ray.Age>=Ray.Life) continue;
		for (int32 Hand=0; Hand<2; ++Hand)
		{
			if (!bVolley && Hand!=(I%2)) continue;
			const auto* BarrelSpec = Barrel(Hero,Hand!=0);
			if (!BarrelSpec) continue;
			Ray.bVolley = bVolley;
			Ray.Seed = Beat*2+Hand;
			Ray.Start = Muzzle(*Hero.GetMesh(),Shot.Hero,Beat,*BarrelSpec);
			Ray.End = bFinal ? KillPoint : Chest + Hero.GetActorRightVector()*(Hand ? -11. : 11.);
			View.Tracer(Ray);
		}
	}
}

void FWeaponView::Pulse(FVector Where, float Age, float Size, FLinearColor Hue) const
{
	if (!GhostFeedback::Contact() || Age<0.f || Age>5.f) return;
	const float A = 1.f-Age*.2f;
	View.Light.Halo(Where,View.Right*Size,View.Up*Size,Hue,A*A*.48f);
	View.Light.Star(Where,View.Right*(Size*1.25f),View.Up*(Size*.11f),Mint,A*A*.9f);
	View.Light.Ring(Where,View.Right,View.Up,Size*(1.16f-A),Size*.14f,Hue,Mint,A*.54f);
}

static void Thorn(const GhostWeaponVisuals::FView& V, FVector Base, FVector Tip, float Width, float Alpha)
{
	if (Alpha<=0.f || Tip.Equals(Base,.01)) return;
	const FVector Side = V.ToEye.Cross(Tip-Base).GetSafeNormal()*Width;
	const FVector Bend = FMath::Lerp(Base,Tip,.36f)-Side*.9f;
	const FVector Path[] = {Base,Bend,Tip};
	for (int32 I=0; I<3; ++I)
	{
		const FVector P = Path[I], Span = I==2 ? FVector::ZeroVector : Side;
		V.Ink.Point(P-Span,FLinearColor(.005f,.048f,.04f),Alpha);
		V.Ink.Point(P,Jade,Alpha);
		V.Ink.Point(P+Span,FLinearColor(.006f,.17f,.087f),Alpha);
		if (I) V.Ink.Bridge(3);
	}
	V.Light.Star((Tip+Bend)*.5,(Tip-Bend)*.6,Side*.39,Pollen,Alpha*.68f);
}

void FWeaponView::Vines() const
{
	const float K = Frame-Shot.KillFrame;
	const float Bind = FMath::SmoothStep(-8.f,0.f,K);
	const float Alpha = 1.f-FMath::SmoothStep(0.f,6.f,K);
	const FVector R = Hero.GetActorRightVector();
	for (int32 I=0; I<2 && Shot.Beats.IsValidIndex(I); ++I)
	{
		const float Age = Frame-Shot.Beats[I];
		if (Age < -6.f || Alpha<=0.f) continue;
		const float Sign = I ? -1.f : 1.f;
		const FVector Base = Floor+R*(Sign*46.f);
		const FVector Palm = Hero.GetMesh()->GetSocketLocation(I ? TEXT("hand_l") : TEXT("hand_r"));
		const float Fly = FMath::SmoothStep(-6.f,0.f,Age);
		if (GhostFeedback::Trails() && Age<=0.f)
		{
			const FVector Seed = FMath::Lerp(Palm,Base,Fly)+Vertical*(44.f*FMath::Sin(Fly*UE_PI));
			View.Light.Halo(Seed,View.Right*25,View.Up*25,Jade,.78f);
			View.Light.Star(Seed,View.Right*11,View.Up*11,Pollen,1.f);
		}
		if (Age<0.f) continue;
		if (GhostFeedback::Ground()) View.Light.Ring(Base,R,Hero.GetActorForwardVector(),28.f,5.f,Jade,Pollen,Alpha*.71f);
		if (!GhostFeedback::Attached()) continue;
		const float Reach = FMath::SmoothStep(0.f,7.f,Age);
		const FVector End = K<0 ? Chest : KillPoint;
		FVector Nodes[5], Tips[5];
		for (int32 J=0; J<=30; ++J)
		{
			const float T = J*Reach/30.f;
			const FVector Curl = R.RotateAngleAxis(Sign*T*380.f,Vertical);
			const FVector P = FMath::Lerp(Base,End,T)+Curl*(Sign*FMath::Sin(T*UE_PI)*41.f*(1.f-Bind*.58f));
			const FVector Span = View.Right.RotateAngleAxis(Sign*T*46.f,View.ToEye)*4.8;
			View.Ink.Point(P-Span,FLinearColor(.01f,.045f,.02f),Alpha);
			View.Ink.Point(P,Jade,Alpha);
			View.Ink.Point(P+Span,FLinearColor(.02f,.24f,.08f),Alpha);
			if (J) View.Ink.Bridge(3);
			if (J%6==3)
			{
				Nodes[J/6] = P;
				Tips[J/6] = P+(Curl*Sign+Vertical)*12;
			}
			if (J==30) View.Light.Halo(P,View.Right*14,View.Up*14,Pollen,Alpha*.64f);
		}
		// Insert the spikes after the strip so each bridge joins adjacent vine rows.
		for (int32 J=0; J<5; ++J) Thorn(View,Nodes[J],Tips[J],4.f,Alpha*Reach);
	}
	if (K>=0 && GhostFeedback::Contact())
	{
		const GhostBriarVisuals::FGarden Garden{View.Ink,View.Light,View.ToEye,View.Right,View.Up,View.Scale,GhostFeedback::Full()};
		Garden.Flower(Floor-Hero.GetActorForwardVector()*19,73.f,1.3f*K/FMath::Max(1,Shot.LastFrame-Shot.KillFrame));
	}
}

void FWeaponView::Thorns() const
{
	const FVector R = Hero.GetActorRightVector(), F = Hero.GetActorForwardVector();
	for (int32 I=0; I<Shot.Beats.Num(); ++I)
	{
		const float Age = Frame-Shot.Beats[I];
		if (!GhostFeedback::Trails() || Age < -6.f || Age>3.f) continue;
		const FVector Axis = R.RotateAngleAxis(-69.+I*45.,Vertical);
		const float T = FMath::SmoothStep(-6.f,0.f,Age);
		for (int32 J=-1; J<=1; ++J)
		{
			const FVector Dir = (Vertical*1.8+Axis*(I%2 ? -.9 : .9)+F*(J*.21)).GetSafeNormal();
			const FVector Tip = Chest+R*(J*21.)+Dir*((1.f-T)*175.-16.);
			Thorn(View,Tip+Dir*(J ? 51 : 82),Tip,8.f,1.f-FMath::SmoothStep(0.f,3.f,Age));
		}
	}
	const float K = Frame-Shot.KillFrame;
	if (K < -3.f || !GhostFeedback::Ground()) return;
	const float T = FMath::SmoothStep(-3.f,1.f,K);
	const float Fade = 1.f-FMath::SmoothStep(3.f,11.f,K);
	for (int32 I=0; I<9; ++I)
	{
		const FVector D = R.RotateAngleAxis(40.*I,Vertical);
		const FVector Base = Floor+D*39.f;
		Thorn(View,Base,Base+(Vertical*(111.+I%3*29)-D*26)*T,13.f,Fade);
	}
}

void FWeaponView::Draw() const
{
	if (Shot.Weapon==W::Legacy) return;
	const FLinearColor Hue = WeaponTint(Shot.Weapon);
	const float K = Frame-Shot.KillFrame;
	if (Shot.Weapon==W::Guns) Rounds();
	if (Shot.Weapon==W::Briar)
	{
		if (Shot.bComplex) Thorns();
		else Vines();
	}
	for (int32 I=0; I<Shot.Beats.Num(); ++I)
	{
		const float Age = Frame-Shot.Beats[I];
		if (Age<0.f || Age>5.f) continue;
		const bool bSeed = Shot.Weapon==W::Briar && !Shot.bComplex;
		const FVector Offset = Hero.GetActorRightVector()*(I%2 ? -1. : 1.);
		FVector At = bSeed ? Floor+Offset*46 : Chest+Offset*9;
		if (Shot.Weapon==W::Fist)
		{
			if (Shot.bComplex && I>=2)
				At = FMath::Lerp(Chest,Victim.GetMesh()->GetSocketLocation(TEXT("head")),.6f)+Offset*5;
			if (Shot.bComplex && I==1 && GhostFeedback::Ground())
				View.Light.Ring(FVector(Chest.X,Chest.Y,Floor.Z),Hero.GetActorRightVector(),Hero.GetActorForwardVector(),
					28.f+Age*16.f,13.f,Hue,Mint,.6f*(1.f-Age*.2f));
			if (!Shot.bComplex && I==1)
				At = Victim.GetMesh()->GetSocketLocation(TEXT("spine_02"));
		}
		Pulse(At,Age,bSeed ? 26.f : 39.f,Hue);
	}
	if (Shot.Weapon==W::Fist && GhostFeedback::Trails())
	{
		for (FName Hand : {FName(TEXT("hand_l")),FName(TEXT("hand_r"))})
		{
			const FVector P = Hero.GetMesh()->GetSocketLocation(Hand);
			const float A = (.18f+.4f*FMath::SmoothStep(-7.f,0.f,K))*(1.f-FMath::SmoothStep(0.f,7.f,K));
			View.Light.Halo(P,View.Right*21,View.Up*21,Hue,A);
		}
	}
	// The direct chop passes the chest one frame before the blade reaches
	// the floor. The airborne follow-up hits the floor on the lethal frame.
	const float GroundAge = K-(Shot.Weapon==W::Axe && !Shot.bComplex ? 1.f : 0.f);
	if (!GhostFeedback::Ground() || GroundAge<0.f || GroundAge>11.f) return;
	const bool bFist = Shot.Weapon==W::Fist && Shot.bComplex;
	if (Shot.Weapon==W::Axe || bFist || (Shot.Weapon==W::Staff && !Shot.bComplex))
	{
		const float T = GroundAge/11.f;
		const FVector At = bFist || Shot.Weapon==W::Axe ? FVector(KillPoint.X,KillPoint.Y,Floor.Z) : Floor;
		View.Light.Ring(At,Hero.GetActorRightVector(),Hero.GetActorForwardVector(),
			(16.f+(bFist ? 87.f : 158.f)*FMath::Sqrt(T)),16.f*(1.f-T),Hue,Mint,(1.f-T)*.84f);
	}
}
}
