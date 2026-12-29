#include "Combat/GhostCombatComponent.h"

#include "AI/GhostMeleeCombo.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostGymGameMode.h"

namespace GhostPursuit
{
	constexpr float MaxStep = 395.f;
	constexpr float StopRange = 106.f;
	constexpr float Speed = 840.f;
	constexpr float TurnRate = 580.f;

	static bool CanClose(AGhostEnemyCharacter& Enemy, const ACharacter* Hero)
	{
		if (!IsValid(Hero) || Enemy.IsPassive() || !Enemy.GetCharacterMovement()->IsMovingOnGround() ||
			UGhostExecutionComponent::Protected(Hero) || UGhostExecutionComponent::Occupied(&Enemy)) return false;
		const auto* HP = Hero->FindComponentByClass<UGhostHealthComponent>();
		const auto* Gym = Enemy.GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
		if (!HP || HP->IsDead() || (Gym && (Gym->bExecuting || Gym->BetweenWaves()))) return false;
		const FVector Gap = Hero->GetActorLocation() - Enemy.GetActorLocation();
		if (FMath::Abs(Gap.Z) > 100. || Gap.Size2D() > StopRange + MaxStep ||
			Gap.GetSafeNormal2D().Dot(Enemy.GetActorForwardVector()) < -.26) return false;
		FCollisionQueryParams Check(SCENE_QUERY_STAT(GhostPunchLane), false, &Enemy);
		Check.AddIgnoredActor(Hero);
		return !Enemy.GetWorld()->LineTraceTestByChannel(Enemy.GetActorLocation(), Hero->GetActorLocation(),
			ECC_Visibility, Check);
	}
}

bool UGhostCombatComponent::BeginMissChase()
{
	using namespace GhostPursuit;
	if (!GhostMelee::CanLink(Active->ID) || ActiveSet->Run.IsEmpty() || !ActiveSet->Run[0]) return false;
	auto* Enemy = CastChecked<AGhostEnemyCharacter>(Character);
	auto* Hero = UGameplayStatics::GetPlayerCharacter(Enemy,0);
	if (!CanClose(*Enemy, Hero) || Character->GetHorizontalDistanceTo(Hero) < 130.f) return false;
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Anim) return false;
	// Replace recovery, never the strike. The original ID keeps the director's
	// slot, but its sweeps and armor have both ended before this step starts.
	auto* Run = Anim->PlaySlotAnimationAsDynamicMontage(ActiveSet->Run[0], TEXT("DefaultSlot"), .075f, .08f, 1.f, 2);
	if (!Run) return false;
	StopStep();
	Montage = Run;
	Target = Hero;
	ChaseTravel = ChaseElapsed = 0.f;
	bTookOpeningHit = false;
	return true;
}

void UGhostCombatComponent::AdvanceMissChase(float Delta)
{
	using namespace GhostPursuit;
	if (Delta <= 0.f) return;
	auto* Enemy = CastChecked<AGhostEnemyCharacter>(Character);
	auto* Hero = Target.Get();
	auto* Anim = Enemy->GetMesh()->GetAnimInstance();
	ChaseElapsed += Delta;
	if (!UsesMeleePoise() || IsMeleeBroken() || IsStunned() || Health->IsDead() || !CanClose(*Enemy, Hero) ||
		ChaseElapsed > .60f || !Anim || !Montage || !Anim->Montage_IsPlaying(Montage))
	{
		FinishMove(false);
		return;
	}
	const FVector Gap = Hero->GetActorLocation() - Enemy->GetActorLocation();
	const double Yaw = FMath::FixedTurn(Enemy->GetActorRotation().Yaw, Gap.Rotation().Yaw, double(TurnRate * Delta));
	Enemy->SetActorRotation(FRotator(0., Yaw, 0.));
	const float Error = FMath::Abs(FMath::FindDeltaAngleDegrees(float(Yaw), float(Gap.Rotation().Yaw)));
	const float Distance = float(Gap.Size2D()) - StopRange;
	if (Distance <= 4.f && Error < 8.f)
	{
		// Reacquire only between punches. The following attack uses its fixed
		// authored step for both the actual sweep and perfect-dodge prediction.
		ChaseElapsed = -1.f;
		if (!Enemy->ContinueMeleeCombo() && Active) FinishMove(false);
		return;
	}
	const float Stride = Speed * (1.f - FMath::SmoothStep(12.f, 55.f, Error)) *
		FMath::Lerp(.50f, 1.f, FMath::SmoothStep(0.f, .105f, ChaseElapsed));
	Anim->Montage_SetPlayRate(Montage, FMath::Clamp(Stride / 435.f, .65f, 1.95f));
	const float Travel = FMath::Clamp(Distance, 0.f, Stride * Delta);
	if (Travel + ChaseTravel > MaxStep ||
		(Travel > 0.f && !UGhostApproachComponent::SafeStep(*Enemy, Gap.GetSafeNormal2D()*Travel, true)))
	{
		FinishMove(false);
		return;
	}
	ChaseTravel += Travel;
}
