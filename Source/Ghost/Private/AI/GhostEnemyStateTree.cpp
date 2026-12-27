#include "AI/GhostEnemyStateTree.h"

#include "Combat/GhostCombatComponent.h"
#include "Characters/GhostEnemyCharacter.h"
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
		if (Enemy.IsPassive())
		{
			return nullptr;
		}
		APawn* Target = UGameplayStatics::GetPlayerPawn(&Enemy, 0);
		const auto* Health = IsValid(Target) ? Target->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		return Health && !Health->IsDead() ? Target : nullptr;
	}

	static bool InRange(AAIController& AI, const AGhostEnemyCharacter& Enemy, const APawn* Target)
	{
		return Target && Enemy.GetDistanceTo(Target) <= Enemy.PunchRange && AI.LineOfSightTo(Target);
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
		return GhostEnemy::InRange(*AI, *Enemy, GhostEnemy::GetTarget(*Enemy));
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
		Data.Remaining = Enemy ? Enemy->PunchCooldown : 0.f;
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
	if (GhostEnemy::IsStaggered(*Enemy))
	{
		return Data.Action == EGhostEnemyAction::Stunned ? EStatus::Running : EStatus::Failed;
	}
	APawn* Target = GhostEnemy::GetTarget(*Enemy);
	if (!Target)
	{
		return Data.Action == EGhostEnemyAction::Idle ? EStatus::Running : EStatus::Failed;
	}
	Data.Remaining -= DeltaTime;
	switch (Data.Action)
	{
	case EGhostEnemyAction::Chase:
	{
		const bool bIdle = AI->GetMoveStatus() == EPathFollowingStatus::Idle;
		const float StopDistance = FMath::Min(Enemy->ChaseStopDistance, Enemy->PunchRange);
		if ((bIdle || Enemy->GetDistanceTo(Target) <= StopDistance) && GhostEnemy::InRange(*AI, *Enemy, Target))
		{
			return EStatus::Succeeded;
		}
		if (bIdle && Data.Remaining <= 0.f)
		{
			// The stop distance is measured between capsule centers, just like PunchRange.
			FAIMoveRequest Move(Target);
			Move.SetReachTestIncludesAgentRadius(false).SetReachTestIncludesGoalRadius(false);
			Move.SetAcceptanceRadius(StopDistance).SetAllowPartialPath(false);
			AI->MoveTo(Move);
			Data.Remaining = .35f; // Avoid restarting an impossible path every frame.
		}
		return EStatus::Running;
	}
	case EGhostEnemyAction::Punch:
	{
		if (Data.bStartedPunch)
		{
			return Enemy->Combat->IsBusy() ? EStatus::Running : EStatus::Succeeded;
		}
		if (!GhostEnemy::InRange(*AI, *Enemy, Target))
		{
			return EStatus::Failed;
		}
		const float DesiredYaw = (Target->GetActorLocation() - Enemy->GetActorLocation()).Rotation().Yaw;
		const float Yaw = FMath::FixedTurn(Enemy->GetActorRotation().Yaw, DesiredYaw, 600.f * DeltaTime);
		Enemy->SetActorRotation(FRotator(0.f, Yaw, 0.f));
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw, DesiredYaw)) <= 8.f)
		{
			const auto* Set = Enemy->Combat->MoveSet.Get();
			Data.bStartedPunch = Set && Enemy->Combat->TryStartMove(Set->GroundLight);
			if (!Data.bStartedPunch)
			{
				return EStatus::Failed;
			}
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
