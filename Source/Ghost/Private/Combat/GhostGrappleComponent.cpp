#include "Combat/GhostGrappleComponent.h"
#include "Training/GhostTrainingRules.h"

#include "Characters/GhostCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostThreat.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "../Feedback/GhostGrappleVisuals.h"
#include "Feedback/GhostHandShape.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/Scene.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

namespace GhostChain
{
	constexpr float Windup = .042f;
	constexpr float CatchTime = .155f;
	constexpr float LoadTime = .04f;
	constexpr float ReleaseTime = .16f;

	// A standing duelist can see a hand coming from the front. A stagger, a
	// broken stance or being juggled is a reliable opening, even during a duel.
	bool CanBrace(const AGhostRivalCharacter& Rival, const ACharacter& Hero)
	{
		return !Rival.IsDrawing() && !Rival.Combat->IsStunned() && !Rival.Guard->IsBroken() &&
			Rival.GetCharacterMovement()->IsMovingOnGround() &&
			Rival.GetActorForwardVector().Dot((Hero.GetActorLocation() - Rival.GetActorLocation()).GetSafeNormal2D()) >=
				FMath::Cos(FMath::DegreesToRadians(Rival.Guard->HalfAngle));
	}

	FVector HookPoint(const ACharacter& Body, bool bLarge)
	{
		if (!bLarge) return Body.GetMesh()->GetSocketLocation(TEXT("spine_04"));
		return Body.GetActorLocation() + FVector::UpVector * (.56f * Body.GetSimpleCollisionHalfHeight());
	}

	// Project the stand-off point, not the opponent's feet. On a slope the
	// two capsules can be standing on different steps.
	bool LandingPoint(UCharacterMovementComponent& Movement, const ACharacter& Other, FVector& Aim)
	{
		Aim.Z += Movement.GetOwner()->GetSimpleCollisionHalfHeight() - Other.GetSimpleCollisionHalfHeight()
			+ Movement.MaxStepHeight * .4f;
		FFindFloorResult Floor;
		Movement.FindFloor(Aim, Floor, false);
		if (!Floor.IsWalkableFloor() || Cast<APawn>(Floor.HitResult.GetActor())) return false;
		const float Clearance = .5f * (UCharacterMovementComponent::MIN_FLOOR_DIST + UCharacterMovementComponent::MAX_FLOOR_DIST);
		Aim.Z += Clearance - Floor.GetDistanceToFloor();
		return true;
	}

	// Sample only the gesture within each clip. Distance changes travel time, not the
	// point at which the arm straightens, the line tightens or the fighter lets go.
	void Pose(ACharacter& Body, TWeakObjectPtr<UAnimMontage>& Track, UAnimSequence* Clip, float Key)
	{
		auto* Anim = Body.GetMesh()->GetAnimInstance();
		if (!Anim || !Clip) return;
		if (!Track.IsValid())
		{
			Track = Anim->PlaySlotAnimationAsDynamicMontage(Clip,TEXT("DefaultSlot"),.055f,.09f,1.f,1,0.f);
			if (!Track.IsValid()) return;
			Anim->Montage_SetPlayRate(Track.Get(),0.f);
		}
		Anim->Montage_SetPosition(Track.Get(), FMath::Min(Clip->GetPlayLength(), Key / float(Clip->GetSamplingFrameRate().AsDecimal())));
	}

