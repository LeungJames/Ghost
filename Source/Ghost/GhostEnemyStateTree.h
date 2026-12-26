#pragma once

#include "CoreMinimal.h"
#include "Conditions/StateTreeAIConditionBase.h"
#include "Tasks/StateTreeAITask.h"
#include "GhostEnemyStateTree.generated.h"

UENUM()
enum class EGhostEnemyAction : uint8
{
	Dead,
	Stunned,
	Idle,
	Chase,
	Punch,
	Cooldown
};

USTRUCT()
struct GHOST_API FGhostEnemyConditionData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Parameter")
	EGhostEnemyAction Action = EGhostEnemyAction::Idle;
};

USTRUCT(meta=(DisplayName="Enemy can enter action", Category="Ghost"))
struct GHOST_API FGhostEnemyCondition : public FStateTreeAIConditionBase
{
	GENERATED_BODY()

	using FInstanceDataType = FGhostEnemyConditionData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT()
struct GHOST_API FGhostEnemyTaskData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Parameter")
	EGhostEnemyAction Action = EGhostEnemyAction::Idle;

	UPROPERTY(Transient)
	float Remaining = 0.f;

	UPROPERTY(Transient)
	bool bStartedPunch = false;
};

USTRUCT(meta=(DisplayName="Perform enemy action", Category="Ghost"))
struct GHOST_API FGhostEnemyTask : public FStateTreeAITaskBase
{
	GENERATED_BODY()

	using FInstanceDataType = FGhostEnemyTaskData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};
