#pragma once

#include "CoreMinimal.h"
#include "Combat/Data/GhostEffects.h"
#include "GhostGuardFeedbackProfile.generated.h"

struct FGhostHitWindow;
enum class EGhostCutRole : uint8;
class UGhostMoveSetDataAsset;

enum class EGhostGuardOutcome : uint8 { None, Block, Break, Parry, Lethal };
enum class EGhostGuardStyle : uint8 { Katana, Ember, Fist, Axe, Staff, Orbit, Briar };

UENUM()
enum class EGhostGuardForce : uint8 { Rapid, Projectile, Fist, Blade, Heavy, Massive, Rush };

/** All three times start together, after local hit stop. They never gate an action. */
USTRUCT()
struct GHOST_API FGhostGuardMotion
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, meta=(ClampMin="0",ClampMax="75")) float Slide = 0.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0")) float Brake = 0.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin=".01")) float TravelSeconds = .1f;
	UPROPERTY(EditAnywhere, meta=(ClampMin=".01")) float Recovery = .15f;
};

USTRUCT()
struct GHOST_API FGhostGuardTuning
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) FGhostGuardMotion Motion;
	UPROPERTY(EditAnywhere, meta=(ClampMin=".01")) float Seconds = .1f;
	UPROPERTY(EditAnywhere) float FOV = 0.f;
	/** Positive values push the camera forward and down, respectively. */
	UPROPERTY(EditAnywhere) float Travel = 0.f;
	UPROPERTY(EditAnywhere) float Sink = 0.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0")) float Shake = 0.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0",ClampMax="64")) int32 Sparks = 0;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0",ClampMax="2")) float PoseStrength = 1.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0",ClampMax="2")) float RumbleScale = 1.f;
	/** Optional replacement for the metal transient (or fracture on break). */
	UPROPERTY(EditAnywhere) TObjectPtr<USoundBase> ImpactSound = nullptr;
};

/** Synchronous snapshot of one resolved player contact, independent of damage confirmation. */
struct GHOST_API FGhostGuardResult
{
	FGhostHitContext Contact;
	EGhostGuardOutcome Outcome = EGhostGuardOutcome::None;
	EGhostGuardForce Force = EGhostGuardForce::Blade;
	EGhostGuardStyle Style = EGhostGuardStyle::Katana;
	FVector PushDirection = FVector::ZeroVector;
	bool bLeft = false, bShatter = false;
	EGhostCutRole Cut{};
	bool bIntermediate = false;
	float PostureBefore = 0.f, PostureAfter = 0.f;
	FGhostGuardTuning Tuning;
	bool IsHeavy() const { return Force == EGhostGuardForce::Heavy || Force == EGhostGuardForce::Massive || Force == EGhostGuardForce::Rush; }
};

UCLASS()
class GHOST_API UGhostGuardFeedbackProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UGhostGuardFeedbackProfile();
	UPROPERTY(EditAnywhere, Category=Impact) TMap<EGhostGuardForce, FGhostGuardTuning> Blocks;
	UPROPERTY(EditAnywhere, Category=Impact) TMap<FName, EGhostGuardForce> MoveOverrides;
	UPROPERTY(EditAnywhere, Category=Impact) FGhostGuardTuning Parry;
	UPROPERTY(EditAnywhere, Category=Impact) TMap<EGhostGuardForce, FGhostGuardMotion> ParryMotion;
	UPROPERTY(EditAnywhere, Category=Impact) FGhostGuardTuning Break;
	void Configure(FGhostGuardResult& Result, const FGhostHitWindow& Hit, const UGhostMoveSetDataAsset* Set) const;
};
