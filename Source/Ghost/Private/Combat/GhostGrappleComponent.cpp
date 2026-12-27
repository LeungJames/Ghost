#include "Combat/GhostGrappleComponent.h"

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
#include "../Feedback/GhostSurfaceBatch.h"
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
	return FMath::Max(0.f,float(Ready-GetWorld()->GetTimeSeconds()));
}

bool UGhostGrappleComponent::TryLaunch()
{
	auto* C = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	const auto* Party = GetOwner()->FindComponentByClass<UGhostPartyComponent>();
	if (Pulling() || !C || !C->Targeting || C->IsFrozen() || C->IsStunned() || (Party && Party->IsMage()) ||
		UGhostExecutionComponent::Occupied(GetOwner())) return false;
	if (C->Active && (C->Active->bUninterruptible || C->Active->LinkFrom < 0 || C->Frame < C->Active->LinkFrom)) return false;
	const bool bAir = C->Movement->IsFalling();
	if (bAir ? bAirSpent : Cooldown()>0.f) return false;
	auto* Hero = C->Character.Get();
	auto* Other = C->Targeting->SelectTarget(Hero->GetControlRotation().Vector(),false,C->Target.Get(),Range);
	if (!Other || FGhostThreat::IsSpecialAttack(Other) || UGhostExecutionComponent::Protected(Other)) return false;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = ImmuneUntil.CreateIterator(); It; ++It)
		if (!It.Key().IsValid() || It.Value() <= Now) It.RemoveCurrent();
	if (ImmuneUntil.Contains(Other)) return false;
	bPullSelf = Other->FindComponentByClass<UGhostPoiseComponent>() != nullptr;
	const FVector Aim = (Other->GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal2D();
	Stop = bPullSelf ? Hero->GetSimpleCollisionRadius()+Other->GetSimpleCollisionRadius()+FMath::Max(12.f,C->SelectedSet()->ChaseGap) : 120.f;
	const float Distance = Hero->GetHorizontalDistanceTo(Other);
	if ((!bPullSelf && Hero->GetDistanceTo(Other)<Stop-15.f) || Aim.IsNearlyZero()) return false;
	if (bPullSelf) Stop = FMath::Min(Stop,Distance);
	C->FinishMove(false);
	C->Pending = {};
	C->ClearCounter();
	C->ResetDirection();
	C->bShootDown = false;
	C->Target = Other;
	C->Movement->StopMovementImmediately();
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
		C->SetHang(Duration);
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
	if (Surface) Surface->ClearAllMeshSections();
	Duration = 0.f;
	Target.Reset();
}

