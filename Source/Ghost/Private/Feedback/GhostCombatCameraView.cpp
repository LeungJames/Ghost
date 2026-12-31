#include "GhostCombatCameraModifier.h"
#include "Combat/GhostExecutionComponent.h"

#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Scene.h"
#include "Combat/GhostApproachComponent.h"
#include "Training/GhostGymGameMode.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GhostCombatView
{
	static TAutoConsoleVariable<int32> Close(TEXT("Ghost.Feedback.Close"),1,TEXT("Enable near shoulder framing"));
	static float Pulse(float T, float Peak)
	{
		const float Phase = T < Peak ? T / Peak : (1.f-T)/(1.f-Peak);
		return FMath::SmoothStep(0.f,1.f,Phase);
	}

	// Work from the view being composed, rather than projecting through last
	// frame's camera cache. FOV is horizontal on the combat camera.
	static FVector2D Project(const FMinimalViewInfo& View, float Aspect, const FVector& Point)
	{
		const FVector V = View.Rotation.UnrotateVector(Point - View.Location);
		if (V.X < 1.) return FVector2D(-1., -1.);
		const double Half = V.X * FMath::Tan(FMath::DegreesToRadians(View.FOV * .5f));
		return FVector2D(.5 + .5*V.Y/Half, .5 - .5*V.Z*Aspect/Half);
	}

	static float Margin(const FMinimalViewInfo& View, float Aspect, const AActor& Actor)
	{
		float Safe = 1.f;
		auto Check = [&](FVector At, float Limit)
		{
			const FVector2D UV = Project(View, Aspect, At);
			const float D = FMath::Max(FMath::Abs(UV.X-.5), FMath::Abs(UV.Y-.5));
			Safe = FMath::Min(Safe,1.f-FMath::SmoothStep(Limit-.13f,Limit,D));
		};
		const FVector P = Actor.GetActorLocation();
		const FVector Extent = FVector::UpVector * Actor.GetSimpleCollisionHalfHeight();
		Check(P+Extent,.5f);
		Check(P+Extent*.32,.49f);
		Check(P-Extent,Actor.IsA<AGhostCharacter>() ? .59f : .50f);
		if (const auto* Enemy = Cast<AGhostBossCharacter>(&Actor))
		{
			const auto* Weapon = Enemy->Combat->CurrentSet();
			if (Weapon && !Enemy->Combat->CurrentMove().IsNone())
			{
				const auto Grip = Weapon->Grip * Enemy->GetMesh()->GetSocketTransform(TEXT("hand_r"));
				Check(Grip.TransformPosition(Weapon->BladeTip),.53f);
			}
		}
		return Safe;
	}
}

