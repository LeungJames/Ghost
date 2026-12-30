#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostExecutionComponent.h"

#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"

namespace GhostTargeting
{
	static bool Alive(const ACharacter* Fighter)
	{
		const auto* Health = IsValid(Fighter) ? Fighter->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		return Health && !Health->IsDead();
	}

	static bool Visible(const ACharacter& From, const ACharacter& To)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostTargetLOS), false, &From);
		Params.AddIgnoredActor(&To);
		return !From.GetWorld()->LineTraceTestByChannel(UGhostTargetingComponent::AimPoint(From),
			UGhostTargetingComponent::AimPoint(To), ECC_Visibility, Params);
	}
}

UGhostTargetingComponent::UGhostTargetingComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

FVector UGhostTargetingComponent::AimPoint(const ACharacter& Fighter)
{
	return Fighter.GetActorLocation() + FVector::UpVector * (Fighter.GetSimpleCollisionHalfHeight() * .26f);
}

ACharacter* UGhostTargetingComponent::GetLockedTarget() const
{
	auto* Enemy = Locked.Get();
	return GhostTargeting::Alive(Enemy) && GetOwner()->GetDistanceTo(Enemy) <= ShotRange ? Enemy : nullptr;
}

ACharacter* UGhostTargetingComponent::SelectTarget(FVector Direction, bool bRanged, ACharacter* Previous, float OverrideRange) const
{
	const auto* Player = Cast<ACharacter>(GetOwner());
	if (!GhostTargeting::Alive(Player)) return nullptr;
	const float Range = OverrideRange > 0.f ? OverrideRange : bRanged ? LockRange : MeleeRange;
	// Custom melee ranges are floor distances. Height is checked by the
	// traversal itself, so capsule height differences cannot steal the boundary.
	auto InRange = [&](const ACharacter& Target)
	{
		const FVector Offset = Player->GetActorLocation()-Target.GetActorLocation();
		return (OverrideRange>0.f ? Offset.SizeSquared2D() : Offset.SizeSquared()) <= FMath::Square(Range);
	};
	if (ACharacter* Focus = GetLockedTarget())
	{
		// Do not silently redirect an attack to a different pawn during the occlusion grace period.
		return (bRanged || InRange(*Focus)) && GhostTargeting::Visible(*Player, *Focus)
			? Focus : nullptr;
	}
	if (!bRanged && Player->GetCharacterMovement()->IsFalling() && GhostTargeting::Alive(Previous)
		&& InRange(*Previous) && GhostTargeting::Visible(*Player, *Previous))
		return Previous;

	// Backward input is a retreat shot, so face the view even when moving away.
	if (bRanged) Direction = Player->GetControlRotation().Vector();
	const FVector Forward = Direction.GetSafeNormal2D(UE_SMALL_NUMBER, Player->GetActorForwardVector());

	const FVector Origin = Player->GetActorLocation();
	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostSelectTarget), false, Player);
	GetWorld()->OverlapMultiByObjectType(Overlaps, Origin, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
		FCollisionShape::MakeSphere(Range), Params);
	ACharacter* Best = nullptr;
	double BestScore = -1.;
	for (const auto& Result : Overlaps)
	{
		auto* Other = Cast<ACharacter>(Result.GetActor());
		if (!GhostTargeting::Alive(Other) || Other->IsA<AGhostCharacter>() || !Other->FindComponentByClass<UGhostCombatComponent>())
			continue;
		const FVector Offset = Other->GetActorLocation() - Origin;
		const double Dot = Forward.Dot(Offset.GetSafeNormal2D());
		const double Score = Dot - Offset.Size() / (2. * Range) + (Other == Previous ? .35 : 0.);
		if (Dot < .5 || !InRange(*Other) || Score <= BestScore) continue;
		if (!GhostTargeting::Visible(*Player, *Other)) continue;
		Best = Other;
		BestScore = Score;
	}
	return Best;
}

