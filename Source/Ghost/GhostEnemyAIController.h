#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "GhostEnemyAIController.generated.h"

class UStateTree;
class UStateTreeAIComponent;

UCLASS()
class GHOST_API AGhostEnemyAIController : public AAIController
{
	GENERATED_BODY()

public:
	AGhostEnemyAIController();
	void ResetBehavior();

protected:
	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;

private:
	UPROPERTY(VisibleAnywhere, Category="AI")
	TObjectPtr<UStateTreeAIComponent> StateTreeAI;

	UPROPERTY(EditDefaultsOnly, Category="AI")
	TSoftObjectPtr<UStateTree> Behavior;
};