void UGhostCombatCameraModifier::UpdateFraming(double Now, float BossVisibility)
{
	FOffset Target;
	float TargetDim = 0.f;
	const auto* Set = Combat->CurrentSet();
	const auto* Move = Set && !Combat->CurrentMove().IsNone() ? Set->Find(Combat->CurrentMove()) : nullptr;
	if (Move)
	{
		const float Frame = Combat->GetFrame();
		const float End = Move->Hits.IsEmpty() ? Move->EndFrame : Move->Hits[0].Start;
		const float Progress = FMath::Clamp((Frame-Move->StartFrame)/FMath::Max(1.f,End-Move->StartFrame),0.f,1.f);
		const float Windup = FMath::SmoothStep(0.f,1.f,Progress);
		const auto* Profile = Move->Hits.IsEmpty() ? nullptr : Move->Hits[0].Presentation.Get();
		if (Move->Action == EGhostAction::Charge) TargetDim = Windup*(Move->ID == TEXT("Mage.Charge") ? .39f : .19f);
		if (Frame < End && Move->ID == TEXT("Mage.Storm")) TargetDim = .44f;
		if (Frame < End && Move->ID == TEXT("Katana.Ground.Heavy")) TargetDim = Windup*.27f;
		const bool bDiving = Move->Action == EGhostAction::DiveStart || Move->Action == EGhostAction::DiveLoop
			|| (Move->Action == EGhostAction::Shoot && Move->VerticalSpeed < 0.f);
		if (Move->Action == EGhostAction::Charge || (Profile && Profile->Cue.bCharged && Frame < End))
		{
			const float Weight = Move->Action == EGhostAction::Charge ? Windup : 1.f - .45f*Windup;
			Target.Travel = FVector(9, 8, -21) * Weight;
			Target.Tilt.Pitch = 1.4*Weight;
			Target.Lens = -4.f*Weight;
		}
		else if (Move->Action == EGhostAction::Launcher && Frame < End)
		{
			Target.Travel.Z = -30;
			Target.Tilt.Pitch = 2.1;
			Target.Lens = 2.f;
		}
		else if (bDiving)
		{
			Target.Travel = FVector(-14,0,-32);
			Target.Tilt.Pitch = -3.5;
			Target.Lens = 3.5f;
		}
		else if (Move->RetreatDistance > 0.f && Move->TravelDelay > 0.f && Frame < End)
		{
			const float Draw = FMath::SmoothStep(.48f,1.f,Progress);
			Target.Travel.X = FMath::Lerp(-26.f,16.f,Draw);
			Target.Lens = FMath::Lerp(4.5f,-2.f,Draw);
		}
		else if (Profile && Profile->Cue.bHeavy && Frame < End && !Profile->Cue.bCounter)
		{
			const bool bFist = Profile->Cue.Weapon == EGhostWeaponFeel::Fist;
			Target.Travel = FVector(-19, 5, bFist ? -17 : -4) * Windup;
			Target.Lens = 3.5f*Windup;
			Target.Tilt.Pitch = (bFist ? 1.8f : .5f)*Windup;
		}
		else if (Move->Distance >= 260.f && Move->Action != EGhostAction::Dodge && Frame < End)
		{
			Target.Travel.X = -18;
			Target.Lens = 5.f;
		}
		else if (Move->bAir && Move->Action != EGhostAction::Dodge && Move->Action != EGhostAction::Reaction)
		{
			const double Height = Opponent.IsValid() ? Opponent->GetActorLocation().Z - Hero->GetActorLocation().Z : 0.;
			Target.Travel.Z = FMath::Clamp(Height*.16 + Hero->GetVelocity().Z*.028,-22.,29.);
			Target.Travel.X = -13;
			Target.Tilt.Pitch = Target.Travel.Z * .056;
			Target.Lens = 2.f;
		}
	}

	// Widen along the planted blades' separation without steering the player or the lock.
	if (Set && Set->OrbitProfile && Impact.Kind < EBeat::Heavy)
	{
		const auto* Blades = Hero->FindComponentByClass<UGhostOrbitBladeComponent>();
		if (Blades && Blades->HasAnchor())
		{
			const FVector Center = (Blades->Anchor(0)+Blades->Anchor(1))*.5;
			const float Weight = FMath::SmoothStep(155.f,520.f,float(FVector::Dist(Center,Hero->GetActorLocation())));
			Target.Travel.X -= Weight*35.f;
			Target.Lens += Weight*4.f;
		}
	}

	// Read the committed attack, not the boss's next AI selection. Only give
	// extra headroom when the windup is actually in frame and within reach.
	if (BossVisibility > 0.f && Impact.Kind < EBeat::Heavy && Boss.IsValid())
	{
		const auto* Source = Boss->Combat.Get();
		const auto* Attacks = Source ? Source->CurrentSet() : nullptr;
		const auto* Attack = Attacks && !Source->CurrentMove().IsNone() ? Attacks->Find(Source->CurrentMove()) : nullptr;
		if (Attack && !Attack->Hits.IsEmpty() && !Source->IsStunned())
		{
			const float Until = (Attack->Hits[0].Start-Source->GetFrame()) / FMath::Max(1.f,Attack->FPS()*Attack->Rate);
			const float Weight = BossVisibility * GhostCombatView::Pulse(1.f-Until/.48f, .72f);
			Target.Travel.X -= Weight * 15.f;
			Target.Lens += Weight * 2.4f;
		}
	}
	const float Delta = LastView < 0. ? 0.f : float(Now - LastView);
	LastView = Now;
	const float Blend = 1.f - FMath::Exp(-19.f * Delta);
	Dim = FMath::Lerp(Dim,TargetDim,Blend);
	const float Pull = Tension * (1.f - FMath::SmoothStep(.05f,.17f,float(Now-TensionAt)));
	Target.Travel.X += Pull * 13.f;
	Target.Lens -= Pull * 3.f;
	// Leave headroom as the full tornado develops. Recovery is independent
	// of the hit shake and may immediately yield to the next stronger beat.
	if (Now-VortexAt < 1.34 && Impact.Kind < EBeat::Storm)
	{
		const float Lift = 1.f-FMath::SmoothStep(.88f,1.34f,float(Now-VortexAt));
		Target.Travel.X -= Lift*36.f;
		Target.Lens += Lift*7.f;
		Target.Tilt.Pitch += Lift*5.7f;
	}
	Framing.Travel = FMath::Lerp(Framing.Travel, Target.Travel, Blend);
	Framing.Tilt = FMath::Lerp(Framing.Tilt, Target.Tilt, Blend);
	Framing.Lens = FMath::Lerp(Framing.Lens, Target.Lens, Blend);
}

