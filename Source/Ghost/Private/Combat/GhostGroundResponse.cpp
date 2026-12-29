#include "Combat/GhostCombatComponent.h"

#include "Animation/AnimSequence.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostWarpComponent.h"
#include "Components/CapsuleComponent.h"
#include "Curves/CurveFloat.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/RootMotionSource.h"

namespace GhostGround
{
	// Only an unambiguous rear contact can substitute for an ordinary reaction.
	// Keep the hit bone for the regional impulse and preserve explicitly directed attacks.
	static UAnimSequence* RearVariant(const FGhostReactionSet& Set, const FGhostMoveDefinition& Move,
		const FGhostHitWindow& Hit, double FromBehind, bool bAir)
	{
		using R = EGhostReactionType;
		if (FromBehind < .7071 || Move.bAir != bAir || Hit.LaunchSpeed > 0.f ||
			(Hit.Shape != EGhostHitShape::Blade && Hit.Shape != EGhostHitShape::Fist) ||
			(Hit.Reaction.Type != R::Default && Hit.Reaction.Type != R::Medium &&
				!(bAir && Hit.Reaction.Type == R::Air))) return nullptr;

		auto* Alt = bAir ? Set.AirBack.Get() : Set.GroundBack.Get();
		const auto* Base = Move.Animation.Get();
		if (!Alt || !Base || Base->GetSkeleton() != Alt->GetSkeleton() || Alt->bEnableRootMotion ||
			Alt->GetSamplingFrameRate() != Base->GetSamplingFrameRate() || Alt->GetNumberOfSampledKeys() <= Move.EndFrame ||
			Base->GetAdditiveAnimType() != Alt->GetAdditiveAnimType()) return nullptr;
		if (bAir) return Alt->GetAdditiveAnimType() == AAT_None && Alt->bForceRootLock ? Alt : nullptr;
		return Alt->GetAdditiveAnimType() == AAT_LocalSpaceBase && Alt->IsValidAdditive() ? Alt : nullptr;
	}

	static EGhostReactionType Direction(const ACharacter& Defender, FVector Away,
		const FGhostHitWindow& Hit, const FGhostHitContext* Contact)
	{
		using R = EGhostReactionType;
		if (Hit.LaunchSpeed > 0.f) return R::Launch;
		if (Hit.Reaction.Type == R::Slam) return R::Slam;
		if (Defender.GetCharacterMovement()->IsFalling())
		{
			if (!Contact) return R::Air;
			// Read the force in the defender's frame. A straight jab has little
			// lateral travel, but the hand tells us which shoulder takes the hit.
			const FVector Right = Defender.GetActorRightVector();
			double Push = Contact->SlashDirection.Dot(Right);
			if (Hit.Shape == EGhostHitShape::Fist)
			{
				if (Contact->SourceBone == TEXT("hand_l") || Contact->SourceBone == TEXT("hand_r"))
					Push = (Contact->SourceBone == TEXT("hand_l") ? 1. : -1.) *
						FVector::CrossProduct(FVector::UpVector, Away).Dot(Right);
				else return R::Air;
			}
			if (FMath::Abs(Push) < .25) return R::Air;
			return Push < 0. ? R::AirLeft : R::AirRight;
		}
		if (Hit.Reaction.Type != R::Medium && Hit.Reaction.Type != R::Default) return Hit.Reaction.Type;

		// Read the incoming side in defender space. Prefer the real contact for a head-on sweep.
		const FVector Right = Defender.GetActorRightVector();
		double Side = -Away.Dot(Right);
		if (Contact && FMath::Abs(Side) < .25)
		{
			Side = (Contact->ImpactPoint - Defender.GetActorLocation()).Dot(Right) / Defender.GetSimpleCollisionRadius();
			if (FMath::Abs(Side) < .12) Side = -Contact->SlashDirection.Dot(Right);
		}
		if (FMath::Abs(Side) < .12) return Hit.Reaction.Type;
		return Side < 0. ? R::LightLeft : R::LightRight;
	}

	static float Unobstructed(const ACharacter& Fighter, FVector Direction, float Distance)
	{
		const UCapsuleComponent* Capsule = Fighter.GetCapsuleComponent();
		const auto Origin = Fighter.GetActorLocation();
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostGroundSlide), false, &Fighter);
		FHitResult Hit;
		if (Fighter.GetWorld()->SweepSingleByChannel(Hit, Origin, Origin + Direction * Distance,
			FQuat::Identity, Capsule->GetCollisionObjectType(), Capsule->GetCollisionShape(), Query,
			FCollisionResponseParams(Capsule->GetCollisionResponseToChannels())))
			return FMath::Max(0.f, Hit.Distance - 1.f);
		return Distance;
	}
}

