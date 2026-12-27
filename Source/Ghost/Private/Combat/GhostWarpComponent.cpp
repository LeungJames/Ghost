#include "Combat/GhostWarpComponent.h"

#include "Combat/GhostHealthComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/Data/GhostWarpSettings.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "MotionWarpingAdapter.h"
#include "RootMotionModifier_SkewWarp.h"

namespace GhostWarp
{
	static const FName TargetName(TEXT("GhostStrike"));
	static TAutoConsoleVariable<int32> Enabled(TEXT("Ghost.Combat.Warp"), 1,
		TEXT("Use Motion Warping for matching ground strikes. Set to 0 to use the original clip and dash."));
}

bool FGhostWarpSettings::IsValidFor(const FGhostMoveDefinition& Move) const
{
	return !Move.bAir && (Move.Action == EGhostAction::Strike || Move.Action == EGhostAction::Launcher)
		&& !Move.Hits.IsEmpty() && Move.Animation && Source.Get() == Move.Animation.Get()
		&& Animation && Animation->HasRootMotion() && Animation->GetSkeleton() == Move.Animation->GetSkeleton()
		&& Animation->GetSamplingFrameRate() == Move.Animation->GetSamplingFrameRate()
		&& Animation->GetNumberOfSampledKeys() == Move.Animation->GetNumberOfSampledKeys()
		&& Move.StartFrame >= 0 && EndFrame > Move.StartFrame && EndFrame <= Move.EndFrame
		&& Move.EndFrame < Animation->GetNumberOfSampledKeys() && Move.FPS() > 0.f && Move.Rate > 0.f
		&& MaxDistance > 0.f && StandOff >= 0.f && MissDistance >= 0.f && MissDistance <= MaxDistance;
}

UAnimMontage* UGhostWarpComponent::TryPlay(const FGhostMoveDefinition& Move, ACharacter* Target, FVector Direction)
{
	Stop();
	const FGhostWarpSettings& Warp = Move.Warp;
	if (!Warp.bEnabled || GhostWarp::Enabled.GetValueOnGameThread() == 0 || !Warp.IsValidFor(Move)) return nullptr;
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	if (FMotionWarpingCVars::CVarMotionWarpingDisable.GetValueOnGameThread() != 0) return nullptr;
#endif

	auto* Fighter = Cast<ACharacter>(GetOwner());
	auto* Movement = Fighter ? Fighter->GetCharacterMovement() : nullptr;
	auto* Anim = Fighter && Fighter->GetMesh() ? Fighter->GetMesh()->GetAnimInstance() : nullptr;
	if (!Anim || !Movement || !Movement->IsMovingOnGround() || !GetOwnerAdapter()
		|| !Movement->ProcessRootMotionPreConvertToWorld.IsBoundToObject(GetOwnerAdapter())) return nullptr;

	const float Start = Move.StartFrame / Move.FPS();
	const float End = Warp.EndFrame / Move.FPS();
	// A shortened warp window must not release unscaled root motion into the recovery.
	const FTransform Tail = UMotionWarpingUtilities::ExtractRootMotionFromAnimation(
		Warp.Animation, End, Move.EndFrame / Move.FPS());
	if (!Tail.GetTranslation().IsNearlyZero(.5) || !Tail.GetRotation().IsIdentity(.001)) return nullptr;

	Instance = Anim;
	PreviousMode = Anim->RootMotionMode;
	Anim->SetRootMotionMode(ERootMotionMode::RootMotionFromMontagesOnly);
	UAnimMontage* Montage = Anim->PlaySlotAnimationAsDynamicMontage(Warp.Animation, TEXT("DefaultSlot"),
		Move.BlendIn, Move.BlendOut, Move.Rate, 1, 0.f, Start);
	AttackMontage = Montage;
	// The character adapter supplies the dynamic montage, not its source sequence, as the context.
	const FAnimMontageInstance* RootInstance = Fighter->GetRootMotionAnimMontageInstance();
	if (!Montage || !RootInstance || RootInstance->Montage != Montage
		|| !URootMotionModifier_SkewWarp::AddRootMotionModifierSkewWarp(this, Montage, Start, End,
			GhostWarp::TargetName, EWarpPointAnimProvider::None, FTransform::Identity, NAME_None, true, true, false))
	{
		if (Montage) Anim->Montage_Stop(0.f, Montage);
		Stop();
		return nullptr;
	}

	Origin = Fighter->GetActorLocation();
	AimDirection = Direction.GetSafeNormal2D();
	if (AimDirection.IsNearlyZero()) AimDirection = Fighter->GetActorForwardVector().GetSafeNormal2D();
	MaxDistance = Warp.MaxDistance;
	StandOff = Warp.StandOff;
	LockTime = FMath::Min(End, Move.Hits[0].Start / Move.FPS());
	Focus = Target;
	if (Focus.IsValid())
	{
		UpdateTarget(this);
		OnPreUpdate.AddUniqueDynamic(this, &UGhostWarpComponent::UpdateTarget);
	}
	else
	{
		SetDestination(*Fighter, Warp.MissDistance);
	}
	return Montage;
}