void UGhostCombatCameraModifier::Composite(double Now, const FMinimalViewInfo& View, float Aspect)
{
	Mono = Blur = 0.f;
	if (!Screen || !GhostFeedback::ScreenFX()) return;
	FVector Point = Focus;
	FLinearColor Tint = Accent;
	float Squeeze = 0.f, Recovery = -1.f, Shade = Dim;
	const float Parry = Impact.bParry ? float(Now - Impact.Start) * (Impact.bShiftParry ? 1.7f : 1.f) : 1.f;
	const bool bFlash = Parry >= 0.f && Parry < .25f;
	const float Guard = float(Now-GuardAt)*60.f;
	const float Evade = float(Now-DodgeAt);
	const float Change = float(Now-SwitchedAt);
	const float Burst = float(Now-BurstAt);
	const float Storm = float(Now-StormAt);
	const float Pull = Tension * (1.f - FMath::SmoothStep(.05f,.17f,float(Now-TensionAt)));
	FLinearColor Crack = FLinearColor::Black;
	if (bFlash)
	{
		Point = GuardPoint;
		Tint = FLinearColor(1.f,.76f,.31f);
		Mono = 1.f - FMath::SmoothStep(.135f,.25f,Parry);
		const float Press = (.55f + .45f*FMath::SmoothStep(0.f,.035f,Parry)) * (1.f-FMath::SmoothStep(.085f,.21f,Parry));
		Squeeze = .19f*Press;
		Blur = .29f*Press;
		Shade = .68f*(1.f-FMath::SmoothStep(.1f,.25f,Parry));
	}
	else if (Combat.IsValid() && Combat->IsCounterShifting())
	{
		using Timing = FGhostCounterShiftSettings;
		const float Age = Combat->CounterShiftAlpha()*Timing::Duration;
		const float Flow = 1.f-FMath::SmoothStep(Timing::Gather,Timing::Reveal,Age);
		const auto& Lane = Combat->CounterShiftPath();
		Point = Lane.At(Lane.Parameter(FMath::SmoothStep(Timing::Dissolve,Timing::Reveal,Age)));
		Tint = Combat->IsRedCounterShift() ? FLinearColor(1.f,.09f,.02f) : FLinearColor(.03f,.49f,1.f);
		Mono = (.52f+.28f*(1.f-FMath::SmoothStep(0.f,Timing::Dispersed,Age)))*Flow;
		Blur = (.21f+.38f*(1.f-FMath::SmoothStep(0.f,Timing::Dispersed,Age)))*Flow;
		Shade = .19f*Flow;
		Squeeze = .026f*Flow;
	}
	else if (Burst < .46f)
	{
		Point = MagicCenter;
		Tint = FLinearColor(.68f,.55f,1.f);
		Crack = FLinearColor(Burst*4.1f, 1.f-FMath::SmoothStep(.095f,.33f,Burst),
			.6f*(1.f-FMath::SmoothStep(.025f,.066f,Burst)));
		Blur = .56f*(1.f-FMath::SmoothStep(.02f,.15f,Burst));
		Shade = .38f*GhostCombatView::Pulse(Burst/.46f,.23f);
	}
	else if (Guard < 13.f)
	{
		Point = GuardPoint;
		Tint = FLinearColor(.93f,.96f,1.f);
		Mono = 1.f - FMath::SmoothStep(8.f,13.f,Guard);
		Recovery = -.25f + 2.f*FMath::SmoothStep(4.f,13.f,Guard);
		const float Press = FMath::SmoothStep(0.f,2.f,Guard)*(1.f-FMath::SmoothStep(5.f,10.f,Guard));
		Squeeze = Press*.119f;
		Shade = .19f*(1.f-FMath::SmoothStep(5.f,12.f,Guard))+.43f*Press;
		Blur = .18f*Press;
	}
	else if (Evade < (bShiftDodge ? .23f : .65f))
	{
		// Clear the monochrome veil in time to read the red trail and the first cut.
		const float Sweep = bShiftDodge ? 1.f-FMath::SmoothStep(.035f,.23f,Evade)
			: 1.f-FMath::SmoothStep(.09f,.65f,Evade);
		Point = DodgePoint;
		Mono = .82f*Sweep;
		Recovery = .27f;
		Blur = .75f*Sweep;
		Shade = .35f*Sweep;
		Squeeze = .028f*Sweep;
	}
	else if (Storm < .28f)
	{
		Point = MagicCenter;
		Shade = .26f*(1.f-FMath::SmoothStep(.03f,.28f,Storm));
		Blur = .37f*(1.f-FMath::SmoothStep(0.f,.13f,Storm));
	}
	else if (Change < (bHandoff ? .29f : .17f))
	{
		const float Fade = 1.f-FMath::SmoothStep(.032f,bHandoff ? .29f : .17f,Change);
		Point = SwapPoint;
		Shade = (bHandoff ? .19f : .14f) * Fade;
		Squeeze = (bHandoff ? .037f : .022f) * Fade;
	}
	else if (Pull > .001f)
	{
		Point = MagicCenter;
		Squeeze = .041f*Pull;
		Shade = .32f*Pull;
		Mono = .54f*Pull;
		Recovery = .21f;
	}
	else
	{
		Mono = .42f*(1.f - FMath::SmoothStep(.043f,.176f,float(Now-InkAt)));
		Blur = BlurPower * GhostCombatView::Pulse(float(Now-BlurAt)/.178f, .2f);
	}
	const auto* Chase = Hero->FindComponentByClass<UGhostApproachComponent>();
	if (!bFlash && Chase && Chase->Running())
	{
		const float Speed = Chase->RushPulse();
		if (Speed > 0.f)
		{
			Point = Chase->RushFocus();
			Blur = FMath::Max(Blur,.96f*Speed);
			Squeeze = FMath::Max(Squeeze,.059f*Speed);
			Shade = FMath::Max(Shade,.12f*Speed);
		}
	}
	const float Wound = 1.f - FMath::SmoothStep(.025f,.215f,float(Now-WoundAt));
	if (Mono + Blur + Wound + Squeeze + Shade + Crack.B + Crack.G <= .001f) return;
	if (Dim > .001f && Mono+Blur+Squeeze < .001f) Point = Hero->GetActorLocation();
	const FVector2D UV = GhostCombatView::Project(View,Aspect,Point);
	const FVector2D Center(FMath::Clamp(UV.X,0.,1.),FMath::Clamp(UV.Y,0.,1.));
	FLinearColor ParryFX = FLinearColor::Black;
	if (bFlash)
	{
		// Reproject the real blade contact every frame. Both radii are in
		// viewport heights, including on ultrawide and constrained cameras.
		const FVector2D Extent(FMath::Max(Center.X,1.-Center.X)*Aspect, FMath::Max(Center.Y,1.-Center.Y));
		const float Reach = float(Extent.Size());
		ParryFX.R = .018f + Reach * FMath::Min(1.f, Parry/.18f);
		ParryFX.G = 1.f - FMath::SmoothStep(.045f,.18f,Parry);
		ParryFX.B = 1.f - FMath::SmoothStep(.008f,.043f,Parry);
		Recovery = FMath::Lerp(-.155f,Reach+.155f,FMath::SmoothStep(.02f,.25f,Parry));
	}
#if !UE_BUILD_SHIPPING
	if (Mono > .01f && FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogTemp,Display,TEXT("GHOST_INK frame=%llu mono=%.2f zoom=%.2f"), GFrameCounter, Mono, Applied.Lens);
#endif
	Screen->SetVectorParameterValue(TEXT("Effect"), FLinearColor(Mono, Blur, Wound));
	Screen->SetVectorParameterValue(TEXT("Focus"), FLinearColor(Center.X, Center.Y, Aspect));
	Screen->SetVectorParameterValue(TEXT("Accent"), Tint);
	Screen->SetVectorParameterValue(TEXT("Lens"), FLinearColor(Squeeze,Recovery,Shade));
	Screen->SetVectorParameterValue(TEXT("Fracture"), Crack);
	Screen->SetVectorParameterValue(TEXT("ParryFX"), ParryFX);
	// Cached blends are reset on every camera evaluation, including the first
	// clean frame. Do not change a volume or persist settings on the hero.
	FPostProcessSettings Layer;
	Layer.WeightedBlendables.Array.Emplace(1.f, Screen.Get());
	CameraOwner->AddCachedPPBlend(Layer, 1.f, VTBlendOrder_Override);
}

