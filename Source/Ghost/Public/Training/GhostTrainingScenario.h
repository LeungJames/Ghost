#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostTrainingScenario.generated.h"

class AGhostEnemyCharacter;

/** Slots are stable so a saved shortcut always selects the same lesson. */
UENUM()
enum class EGhostLesson : uint8
{
	Clash, Riposte, Timing, Feint, Blue, Red, Sweep, Reflect,
	HoldTail, AllParries, Mirage, WaveVolley, WaveRush, Count
};

USTRUCT()
struct FGhostDefenseDrill
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) FString Label;
	UPROPERTY(EditAnywhere) TSubclassOf<AGhostEnemyCharacter> Opponent;
	UPROPERTY(EditAnywhere) FName Move;
	UPROPERTY(EditAnywhere, meta=(Units="cm", ClampMin="80", ClampMax="1600")) float Gap = 150.f;
	UPROPERTY(EditAnywhere) FString Cue;
};

/** Defaults ship in the class. A training pawn may override its opponent, move and stance per lesson. */
UCLASS(BlueprintType)
class GHOST_API UGhostTrainingScenario : public UDataAsset
{
	GENERATED_BODY()
public:
	UGhostTrainingScenario();
	UPROPERTY(EditDefaultsOnly, EditFixedSize, Category=Drills, meta=(TitleProperty="Label"))
	TArray<FGhostDefenseDrill> Drills;
};