void UGhostGrappleComponent::Cancel()
{
	EndTether();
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
	if (!Enemy || FGhostThreat::IsSpecialAttack(Other) || Enemy->Health->IsDead() || UGhostExecutionComponent::Protected(Other) ||
		C.IsStunned() || Hero->GetDistanceTo(Other)>Range+50.f ||
		(C.Targeting->GetLockedTarget() && C.Targeting->GetLockedTarget()!=Other)) return Abort();
	FCollisionQueryParams Q(SCENE_QUERY_STAT(GhostChainLOS),false,Hero);
	Q.AddIgnoredActor(Other);
	if (GetWorld()->LineTraceTestByChannel(Hero->GetActorLocation(),Other->GetActorLocation(),ECC_Visibility,Q)) return Abort();
	Elapsed += Delta;
	if (Elapsed <= GhostChain::CatchTime)
	{
		GhostChain::Pose(*Hero, HeroPose, CastAndReel, 74.f + 8.f * Elapsed / GhostChain::CatchTime);
		if (FApp::CanEverRender() && Elapsed > GhostChain::Windup) Draw(*Hero,*Other);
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
			C.SetHang(Duration - Elapsed + .05f);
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
				Enemy->SetHang(Duration);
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
		// The capsule travels with the leap. Finish at chest height, leaving the
		// grounded target untouched. The crest adds lift even at point-blank range.
		const FVector Aim = UGhostTargetingComponent::AimPoint(*Other) - StandOff;
		Destination = FMath::Lerp(Departure, Aim, FMath::SmoothStep(0.f,1.f,T));
		Destination.Z = FMath::Lerp(Departure.Z,Aim.Z,T) + 4.f*T*(1.f-T)*76.f;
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
	if (bPullSelf)
	{
		AirTarget = Other;
		C.SetHang(.36f);
	}
	else if (bAir)
	{
		C.SetHang(.19f);
		Enemy->SetHang(.22f);
	}
	GhostFeedback::Sound(Hero,TEXT("MorphIce"),Mover.GetActorLocation(),.45f,1.16f);
}

void UGhostGrappleComponent::Draw(ACharacter& Hero,ACharacter& Other)
{
	if (!Surface)
	{
		Surface = NewObject<UProceduralMeshComponent>(&Hero,NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCanEverAffectNavigation(false);
		Surface->RegisterComponent();
		const auto& Style = Hero.FindComponentByClass<UGhostCombatComponent>()->MoveSet->Style;
		Surface->SetMaterial(0,Style.Slash);
		Surface->SetMaterial(1,Style.Glow);
	}
	GhostSlash::FBatch Ink, Glow;
	const FVector Start = Hero.GetMesh()->GetSocketLocation(TEXT("hand_l"));
	const float Reach = FMath::Clamp((Elapsed-GhostChain::Windup)/(GhostChain::CatchTime-GhostChain::Windup),0.f,1.f);
	const FVector End = FMath::Lerp(Start,GhostChain::HookPoint(Other,bPullSelf),Reach);
	const FVector Dir = (End-Start).GetSafeNormal();
	const FVector Up = Dir.Cross(Hero.GetActorRightVector()).GetSafeNormal();
	const FVector Normal = Up.Cross(Dir);
	const int32 N = FMath::Clamp(FMath::CeilToInt((End-Start).Size()/13.),1,132);
	const FLinearColor Pale(.68f,.91f,1.f), Iron(.025f,.034f,.057f), Frost(.08f,.55f,1.f);
	const float Snap = FMath::Clamp((Elapsed - GhostChain::CatchTime)/.13f, 0.f, 1.f);
	const float Tension = FMath::SmoothStep(.75f,1.f,Reach);
	// A tightening line and a single returning pulse make contact readable.
	Glow.Halo(Start,Normal*16.,Up*16.,Frost,.58f);
	Glow.Ring(Start+Dir*5.,Normal,Up,7.f+Reach*2.f,1.2f,Frost,Pale,.72f);
	if (bCaught)
	{
		Glow.Ring(End-Dir*12.,Normal,Up,9.f+Snap*32.f,3.f,Frost,Pale,1.f-Snap);
		Glow.Star(End-Dir*12.,Up*55.,Normal*6.,Pale,1.f-Snap);
		Glow.Star(End-Dir*12.,Normal*44.,Up*4.,Pale,1.f-Snap);
	}
	for (int32 I=0; I<N; ++I)
	{
		const float T = (I+.5f)/N;
		const FVector At = FMath::Lerp(Start,End,T)-Up*(FMath::Sin(T*UE_PI)*(1.5f+10.f*(1.f-Tension)));
		const float Pulse = Tension * (1.f-Snap) * FMath::Max(0.f,1.f-7.f*FMath::Abs(T+Snap-1.f));
		if (Pulse > 0.f) Glow.Star(At,Dir*18.,Up*6.,Frost,Pulse);
		const FVector Y = (I%2 ? Normal : Up);
		for (int32 J=0; J<=12; ++J)
		{
			const float Angle = UE_TWO_PI*J/12.f;
			const FVector Edge = Dir*(FMath::Cos(Angle)*9.)+Y*(FMath::Sin(Angle)*4.5);
			Ink.Point(At+Edge*.48,Iron,.96f);
			Ink.Point(At+Edge,Iron,1.f);
			Ink.Point(At+Edge*1.12,Pale,.94f);
			if (J) Ink.Bridge(3);
		}
	}
	for (float S : {-1.f,1.f})
	{
		const FVector Hook = End+Normal*(S*12)-Dir*9.;
		Glow.Star(Hook,Dir*24+Normal*(S*14),Up*7,Pale,1.f);
		Glow.Star(Hook+Dir*13,Dir*9-Normal*(S*10),Up*6,Pale,1.f);
	}
	Glow.Halo(End,Normal*21.,Up*21.,Pale,.67f);
	Ink.Apply(Surface,0);
	Glow.Apply(Surface,1);
}
