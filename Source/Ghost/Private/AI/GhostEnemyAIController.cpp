#include "AI/GhostEnemyAIController.h"

#include "Ghost/Ghost.h"
#include "Components/StateTreeAIComponent.h"
#include "StateTree.h"

AGhostEnemyAIController::AGhostEnemyAIController()
{
	StateTreeAI = CreateDefaultSubobject<UStateTreeAIComponent>(TEXT("StateTreeAI"));
	StateTreeAI->SetStartLogicAutomatically(false);
	bStartAILogicOnPossess = false;
	Behavior = FSoftObjectPath(TEXT("/Game/Combat/AI/ST_CombatEnemy.ST_CombatEnemy"));
}

void AGhostEnemyAIController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	ResetBehavior();
}

void AGhostEnemyAIController::OnUnPossess()
{
	StateTreeAI->StopLogic(TEXT("Enemy unpossessed"));
	Super::OnUnPossess();
}

void AGhostEnemyAIController::ResetBehavior()
{
	if (StateTreeAI->IsRunning())
	{
		StateTreeAI->StopLogic(TEXT("Reset combat AI"));
	}
	if (!GetPawn())
	{
		return;
	}
	UStateTree* Tree = Behavior.LoadSynchronous();
	if (!Tree || !Tree->IsReadyToRun())
	{
		UE_LOG(LogGhost, Error, TEXT("Enemy StateTree is missing or uncompiled: %s"), *Behavior.ToString());
		return;
	}
	StateTreeAI->SetStateTree(Tree);
	StateTreeAI->StartLogic();
}