void UGhostCombatCameraModifier::ComposeMidKill(double Now)
{
	if (MidKill.Start < 0. || Now - MidKill.Start >= MidKillSeconds) return;
	// Preserve authored pullbacks. The weak push shares the ordinary framing
	// safety and collision pass, with no extra aim, roll, blur or camera shake.
	if (Impact.Kind > EBeat::Heavy || Impact.Peak.Travel.X < 0. || Now - VortexAt < 1.34) return;
	const float Weight = GhostCombatView::Pulse(float(Now - MidKill.Start) / MidKillSeconds, .25f);
	Applied.Travel.X = FMath::Lerp(Applied.Travel.X, FMath::Max(Applied.Travel.X, FinishTravel * MidKillStrength), Weight);
	Applied.Lens = FMath::Lerp(Applied.Lens, FMath::Min(Applied.Lens, FinishLens * MidKillStrength), Weight);
}

void UGhostCombatCameraModifier::FrameAirLock(double Now, FMinimalViewInfo& View, float Aspect, const ACharacter* Target)
{
	if (Combat->IsCounterShifting())
	{
		AirLock = {};
		return;
	}

	// Floor separation excludes differences in body size. Follow the actual
	// launch even if the player stays grounded, releases the button or pursues late.
	const FVector Foot = Hero->GetActorLocation() - FVector::UpVector * Hero->GetSimpleCollisionHalfHeight();
	const float Height = Target ? float(Target->GetActorLocation().Z - Target->GetSimpleCollisionHalfHeight() - Foot.Z) : 0.f;
	const float Weight = FMath::SmoothStep(8.f, 85.f, Height);
	if (Weight <= 0.f && AirLock.Travel.IsNearlyZero(.1) && AirLock.Lens < .02f)
	{
		AirLock = {};
		return;
	}
	const float Dt = LastView < 0. ? 0.f : FMath::Clamp(float(Now - LastView), 0.f, .08f);
	const float Open = 1.f - FMath::Exp(-25.f * Dt);
	const float Recover = 1.f - FMath::Exp(-10.f * Dt);
	const float Lens = FMath::Max(0.f, 93.f - View.FOV) * FMath::SmoothStep(10.f, 220.f, Height);
	AirLock.Lens = FMath::Lerp(AirLock.Lens, Lens, Lens > AirLock.Lens ? Open : Recover);
	View.FOV += AirLock.Lens;
	// With MaintainYFOV a wider viewport adds horizontal space only. Using
	// the window aspect there would pull the camera too far back on wide screens.
	const auto* PC = CameraOwner->GetOwningPlayerController();
	const auto* Local = PC ? PC->GetLocalPlayer() : nullptr;
	const auto Axis = View.AspectRatioAxisConstraint.Get(Local ? Local->AspectRatioAxisConstraint.GetValue() : AspectRatio_MaintainYFOV);
	const bool bFixedY = Axis == AspectRatio_MaintainYFOV || (Axis == AspectRatio_MajorAxisFOV && Aspect <= 1.f);
	const float VerticalAspect = bFixedY && View.AspectRatio > 0.f ? View.AspectRatio : Aspect;
	const double Slope = FMath::Tan(FMath::DegreesToRadians(.5 * View.FOV)) / FMath::Max(.5f, VerticalAspect);
	FVector Desired = FVector::ZeroVector;
	FVector Head = FVector::ZeroVector;
	if (Weight > 0.f)
	{
		Head = Target->GetActorLocation() + FVector::UpVector * Target->GetSimpleCollisionHalfHeight();
		const double Lead = FMath::Clamp((Target->GetVelocity().Z - Hero->GetVelocity().Z) * .05, 0., 55.);
		const FVector Top = View.Rotation.UnrotateVector(Head + FVector::UpVector * Lead - View.Location);
		const FVector Bottom = View.Rotation.UnrotateVector(Foot - View.Location);
		// Leave 14% above the enemy and 11% below the player. Solve for the
		// smallest pullback that satisfies both projected edges at this FOV.
		const double Above = Slope * .72, Below = Slope * .78;
		const double MinLift = Top.Z - Above * Top.X;
		const double MaxLift = Bottom.Z + Below * Bottom.X;
		const double Pull = FMath::Max(0., (MinLift - MaxLift) / (Above + Below));
		Desired = FVector(-Pull, 0., FMath::Max(0., MinLift - Above * Pull)) * Weight;
	}
	AirLock.Travel = FMath::Lerp(AirLock.Travel, Desired, Desired.X < AirLock.Travel.X ? Open : Recover);

	// Never swing the eye through a wall. If the available arm is too short,
	// spend pitch first, then widen only as much as the pair requires.
	const FVector Eye = View.Location + View.Rotation.RotateVector(AirLock.Travel);
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostAirLock), false, Hero.Get());
	if (Target) Query.AddIgnoredActor(Target);
	const auto Probe = FCollisionShape::MakeSphere(12.f);
	FHitResult Wall;
	const bool bHit = GetWorld()->SweepSingleByChannel(Wall,View.Location,Eye,FQuat::Identity,ECC_Camera,Probe,Query);
	const FVector SafeEye = bHit ? FMath::Lerp(View.Location,Eye,FMath::Max(0.f,Wall.Time-.02f)) : Eye;
	if (!GetWorld()->SweepTestByChannel(Hero->GetActorLocation(),SafeEye,FQuat::Identity,ECC_Camera,Probe,Query))
		View.Location = SafeEye;
	if (Weight <= 0.f) return;
	auto Elevation = [&](FVector Point)
	{
		const FVector Local = View.Rotation.UnrotateVector(Point - View.Location);
		return FMath::Atan2(Local.Z, FMath::Max(1., Local.X));
	};
	const double High = Elevation(Head), Low = Elevation(Foot);
	const double Limit = FMath::Atan(Slope * .83);
	const double Center = (High + Low) * .5;
	const double Tilt = High - Low > 2. * Limit ? Center : FMath::Clamp(0., High - Limit, Low + Limit);
	View.Rotation.Pitch += FMath::Clamp(FMath::RadiansToDegrees(Tilt), -15., 45.) * Weight;
	if (High - Low > 2. * Limit)
	{
		const double Required = FMath::Atan(FMath::Tan((High - Low) * .5) * VerticalAspect / .83);
		const float Wide = FMath::Min(112.f, float(FMath::RadiansToDegrees(2. * Required)));
		View.FOV = FMath::Lerp(View.FOV, FMath::Max(View.FOV, Wide), Weight);
	}
}

