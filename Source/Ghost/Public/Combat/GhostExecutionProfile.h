#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostExecutionProfile.generated.h"

class UAnimSequence;
class UNiagaraSystem;
class USoundBase;
class UMaterialInterface;

UENUM(BlueprintType)
enum class EGhostExecutionStyle : uint8 { Paired, StarCage, VoidCollapse, GiantBlade, ThunderCourt, Ranged };

/** Legacy rows belong to the duel, boss and existing rear-only katana performances. */
UENUM(BlueprintType)
enum class EGhostExecutionWeapon : uint8 { Legacy, Katana, Fist, Axe, Guns, Staff, Orbit, Briar };

/** Both actors are evaluated against the same 30 fps timeline, even when a source clip is 60 fps. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostExecutionSegment
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) TObjectPtr<UAnimSequence> Clip;
	UPROPERTY(EditAnywhere) int32 Begin = 0;
	UPROPERTY(EditAnywhere) int32 End = 0;
	UPROPERTY(EditAnywhere) int32 FirstKey = 0;
	UPROPERTY(EditAnywhere) int32 LastKey = 0;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostExecutionTrack
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) TArray<FGhostExecutionSegment> Segments;
	/** Extracted root positions in actor space. Yaw remains relative to the common staging axis. */
	UPROPERTY(VisibleAnywhere) TArray<FVector> Root;
	const FGhostExecutionSegment* Segment(float Frame) const;
	FVector Position(float Frame) const;
};

USTRUCT(BlueprintType)
struct GHOST_API FGhostExecutionScene
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere) FName ID;
	UPROPERTY(EditAnywhere) EGhostExecutionWeapon Weapon = EGhostExecutionWeapon::Legacy;
	UPROPERTY(EditAnywhere) bool bComplex = false;
	UPROPERTY(EditAnywhere) EGhostExecutionStyle Style = EGhostExecutionStyle::Paired;
	UPROPERTY(EditAnywhere) bool bFromBehind = false;
	UPROPERTY(EditAnywhere) FGhostExecutionTrack Hero;
	UPROPERTY(EditAnywhere) FGhostExecutionTrack Victim;
	UPROPERTY(EditAnywhere) int32 LastFrame = 0;
	UPROPERTY(EditAnywhere) int32 KillFrame = 0;
	UPROPERTY(EditAnywhere) float PlayRate = 1.f;
	UPROPERTY(EditAnywhere) float StartGap = 0.f;
	UPROPERTY(EditAnywhere) int32 MatchFrame = 0;
	UPROPERTY(EditAnywhere) TArray<int32> Beats;
	/** Inclusive 30 fps intervals for sword arcs. */
	UPROPERTY(EditAnywhere) TArray<FIntPoint> Swings;
	UPROPERTY(EditAnywhere) float OrbitAngle = 45.f;
	UPROPERTY(EditAnywhere) float PreferredSide = 1.f;
	bool IsBoss() const { return Style == EGhostExecutionStyle::GiantBlade || Style == EGhostExecutionStyle::ThunderCourt; }
	bool IsMage() const
	{
		return Weapon == EGhostExecutionWeapon::Staff || Weapon == EGhostExecutionWeapon::Orbit ||
			Weapon == EGhostExecutionWeapon::Briar || Style == EGhostExecutionStyle::StarCage ||
			Style == EGhostExecutionStyle::VoidCollapse || Style == EGhostExecutionStyle::ThunderCourt;
	}
	bool IsRanged() const { return IsMage() || Weapon == EGhostExecutionWeapon::Guns; }
	bool DrawsSword() const { return Weapon == EGhostExecutionWeapon::Katana || (Weapon == EGhostExecutionWeapon::Legacy && !IsMage()); }
	bool IsComplete() const;
};

UCLASS(BlueprintType)
class GHOST_API UGhostExecutionProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere) TArray<FGhostExecutionScene> Scenes;
	UPROPERTY(EditAnywhere, Category=Range) float SwordRange = 300.f;
	UPROPERTY(EditAnywhere, Category=Range) float GunRange = 1000.f;
	UPROPERTY(EditAnywhere, Category=Range) float GiantRange = 400.f;
	UPROPERTY(EditAnywhere, Category=Range) float MagicRange = 1000.f;
	UPROPERTY(EditAnywhere, Category=Effects) TObjectPtr<UMaterialInterface> Ink;
	UPROPERTY(EditAnywhere, Category=Effects) TObjectPtr<UMaterialInterface> Glow;
	UPROPERTY(EditAnywhere, Category=Effects) TObjectPtr<UNiagaraSystem> Arcane;
	UPROPERTY(EditAnywhere, Category=Effects) TObjectPtr<UNiagaraSystem> Execution;
	UPROPERTY(EditAnywhere, Category=Effects) TObjectPtr<USoundBase> BladeSound;
	UPROPERTY(EditAnywhere, Category=Effects) TObjectPtr<USoundBase> ChargeSound;
	UPROPERTY(EditAnywhere, Category=Effects) TObjectPtr<USoundBase> EndSound;
};
