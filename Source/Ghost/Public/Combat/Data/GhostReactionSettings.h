#pragma once

#include "CoreMinimal.h"
#include "GhostReactionSettings.generated.h"

class UAnimSequence;

/** The attacker requests a response. The defender supplies the matching animation. */
UENUM(BlueprintType)
enum class EGhostReactionType : uint8
{
	Default,
	LightLeft,
	LightRight,
	Medium,
	Heavy,
	Launch,
	Air,
	Slam,
	Death,
	AirLeft,
	AirRight
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostReactionSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reaction")
	EGhostReactionType Type = EGhostReactionType::Default;

	/** Short grounded displacement, separate from a knockback or a launcher. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reaction", meta=(ClampMin="0", Units="cm"))
	float PushDistance = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reaction", meta=(ClampMin="0.01", Units="s"))
	float PushSeconds = .1f;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostReactionSet
{
	GENERATED_BODY()

	/** Maps incoming hits to Reaction move IDs in this character's own move set. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reaction")
	TMap<EGhostReactionType, FName> Moves;

	/** Optional visual variants. Reuse the resolved move's clock, hit stun and authored exits. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reaction")
	TObjectPtr<UAnimSequence> GroundBack;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reaction")
	TObjectPtr<UAnimSequence> AirBack;

	/** Brief upper-body compression on actual floor contact. Never runs a get-up. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Reaction")
	TObjectPtr<UAnimSequence> SlamLanding;
};