float UGhostCombatCameraModifier::FrameCounterShift(double Now, FMinimalViewInfo& View, float Aspect)
{
	const FShiftPose Shoulder{View.Location, View.Rotation, View.FOV};
	auto* Enemy = Combat->IsCounterShifting() ? Combat->CounterShiftTarget() : nullptr;
	if (!IsValid(Enemy) && (Shift.Progress < 0.f || Shift.Progress >= .9f))
	{
		if (Shift.Progress >= .9f) Shift = {};
		Shift.Previous = Shoulder;
		return 0.f;
	}

	auto Blend = [](const FShiftPose& A, const FShiftPose& B, float T)
	{
		return FShiftPose{FMath::Lerp(A.Eye, B.Eye, T),
			FQuat::Slerp(A.Look.Quaternion(), B.Look.Quaternion(), T).Rotator(), FMath::Lerp(A.Lens, B.Lens, T)};
	};
	FShiftPose Shot;
	FVector Pivot;
	float Weight;
	if (IsValid(Enemy))
	{
		// Capture the shoulder before contact offsets. The arm can update a frame
		// before or after the warp, so neither phase reads the capsule at crossing.
		const float T = Combat->CounterShiftAlpha();
		if (Enemy != Shift.Target.Get() || T < Shift.Progress || Shift.ReleaseAt >= 0.)
		{
			Shift.Entry = Shift.Previous.Lens > 0.f ? Shift.Previous : Shoulder;
			Shift.Target = Enemy;
			Shift.ReleaseAt = -1.;
			RevealAt = -1.;
		}
		Shift.Progress = T;
		const bool bRed = Combat->IsRedCounterShift();
		if (bRed) bShiftDodge = true;
		else if (Impact.bParry) Impact.bShiftParry = true;
		const FVector From = Combat->CounterShiftStart();
		const FVector To = Combat->CounterShiftEnd();
		const FVector Path = To - From;
		const FVector Center = Enemy->GetActorLocation();
		using Timing = FGhostCounterShiftSettings;
		const float Age = T*Timing::Duration;
		const auto& Lane = Combat->CounterShiftPath();
		const float Progress = FMath::SmoothStep(Timing::Dissolve,Timing::Reveal,Age);
		const FVector Flow = Lane.At(Lane.Parameter(Progress));
		Pivot = FMath::Lerp(Center,Flow,.33) + FVector::UpVector * 6.;

		// Open the angle on the side the player was already watching from.
		// The free camera needs a shallower arc because it returns to the same yaw.
		const float Strength = FMath::Min(1.f,GhostFeedback::CameraScale());
		const bool bLocked = Targeting.IsValid() && Targeting->GetLockedTarget() == Enemy;
		const double Yaw = Shift.Entry.Look.Yaw;
		const double Bearing = FMath::FindDeltaAngleDegrees(Yaw, Path.Rotation().Yaw);
		const double Turn = bLocked ? FMath::Clamp(FMath::FindDeltaAngleDegrees(Yaw, Hero->GetControlRotation().Yaw), -36., 36.)
			: FMath::Clamp(Bearing - (Bearing < 0. ? -90. : 90.), -19., 19.);
		const FRotator Look(FMath::Lerp(Shift.Entry.Look.Pitch, bRed ? -20. : -16., Strength),
			Yaw + Turn * (bLocked ? 1.f : Strength), 0.);
		const double Extent = FMath::Max(Enemy->GetSimpleCollisionHalfHeight(),Hero->GetSimpleCollisionHalfHeight());
		const double Width = FMath::Min(560.,Path.Size2D());
		const FVector Bend = Lane.At(.5f)-Center;
		const double Desired = Extent * FMath::Max(1.7f,Aspect) * 1.35 + Width * .42 + Bend.Size2D()*.35;
		const double Radius = FMath::Lerp(double(ShoulderDistance), FMath::Max(double(ShoulderDistance),Desired), Strength);
		const float Lens = FMath::Lerp(Shift.Entry.Lens, FMath::Max(Shift.Entry.Lens, bRed ? 88.f : 91.f), Strength);
		const FVector Slide = FVector::VectorPlaneProject(Bend,Look.Vector())*.34*Strength;
		const FVector Eye = Pivot - Look.Vector()*Radius + Slide;
		const FShiftPose Wide{Eye, (Pivot-Eye).Rotation(), Lens};
		const float Open = FMath::SmoothStep(0.f,Timing::Cross,Age);
		const float Return = FMath::SmoothStep(Timing::Gather,Timing::Duration,Age);
		Shot = Blend(Blend(Shift.Entry, Wide, Open), Shoulder, Return);
		Weight = Open * (1.f - Return);
	}
	else
	{
		// A buffered strike, interruption or lost target can end the move early.
		// Hand back to the live view on audio time, even under a hit stop.
		if (Shift.ReleaseAt < 0.)
		{
			Shift.Entry = Shift.Previous;
			Shift.ReleaseAt = Now;
		}
		const float Fade = FMath::SmoothStep(0.f,.09f,float(Now - Shift.ReleaseAt));
		if (Fade >= 1.f)
		{
			Shift = {};
			Shift.Previous = Shoulder;
			return 0.f;
		}
		Shot = Blend(Shift.Entry, Shoulder, Fade);
		Pivot = Hero->GetActorLocation();
		Weight = 0.f;
	}

	// The ordinary shoulder was collision-tested, but a chord between two
	// safe camera positions can still cut through a corner.
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostCounterCamera),false,Hero.Get());
	if (Shift.Target.IsValid()) Query.AddIgnoredActor(Shift.Target.Get());
	const auto Probe = FCollisionShape::MakeSphere(12.f);
	FHitResult Wall;
	if (Shift.Previous.Lens > 0.f && GetWorld()->SweepSingleByChannel(Wall,Shift.Previous.Eye,Shot.Eye,
		FQuat::Identity,ECC_Camera,Probe,Query) && !Wall.bStartPenetrating)
		Shot.Eye = Wall.Location + Wall.ImpactNormal * 2.;
	if (GetWorld()->SweepSingleByChannel(Wall,Pivot,Shot.Eye,FQuat::Identity,ECC_Camera,Probe,Query))
	{
		if (Wall.bStartPenetrating || Wall.Distance < 60.f) Shot = Shoulder;
		else Shot.Eye = Wall.Location + Wall.ImpactNormal * 2.;
	}
	View.Location = Shot.Eye;
	View.Rotation = Shot.Look;
	View.FOV = Shot.Lens;
	Shift.Previous = Shot;
	return Weight;
}

