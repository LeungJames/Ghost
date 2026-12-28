#include "Combat/GhostExecutionComponent.h"
#include "Camera/CameraTypes.h"
#include "Characters/GhostCharacter.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "GameFramework/SpringArmComponent.h"

bool UGhostExecutionComponent::ModifyCamera(FMinimalViewInfo& View) const
{
	if (!bExecuting || !Other.Body.IsValid() || !Lead.Body.IsValid()) return false;
	const float Strength = FMath::Min(1.f,GhostFeedback::CameraScale());
	const bool bBoss = Scene.IsBoss(), bMagic = Scene.IsMage();
	const float Finish = float(Scene.KillFrame);
	const float Elapsed = Frame-Finish;
	const float Orbit = FMath::SmoothStep(1.f,Finish,Frame);
	const float Push = FMath::SmoothStep(-6.f,1.f,Elapsed)*(1.f-FMath::SmoothStep(2.f,13.f,Elapsed));
	const float Duel = Stage.bDuel && !bMagic ? 1.f : 0.f;
	const float Bind = Duel*(1.f-FMath::SmoothStep(0.f,7.f,FMath::Abs(Frame-Scene.MatchFrame)));
	const float Kneel = Duel*FMath::SmoothStep(2.f,17.f,Elapsed);
	const float Cover = FMath::SmoothStep(0.f,8.f,Frame) *
		(1.f-FMath::SmoothStep(float(Scene.LastFrame)-15.f,float(Scene.LastFrame),Frame));

	const FVector Z = FVector::UpVector;
	const FVector A = Lead.Body->GetActorLocation() + Z*22;
	const FVector B = Other.Body->GetActorLocation() + Z*(bBoss ? 42 : 21);
	const float Separation = float(FVector::Dist2D(A,B));
	const float Weight = bMagic ? FMath::Lerp(.40f,.46f,Orbit) : .5f;
	FVector Focus = FMath::Lerp(A,B,Weight);
	Focus += Z*Bind*19 + (B-A)*(.16*Kneel);
	if (bKilled) Focus = FMath::Lerp(Focus,KillPoint,(bMagic ? .06f : .35f)*Push);
	Focus -= Z*(FMath::SmoothStep(3.f,21.f,Elapsed)*(bBoss ? 108.f : 60.f));
	const float Yaw = Stage.Side * FMath::Lerp(9.f,FMath::Clamp(Scene.OrbitAngle,30.f,55.f),Orbit);
	const FVector Travel = Stage.Forward.RotateAngleAxis(Yaw+Stage.Side*Duel*Orbit*11.f,Z);
	// Keep the caster in the near third, including the longest staff-to-target span.
	const float ExtraWidth = bMagic ? Separation*.56f : Separation*.37f;
	const float Dolly = bMagic ? 89.f : bBoss ? 124.f : 94.f;
	const float Radius = (bMagic ? (bBoss ? 490.f : 397.f) : bBoss ? 418.f : 273.f) + ExtraWidth - Push*Dolly;
	const float Lift = bMagic ? FMath::Lerp(148.f,54.f,Orbit) : FMath::Lerp(bBoss ? 68.f : 55.f,bBoss ? -32.f : 18.f,Orbit);
	const FVector Desired = Focus - Travel*(Radius-19.f*Bind) + Z*(Lift-Kneel*16.f);
	const float Blend = Cover*Strength;
	FVector Eye = FMath::Lerp(View.Location,Desired,Blend);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostExecutionCamera),false,Hero);
	Params.AddIgnoredActor(Other.Body.Get());
	FHitResult Wall;
	if (Blend > .02f && GetWorld()->SweepSingleByChannel(Wall,Focus,Eye,FQuat::Identity,ECC_Camera,
		FCollisionShape::MakeSphere(11.f),Params))
	{
		if (Wall.bStartPenetrating || Wall.Distance < 61.f) Eye = View.Location;
		else Eye = Wall.Location + Wall.ImpactNormal*4;
	}
	FRotator Aim = (Focus - Eye).Rotation();
	Aim.Roll = Stage.Side * (bBoss ? 8. : 6.5) * Push;
	// At full cover the staged look-at replaces the shoulder rotation. Carry
	// only the rig's shake into that shot, never the player's aim or orbit.
	if (bKilled && Elapsed < 9.f)
	{
		const auto* Player = Cast<AGhostCharacter>(Hero);
		const auto* Feedback = Player ? Player->FindComponentByClass<UGhostCombatFeedbackComponent>() : nullptr;
		if (Feedback && Feedback->IsShaking())
		{
			const FRotator Arm = Player->GetCameraBoom()->GetSocketRotation(USpringArmComponent::SocketName);
			const FRotator Noise = (View.Rotation-Arm).GetNormalized();
			Aim += FRotator(FMath::Clamp(Noise.Pitch,-4.,4.), FMath::Clamp(Noise.Yaw,-3.,3.), FMath::Clamp(Noise.Roll,-2.,2.));
		}
	}
	View.Rotation = FQuat::Slerp(View.Rotation.Quaternion(),Aim.Quaternion(),Blend).Rotator();
	View.Location = Eye;
	View.FOV = FMath::Lerp(View.FOV,(bMagic ? 76.f : bBoss ? 71.f : 65.f) - Push*(bMagic ? 6.f : 8.f) - Bind*4.f,Blend);
	if (GhostFeedback::ScreenFX() && Elapsed >= 0.f && Elapsed < 2.3f)
	{
		const float Flash = 1.f-FMath::SmoothStep(.26f,2.3f,Elapsed);
		auto& PP = View.PostProcessSettings;
		PP.bOverride_ColorSaturation = true;
		PP.ColorSaturation = FVector4(1.f-Flash,1.f-Flash,1.f-Flash,1.f);
		PP.bOverride_VignetteIntensity = true;
		PP.VignetteIntensity = .36f + Flash*.47f;
		View.PostProcessBlendWeight = FMath::Max(View.PostProcessBlendWeight,Flash);
	}
	return true;
}