	void Release(ACharacter* Body, TWeakObjectPtr<UAnimMontage>& Track, float BlendOut = .09f)
	{
		if (Body && Track.IsValid())
			if (auto* Anim = Body->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(BlendOut,Track.Get());
		Track.Reset();
	}
}

UGhostGrappleComponent::UGhostGrappleComponent()
{
	static ConstructorHelpers::FObjectFinder<UAnimSequence> CastClip(TEXT("/Game/Combat/Animations/AS_Arcane_skill6"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> FlyClip(TEXT("/Game/AnimationPacks/InsaneGunner/Animations/Gun_front_jump_shoot_rolling_Inplace"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> DragClip(TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/Volume2/hit_light_blow"));
	CastAndReel = CastClip.Object;
	Vault = FlyClip.Object;
	DragReaction = DragClip.Object;
	static ConstructorHelpers::FObjectFinder<UGhostHandShape> Shape(TEXT("/Game/Combat/FX/DA_SpiritHand"));
	HandShape = Shape.Object;
}

float UGhostGrappleComponent::Cooldown() const
{
	if (const auto* Lab = GhostPractice::Active(GetWorld()); Lab && Lab->bChain) return 0.f;
	return FMath::Max(0.f,float(Ready-GetWorld()->GetTimeSeconds()));
}

bool UGhostGrappleComponent::TryLaunch(FVector Input)
{
	auto* C = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	const auto* Party = GetOwner()->FindComponentByClass<UGhostPartyComponent>();
	if (Pulling() || !C || !C->Targeting || C->IsCounterShifting() || C->IsFrozen() || C->IsStunned() || (Party && Party->IsMage()) ||
		UGhostExecutionComponent::Occupied(GetOwner())) return false;
	if (C->Active && (C->Active->bUninterruptible || C->Active->LinkFrom < 0 || C->Frame < C->Active->LinkFrom)) return false;
	const bool bAir = C->Movement->IsFalling();
	if (bAir ? bAirSpent : Cooldown()>0.f) return false;
	auto* Hero = C->Character.Get();
	const FVector View = Hero->GetControlRotation().Vector().GetSafeNormal2D();
	auto* Other = C->Targeting->SelectTarget(View, false, C->Target.Get(), Range);
	// In a broadside view the opponent directly in front of the fighter can sit
	// outside the camera cone. Never override a lock or hook behind the camera.
	if (!Other && !C->Targeting->GetLockedTarget())
	{
		const FVector Facing = Hero->GetActorForwardVector();
		if (Facing.Dot(View) > 0. && Facing.Dot(View) < .99)
		{
			auto* Candidate = C->Targeting->SelectTarget(Facing, false, C->Target.Get(), Range);
			if (Candidate && View.Dot(Candidate->GetActorLocation() - Hero->GetActorLocation()) > 0.)
				Other = Candidate;
		}
	}
	if (!Other || FGhostThreat::IsSpecialAttack(Other) || UGhostExecutionComponent::Protected(Other) ||
		Hero->GetDistanceTo(Other) > Range || !C->SelectedSet()) return false;
	auto* Defender = Other->FindComponentByClass<UGhostCombatComponent>();
	if (!Defender || !Defender->Movement || !Defender->Health || Defender->Health->IsDead()) return false;
	const FVector Aim = (Other->GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal2D(
		UE_SMALL_NUMBER, Hero->GetActorForwardVector());
	// Read once before ResetDirection. A sideways flick or stick drift still
	// chases; an immovable boss always acts as an anchor.
	const bool bBoss = Defender->Poise && !Defender->UsesMeleePoise();
	bPullSelf = bBoss || Input.GetClampedToMaxSize2D(1.).Dot(Aim) > -.55;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = ImmuneUntil.CreateIterator(); It; ++It)
		if (!It.Key().IsValid() || It.Value() <= Now) It.RemoveCurrent();
	if (!bPullSelf && (ImmuneUntil.Contains(Other) || Defender->ResistsControl())) return false;
	Stop = Hero->GetSimpleCollisionRadius() + Other->GetSimpleCollisionRadius() + FMath::Max(12.f,C->SelectedSet()->ChaseGap);
	const float Distance = Hero->GetHorizontalDistanceTo(Other);
	if (!bAir && !bBoss && Defender->Movement->IsMovingOnGround() && Distance <= Stop + 8.f && Defender->LastPush <= 0.f)
		return false;
	C->ReleaseGuard();
	C->FinishMove(false);
	C->DelayedRise = {};
	if (Visuals) ClearVisuals();
	C->Pending = {};
	C->ClearCounter();
	C->ResetDirection();
	C->bShootDown = false;
	C->Target = Other;
	const double FallSpeed = C->InAirDescent() ? FMath::Min(0., C->Movement->Velocity.Z) : 0.;
	C->Movement->StopMovementImmediately();
	C->Movement->Velocity.Z = FallSpeed;
	Hero->SetActorRotation(Aim.Rotation());
	Elapsed = 0.f;
	bCaught = bDeflected = bGroundLeap = false;
	Target = Other;
	Duration = GhostChain::CatchTime + GhostChain::LoadTime + FMath::Clamp((Distance-Stop)/3900.f,bPullSelf ? .19f : .17f,.37f);
	AirTarget.Reset();
	Hero->StopJumping();
	Hero->ConsumeMovementInputVector();
	if (C->BoneImpact) C->BoneImpact->Grip = this;
	GhostChain::Pose(*Hero, HeroPose, CastAndReel, 74.f);
	// Commit a visible guard on the button edge. Do not auto-block once a
	// genuine opening expires while the hand is still travelling.
	if (auto* Rival = Cast<AGhostRivalCharacter>(Other); !bPullSelf && Rival && !Defender->IsBusy() &&
		GhostChain::CanBrace(*Rival, *Hero))
		Defender->TryStartMove(Rival->Guard->GuardMove);
	if (bAir)
	{
		bAirSpent = true;
		if (!C->InAirDescent()) C->SetHang(Duration);
	}
	else Ready = Now+GroundDelay;
	if (auto* FX = Hero->FindComponentByClass<UGhostWeaponFXComponent>())
		FX->FractureIceAlong(Hero->GetActorLocation(),Other->GetActorLocation());
	GhostFeedback::Sound(Hero,TEXT("MorphIce"),Hero->GetActorLocation(),.54f,.74f);
	return true;
}

void UGhostGrappleComponent::EndTether()
{
	if (!Pulling()) return;
	GhostChain::Release(Cast<ACharacter>(GetOwner()), HeroPose);
	GhostChain::Release(Target.Get(), DragPose);
	for (AActor* Body : {GetOwner(), static_cast<AActor*>(Target.Get())})
		if (auto* Impact = Body ? Body->FindComponentByClass<UGhostBoneImpactComponent>() : nullptr; Impact && Impact->Grip.Get() == this)
			Impact->Grip.Reset();
	if (HookLight) HookLight->SetVisibility(false);
	Duration = 0.f;
	Target.Reset();
}

void UGhostGrappleComponent::Cancel()
{
	EndTether();
	if (Visuals) ClearVisuals();
	AirTarget.Reset();
	// An execution or knockdown can take the slot before another combat tick.
	if (StowWeight > 0.f) CastChecked<AGhostCharacter>(GetOwner())->StowSheath(0.f);
	StowWeight = 0.f;
}

void UGhostGrappleComponent::Reset()
{
	Cancel();
	Ready = 0.;
	bAirSpent = false;
	ImmuneUntil.Reset();
}

bool UGhostGrappleComponent::SamplePose(const ACharacter& Body, FGhostGuardPose& Pose, FGhostGripPose& Arm) const
{
	const auto* Other = Target.Get();
	const auto* Hero = Cast<ACharacter>(GetOwner());
	if (!Hero || !Other || !Pulling()) return false;
	const float Held = Elapsed - GhostChain::CatchTime;
	const float Fade = FMath::SmoothStep(0.f,.085f,Duration-Elapsed);
	const FQuat Mesh = Body.GetMesh()->GetComponentQuat();
	const FVector Toward = (Other->GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal2D(
		UE_SMALL_NUMBER, Hero->GetActorForwardVector());
	Pose = {};
	Pose.Away = Mesh.UnrotateVector(-Toward);
	if (&Body == Other)
	{
		// The chest moves first, the hips and feet follow the pull.
		const float Strain = Fade * FMath::SmoothStep(0.f,.068f,Held);
		Pose.Lean = 26.f * Strain;
		Pose.Twist = 13.f * Strain;
		Pose.Arm = -14.f * Strain;
		if (Body.GetCharacterMovement()->IsMovingOnGround())
		{
			Pose.Drop = 11.f * Strain;
			Pose.Step = 22.f * Strain;
			Pose.StepPhase = FMath::Clamp(Held / (Duration-GhostChain::CatchTime),0.f,1.f);
		}
		return true;
	}
	const float DrawBack = bDeflected ? FMath::SmoothStep(0.f,.065f,Held) :
		FMath::SmoothStep(.01f, bPullSelf ? .17f : .117f,Held);
	const float Weight = FMath::SmoothStep(0.f,.085f,Elapsed) * Fade;
	const float Load = Weight * DrawBack;
	Pose.Lean = bPullSelf ? -14.f * Load : (bDeflected ? 18.f : 14.f) * Load - 5.f * (Weight-Load);
	Pose.Twist = -19.f * Load;
	if (Body.GetCharacterMovement()->IsMovingOnGround())
	{
		const float Coil = bPullSelf ? FMath::SmoothStep(-.064f,0.f,Held) *
			(1.f - FMath::SmoothStep(0.f,GhostChain::LoadTime,Held)) : 0.f;
		Pose.Drop = Weight * (5.f + 8.f * Coil) + Load * 9.f;
	}
	// Keep the shoulder-to-hand line aimed at the target even on a high juggle.
	// Retract the wrist to the ribs as the back foot takes the load.
	const FVector Aim = (Other->GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal(UE_SMALL_NUMBER,Toward);
	const FVector Left = Toward.Cross(FVector::UpVector);
	Arm.Weight = Weight;
	if (bGroundLeap)
		Arm.LeapPhase = FMath::Clamp((Held-GhostChain::LoadTime)/(Duration-GhostChain::CatchTime-GhostChain::LoadTime),0.f,1.f);
	Arm.Extension = Mesh.UnrotateVector(Aim * (.98f - .6f * DrawBack) - FVector::UpVector * (.25f * DrawBack));
	Arm.Pole = Mesh.UnrotateVector(Left * .78f - FVector::UpVector * .62f - Toward * .32f);
	return true;
}

void UGhostGrappleComponent::Advance(UGhostCombatComponent& C, float Delta)
{
	// The last slipstream samples drift in world space while the first air strike starts.
	if (!Pulling() && Visuals && !Visuals->Fade(Surface)) ClearVisuals();
	if (!Pulling() && StowWeight <= 0.f) return;
	StowWeight = FMath::FInterpConstantTo(StowWeight, Pulling() ? 1.f : 0.f, Delta, 14.f);
	CastChecked<AGhostCharacter>(GetOwner())->StowSheath(StowWeight);
	if (!Pulling()) return;

	auto* Other = Target.Get();
	auto* Enemy = Other ? Other->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	auto* Hero = C.Character.Get();
	auto Abort = [&]
	{
		Cancel();
		C.Pending = {};
		C.bShootDown = false;
		C.SetHang(0.f);
	};
	if (!Enemy || (!bPullSelf && Enemy->ResistsControl()) || FGhostThreat::IsSpecialAttack(Other) || Enemy->Health->IsDead() || UGhostExecutionComponent::Protected(Other) ||
		C.IsStunned() || Hero->GetDistanceTo(Other)>Range+50.f ||
		(C.Targeting->GetLockedTarget() && C.Targeting->GetLockedTarget()!=Other)) return Abort();
	FCollisionQueryParams Q(SCENE_QUERY_STAT(GhostChainLOS),false,Hero);
	Q.AddIgnoredActor(Other);
	if (GetWorld()->LineTraceTestByChannel(Hero->GetActorLocation(),Other->GetActorLocation(),ECC_Visibility,Q)) return Abort();
	Elapsed += Delta;
	if (Elapsed <= GhostChain::CatchTime)
	{
		GhostChain::Pose(*Hero, HeroPose, CastAndReel, 74.f + 8.f * Elapsed / GhostChain::CatchTime);
		if (FApp::CanEverRender()) Draw(*Hero,*Other);
		return;
	}
	const bool bAir = C.Movement->IsFalling();
	if (!bCaught && !bPullSelf && !bDeflected)
	{
		if (auto* Rival = Cast<AGhostRivalCharacter>(Other); Rival && GhostChain::CanBrace(*Rival,*Hero))
		{
			// Never cancel a live blade with the hand. Its recovery, on the
			// other hand, is a deliberate opening even if Moon faces the hero.
			const bool bCut = Enemy->Active && Enemy->Active->Hits.ContainsByPredicate(
				[Enemy](const FGhostHitWindow& Hit) { return Enemy->Frame <= Hit.End; });
			// Catch may tick before the defender on the same frame. A raised
			// blade already deflects the hand, but its lowered recovery does not.
			const bool bRaising = Enemy->Active && Enemy->CurrentMove() == Rival->Guard->GuardMove &&
				Enemy->Frame < Enemy->Active->StartFrame + Rival->Guard->Start * Enemy->Active->FPS() * Enemy->Active->Rate;
			if (bRaising || Rival->Guard->IsGuarding() || bCut)
			{
				bDeflected = true;
				Duration = GhostChain::CatchTime + GhostChain::ReleaseTime;
				GhostFeedback::Sound(Hero,TEXT("RiftCut"),GhostChain::HookPoint(*Other,false),.7f,1.23f);
			}
		}
	}
	const float Held = Elapsed - GhostChain::CatchTime;
	if (bDeflected)
	{
		GhostChain::Pose(*Hero,HeroPose,CastAndReel,82.f - 7.f * FMath::SmoothStep(0.f,GhostChain::ReleaseTime,Held));
		if (Elapsed >= Duration) return Abort();
		if (FApp::CanEverRender()) Draw(*Hero,*Other);
		return;
	}
	if (!bCaught)
	{
		bCaught = true;
		const bool bBoss = Enemy->Poise && !Enemy->UsesMeleePoise();
		const FVector Grip = GhostChain::HookPoint(*Other,bBoss);
		GhostFeedback::Sound(Hero,TEXT("IceBreak"),Grip,.46f,.83f);
		GhostFeedback::Sound(Hero,TEXT("Land"),Grip,.52f,.73f);
		Departure = (bPullSelf ? Hero : Other)->GetActorLocation();
		if (bPullSelf)
		{
			GhostFeedback::Sound(Hero,TEXT("Wind"),Departure,.48f,1.05f);
			bGroundLeap = C.Movement->IsMovingOnGround() && !bBoss && Enemy->Movement->IsMovingOnGround();
			if (bAir && !C.InAirDescent()) C.SetHang(Duration - Elapsed + .05f);
		}
		else
		{
			ImmuneUntil.Add(Other,GetWorld()->GetTimeSeconds()+Resistance);
			const float ExistingHang = Enemy->HangRemaining;
			Enemy->InterruptMove();
			if (Enemy->BoneImpact) Enemy->BoneImpact->Grip = this;
			Enemy->Movement->StopMovementImmediately();
			if (Enemy->Movement->IsFalling() && ExistingHang > 0.f) Enemy->SetHang(ExistingHang);
		}
	}
	// Renew only a short minimum while attached. An evade or wall abort
	// naturally releases it without clearing a longer hit stun or juggle.
	const bool bArriving = Elapsed >= Duration;
	const float Hold = FMath::Max(.055f,2.f*Delta);
	if (!bPullSelf)
		Enemy->StunRemaining = FMath::Max(Enemy->StunRemaining,Hold);
	if (!C.InAirDescent() && Enemy->Movement->IsFalling() && !Enemy->ResistsControl() &&
		(!bPullSelf || Enemy->IsStunned() || (Enemy->Active && Enemy->Active->Action == EGhostAction::Reaction)))
	{
		if (Enemy->HangRemaining < Hold)
			Enemy->SetHang(Hold,FMath::Clamp(float(Enemy->Movement->Velocity.Z),-25.f,120.f));
	}
	auto& Mover = bPullSelf ? *Hero : *Other;
	// Hold a short compression beat, then accelerate sharply and settle into range.
	const float T = FMath::Clamp((Held-GhostChain::LoadTime)/(Duration-GhostChain::CatchTime-GhostChain::LoadTime),0.f,1.f);
	const float Travel = FMath::SmoothStep(0.f,1.f,T*(1.46f-.46f*T));
	const FVector Bearing = (Other->GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal2D(
		UE_SMALL_NUMBER, Hero->GetActorForwardVector());
	Hero->SetActorRotation(Bearing.Rotation());
	const FVector StandOff = Bearing * Stop;
	// Directly overhead the capsules overlap in plan. Make room sideways
	// before converging vertically, keeping both steps fully swept.
	const FVector Anchor = (bPullSelf ? Other : Hero)->GetActorLocation();
	const bool bStacked = FVector::Dist2D(Departure,Anchor) < Hero->GetSimpleCollisionRadius()+Other->GetSimpleCollisionRadius()+3.f;
	const float Across = bStacked ? FMath::SmoothStep(0.f,.30f,T) : Travel;
	const float Lift = bStacked ? FMath::SmoothStep(.30f,1.f,T) : Travel;
	FVector Destination;
	if (bPullSelf)
	{
		// A ground-to-ground chase has its own landing. A launched target
		// instead holds the original aerial anchor and its attack window.
		if (Enemy->Movement->IsFalling()) bGroundLeap = false;
		FVector Aim = (bGroundLeap ? Other->GetActorLocation() : UGhostTargetingComponent::AimPoint(*Other)) - StandOff;
		if (bGroundLeap && !GhostChain::LandingPoint(*C.Movement,*Other,Aim)) return Abort();
		if (T > 0.f)
		{
			// Leave the floor with the first upward displacement, so the
			// compression pose cannot accidentally refund an aerial grapple.
			if (!bAir && Lift > 0.f)
			{
				bAirSpent = true;
				C.Movement->SetMovementMode(MOVE_Falling);
				C.SetHang(Duration-Elapsed+.05f);
			}
			// Unwind the vault during descent so the lead foot can plant
			// before the first grounded swing takes ownership of the slot.
			if (bGroundLeap && Duration-Elapsed <= .065f)
				GhostChain::Release(Hero,HeroPose,.068f);
			else
			{
				if (HeroPose.IsValid() && HeroPose->GetFirstAnimReference() != Vault.Get())
					GhostChain::Release(Hero,HeroPose);
				GhostChain::Pose(*Hero, HeroPose, Vault, 7.f + 15.f * T);
			}
		}
		// Keep vertical take-off and landing brisk, even as horizontal travel
		// eases into the strike distance. A short hop should stay low.
		const float Arc = bGroundLeap ? T : Lift;
		const float Height = bGroundLeap ? FMath::Clamp(36.f + .095f * float(FVector::Dist2D(Departure,Aim)),42.f,84.f) : 52.f;
		Destination = FMath::Lerp(Departure, Aim, Across);
		Destination.Z = FMath::Lerp(Departure.Z,Aim.Z,Lift) + 4.f*Arc*(1.f-Arc)*Height;
		if (C.InAirDescent()) Destination.Z = FMath::Min(Destination.Z, Hero->GetActorLocation().Z);
	}
	else
	{
		if (Lift > 0.f && bAir && Enemy->Movement->IsMovingOnGround())
		{
			Enemy->Movement->SetMovementMode(MOVE_Falling);
			if (!C.InAirDescent()) Enemy->SetHang(Hold);
		}
		GhostChain::Pose(*Hero, HeroPose, CastAndReel, 82.f + 13.f * FMath::SmoothStep(.012f,.145f,Held));
		GhostChain::Pose(*Other, DragPose, DragReaction, 1.f + 5.f * FMath::SmoothStep(0.f,.07f,Held) + 8.f * T);
		FVector End = Hero->GetActorLocation() + StandOff;
		if (!bAir) End.Z += Other->GetSimpleCollisionHalfHeight() - Hero->GetSimpleCollisionHalfHeight();
		Destination = FMath::Lerp(Departure, End, Across);
		Destination.Z = FMath::Lerp(Departure.Z,End.Z,Lift);
		if (!bAir && Enemy->Movement->IsMovingOnGround()) Destination.Z = Other->GetActorLocation().Z;
	}
	if (!UGhostApproachComponent::SafeStep(Mover,Destination-Mover.GetActorLocation(),Mover.GetCharacterMovement()->IsMovingOnGround()))
		return Abort();
	if (!bArriving)
	{
		if (FApp::CanEverRender()) Draw(*Hero,*Other);
		return;
	}
	// Resolve the grounded command on the arrival tick, before the attack
	// buffer is consumed. An ordinary landing also clears the air-use flag.
	if (bGroundLeap)
	{
		C.SetHang(0.f);
		C.Movement->StopMovementImmediately();
		C.Movement->SetMovementMode(MOVE_Walking);
		C.Movement->bForceNextFloorCheck = true;
	}
	// On success the scabbard can blend back into the next attack.
	EndTether();
	if (!bPullSelf) Enemy->StunRemaining = FMath::Max(Enemy->StunRemaining,.25f);
	if (C.Movement->IsFalling()) AirTarget = Other;
	if (Visuals && !Visuals->Fade(Surface)) ClearVisuals();
	if (C.Movement->IsFalling() && !C.InAirDescent())
	{
		C.SetHang(bPullSelf ? .36f : .19f);
		if (!bPullSelf && Enemy->HangRemaining < .22f) Enemy->SetHang(.22f);
		if (bPullSelf && Enemy->Movement->IsFalling() && Enemy->IsStunned() && Enemy->HangRemaining < .14f &&
			!Enemy->ResistsControl()) Enemy->SetHang(.14f);
	}
	GhostFeedback::Sound(Hero,TEXT("MorphIce"),Mover.GetActorLocation(),.45f,1.16f);
}

void UGhostGrappleComponent::ClearVisuals()
{
	if (HookLight) HookLight->SetVisibility(false);
	if (Surface) Surface->ClearAllMeshSections();
	Visuals.Reset();
}

void UGhostGrappleComponent::Draw(ACharacter& Hero,ACharacter& Other)
{
	if (Hero.GetNetMode() == NM_DedicatedServer) return;
	if (!Surface)
	{
		const auto& Style = Hero.FindComponentByClass<UGhostCombatComponent>()->MoveSet->Style;
		Surface = NewObject<UProceduralMeshComponent>(&Hero,NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0,Style.Slash);
		auto* Glass = GhostFeedback::Glass();
		Surface->SetMaterial(1,Glass ? Glass : Style.Slash.Get());
		Surface->SetMaterial(2,Style.Glow);
		Surface->RegisterComponent();
	}
	if (!Visuals) Visuals = MakeShared<FGhostGrappleVisuals>();
	const FVector Hand = Hero.GetMesh()->GetSocketLocation(TEXT("hand_l"));
	const float Charge = FMath::Min(1.f,Elapsed/GhostChain::Windup);
	const float Reach = FMath::Clamp((Elapsed-GhostChain::Windup)/(GhostChain::CatchTime-GhostChain::Windup),0.f,1.f);
	const float Held = FMath::Max(0.f,Elapsed-GhostChain::CatchTime);
	const bool bLarge = Other.GetSimpleCollisionHalfHeight() > 135.f;
	// Wrap the rib cage below the pauldrons, leaving the face and blade readable.
	const FVector Chest = GhostChain::HookPoint(Other,bLarge) - FVector::UpVector*(bLarge ? 0. : 14.);
	const FVector Point = FMath::Lerp(Hand,Chest,Reach);
	const FVector Mover = (bPullSelf ? Hero : Other).GetActorLocation();
	Visuals->Draw(Surface,{Hand,Point,Hero.GetActorRightVector(),Mover,
		Charge,Reach,Held,Held/(Duration-GhostChain::CatchTime),bPullSelf,bCaught,bDeflected,bLarge,HandShape.Get()});
	if (!GhostFeedback::Lights() || !GhostFeedback::Full())
	{
		if (HookLight) HookLight->SetVisibility(false);
		return;
	}
	if (!HookLight)
	{
		HookLight = NewObject<UPointLightComponent>(&Hero,NAME_None,RF_Transient);
		HookLight->SetMobility(EComponentMobility::Movable);
		HookLight->SetCastShadows(false);
		HookLight->SetIntensityUnits(ELightUnits::Candelas);
		HookLight->SetLightColor(FLinearColor(.012f,.19f,1.f));
		HookLight->SetAttenuationRadius(220.f);
		HookLight->RegisterComponent();
	}
	const float Flash = bCaught && GhostFeedback::Contact() ? 1.f-FMath::SmoothStep(.025f,.12f,Held) : 0.f;
	HookLight->SetWorldLocation(Point + (Hand-Point).GetClampedToMaxSize(37.) + FVector::UpVector*26.);
	HookLight->SetIntensity(Charge*(bDeflected ? 4.f*(1.f-FMath::SmoothStep(.01f,.12f,Held)) : 4.f+Flash*10.f));
	HookLight->SetVisibility(true);
}
