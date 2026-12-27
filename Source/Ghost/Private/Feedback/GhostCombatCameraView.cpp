#include "GhostCombatCameraModifier.h"
#include "Combat/GhostExecutionComponent.h"

#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Engine/Scene.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GhostCombatView
{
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
		const FVector2D UV = Project(View, Aspect, Actor.GetActorLocation());
		const double Dist = FMath::Max(FMath::Abs(UV.X-.5), FMath::Abs(UV.Y-.5));
		return 1.f - FMath::SmoothStep(.29f, .49f, float(Dist));
	}
}

void UGhostCombatCameraModifier::UpdateFraming(double Now, float BossVisibility)
{
	FOffset Target;
	const auto* Set = Combat->CurrentSet();
	const auto* Move = Set && !Combat->CurrentMove().IsNone() ? Set->Find(Combat->CurrentMove()) : nullptr;
	if (Move)
	{
		const float Frame = Combat->GetFrame();
		const float End = Move->Hits.IsEmpty() ? Move->EndFrame : Move->Hits[0].Start;
		const float Progress = FMath::Clamp((Frame-Move->StartFrame)/FMath::Max(1.f,End-Move->StartFrame),0.f,1.f);
		const float Windup = FMath::SmoothStep(0.f,1.f,Progress);
		const auto* Profile = Move->Hits.IsEmpty() ? nullptr : Move->Hits[0].Presentation.Get();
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
	Framing.Travel = FMath::Lerp(Framing.Travel, Target.Travel, Blend);
	Framing.Tilt = FMath::Lerp(Framing.Tilt, Target.Tilt, Blend);
	Framing.Lens = FMath::Lerp(Framing.Lens, Target.Lens, Blend);
}

void UGhostCombatCameraModifier::Composite(double Now, FVector2D Center, float Aspect)
{
	Mono = Blur = 0.f;
	if (!Screen || !GhostFeedback::ScreenFX()) return;
	Mono = 1.f - FMath::SmoothStep(.053f,.205f,float(Now-InkAt));
	Blur = BlurPower * GhostCombatView::Pulse(float(Now-BlurAt)/.178f, .2f);
	const float Wound = 1.f - FMath::SmoothStep(.025f,.215f,float(Now-WoundAt));
	if (Mono + Blur + Wound <= .001f) return;
#if !UE_BUILD_SHIPPING
	if (Mono > .01f && FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogTemp,Display,TEXT("GHOST_INK frame=%llu mono=%.2f zoom=%.2f"), GFrameCounter, Mono, Applied.Lens);
#endif
	Screen->SetVectorParameterValue(TEXT("Effect"), FLinearColor(Mono, Blur, Wound));
	Screen->SetVectorParameterValue(TEXT("Focus"), FLinearColor(Center.X, Center.Y, Aspect));
	Screen->SetVectorParameterValue(TEXT("Accent"), Accent);
	// Cached blends are reset on every camera evaluation, including the first
	// clean frame. Do not change a volume or persist settings on the hero.
	FPostProcessSettings Layer;
	Layer.WeightedBlendables.Array.Emplace(1.f, Screen.Get());
	CameraOwner->AddCachedPPBlend(Layer, 1.f, VTBlendOrder_Override);
}

bool UGhostCombatCameraModifier::ModifyCamera(float DeltaTime, FMinimalViewInfo& View)
{
	using namespace GhostCombatView;
	if (!IsValid(CameraOwner) || !Hero.IsValid() || !Combat.IsValid() || CameraOwner->GetViewTarget() != Hero.Get())
		return false;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	int32 W = 0, H = 0;
	if (const auto* PC = CameraOwner->GetOwningPlayerController()) PC->GetViewportSize(W,H);
	const float Aspect = View.bConstrainAspectRatio || W <= 0 || H <= 0 ? View.AspectRatio : float(W)/H;
	if (!Boss.IsValid() && Now >= NextBossQuery)
	{
		NextBossQuery = Now + 1.;
		for (TActorIterator<AGhostBossCharacter> It(GetWorld()); It; ++It) { Boss = *It; break; }
	}
	const float Visible = Boss.IsValid() && Hero->GetDistanceTo(Boss.Get()) < 1100.f ? Margin(View,Aspect,*Boss) : 0.f;
	if (Impact.Kind != EBeat::None && Age() >= Impact.Seconds) Impact = {};
	UpdateFraming(Now, Visible);
	const auto* Target = Targeting.IsValid() ? Targeting->GetLockedTarget() : nullptr;
	const AActor* FocusActor = Target ? Target : Impact.Kind != EBeat::None ? Opponent.Get() : nullptr;
	float Safe = Margin(View,Aspect,*Hero);
	if (IsValid(FocusActor)) Safe = FMath::Min(Safe,Margin(View,Aspect,*FocusActor));

	Applied = Framing;
	FRotator Shake = FRotator::ZeroRotator;
	if (Impact.Kind != EBeat::None)
	{
		const float Time = FMath::Max(0.f, Age()-Impact.Delay);
		const float T = Time / (Impact.Seconds-Impact.Delay);
		const float Weight = Pulse(T, Impact.Crest);
		const float FramingWeight = 1.f-Weight;
		Applied.Travel = Framing.Travel * FramingWeight + Impact.Peak.Travel * Weight;
		Applied.Tilt = Framing.Tilt * FramingWeight + Impact.Peak.Tilt * Weight;
		Applied.Lens = Framing.Lens * FramingWeight + Impact.Peak.Lens * Weight;
		if (Impact.bRebound) Applied.Travel.X -= 13.f * Pulse((T-.34f)/.66f,.42f);
		if (Impact.Kind >= EBeat::Break)
		{
			const float Pull = Pulse((T-.25f)/.75f,.55f);
			Applied.Travel.X -= Pull*43.f;
			Applied.Lens += Pull*5.f;
		}
		const float Amplitude = Time > 0.f ? Impact.Shake * FMath::Exp(-3.8f*T) * (1.f-T) : 0.f;
		const float Phase = Impact.Frequency * Time;
		const float Wave = FMath::Sin(Phase + .88f), Cross = FMath::Sin(Phase*1.3f + .32f);
		Shake = FRotator(Wave*(Impact.bVertical ? 1.8f : .87f), Cross*(Impact.bVertical ? .19f : .68f),
			-.29f*Wave) * Amplitude;
	}
	if (Impact.Kind < EBeat::Heavy && Now-ShotAt < .105)
	{
		const float Kick = Pulse(float(Now-ShotAt)/.105f, .17f);
		Applied.Lens += ZoomKick*Kick;
		Applied.Travel.X -= (1.f + ZoomKick*2.f)*Kick;
		Shake += FRotator(.24f+ZoomKick*.21f, .19f*ShotSide, -.21f*ShotSide) * Kick;
	}

	// Keep both subjects within the original composition. Widening the view
	// remains safe at the edge, pushing in and panning do not.
	const float Scale = GhostFeedback::CameraScale();
	Applied.Travel *= Scale * Safe;
	Applied.Travel = Applied.Travel.GetClampedToMaxSize(65.);
	Applied.Lens *= Scale * (Applied.Lens < 0.f ? Safe : 1.f);
	Applied.Lens = FMath::Clamp(Applied.Lens,-14.f,14.f);
	Applied.Tilt = Applied.Tilt * (Scale*Safe) + Shake * (GhostFeedback::ShakeScale()*(.35f+.65f*Safe));
	Applied.Tilt.Pitch = FMath::Clamp(Applied.Tilt.Pitch,-6.,6.);
	Applied.Tilt.Yaw = FMath::Clamp(Applied.Tilt.Yaw,-4.,4.);
	Applied.Tilt.Roll = FMath::Clamp(Applied.Tilt.Roll,-3.,3.);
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
	if (auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>()) Party->ModifyCamera(View);
	if (auto* Execution = Hero->FindComponentByClass<UGhostExecutionComponent>()) Execution->ModifyCamera(View);
	Composite(Now,Project(View,Aspect,Focus),Aspect);
	return false;
}