bool UGhostCombatCameraModifier::ModifyCamera(float DeltaTime, FMinimalViewInfo& View)
{
	using namespace GhostCombatView;
	if (!IsValid(CameraOwner) || !Hero.IsValid() || !Combat.IsValid())
		return false;
	const auto* Health = Hero->FindComponentByClass<UGhostHealthComponent>();
	if (CameraOwner->GetViewTarget() != Hero.Get() || (Health && Health->IsDead()))
	{
		ResetPresentation();
		return false;
	}
	if (auto* Execution = Hero->FindComponentByClass<UGhostExecutionComponent>(); Execution && Execution->IsExecuting())
	{
		ResetPresentation();
		Execution->ModifyCamera(View);
		return false;
	}
	const double Now = GetWorld()->GetAudioTimeSeconds();
	int32 W = 0, H = 0;
	if (const auto* PC = CameraOwner->GetOwningPlayerController()) PC->GetViewportSize(W,H);
	const float Aspect = View.bConstrainAspectRatio || W <= 0 || H <= 0 ? View.AspectRatio : float(W)/H;
	if (!Boss.IsValid() && Now >= NextBossQuery)
	{
		NextBossQuery = Now + 1.;
		for (TActorIterator<AGhostBossCharacter> It(GetWorld()); It; ++It) { Boss = *It; break; }
	}
	const auto* Target = Targeting.IsValid() ? Targeting->GetLockedTarget() : nullptr;
	const auto* Set = Combat->CurrentSet();
	const auto* Move = Set ? Set->Find(Combat->CurrentMove()) : nullptr;
	const auto* Approach = Hero->FindComponentByClass<UGhostApproachComponent>();
	const auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	const bool bSprint = Approach && Approach->Running();
	// Free dodge already has a lens pulse. Changing its underlying lens as
	// well leaves a visible second zoom after the slow-motion recovery.
	const bool bStrike = Move && Move->Action != EGhostAction::Dodge && Move->Action != EGhostAction::Reaction;
	// A raised guard should not pull an unlocked camera into melee framing
	// while the actual light/heavy reaction is trying to kick it backwards.
	const bool bBlock = Impact.Kind == EBeat::Block || Impact.Kind == EBeat::GuardBreak;
	const bool bDuel = Target || bStrike || (!bBlock && Impact.Kind != EBeat::None && Impact.Kind != EBeat::Dodge);
	const bool bFist = Set && Set->GroundLight == TEXT("Fist.JabL");
	float Arm = !bDuel ? 285.f : bFist ? 230.f : 248.f;
	float Lens = !bDuel ? 86.f : bFist ? 82.f : 83.f;
	if (bStrike && Set->DisplayName == TEXT("AXE"))
	{
		const bool bWide = !Move->Hits.IsEmpty() && (Move->Hits.Num()>1 || Move->Hits[0].Damage>=28.f);
		Arm = bWide ? 334.f : 267.f;
		Lens = bWide ? 91.f : 86.f;
	}
	if (Hero->GetCharacterMovement()->IsFalling()) { Arm = 333.f; Lens = 91.f; }
	// Don't stack the two-to-one shoulder transition on top of the push.
	if (Gym && (Gym->AliveCount() > 1 || (MidKill.Start >= 0. && Now - MidKill.Start < MidKillSeconds)))
		{ Arm = 365.f; Lens = 93.f; }
	if (Boss.IsValid() && Hero->GetDistanceTo(Boss.Get()) < 1250.f)
	{
		const bool bAttack = !Boss->Combat->CurrentMove().IsNone();
		Arm = bAttack ? 435.f : 365.f;
		Lens = bAttack ? 94.f : 90.f;
	}
	// Leave room for both the caster's trailing foot and the launched victim.
	// Use separation rather than the instantaneous hit camera to avoid pumping.
	auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
	if (Party && Party->IsMage() && bStrike && Move->bAir && Hero->GetCharacterMovement()->IsFalling())
	{
		const float Height = Target ? Target->GetActorLocation().Z-Hero->GetActorLocation().Z : 0.f;
		const float Lift = FMath::SmoothStep(20.f,125.f,Height);
		Arm = FMath::Max(Arm,354.f+54.f*Lift);
		Lens = FMath::Max(Lens,92.f+3.f*Lift);
	}
	if (bSprint)
	{
		const float Speed = Approach->RushPulse() * FMath::Min(1.f,GhostFeedback::CameraScale());
		Arm = FMath::Lerp(Arm,FMath::Max(Arm,325.f),Speed);
		Lens = FMath::Lerp(Lens,99.f,Speed);
	}
	const bool bNear = Close.GetValueOnGameThread()!=0;
	if (!bNear)
	{
		Arm = 400.f + (Target ? Hero->GetDistanceTo(Target)*.075f + FMath::Max(0.f,Target->GetSimpleCollisionHalfHeight()-Hero->GetSimpleCollisionHalfHeight())*1.45f : 0.f);
		Lens = 90.f;
	}
	const float BlendTime = FMath::Clamp(DeltaTime,0.f,.05f);
	ShoulderDistance = FMath::FInterpTo(ShoulderDistance,Arm,BlendTime,9.f);
	ShoulderFOV = FMath::FInterpTo(ShoulderFOV,Lens,BlendTime,bSprint ? 19.f : 10.f);
	const auto* Boom = Hero->GetCameraBoom();
	const FVector Base = Hero->GetActorLocation()+Boom->TargetOffset;
	const FVector Back = -View.Rotation.Vector();
	const float Available = FMath::Min(ShoulderDistance,float((View.Location-Base).Dot(Back))
		+ FMath::Max(0.f,ShoulderDistance-Boom->TargetArmLength));
	if (Available > 70.f)
	{
		const FVector Offset = bNear ? View.Rotation.RotateVector(FVector(0,Target ? 8 : 32,8)) : FVector::ZeroVector;
		const FVector Desired = Base+Back*Available+Offset;
		FHitResult Obstruction;
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostShoulder),false,Hero.Get());
		if (!GetWorld()->SweepSingleByChannel(Obstruction,Base,Desired,FQuat::Identity,ECC_Camera,
			FCollisionShape::MakeSphere(12.f),Query)) View.Location = Desired;
		else if (!Obstruction.bStartPenetrating) View.Location = Obstruction.Location;
	}
	// Orbit the rendered view only. Keep the original shoulder and aim if
	// either the lateral sweep or the new line back to the hero is blocked.
	const float Reveal = float(Now-RevealAt);
	if (bNear && RevealAt >= 0. && Reveal < .72f && Available > 140.f)
	{
		const float Weight = FMath::SmoothStep(.04f,.25f,Reveal) * (1.f-FMath::SmoothStep(.32f,.72f,Reveal));
		const float Yaw = RevealYaw * Weight * FMath::Clamp(GhostFeedback::CameraScale(),0.f,1.f);
		const FVector Pivot = Base + View.Rotation.Vector()*52.f;
		const FVector Eye = Pivot + (View.Location-Pivot).RotateAngleAxis(Yaw,FVector::UpVector);
		FHitResult Wall;
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostReveal), false, Hero.Get());
		const auto Probe = FCollisionShape::MakeSphere(12.f);
		const bool bBlocked = GetWorld()->SweepSingleByChannel(Wall,View.Location,Eye,FQuat::Identity,ECC_Camera,Probe,Query);
		const float Fraction = bBlocked ? FMath::Max(0.f,Wall.Time-.03f) : 1.f;
		const FVector SafeEye = FMath::Lerp(View.Location,Eye,Fraction);
		if (!GetWorld()->SweepTestByChannel(Base,SafeEye,FQuat::Identity,ECC_Camera,Probe,Query))
		{
			View.Location = SafeEye;
			View.Rotation.Yaw += Yaw*Fraction;
		}
	}
	View.FOV = ShoulderFOV;
	FrameAirLock(Now,View,Aspect,Target);
	const float ShiftWeight = FrameCounterShift(Now,View,Aspect);
	const float Visible = Boss.IsValid() && Hero->GetDistanceTo(Boss.Get()) < 1100.f ? Margin(View,Aspect,*Boss) : 0.f;
	if (Impact.Kind != EBeat::None && Age() >= Impact.Seconds) Impact = {};
	UpdateFraming(Now, Visible);
	const AActor* FocusActor = ShiftWeight > 0.f ? Shift.Target.Get() :
		Target ? Target : Impact.Kind != EBeat::None ? Opponent.Get() : nullptr;
	float Safe = Margin(View,Aspect,*Hero);
	if (IsValid(FocusActor)) Safe = FMath::Min(Safe,Margin(View,Aspect,*FocusActor));

	Applied = Framing;
	FRotator KickTilt = FRotator::ZeroRotator;
	const bool bCloseImpact = Impact.Kind >= EBeat::GuardBreak;
	const bool bKill = Impact.Kind == EBeat::Kill;
	if (Impact.Kind != EBeat::None)
	{
		const float Time = FMath::Max(0.f, Age()-Impact.Delay);
		const float T = Time / (Impact.Seconds-Impact.Delay);
		const bool bRecoil = Impact.Kind == EBeat::Parry;
		const float Weight = bRecoil ? Pulse(T/.55f, Impact.Crest/.55f) : Pulse(T, Impact.Crest);
		const float FramingWeight = 1.f-Weight;
		Applied.Travel = Framing.Travel * FramingWeight + Impact.Peak.Travel * Weight;
		Applied.Tilt = Framing.Tilt * FramingWeight + Impact.Peak.Tilt * Weight;
		Applied.Lens = Framing.Lens * FramingWeight + Impact.Peak.Lens * Weight;
		if (Impact.bRebound) Applied.Travel.X -= 13.f * Pulse((T-.34f)/.66f,.42f);
		if (bRecoil)
		{
			const float Rebound = Pulse((T-.43f)/.57f,.39f);
			Applied.Travel.X -= 8.f * Rebound;
			Applied.Lens += 1.15f * Rebound;
			Applied.Tilt.Roll -= .26 * Impact.Peak.Tilt.Roll * Rebound;
		}
		if (bCloseImpact)
		{
			// A single move through the contact. Frame the hit and both torsos
			// instead of cancelling the push when the player's feet leave frame.
			const FVector2D UV = Project(View,Aspect,Focus);
			const float Edge = float(FMath::Max(FMath::Abs(UV.X-.5),FMath::Abs(UV.Y-.5)));
			const float VisibleHit = 1.f-FMath::SmoothStep(.31f,.49f,Edge);
			const float Depth = float((Base-View.Location).Dot(View.Rotation.Vector()));
			const float Room = FMath::SmoothStep(135.f,235.f,Depth);
			Safe = FMath::Lerp(Safe, Room*VisibleHit, FMath::SmoothStep(0.f,.3f,Weight));
			const FVector Center = FMath::Lerp(Hero->GetActorLocation()+FVector::UpVector*28., Focus, .64);
			const FVector Eye = View.Location + View.Rotation.RotateVector(Applied.Travel);
			const FRotator Aim = ((Center-Eye).Rotation()-View.Rotation).GetNormalized();
			Applied.Tilt.Pitch += FMath::Clamp(Aim.Pitch,-10.,10.) * Weight;
			Applied.Tilt.Yaw += FMath::Clamp(Aim.Yaw,-6.,6.) * Weight;
		}
		if (!Impact.bNativeShake)
		{
			// Spring-arm fallback and non-contact spell pulses.
			const float Amplitude = Time > 0.f ? Impact.Shake * FMath::Exp(-3.8f*T) * (1.f-T) : 0.f;
			const float Phase = Impact.Frequency * Time;
			const float Wave = FMath::Sin(Phase + .88f), Cross = FMath::Sin(Phase*1.3f + .32f);
			KickTilt = FRotator(Wave*(Impact.bVertical ? 1.8f : .87f), Cross*(Impact.bVertical ? .19f : .68f),
				-.29f*Wave) * Amplitude;
		}
	}
	ComposeMidKill(Now);
	if (Impact.Kind < EBeat::Heavy && Now-ShotAt < .105)
	{
		const float Kick = Pulse(float(Now-ShotAt)/.105f, .17f);
		Applied.Lens += ZoomKick*Kick;
		Applied.Travel.X -= (1.f + ZoomKick*2.f)*Kick;
		KickTilt += FRotator(.24f+ZoomKick*.21f, .19f*ShotSide, -.21f*ShotSide) * Kick;
	}

	// Keep both subjects within the original composition. Widening the view
	// remains safe at the edge, pushing in and panning do not.
	// Leave the initial impact intact, then make room for the crossing arc.
	const float Scale = GhostFeedback::CameraScale() * (1.f - .78f * ShiftWeight);
	const double MaxTravel = bKill ? 116. : bCloseImpact ? 89. : 65.;
	const float MaxLens = bKill ? 22.f : bCloseImpact ? 18.f : 14.f;
	const double MaxPitch = bKill ? 12. : bCloseImpact ? 9. : 6.;
	const double MaxYaw = bCloseImpact ? 7. : 4.;
	const double MaxRoll = bKill ? 8. : bCloseImpact ? 5.5 : 3.;
	Applied.Travel *= Scale * Safe;
	Applied.Travel = Applied.Travel.GetClampedToMaxSize(MaxTravel);
	Applied.Lens *= Scale * (Applied.Lens < 0.f ? Safe : 1.f);
	Applied.Lens = FMath::Clamp(Applied.Lens,-MaxLens,MaxLens);
	Applied.Tilt = Applied.Tilt * (Scale*Safe) + KickTilt * (GhostFeedback::ShakeScale()*(.35f+.65f*Safe));
	Applied.Tilt.Pitch = FMath::Clamp(Applied.Tilt.Pitch,-MaxPitch,MaxPitch);
	Applied.Tilt.Yaw = FMath::Clamp(Applied.Tilt.Yaw,-MaxYaw,MaxYaw);
	Applied.Tilt.Roll = FMath::Clamp(Applied.Tilt.Roll,-MaxRoll,MaxRoll);
	if (!Applied.Travel.IsNearlyZero(.01))
	{
		const FVector Delta = View.Rotation.RotateVector(Applied.Travel);
		FHitResult Block;
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostCameraTravel), false, Hero.Get());
		const bool bBlocked = GetWorld()->SweepSingleByChannel(Block,View.Location,View.Location+Delta,
			FQuat::Identity,ECC_Camera,FCollisionShape::MakeSphere(8.f),Params);
		const float Fraction = bBlocked ? FMath::Max(0.f,Block.Time-.025f) : 1.f;
		View.Location += Delta * Fraction;
		Applied.Travel *= Fraction;
	}
	View.Rotation += Applied.Tilt;
	View.FOV = FMath::Clamp(View.FOV + Applied.Lens,1.f,179.f);
	if (Party) Party->ModifyCamera(View);
	Composite(Now,View,Aspect);
	return false;
}
