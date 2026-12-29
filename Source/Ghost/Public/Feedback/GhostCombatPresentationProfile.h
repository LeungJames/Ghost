#pragma once

#include "CoreMinimal.h"
#include "Combat/Data/GhostEffects.h"
#include "GhostCombatPresentationProfile.generated.h"

UENUM(BlueprintType)
enum class EGhostWeaponFeel : uint8 { Katana, Fist, Gun, Boss, Enemy, Mage, Orbit, Axe, Ember, Briar };

/** Authored once for similar attacks. Durations are seconds of undilated time. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostPresentationCue
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) EGhostWeaponFeel Weapon = EGhostWeaponFeel::Enemy;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax=".3")) float Stop = .04f;
	UPROPERTY(EditAnywhere) float FOV = -2.f;
	UPROPERTY(EditAnywhere) float Shake = .55f;
	UPROPERTY(EditAnywhere) float Strength = 1.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="-1", ClampMax="1")) float Side = 0.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin=".1", ClampMax="1")) float SlowRate = 1.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax=".5")) float SlowSeconds = 0.f;
	UPROPERTY(EditAnywhere) float Rumble = .34f;
	UPROPERTY(EditAnywhere) float FlashSeconds = .054f;
	UPROPERTY(EditAnywhere) FLinearColor Tint = FLinearColor(.06f,.54f,1.f);
	UPROPERTY(EditAnywhere) bool bHeavy = false;
	UPROPERTY(EditAnywhere) bool bRapid = false;
	UPROPERTY(EditAnywhere) bool bLaunch = false;
	UPROPERTY(EditAnywhere) bool bSlam = false;
	UPROPERTY(EditAnywhere) bool bCounter = false;
	UPROPERTY(EditAnywhere) bool bCharged = false;
};

UCLASS(BlueprintType)
class GHOST_API UGhostCombatPresentationProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere) FGhostPresentationCue Cue;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> TransientLayer;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> TailLayer;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> ArmorLayer;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> BreakLayer;
};

/** Immutable snapshot after damage/armor resolution. Local effects run per victim,
 * camera and timing run once per window, even across multiple sweep ticks. */
struct GHOST_API FGhostResolvedHit
{
	FGhostHitContext Contact;
	const UGhostCombatPresentationProfile* Profile = nullptr;
	FGhostPresentationCue Cue;
	uint32 AttackSerial = 0;
	int32 WoundStacks = 0;
	int32 Ignition = 0;
	bool bArmored = false;
	bool bBrokePoise = false;
	bool bKilled = false;
	bool bFirstInWindow = false;
	bool bAirStrike = false;
	bool bRanged = false;
};

namespace GhostFeedback
{
	GHOST_API bool Full();
	GHOST_API bool Trails();
	GHOST_API bool Contact();
	GHOST_API bool Ground();
	GHOST_API bool Lights();
	GHOST_API bool Attached();
	GHOST_API bool Audio();
	/** Resolves an authored combat FX material, logging a warning when the asset is absent. */
	GHOST_API UMaterialInterface* Material(const TCHAR* Name);
	GHOST_API UMaterialInterface* Glass();
	GHOST_API void PrepareSounds(TMap<FName,TObjectPtr<USoundBase>>& Bank);
	GHOST_API void Sound(AActor* Owner, FName ID, FVector At, float Volume, float Pitch = 1.f);
	GHOST_API float CameraScale();
	GHOST_API float ShakeScale();
	GHOST_API bool ScreenFX();
	GHOST_API float ParticleScale();
	GHOST_API float HitStopScale();
	GHOST_API bool SlowMotion();
	GHOST_API float RumbleScale();
}
