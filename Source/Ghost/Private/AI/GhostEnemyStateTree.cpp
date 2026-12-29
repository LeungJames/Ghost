#include "AI/GhostEnemyStateTree.h"

#include "AI/GhostHordeDirector.h"
#include "AI/GhostRivalProfile.h"
#include "Training/GhostQuickTraining.h"
#include "Engine/World.h"
#include "NavigationData.h"
#include "Training/GhostGymGameMode.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostHealthComponent.h"
#include "AIController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Navigation/PathFollowingComponent.h"
#include "StateTreeExecutionContext.h"

namespace GhostEnemy
{
	static AAIController* GetAI(FStateTreeExecutionContext& Context)
	{
		UObject* Owner = Context.GetOwner();
		return Cast<AAIController>(Owner);
	}

	static bool IsStaggered(const AGhostEnemyCharacter& Enemy)
	{
		return Enemy.Combat->IsStunned() || Enemy.GetCharacterMovement()->IsFalling();
	}

	static APawn* GetTarget(const AGhostEnemyCharacter& Enemy)
	{
		if (const auto* S = GhostQuick::Active(Enemy.GetWorld()); S && S->Behavior == EGhostBehavior::Defense)
			return nullptr;
		const auto* Gym = Enemy.GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
		if (const auto* Rival = Cast<AGhostRivalCharacter>(&Enemy); Rival && Rival->IsDrawing()) return nullptr;
		// Keep spectators in Chase so they can sidestep. Only the chosen pair
		// relinquishes movement to the execution timeline.
		if (Enemy.IsPassive() || UGhostExecutionComponent::Occupied(&Enemy) || (Gym && Gym->bExecuting && !Gym->Director))
		{
			return nullptr;
		}
		APawn* Target = UGameplayStatics::GetPlayerPawn(&Enemy, 0);
		const auto* Health = IsValid(Target) ? Target->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		return Health && !Health->IsDead() ? Target : nullptr;
	}

	static FName FindAttack(AAIController& AI, const AGhostEnemyCharacter& Enemy, const APawn* Target, bool bPursuing = false)
	{
		if (!Target || Enemy.Combat->IsBusy()) return NAME_None;
		const auto* Gym = Enemy.GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
		if (Gym && Gym->bExecuting) return NAME_None;
		const FName Move = Enemy.SelectAttack(*Target, bPursuing);
		return !Move.IsNone() && AI.LineOfSightTo(Target) ? Move : NAME_None;
	}
}

bool FGhostEnemyCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	AAIController* AI = GhostEnemy::GetAI(Context);
	const auto* Enemy = AI ? Cast<AGhostEnemyCharacter>(AI->GetPawn()) : nullptr;
	if (!Enemy)
	{
		return false;
	}
	switch (Context.GetInstanceData(*this).Action)
	{
	case EGhostEnemyAction::Dead:
		return Enemy->Health->IsDead();
	case EGhostEnemyAction::Stunned:
		return GhostEnemy::IsStaggered(*Enemy);
	case EGhostEnemyAction::Idle:
		return !GhostEnemy::GetTarget(*Enemy);
	case EGhostEnemyAction::Punch:
		// The original tree serializes this action as Punch. The pawn chooses the actual move.
		return !GhostEnemy::FindAttack(*AI, *Enemy, GhostEnemy::GetTarget(*Enemy)).IsNone();
	default:
		return true;
	}
}

EStateTreeRunStatus FGhostEnemyTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	Data.bStartedPunch = false;
	Data.Remaining = 0.f;
	if (Data.Action == EGhostEnemyAction::Cooldown)
	{
		AAIController* AI = GhostEnemy::GetAI(Context);
		const auto* Enemy = AI ? Cast<AGhostEnemyCharacter>(AI->GetPawn()) : nullptr;
		// The director counts recovery while the previous attacker backs away.
		const auto* Gym = Enemy ? Enemy->GetWorld()->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		Data.Remaining = Enemy && !(Gym && Gym->Director) ? Enemy->AttackRecovery() : 0.f;
		if (const auto* S = Enemy ? GhostQuick::Active(Enemy->GetWorld()) : nullptr) Data.Remaining *= S->RecoveryScale();
	}
	return EStateTreeRunStatus::Running;
}