FRotator UGhostTargetingComponent::MovementRotation() const
{
	const auto* Fighter = CastChecked<ACharacter>(GetOwner());
	const auto* Focus = GetLockedTarget();
	const double Yaw = Focus ? (Focus->GetActorLocation() - Fighter->GetActorLocation()).Rotation().Yaw
		: Fighter->GetControlRotation().Yaw;
	return FRotator(0, Yaw, 0);
}

void UGhostTargetingComponent::ToggleLock()
{
	if (IsComponentTickEnabled())
	{
		ResetLock();
		return;
	}
	auto* Player = Cast<ACharacter>(GetOwner());
	if (!Player || !Player->IsLocallyControlled()) return;
	Acquire(SelectTarget(FVector::ZeroVector, true, nullptr));
}

void UGhostTargetingComponent::Acquire(ACharacter* Target)
{
	if (!Target) return;
	auto* Player = CastChecked<ACharacter>(GetOwner());
	Locked = Target;
	OccludedFor = 0.f;
	if (auto* Combat = Player->FindComponentByClass<UGhostCombatComponent>()) Combat->ResetDirection();
	if (IsComponentTickEnabled()) return;
	Boom = Player->FindComponentByClass<USpringArmComponent>();
	if (Boom.IsValid())
	{
		RestLength = Boom->TargetArmLength;
		RestOffset = Boom->TargetOffset;
		Boom->AddTickPrerequisiteComponent(this);
	}
	SetComponentTickEnabled(true);
}

void UGhostTargetingComponent::CycleTarget(int32 Direction)
{
	auto* Player = Cast<ACharacter>(GetOwner());
	if (!GhostTargeting::Alive(Player) || !Player->IsLocallyControlled()) return;
	const auto* Current = GetLockedTarget();
	const FVector Origin = Player->GetActorLocation();
	const double Base = Current ? (Current->GetActorLocation()-Origin).Rotation().Yaw : 0.;
	ACharacter* Best = nullptr;
	double BestAngle = 361., BestDistance = TNumericLimits<double>::Max();
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
	{
		auto* Other = *It;
		if (Other == Current || Other->IsHidden() || !GhostTargeting::Alive(Other)) continue;
		const FVector Offset = Other->GetActorLocation() - Origin;
		const double Distance = Offset.SizeSquared();
		if (Distance > FMath::Square(LockRange) || !GhostTargeting::Visible(*Player,*Other)) continue;
		// Yaw increases towards screen-right. Wrap at 360 so pressing one direction
		// repeatedly visits the whole formation. No current target means nearest.
		double Angle = 0.;
		if (Current)
		{
			Angle = FRotator::ClampAxis((Offset.Rotation().Yaw-Base)*(Direction < 0 ? -1. : 1.));
			if (Angle < UE_KINDA_SMALL_NUMBER)
			{
				const double Existing = FVector::DistSquared(Origin,Current->GetActorLocation());
				Angle = ((Direction < 0) == (Distance < Existing)) ? 0. : 360.;
			}
		}
		if (Angle > BestAngle || (Angle == BestAngle && Distance >= BestDistance)) continue;
		BestAngle = Angle;
		BestDistance = Distance;
		Best = Other;
	}
	Acquire(Best);
}

void UGhostTargetingComponent::FocusCounter(ACharacter* Enemy)
{
	// Preserve free camera. An existing lock follows the opponent we countered.
	if (IsComponentTickEnabled() && Locked.Get() != Enemy) Acquire(Enemy);
}

void UGhostTargetingComponent::ResetLock()
{
	if (auto* Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>()) Combat->ResetDirection();
	if (Boom.IsValid())
	{
		Boom->RemoveTickPrerequisiteComponent(this);
		Boom->TargetArmLength = RestLength;
		Boom->TargetOffset = RestOffset;
	}
	Boom.Reset();
	Locked.Reset();
	OrbitSide = 1.f;
	OccludedFor = 0.f;
	SetComponentTickEnabled(false);
}

void UGhostTargetingComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (UGhostExecutionComponent::Occupied(GetOwner())) return;
	auto* Player = Cast<ACharacter>(GetOwner());
	auto* PC = Player ? Cast<APlayerController>(Player->GetController()) : nullptr;
	if (PC && !GhostTargeting::Alive(Locked.Get())) CycleTarget(0);
	auto* Enemy = GetLockedTarget();
	if (!PC || !PC->IsLocalController() || !GhostTargeting::Alive(Player) || !Enemy)
	{
		ResetLock();
		return;
	}
	if (GhostTargeting::Visible(*Player, *Enemy)) OccludedFor = 0.f;
	else if ((OccludedFor += Delta) >= OcclusionGrace)
	{
		ResetLock();
		return;
	}

	const auto* Combat = Player->FindComponentByClass<UGhostCombatComponent>();
	// Drive the arm behind the counter shot towards the *arrival* composition.
	// A capsule teleport midway through the arc must not reverse the view axis.
	const bool bShifting = Combat && Combat->IsCounterShifting();
	const FVector Travel = bShifting ? Combat->CounterShiftEnd() - Player->GetActorLocation() : FVector::ZeroVector;
	const FVector Offset = AimPoint(*Enemy) - AimPoint(*Player) - Travel;
	const float Distance = float(Offset.Size2D());
	const float Height = FMath::Max(0.f, Enemy->GetSimpleCollisionHalfHeight() - Player->GetSimpleCollisionHalfHeight());
	const double Yaw = Distance > 1.f ? Offset.Rotation().Yaw : PC->GetControlRotation().Yaw;
	const float Pitch = FMath::Clamp(-13.f + FMath::RadiansToDegrees(FMath::Atan2(float(Offset.Z), Distance + 400.f)), -35.f, 5.f);
	// Frame the pair at an angle in close quarters. Input stays relative to the opponent.
	// Use the nearer of the two mirrored shoulders. Keep the lateral centering
	// offset on the same side as the opponent even when the fighters trade places.
	if (bShifting)
		OrbitSide = FMath::FindDeltaAngleDegrees(PC->GetControlRotation().Yaw, Yaw) < 0. ? -1.f : 1.f;
	const float Orbit = FMath::GetMappedRangeValueClamped(FVector2D(110, 750), FVector2D(49, 14), Distance);
	const float Bias = FMath::Min(100.f, Distance * .46f * FMath::Sin(FMath::DegreesToRadians(Orbit)));
	// Directly overhead the horizontal bearing is undefined. Keep the last
	// shoulder instead of subtracting the orbit angle from itself every tick.
	const float BearingWeight = FMath::SmoothStep(5.f, 50.f, Distance);
	const double CurrentYaw = PC->GetControlRotation().Yaw;
	const FRotator View(Pitch, CurrentYaw + BearingWeight * FMath::FindDeltaAngleDegrees(CurrentYaw, Yaw - OrbitSide * Orbit), 0);
	PC->SetControlRotation(FMath::RInterpTo(PC->GetControlRotation(), View, Delta, 12.f));
	if (Combat && !bShifting && !Combat->IsBusy())
	{
		const double Facing = FMath::FixedTurn(Player->GetActorRotation().Yaw, Yaw, 720. * Delta * BearingWeight);
		Player->SetActorRotation(FRotator(0,Facing,0));
	}
	if (Boom.IsValid())
	{
		const float Extra = FMath::Clamp(Height * 1.3f + (Distance-360.f) * .055f, 0.f, 175.f);
		Boom->TargetArmLength = FMath::FInterpTo(Boom->TargetArmLength, RestLength + Extra, Delta, 6.f);
		const FVector Raised = RestOffset + FVector::UpVector * FMath::Min(95.f, 13.f + Height * .4f)
			+ View.RotateVector(FVector::RightVector) * (OrbitSide * Bias);
		Boom->TargetOffset = FMath::VInterpTo(Boom->TargetOffset, Raised, Delta, 6.f);
	}
}

void UGhostTargetingComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	ResetLock();
	Super::EndPlay(Reason);
}