float UGhostWarpComponent::GetDistanceMoved() const
{
	return AttackMontage.IsValid() && GetOwner() ? float(FVector::Dist2D(Origin, GetOwner()->GetActorLocation())) : 0.f;
}

void UGhostWarpComponent::UpdateTarget(UMotionWarpingComponent* Component)
{
	if (!Instance.IsValid() || !AttackMontage.IsValid()) return;
	auto* Fighter = CastChecked<ACharacter>(GetOwner());
	if (FindWarpTarget(GhostWarp::TargetName) && Instance->Montage_GetPosition(AttackMontage.Get()) >= LockTime)
	{
		// Keep the previous endpoint through hit-stop and knockback.
		return;
	}

	ACharacter* Other = Focus.Get();
	const auto* Health = Other ? Other->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	if (!Other || (Health && Health->IsDead()))
	{
		SetDestination(*Fighter, 0.f);
		return;
	}
	const FVector Offset = Other->GetActorLocation() - Fighter->GetActorLocation();
	const FVector Heading = Offset.GetSafeNormal2D();
	if (Heading.IsNearlyZero() || Heading.Dot(AimDirection) < 0.)
	{
		SetDestination(*Fighter, 0.f);
		return;
	}
	AimDirection = Heading;
	// Existing strike distances were tuned against the 35 cm sparring capsule.
	const float Gap = float(Offset.Size2D()) - StandOff - (Other->GetSimpleCollisionRadius() - 35.f);
	SetDestination(*Fighter, FMath::Max(0.f, FMath::Min(Gap, MaxDistance - GetDistanceMoved())));
}

void UGhostWarpComponent::SetDestination(ACharacter& Fighter, float Remaining)
{
	const FVector Current = Fighter.GetActorLocation();
	if (Remaining > 0.f)
	{
		const UCapsuleComponent* Capsule = Fighter.GetCapsuleComponent();
		FHitResult Hit;
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostStrikeWarp), false, &Fighter);
		if (GetWorld()->SweepSingleByChannel(Hit, Current, Current + AimDirection * Remaining,
			FQuat::Identity, Capsule->GetCollisionObjectType(), Capsule->GetCollisionShape(), Query,
			FCollisionResponseParams(Capsule->GetCollisionResponseToChannels())))
		{
			Remaining = FMath::Max(0.f, Hit.Distance - 2.f);
		}
	}
	const FVector Destination = Current + AimDirection * Remaining;
	TravelDistance = float(FVector::Dist2D(Origin, Destination));
	AddOrUpdateWarpTargetFromLocation(GhostWarp::TargetName, Destination);
}

void UGhostWarpComponent::CancelApproach()
{
	if (!AttackMontage.IsValid()) return;
	Focus.Reset();
	SetDestination(*CastChecked<ACharacter>(GetOwner()), 0.f);
}

void UGhostWarpComponent::Stop()
{
	if (AimDirection.IsNearlyZero() && !Instance.IsValid()) return;
	OnPreUpdate.RemoveDynamic(this, &UGhostWarpComponent::UpdateTarget);
	RemoveWarpTarget(GhostWarp::TargetName);
	if (const auto* Montage = AttackMontage.Get())
	{
		Modifiers.RemoveAll([Montage](const URootMotionModifier* Modifier)
		{
			return Modifier && Modifier->GetAnimation() == Montage;
		});
	}
	if (Instance.IsValid()) Instance->SetRootMotionMode(PreviousMode);
	Instance.Reset();
	AttackMontage.Reset();
	Focus.Reset();
	TravelDistance = 0.f;
	AimDirection = FVector::ZeroVector;
}

void UGhostWarpComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Stop();
	Super::EndPlay(Reason);
}