EStateTreeRunStatus FGhostEnemyTask::Tick(FStateTreeExecutionContext& Context, float DeltaTime) const
{
	using EStatus = EStateTreeRunStatus;
	AAIController* AI = GhostEnemy::GetAI(Context);
	auto* Enemy = AI ? Cast<AGhostEnemyCharacter>(AI->GetPawn()) : nullptr;
	if (!Enemy)
	{
		return EStatus::Failed;
	}

	FInstanceDataType& Data = Context.GetInstanceData(*this);
	if (Enemy->Health->IsDead())
	{
		return Data.Action == EGhostEnemyAction::Dead ? EStatus::Running : EStatus::Failed;
	}
	Data.Remaining -= DeltaTime;
	if (GhostEnemy::IsStaggered(*Enemy))
	{
		// Punishing the recovery of a committed combo should not erase the
		// rest of its cooldown. Count the brief flinch toward it. In a horde,
		// FinishAttack already owns the attacker's recovery deadline.
		if (Enemy->Combat->UsesMeleePoise() &&
			((Data.Action == EGhostEnemyAction::Punch && Data.bStartedPunch) || Data.Action == EGhostEnemyAction::Cooldown))
		{
			const auto* Gym = Enemy->GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
			if (!Gym || !Gym->Director)
				return Data.Action == EGhostEnemyAction::Punch || Data.Remaining <= 0.f ? EStatus::Succeeded : EStatus::Running;
		}
		return Data.Action == EGhostEnemyAction::Stunned ? EStatus::Running : EStatus::Failed;
	}
	APawn* Target = GhostEnemy::GetTarget(*Enemy);
	if (!Target)
	{
		return Data.Action == EGhostEnemyAction::Idle ? EStatus::Running : EStatus::Failed;
	}
	switch (Data.Action)
	{
	case EGhostEnemyAction::Chase:
	{
		const bool bIdle = AI->GetMoveStatus() == EPathFollowingStatus::Idle;
		if (!GhostEnemy::FindAttack(*AI, *Enemy, Target, !bIdle).IsNone())
		{
			return EStatus::Succeeded;
		}
		const auto* Gym = AI->GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
		if (Gym && Gym->Director)
		{
			FVector Goal;
			if (Data.Remaining > 0.f) return EStatus::Running;
			Data.Remaining = .18f;
			if (!Gym->Director->Destination(*Enemy,Goal))
			{
				if (!bIdle) AI->StopMovement();
				return EStatus::Running;
			}
			const auto Path = AI->GetPathFollowingComponent()->GetPath();
			if (bIdle || !Path || FVector::DistSquared2D(Goal, Path->GetEndLocation()) > FMath::Square(52.))
			{
				FAIMoveRequest Move(Goal);
				Move.SetReachTestIncludesAgentRadius(false).SetReachTestIncludesGoalRadius(false);
				Move.SetAcceptanceRadius(22.f).SetAllowPartialPath(false);
				if (AI->MoveTo(Move).Code == EPathFollowingRequestResult::Failed)
					Gym->Director->PathFailed(*Enemy);
			}
			return EStatus::Running;
		}
		if (const auto* S = GhostQuick::Active(Enemy->GetWorld()); S && S->Behavior == EGhostBehavior::Fixed && S->IsRival())
		{
			const auto* Set = Cast<UGhostRivalProfile>(Enemy->Combat->MoveSet.Get());
			const auto* Choice = Set ? Set->Choice(S->FixedMove()) : nullptr;
			if (Choice && Enemy->GetHorizontalDistanceTo(Target) < Choice->NearRange && !Enemy->Combat->IsBusy())
			{
				if (!bIdle) AI->StopMovement();
				const FVector Away = (Enemy->GetActorLocation() - Target->GetActorLocation()).GetSafeNormal2D();
				Enemy->AddMovementInput(Away);
				return EStatus::Running;
			}
		}
		if (bIdle && Data.Remaining <= 0.f)
		{
			// Request the close-range stop. A longer reaching attack can end pursuit earlier.
			FAIMoveRequest Move(Target);
			Move.SetReachTestIncludesAgentRadius(false).SetReachTestIncludesGoalRadius(false);
			Move.SetAcceptanceRadius(Enemy->ChaseStopDistance).SetAllowPartialPath(false);
			AI->MoveTo(Move);
			Data.Remaining = .35f; // Avoid restarting an impossible path every frame.
		}
		return EStatus::Running;
	}
	case EGhostEnemyAction::Punch:
	{
		if (Data.bStartedPunch)
		{
			if (!Enemy->Combat->IsBusy()) return EStatus::Succeeded;
			if (Enemy->WindupTurnRate > 0.f && !Enemy->Combat->IsFrozen())
			{
				const auto* Move = Enemy->Combat->CurrentSet()->Find(Enemy->Combat->CurrentMove());
				if (Move && !Move->Hits.IsEmpty())
				{
					// Direction must already be stable throughout the predictive dodge window.
					const float FPS = Move->FPS() * Move->Rate;
					const float Lock = FMath::Min(Move->StartFrame + Move->TravelDelay * FPS, Move->Hits[0].Start - .25f * FPS);
					if (Enemy->Combat->GetFrame() < Lock)
					{
						const float Desired = (Target->GetActorLocation() - Enemy->GetActorLocation()).Rotation().Yaw;
						const float Yaw = FMath::FixedTurn(Enemy->GetActorRotation().Yaw, Desired, Enemy->WindupTurnRate * DeltaTime);
						Enemy->SetActorRotation(FRotator(0, Yaw, 0));
					}
				}
			}
			return EStatus::Running;
		}
		const FName Attack = GhostEnemy::FindAttack(*AI, *Enemy, Target);
		if (Attack.IsNone())
		{
			return EStatus::Failed;
		}
		const float DesiredYaw = (Target->GetActorLocation() - Enemy->GetActorLocation()).Rotation().Yaw;
		const float TurnSpeed = Enemy->GetCharacterMovement()->RotationRate.Yaw;
		const float Yaw = FMath::FixedTurn(Enemy->GetActorRotation().Yaw, DesiredYaw, TurnSpeed * DeltaTime);
		Enemy->SetActorRotation(FRotator(0.f, Yaw, 0.f));
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw, DesiredYaw)) <= 8.f)
		{
			// Begin the chosen windup. Once committed, the step cannot follow a sidestep.
			Data.bStartedPunch = Enemy->Combat->TryStartMove(Attack);
			if (!Data.bStartedPunch)
			{
				return EStatus::Failed;
			}
			Enemy->AttackStarted(Attack);
		}
		return EStatus::Running;
	}
	case EGhostEnemyAction::Cooldown:
		return Data.Remaining <= 0.f ? EStatus::Succeeded : EStatus::Running;
	default:
		// A waiting state has cleared. Let the tree select the next eligible action.
		return EStatus::Succeeded;
	}
}

void FGhostEnemyTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	AAIController* AI = GhostEnemy::GetAI(Context);
	if (AI && Context.GetInstanceData(*this).Action == EGhostEnemyAction::Chase)
	{
		if (UPathFollowingComponent* Path = AI->GetPathFollowingComponent())
		{
			// A normal StopMovement would also erase an incoming launcher or knockback.
			const auto* Enemy = Cast<AGhostEnemyCharacter>(AI->GetPawn());
			const bool bKeepVelocity = Enemy && (GhostEnemy::IsStaggered(*Enemy) || Enemy->Health->IsDead());
			Path->AbortMove(*AI, FPathFollowingResultFlags::ForcedScript, FAIRequestID::CurrentRequest,
				bKeepVelocity ? EPathFollowingVelocityMode::Keep : EPathFollowingVelocityMode::Reset);
		}
	}
}
