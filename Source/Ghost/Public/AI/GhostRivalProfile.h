#pragma once

#include "CoreMinimal.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostRivalProfile.generated.h"

/** Reaction of a grounded attacker whose weapon was turned aside. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostDeflection
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UAnimSequence> Clip;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="s", ClampMin=0)) float StartSeconds = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm", ClampMin=0)) float Distance = 30.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="s", ClampMin=".01")) float TravelSeconds = .15f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="s", ClampMin=".01")) float StunSeconds = .55f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin=0)) float PostureCost = 15.f;
	/** Earlier cuts in a combination use the common response. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bFinalOnly = false;
};

/** The AI spends a shared cooldown for all variations of an attack family. */
UENUM(BlueprintType)
enum class EGhostRivalSequence : uint8 { Ordinary, Flurry, Barrage, Finale, Hybrid };

/** Ranges are measured between horizontal capsule centres. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostRivalChoice
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName ID;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm", ClampMin=0)) float NearRange = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm", ClampMin=1)) float FarRange = 175.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="s", ClampMin=0)) float Cooldown = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="s", ClampMin=0)) float Recovery = .42f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bLate = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin=0)) float Weight = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) EGhostRivalSequence Sequence = EGhostRivalSequence::Ordinary;
	/** Shares the opener's weight and cooldown. Never rolled again mid-attack. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FName Slow = NAME_None;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostRivalEscape
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin=1)) float Pressure = 7.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="s", ClampMin=0)) float Cooldown = 5.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin=0, ClampMax=1)) float Chance = .75f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm", ClampMin=0)) float ShortStep = 180.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm", ClampMin=0)) float LongStep = 240.f;
};

/** Reposition between complete attacks. Defaults match the boxer's existing step. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostMissPursuit
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm", ClampMin=0)) float MaxStep = 395.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm", ClampMin=0)) float StopRange = 106.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="cm/s", ClampMin=0)) float Speed = 840.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="s", ClampMin=0)) float MaxSeconds = .60f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Units="deg", ClampMin=0, ClampMax=180)) float HalfAngle = 105.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin=0, ClampMax=1)) float Chance = 1.f;
};

/** Distinct from the player's sword and from giant boss armor. */
UCLASS(BlueprintType)
class GHOST_API UGhostRivalProfile : public UGhostMoveSetDataAsset
{
	GENERATED_BODY()
public:
	UGhostRivalProfile();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Defense) FGhostDeflection DefaultDeflection;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Defense) TMap<FName, FGhostDeflection> Deflections;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Defense, meta=(ClampMin=0)) float LaunchStrain = 20.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Pursuit) TSet<FName> PursuitOpeners;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Pursuit) FGhostMissPursuit FirstPursuit;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Pursuit) FGhostMissPursuit SecondPursuit;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Pressure) FGhostRivalEscape FirstEscape;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Pressure) FGhostRivalEscape SecondEscape;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Pressure, meta=(Units="s", ClampMin=0)) float RelaxAfter = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=Pressure, meta=(ClampMin=0)) float ReliefPerSecond = 2.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(Units="s", ClampMin=0)) float FirstFlurryCooldown = 5.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(Units="s", ClampMin=0)) float SecondFlurryCooldown = 3.5f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(Units="s", ClampMin=0)) float WaveCooldown = 4.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(Units="s", ClampMin=0)) float FinaleCooldown = 10.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(TitleProperty="ID")) TArray<FGhostRivalChoice> Attacks;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=AI, meta=(ClampMin=0, ClampMax=1)) float PhaseThreshold = .5f;
	UPROPERTY(EditAnywhere, Category=AI, meta=(Units="s", ClampMin=".18", ClampMax=".25")) float ReactionDelay = .21f;
	UPROPERTY(EditAnywhere, Category=AI, meta=(Units="s", ClampMin=1, ClampMax=10)) float Memory = 6.f;
	UPROPERTY(EditAnywhere, Category=AI, meta=(ClampMin=0, ClampMax=".65")) float ReadChance = .61f;

	const FGhostRivalChoice* Choice(FName ID) const
	{
		return ID.IsNone() ? nullptr : Attacks.FindByPredicate([ID](const FGhostRivalChoice& Attack)
		{
			return Attack.ID == ID || Attack.Slow == ID;
		});
	}
};
