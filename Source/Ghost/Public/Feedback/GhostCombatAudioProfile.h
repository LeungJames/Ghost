#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostCombatAudioProfile.generated.h"

class USoundBase;
class USoundAttenuation;
class USoundClass;
class USoundMix;
class USoundSubmix;

UENUM(BlueprintType)
enum class EGhostFoley : uint8
{
	Body, Trauma, Bone, Cut, Tear, Burst, Tissue, Fall, Edge, AxeWind, Chop, Pull, Plate, Parry,
	ExhaleM, HurtM, ExhaleF, HurtF, Beast, ThreatBlue, ThreatRed,
	ImpactMetal, ImpactBone, ImpactFlesh, ImpactBody, ImpactSub, ImpactRoom, ImpactVault,
	ImpactDive, ImpactRupture
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostFoleyLayer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) TArray<TObjectPtr<USoundBase>> Variations;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="2")) float Gain = 1.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax=".25")) float PitchSpread = .045f;
};

/** Shared material and vocal layers. Attack timing and elemental accents stay on their original profiles. */
UCLASS(BlueprintType)
class GHOST_API UGhostCombatAudioProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere) TMap<EGhostFoley, FGhostFoleyLayer> Layers;
	UPROPERTY(EditAnywhere) TObjectPtr<USoundAttenuation> Attenuation;
	// Bus tree created by Ghost.BuildCombatAudioBus. Combat and Foley route their
	// one-shots here so slow motion and finishers can duck them together.
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundClass> MasterClass;
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundClass> CombatClass;
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundClass> FoleyClass;
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundClass> AmbienceClass;
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundSubmix> MasterBus;
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundSubmix> CombatBus;
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundSubmix> FoleyBus;
	UPROPERTY(EditAnywhere, Category=Bus) TObjectPtr<USoundSubmix> AmbienceBus;
	UPROPERTY(EditAnywhere, Category=Ducking) TObjectPtr<USoundMix> AccentDuck;
	UPROPERTY(EditAnywhere, Category=Ducking) TObjectPtr<USoundMix> SlowMotionDuck;
	UPROPERTY(EditAnywhere, Category=Ducking) TObjectPtr<USoundMix> ExecutionDuck;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="2")) float Gain = 1.f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="1")) float OriginalImpactGain = .68f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="1")) float SecondaryGain = .22f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", ClampMax="1")) float LightPainChance = .12f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="s")) float VoiceGap = .42f;
	UPROPERTY(EditAnywhere, meta=(ClampMin="1", ClampMax="24")) int32 MaxVoices = 10;
};
