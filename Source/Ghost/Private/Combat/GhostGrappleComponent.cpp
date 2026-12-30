#include "Combat/GhostGrappleComponent.h"
#include "Training/GhostTrainingRules.h"

#include "Characters/GhostCharacter.h"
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
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "../Feedback/GhostGrappleVisuals.h"
#include "Components/PointLightComponent.h"
#include "Engine/Scene.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

namespace GhostChain
{
	constexpr float Windup = .055f;
	constexpr float CatchTime = .17f;

	FVector HookPoint(const ACharacter& Body, bool bLarge)
	{
		if (!bLarge) return Body.GetMesh()->GetSocketLocation(TEXT("spine_04"));
		return Body.GetActorLocation() + FVector::UpVector * (.56f * Body.GetSimpleCollisionHalfHeight());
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
		Anim->Montage_SetPosition(Track.Get(), Key / float(Clip->GetSamplingFrameRate().AsDecimal()));
	}

	void Release(ACharacter* Body, TWeakObjectPtr<UAnimMontage>& Track)
	{
		if (Body && Track.IsValid())
			if (auto* Anim = Body->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(.09f,Track.Get());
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
}

float UGhostGrappleComponent::Cooldown() const
{
	if (const auto* Lab = GhostPractice::Active(GetWorld()); Lab && Lab->bChain) return 0.f;
	return FMath::Max(0.f,float(Ready-GetWorld()->GetTimeSeconds()));
}

bool UGhostGrappleComponent::TryLaunch()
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
	if (!Other || FGhostThreat::IsSpecialAttack(Other) || UGhostExecutionComponent::Protected(Other)) return false;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = ImmuneUntil.CreateIterator(); It; ++It)
		if (!It.Key().IsValid() || It.Value() <= Now) It.RemoveCurrent();
	if (ImmuneUntil.Contains(Other)) return false;
	const auto* Defender = Other->FindComponentByClass<UGhostCombatComponent>();
	if (Defender && Defender->UsesMeleePoise() && Defender->ResistsControl()) return false;
	bPullSelf = Defender && Defender->Poise && !Defender->UsesMeleePoise();
	const FVector Aim = (Other->GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal2D();
	Stop = bPullSelf ? Hero->GetSimpleCollisionRadius()+Other->GetSimpleCollisionRadius()+FMath::Max(12.f,C->SelectedSet()->ChaseGap) : 120.f;
	const float Distance = Hero->GetHorizontalDistanceTo(Other);
	if ((!bPullSelf && Hero->GetDistanceTo(Other)<Stop-15.f) || Aim.IsNearlyZero()) return false;
	if (bPullSelf) Stop = FMath::Min(Stop,Distance);
	C->ReleaseGuard();
	C->FinishMove(false);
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
	bCaught = false;
	Target = Other;
	Duration = GhostChain::CatchTime + FMath::Clamp((Distance-Stop)/3100.f,bPullSelf ? .27f : .21f,.48f);
	AirTarget.Reset();
	Hero->StopJumping();
	Hero->ConsumeMovementInputVector();
	GhostChain::Pose(*Hero, HeroPose, CastAndReel, 74.f);
	if (bAir)
	{
		bAirSpent = true;
		if (!C->InAirDescent()) C->SetHang(Duration);
	}
	else Ready = Now+GroundDelay;
	GhostFeedback::Sound(Hero,TEXT("MorphIce"),Hero->GetActorLocation(),.54f,.74f);
	return true;
}

void UGhostGrappleComponent::EndTether()
{
	if (!Pulling()) return;
	GhostChain::Release(Cast<ACharacter>(GetOwner()), HeroPose);
	GhostChain::Release(Target.Get(), DragPose);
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
	if (!bCaught)
	{
		bCaught = true;
		GhostFeedback::Sound(Hero,TEXT("IceBreak"),GhostChain::HookPoint(*Other,bPullSelf),.31f,1.26f);
		Departure = (bPullSelf ? Hero : Other)->GetActorLocation();
		if (bPullSelf)
		{
			GhostFeedback::Sound(Hero,TEXT("Wind"),Departure,.38f,1.29f);
			GhostChain::Release(Hero, HeroPose);
			bAirSpent = true;
			C.Movement->SetMovementMode(MOVE_Falling);
			if (!C.InAirDescent()) C.SetHang(Duration - Elapsed + .05f);
		}
		else
		{
			ImmuneUntil.Add(Other,GetWorld()->GetTimeSeconds()+Resistance);
			Enemy->InterruptMove();
			Enemy->Movement->StopMovementImmediately();
			Enemy->StunRemaining = FMath::Max(Enemy->StunRemaining,Duration+.08f);
			if (bAir || Enemy->Movement->IsFalling())
			{
				Enemy->Movement->SetMovementMode(MOVE_Falling);
				if (!C.InAirDescent()) Enemy->SetHang(Duration);
			}
		}
	}
	auto& Mover = bPullSelf ? *Hero : *Other;
	const float T = FMath::Clamp((Elapsed-GhostChain::CatchTime)/(Duration-GhostChain::CatchTime),0.f,1.f);
	const FVector StandOff = Hero->GetActorForwardVector() * Stop;
	FVector Destination;
	if (bPullSelf)
	{
		GhostChain::Pose(*Hero, HeroPose, Vault, 7.f + 15.f * T);
		// A fresh vault can crest above its anchor. Once the first three swings
		// are spent, the arc must not lift the capsule against the ongoing fall.
		const FVector Aim = UGhostTargetingComponent::AimPoint(*Other) - StandOff;
		Destination = FMath::Lerp(Departure, Aim, FMath::SmoothStep(0.f,1.f,T));
		Destination.Z = FMath::Lerp(Departure.Z,Aim.Z,T) + 4.f*T*(1.f-T)*76.f;
		if (C.InAirDescent()) Destination.Z = FMath::Min(Destination.Z, Hero->GetActorLocation().Z);
	}
	else
	{
		GhostChain::Pose(*Hero, HeroPose, CastAndReel, 82.f + 13.f * T);
		GhostChain::Pose(*Other, DragPose, DragReaction, 1.f + 14.f * T);
		Destination = FMath::Lerp(Departure, Hero->GetActorLocation()+StandOff, FMath::SmoothStep(0.f,1.f,T));
		if (!bAir && Enemy->Movement->IsMovingOnGround()) Destination.Z = Other->GetActorLocation().Z;
	}
	if (!UGhostApproachComponent::SafeStep(Mover,Destination-Mover.GetActorLocation(),Mover.GetCharacterMovement()->IsMovingOnGround()))
		return Abort();
	if (Elapsed < Duration)
	{
		if (FApp::CanEverRender()) Draw(*Hero,*Other);
		return;
	}
	// On success the scabbard can blend back into the next attack.
	EndTether();
	if (bAir) AirTarget = Other;
	if (Visuals && !Visuals->Fade(Surface)) ClearVisuals();
	if (bPullSelf)
	{
		AirTarget = Other;
		if (!C.InAirDescent()) C.SetHang(.36f);
	}
	else if (bAir && !C.InAirDescent())
	{
		C.SetHang(.19f);
		Enemy->SetHang(.22f);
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
	const FVector Point = FMath::Lerp(Hand,GhostChain::HookPoint(Other,bPullSelf),Reach);
	const FVector Mover = (bPullSelf ? Hero : Other).GetActorLocation();
	Visuals->Draw(Surface,{Hand,Point,Hero.GetActorRightVector(),Mover,
		Charge,Reach,Held,Held/(Duration-GhostChain::CatchTime),bPullSelf,bCaught});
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
		HookLight->SetLightColor(FLinearColor(.035f,.57f,1.f));
		HookLight->SetAttenuationRadius(220.f);
		HookLight->RegisterComponent();
	}
	const float Flash = bCaught && GhostFeedback::Contact() ? 1.f-FMath::SmoothStep(.025f,.12f,Held) : 0.f;
	HookLight->SetWorldLocation(Point + (Hand-Point).GetClampedToMaxSize(37.) + FVector::UpVector*26.);
	HookLight->SetIntensity(Charge*(3.f+Flash*15.f));
	HookLight->SetVisibility(true);
}
