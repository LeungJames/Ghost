#include "Combat/GhostCombatComponent.h"

#include "AI/GhostMeleeCombo.h"
#include "AI/GhostRivalProfile.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostQuickTraining.h"

namespace GhostPursuit
{
	constexpr float TurnRate = 580.f;
	const FGhostMissPursuit Boxer;

	static bool CanClose(AGhostEnemyCharacter& Enemy, const ACharacter* Hero, const FGhostMissPursuit& Step)
	{
		if (!IsValid(Hero) || Enemy.IsPassive() || !Enemy.GetCharacterMovement()->IsMovingOnGround() ||
			UGhostExecutionComponent::Protected(Hero) || UGhostExecutionComponent::Occupied(&Enemy)) return false;
		const auto* HP = Hero->FindComponentByClass<UGhostHealthComponent>();
		const auto* Gym = Enemy.GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
		if (!HP || HP->IsDead() || (Gym && (Gym->bExecuting || Gym->BetweenWaves()))) return false;
		const FVector Gap = Hero->GetActorLocation() - Enemy.GetActorLocation();
		if (FMath::Abs(Gap.Z) > 100. || Gap.Size2D() > Step.StopRange + Step.MaxStep ||
			Gap.GetSafeNormal2D().Dot(Enemy.GetActorForwardVector()) < FMath::Cos(FMath::DegreesToRadians(Step.HalfAngle)))
			return false;
		FCollisionQueryParams Check(SCENE_QUERY_STAT(GhostPursuitLane), false, &Enemy);
		Check.AddIgnoredActor(Hero);
		return !Enemy.GetWorld()->LineTraceTestByChannel(Enemy.GetActorLocation(), Hero->GetActorLocation(),
			ECC_Visibility, Check);
	}

	static bool WantsStep(const UWorld* World, FName ID, bool bRival, float Chance)
	{
		if (const auto* Quick = GhostQuick::Active(World))
		{
			if (Quick->Behavior == EGhostBehavior::Defense || Quick->Behavior == EGhostBehavior::Dummy ||
				Quick->Pursuit == EGhostIntensity::Off) return false;
			if (!bRival && Quick->Behavior == EGhostBehavior::Fixed &&
				(Quick->Pattern == 0 || (Quick->Pattern == 1 && ID != GhostMelee::Fast1))) return false;
			if (Quick->Pursuit == EGhostIntensity::High) return true;
			if (Quick->Pursuit == EGhostIntensity::Low) Chance *= .5f;
		}
		return Chance >= 1.f || FMath::FRand() < Chance;
	}
}

bool UGhostCombatComponent::BeginMissChase()
{
	using namespace GhostPursuit;
	const auto* Rival = Cast<UGhostRivalProfile>(ActiveSet.Get());
	if (Rival)
	{
		if (!PursuitCutsLeft || !Rival->PursuitOpeners.Contains(Active->ID)) return false;
	}
	else if (!GhostMelee::CanLink(Active->ID)) return false;
	if (ActiveSet->Run.IsEmpty() || !ActiveSet->Run[0]) return false;
	auto* Enemy = CastChecked<AGhostEnemyCharacter>(Character);
	auto* Hero = UGameplayStatics::GetPlayerCharacter(Enemy,0);
	const auto& Step = Rival ? (bLatePursuit ? Rival->SecondPursuit : Rival->FirstPursuit) : Boxer;
	if (!CanClose(*Enemy, Hero, Step) || (!Rival && Character->GetHorizontalDistanceTo(Hero) < 130.f) ||
		!WantsStep(GetWorld(),Active->ID,Rival != nullptr,Step.Chance)) return false;
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Anim) return false;
	// Replace recovery, never the strike. The original ID keeps the director's
	// slot, but its sweeps and armor have both ended before this step starts.
	auto* Run = Anim->PlaySlotAnimationAsDynamicMontage(ActiveSet->Run[0], TEXT("DefaultSlot"), .075f, .08f, 1.f, 2);
	if (!Run) return false;
	StopStep();
	if (FX) FX->EndSwing();
	if (Rival)
	{
		PursuitCut = PursuitCutsLeft > 1 && Active->ID != TEXT("Rival.Chase") ? TEXT("Rival.Chase") : TEXT("Rival.Follow");
		--PursuitCutsLeft;
	}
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
	const auto* Rival = Cast<UGhostRivalProfile>(ActiveSet.Get());
	const auto& Step = Rival ? (bLatePursuit ? Rival->SecondPursuit : Rival->FirstPursuit) : Boxer;
	ChaseElapsed += Delta;
	if ((!Rival && !UsesMeleePoise()) || IsDefenseBroken() || IsStunned() || Health->IsDead() ||
		!CanClose(*Enemy, Hero, Step) || ChaseElapsed > Step.MaxSeconds || !Anim || !Montage || !Anim->Montage_IsPlaying(Montage))
	{
		FinishMove(false);
		return;
	}
	const FVector Gap = Hero->GetActorLocation() - Enemy->GetActorLocation();
	const double Yaw = FMath::FixedTurn(Enemy->GetActorRotation().Yaw, Gap.Rotation().Yaw, double(TurnRate * Delta));
	Enemy->SetActorRotation(FRotator(0., Yaw, 0.));
	const float Error = FMath::Abs(FMath::FindDeltaAngleDegrees(float(Yaw), float(Gap.Rotation().Yaw)));
	const float Distance = float(Gap.Size2D()) - Step.StopRange;
	if (Distance <= 4.f && Error < 8.f)
	{
		// Reacquire only between attacks. The following attack uses its fixed
		// authored step for both the actual sweep and perfect-dodge prediction.
		if (Rival)
		{
			const FName Next = PursuitCut;
			if (TryStartMove(Next)) Enemy->AttackStarted(Next);
			else if (Active) FinishMove(false);
		}
		else
		{
			ChaseElapsed = -1.f;
			if (!Enemy->ContinueMeleeCombo() && Active) FinishMove(false);
		}
		return;
	}
	const float Stride = Step.Speed * (1.f - FMath::SmoothStep(12.f, 55.f, Error)) *
		FMath::Lerp(.50f, 1.f, FMath::SmoothStep(0.f, .105f, ChaseElapsed));
	Anim->Montage_SetPlayRate(Montage, FMath::Clamp(Stride / 435.f, .65f, 1.95f));
	const float Travel = FMath::Clamp(Distance, 0.f, Stride * Delta);
	if (Travel + ChaseTravel > Step.MaxStep ||
		(Travel > 0.f && !UGhostApproachComponent::SafeStep(*Enemy, Gap.GetSafeNormal2D()*Travel, true)))
	{
		FinishMove(false);
		return;
	}
	ChaseTravel += Travel;
}