void UGhostCombatComponent::ResolveReaction(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact, FName Previous)
{
	const FVector Back = -Character->GetActorForwardVector();
	const FVector Away = Attacker ? (Character->GetActorLocation() - Attacker->GetActorLocation()).GetSafeNormal2D(UE_SMALL_NUMBER, Back) : Back;
	auto Type = GhostGround::Direction(*Character, Away, Hit, Contact);
	if (Hit.Rebound.Height > 0.f && TryRebound(Attacker, Hit, Contact))
	{
		Type = EGhostReactionType::Launch;
	}
	else if (Hit.LaunchSpeed > 0.f)
	{
		Movement->SetMovementMode(MOVE_Falling);
		Movement->Velocity = FVector(0, 0, Hit.LaunchSpeed);
	}
	else if (Hit.Reaction.PushDistance <= 0.f && Hit.Knockback > 0.f && Movement->IsMovingOnGround())
	{
		// Existing moves without a grounded slide still support the airborne knockback.
		Movement->Velocity = Away * Hit.Knockback;
		Movement->Velocity.Z = 160.f;
		Movement->SetMovementMode(MOVE_Falling);
	}
	else
	{
		Movement->Velocity.X = Movement->Velocity.Y = 0;
		if (Movement->IsFalling() && Type == EGhostReactionType::Slam)
			Movement->Velocity.Z = FMath::Min(Movement->Velocity.Z, -900.);
	}
	if (!MoveSet) return;
	const FName* Mapped = MoveSet->Reactions.Moves.Find(Type);
	// A second sweep from the same side can arrive at maximum bend. Recoil
	// backwards instead of blending the already bent pose back into itself.
	if ((Type == EGhostReactionType::AirLeft || Type == EGhostReactionType::AirRight) &&
		(!Mapped || *Mapped == Previous))
		Mapped = MoveSet->Reactions.Moves.Find(EGhostReactionType::Air);
	const auto* Move = Mapped ? MoveSet->Find(*Mapped) : nullptr;
	if (!Move || Move->Action != EGhostAction::Reaction)
		Move = MoveSet->Find(Movement->IsFalling() ? MoveSet->AirHit : MoveSet->GroundHit);
	if (!Move || Move->Action != EGhostAction::Reaction) return;
	const double RearDot = Character->GetActorForwardVector().Dot(Away);
	auto* Rear = GhostGround::RearVariant(MoveSet->Reactions, *Move, Hit, RearDot, Movement->IsFalling());
	if (!StartMove(MoveSet, Move->ID, false, false, nullptr, false, Rear)) return;
	SlideOnGround(Away,Hit.Reaction);
}

void UGhostCombatComponent::PlayDeflection(UAnimSequence* Clip, float StartSeconds, float StunSeconds,
	FVector Away, float Distance, float TravelSeconds)
{
	InterruptMove();
	StunRemaining = StunSeconds;
	if (MoveSet && StartMove(MoveSet,MoveSet->GroundHit,false,false,nullptr,false,Clip,StartSeconds,StunSeconds))
		bShortReaction = true;
	BeginRecoil(Away, Distance, TravelSeconds);
}

float UGhostCombatComponent::BeginRecoil(FVector Away, float Distance, float Seconds)
{
	StopStep();
	LastPush = 0.f;
	if (!Movement->IsMovingOnGround() || Distance <= 0.f || Seconds <= 0.f) return 0.f;
	Movement->StopMovementImmediately();
	Away = Away.GetSafeNormal2D(UE_SMALL_NUMBER,-Character->GetActorForwardVector());

	// The capsule sweep stops a slide at a wall. Probe the floor along the
	// route too so the override cannot send a staggered fighter off a ledge.
	const FVector Start = Character->GetActorLocation();
	const FVector Down = FVector::UpVector * (Character->GetSimpleCollisionHalfHeight() + 36.f);
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostRecoilFloor), false, Character);
	FGhostReactionSettings Slide;
	Slide.PushSeconds = Seconds;
	Slide.PushDistance = 0.f;
	const int32 Steps = FMath::CeilToInt(Distance / 12.f);
	for (int32 Index = 1; Index <= Steps; ++Index)
	{
		const float Travel = Distance * Index / Steps;
		const FVector At = Start + Away * Travel;
		FHitResult Ground;
		if (!GetWorld()->LineTraceSingleByChannel(Ground, At, At-Down, ECC_Visibility, Query) ||
			!Movement->IsWalkable(Ground)) break;
		Slide.PushDistance = Travel;
	}
	SlideOnGround(Away, Slide);
	return LastPush;
}

