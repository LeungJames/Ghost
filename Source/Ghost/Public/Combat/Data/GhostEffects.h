#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostEffects.generated.h"

class UNiagaraSystem;
class USoundBase;
class UMaterialInterface;

USTRUCT(BlueprintType)
struct GHOST_API FGhostHitContext
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) TObjectPtr<AActor> Attacker;
	UPROPERTY(BlueprintReadOnly) TObjectPtr<AActor> Victim;
	UPROPERTY(BlueprintReadOnly) FVector ImpactPoint = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) FVector ImpactNormal = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) FVector SlashDirection = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) FVector AttackDirection = FVector::ZeroVector;
	/** Approximate contact bone projected from the gameplay capsule. */
	UPROPERTY(BlueprintReadOnly) FName HitBone;
	UPROPERTY(BlueprintReadOnly) FName SourceBone = TEXT("hand_r");
	UPROPERTY(BlueprintReadOnly) FName MoveID;
	UPROPERTY(BlueprintReadOnly) int32 HitIndex = INDEX_NONE;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostBoneImpactSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="20")) float VictimDegrees = 6.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="6")) float RecoilDegrees = 1.5f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax=".4", Units="s")) float Duration = .11f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax=".6")) float ReboundRatio = .3f;
};

UCLASS(BlueprintType)
class GHOST_API UGhostImpactProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UNiagaraSystem> Sparks;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<USoundBase> Sound;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FLinearColor Color = FLinearColor(1,.32f,.025f);
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin=".1")) float Size = 1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0")) float FlashSeconds = .058f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="1")) float FlashOpacity = .83f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="1")) float ImpactVolume = .72f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", ClampMax="2")) float FragmentDensity = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UMaterialInterface> FlashMaterial;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0")) float RingRadius = 0;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bGroundWave = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Bone Impact") FGhostBoneImpactSettings BoneImpact;
	/** Optional per-move tuning for moves sharing the same sound and sparks. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Bone Impact") TMap<FName, FGhostBoneImpactSettings> BoneImpactOverrides;
#if WITH_EDITORONLY_DATA
	/** Seed the original profiles once, preserving subsequent designer edits. */
	UPROPERTY() bool bBoneImpactConfigured = false;
#endif
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostSwingFX
{
	GENERATED_BODY()

	/** Absolute frames in the source animation. -1 disables the blade. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 Start = -1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 End = -1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float TrailSeconds = .13f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float ReachScale = 1.20f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float Width = 43;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float ArcTilt = 26;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bReverse = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) int32 SoundFrame = -1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<USoundBase> Sound;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float Pitch = 1.f;
	/** Spawn echoes only on a long approach, or for named power moves. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly) bool bEcho = false;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostWeaponStyle
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UMaterialInterface> Slash;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UMaterialInterface> Glow;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<UMaterialInterface> Silhouette;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) FLinearColor Tint = FLinearColor(.02f,.55f,1);
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<USoundBase> Draw;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<USoundBase> Sheathe;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<USoundBase> Jump;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) TObjectPtr<USoundBase> Land;
	UPROPERTY(EditAnywhere, BlueprintReadOnly) float EchoThreshold = 95;
};
