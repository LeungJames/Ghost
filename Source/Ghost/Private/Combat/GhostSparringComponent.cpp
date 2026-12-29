#include "Combat/GhostSparringComponent.h"

#include "Animation/AnimSequence.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostQuickTraining.h"
#include "UObject/ConstructorHelpers.h"

namespace GhostSparring
{
	constexpr float Raise = .10f;
	constexpr float Lower = Raise + .53f;
	constexpr float Recovery = Lower + .15f;
	constexpr float Cooldown = 2.5f;
	constexpr float Resist = .38f;
}

UGhostSparringComponent::UGhostSparringComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	static ConstructorHelpers::FObjectFinder<UAnimSequence> High(
		TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/Volume2/Side_HighBlock"));
	Cover = High.Object;
}

void UGhostSparringComponent::BeginPlay()
{
	Super::BeginPlay();
	Boxer = GetOwner<AGhostEnemyCharacter>();
}

void UGhostSparringComponent::Reset()
{
	Start = AttemptUntil = ImpactAt = -1.;
	Ready = 0.;
	bLift = false;
}

bool UGhostSparringComponent::Grounded() const
{
	return Boxer && Boxer->Combat->UsesMeleePoise() && !Boxer->Combat->IsMeleeBroken() &&
		!Boxer->Health->IsDead() && Boxer->GetCharacterMovement()->IsMovingOnGround() &&
		!UGhostExecutionComponent::Occupied(Boxer);
}

void UGhostSparringComponent::AfterVolley()
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (Grounded() && !Boxer->IsPassive() && Ready <= Now)
		AttemptUntil = Now + .52;
}

void UGhostSparringComponent::TookHit(const FGhostHitWindow& Hit, AActor* Attacker)
{
	// Getting caught from behind, during startup or by an area hit opens the guard.
	Start = AttemptUntil = ImpactAt = -1.;
	if (!Grounded() || !Attacker) return;
	if (Hit.LaunchSpeed > 0.f)
	{
		bLift = true;
		ImpactAt = GetWorld()->GetTimeSeconds();
		Away = (Boxer->GetActorLocation() - Attacker->GetActorLocation()).GetSafeNormal2D();
		Load = 1.f;
	}
	if (!Boxer->Combat->HasAttackArmor() && !Hit.bLowStagger &&
		(Hit.Shape == EGhostHitShape::Fist || Hit.Shape == EGhostHitShape::Blade)) AfterVolley();
}

void UGhostSparringComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (!Grounded())
	{
		Start = AttemptUntil = ImpactAt = -1.;
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Boxer->IsPassive() || Boxer->Combat->IsStunned() || !Boxer->Combat->CurrentMove().IsNone())
	{
		Start = -1.;
		return;
	}
	if (Start >= 0. && !IsBracing()) Start = -1.;
	const auto* Settings = GhostQuick::Active(GetWorld());
	const float Weight = Settings ? Settings->GuardWeight() : 1.f;
	if (Weight <= 0.f)
	{
		Start = AttemptUntil = -1.;
		return;
	}
	const bool bDefense = Settings && Settings->Behavior == EGhostBehavior::Defense;
	if (bDefense && Start < 0.) AttemptUntil = Now;
	if (AttemptUntil < Now || Now < Ready || Boxer->Combat->IsFrozen() || IsResistingLift()) return;
	const auto* Player = UGameplayStatics::GetPlayerCharacter(this, 0);
	if (!Player || UGhostExecutionComponent::Protected(Player)) return;
	const FVector To = Player->GetActorLocation() - Boxer->GetActorLocation();
	if (!bDefense && (To.Size2D() > 245. || Boxer->GetActorForwardVector().Dot(To.GetSafeNormal2D()) < .50)) return;
	// Respond to a completed exchange. No polling inputs or interrupting a live chain.
	Start = Now;
	Ready = Now + (bDefense ? 1.12f : GhostSparring::Cooldown) / Weight;
	AttemptUntil = -1.;
}

bool UGhostSparringComponent::IsBracing() const
{
	return Start >= 0. && GetWorld()->GetTimeSeconds() - Start < GhostSparring::Recovery &&
		Grounded() && !Boxer->IsPassive() && !Boxer->Combat->IsStunned() && Boxer->Combat->CurrentMove().IsNone();
}

bool UGhostSparringComponent::IsCovering() const
{
	const double Phase = GetWorld()->GetTimeSeconds() - Start;
	return Phase >= GhostSparring::Raise && Phase < GhostSparring::Lower && IsBracing();
}

bool UGhostSparringComponent::IsResistingLift() const
{
	return bLift && ImpactAt >= 0. && GetWorld()->GetTimeSeconds() - ImpactAt < GhostSparring::Resist && Grounded();
}

bool UGhostSparringComponent::CanCatch(const ACharacter& Attacker, const FGhostHitWindow& Hit) const
{
	if ((Hit.Shape != EGhostHitShape::Blade && Hit.Shape != EGhostHitShape::Fist) || !IsCovering()) return false;
	const FVector To = Attacker.GetActorLocation() - Boxer->GetActorLocation();
	return Boxer->GetActorForwardVector().Dot(To.GetSafeNormal2D()) >= .5;
}

void UGhostSparringComponent::CatchBlow(const ACharacter& Attacker, bool bHeavy)
{
	bLift = false;
	ImpactAt = GetWorld()->GetTimeSeconds();
	Load = bHeavy ? .95f : .64f;
	Away = (Boxer->GetActorLocation() - Attacker.GetActorLocation()).GetSafeNormal2D();
}

bool UGhostSparringComponent::Sample(FGhostGuardPose& Pose) const
{
	using namespace GhostSparring;
	const bool bRaise = IsBracing();
	if (!Cover || (!bRaise && !IsResistingLift())) return false;
	const double Now = GetWorld()->GetTimeSeconds();
	const float Phase = float(Now - Start);
	const float T = FMath::Min(1.f, float(Now - ImpactAt) / (bLift ? Resist : .23f));
	const float Weight = bRaise ? FMath::SmoothStep(0.f,Raise,Phase) * (1.f-FMath::SmoothStep(Lower,Recovery,Phase))
		: (1.f - FMath::SmoothStep(.48f,1.f,T));
	const float Pulse = Load * (.56f + .44f * FMath::SmoothStep(0.f,.20f,T)) * (1.f - FMath::SmoothStep(.38f,1.f,T));
	Pose = {};
	// Preserve the attacking fist and its collision path through an armored swing.
	const bool bSwing = Boxer->Combat->HasAttackArmor();
	if (!bSwing)
	{
		Pose.Stance = Cover;
		Pose.StanceTime = 6.f / Cover->GetSamplingFrameRate().AsDecimal();
		Pose.StanceWeight = Weight;
	}
	Pose.Away = Boxer->GetMesh()->GetComponentQuat().UnrotateVector(T < 1.f ? Away : -Boxer->GetActorForwardVector());
	Pose.Lean = bSwing ? 4.f * Pulse : -7.f * Weight + (bLift ? 24.f : 16.f) * Pulse;
	Pose.Twist = 10.f * Pulse;
	Pose.Drop = bSwing ? 0.f : 4.f * Weight + (bLift ? 12.f : 7.f) * Pulse;
	Pose.StepPhase = T < 1.f ? T : 0.f;
	Pose.Step = !bSwing && T < 1.f ? 14.f * Load : 0.f;
	Pose.bPlantRearFoot = true;
	return true;
}