void UGhostCombatComponent::SlideOnGround(FVector Away, const FGhostReactionSettings& Slide)
{
	if (!Movement->IsMovingOnGround() || Slide.PushDistance <= 0.f || Slide.PushSeconds <= 0.f) return;
	LastPush = GhostGround::Unobstructed(*Character, Away, Slide.PushDistance);
	if (LastPush <= UE_KINDA_SMALL_NUMBER) return;
	if (MotionID) StopStep();

	// A position curve reaches the same endpoint even when a tick crosses the last key.
	// CharacterMovement still owns floor following, collisions and any interruption.
	if (!SlideEase)
	{
		SlideEase = NewObject<UCurveFloat>(this);
		for (int32 I = 0; I <= 8; ++I)
		{
			const float T = I / 8.f;
			SlideEase->FloatCurve.AddKey(T, T * (2.f - T));
		}
	}
	Character->ConsumeMovementInputVector();
	auto SlideSource = MakeShared<FRootMotionSource_MoveToDynamicForce>();
	SlideSource->InstanceName = TEXT("GhostSlide");
	SlideSource->Priority = 500;
	SlideSource->AccumulateMode = ERootMotionAccumulateMode::Override;
	SlideSource->Settings.SetFlag(ERootMotionSourceSettingsFlags::IgnoreZAccumulate);
	SlideSource->StartLocation = Character->GetActorLocation();
	SlideSource->InitialTargetLocation = SlideSource->TargetLocation = SlideSource->StartLocation + Away * LastPush;
	SlideSource->TimeMappingCurve = SlideEase;
	SlideSource->bRestrictSpeedToExpected = true;
	SlideSource->Duration = Slide.PushSeconds;
	SlideSource->FinishVelocityParams.Mode = ERootMotionFinishVelocityMode::ClampVelocity;
	SlideSource->FinishVelocityParams.ClampVelocity = 0.f;
	MotionID = Movement->ApplyRootMotionSource(SlideSource);
}

void UGhostCombatComponent::StopStep()
{
	if (!MotionID) return;
	// Removing a previous step must not zero the next hit's launch velocity.
	if (auto Step = Movement->GetRootMotionSourceByID(MotionID))
		Step->FinishVelocityParams.Mode = ERootMotionFinishVelocityMode::MaintainLastRootMotionVelocity;
	Movement->RemoveRootMotionSourceByID(MotionID);
	MotionID = 0;
	Movement->Velocity.X = Movement->Velocity.Y = 0;
}

void UGhostCombatComponent::PreparePursuit(ACharacter* Previous, float Pushed)
{
	auto& M = Playing;
	if (Pushed <= 0.f || ActiveSet->PursuitLimit <= 0.f || M.bAir || M.Hits.IsEmpty() ||
		(M.Action != EGhostAction::Strike && M.Action != EGhostAction::Launcher) ||
		M.RetreatDistance > 0.f || M.TravelDelay > 0.f || M.Distance < 0.f) return;
	if (Target.IsValid() && Target.Get() != Previous) return; // A new opponent gets only the ordinary approach.
	const auto Toward = Target.IsValid() ?
		(Target->GetActorLocation() - Character->GetActorLocation()).GetSafeNormal2D() : FVector::ZeroVector;
	if (Toward.IsNearlyZero() || AttackDirection.Dot(Toward) < -.25 || !Target->GetCharacterMovement()->IsMovingOnGround())
	{
		// A reverse input, death or occlusion can still lead to an in-place swing.
		M.Warp.bEnabled = false;
		M.Distance = 0.f;
		return;
	}
	// Raise the *cap* on a single, already legal follow-up. Both controllers still
	// clamp to the actual capsule gap. No displacement runs while waiting for input.
	const float Extra = FMath::Min(Pushed, ActiveSet->PursuitLimit);
	M.Warp.MaxDistance += Extra;
	M.Distance += Extra;
	const float Windup = M.SecondsTo(M.Hits[0].Start);
	if (Windup > 0.f) M.TravelSeconds = FMath::Min(M.TravelSeconds, Windup);
	bPursuing = true;
}

void UGhostCombatComponent::UpdatePursuit()
{
	if (!bPursuing) return;
	if (Frame >= Active->Hits[0].Start)
	{
		bPursuing = false;
		return;
	}
	const auto* Focus = Target.Get();
	const auto* HP = Focus ? Focus->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	const auto* Locked = Targeting ? Targeting->GetLockedTarget() : nullptr;
	if (HP && !HP->IsDead() && (!Locked || Locked == Focus) && Focus->GetCharacterMovement()->IsMovingOnGround())
	{
		const auto Start = Character->GetActorLocation();
		const auto End = Focus->GetActorLocation();
		const auto Direction = CastChecked<AGhostCharacter>(Character)->GetCombatDirection();
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostPursuit), false, Character);
		Query.AddIgnoredActor(Focus);
		if (Direction.Dot((End - Start).GetSafeNormal2D()) >= -.25 &&
			!GetWorld()->LineTraceTestByChannel(Start, End, ECC_Visibility, Query)) return;
	}
	bPursuing = false;
	StopStep();
	if (Approach) Approach->Track(0.f);
	if (Warp) Warp->CancelApproach();
}
