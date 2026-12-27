#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostClashProfile.generated.h"

class UCameraShakeAsset;
class UMaterialInterface;
class USoundBase;

/** Cosmetic settings only. Windows, hit stop and poise belong to combat. */
UCLASS(BlueprintType)
class GHOST_API UGhostClashProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category=Light) TObjectPtr<UMaterialInterface> Ink;
	UPROPERTY(EditAnywhere, Category=Light) TObjectPtr<UMaterialInterface> Glow;
	UPROPERTY(EditAnywhere, Category=Light) FLinearColor Sparks = FLinearColor(1.f, .45f, .045f);
	UPROPERTY(EditAnywhere, Category=Light) FLinearColor Blade = FLinearColor(.035f, .68f, 1.f);
	UPROPERTY(EditAnywhere, Category=Light) FLinearColor Fists = FLinearColor(.58f, .83f, 1.f);
	UPROPERTY(EditAnywhere, Category=Light, meta=(ClampMin="0", Units="cm")) float RingRadius = 98.f;
	UPROPERTY(EditAnywhere, Category=Light, meta=(ClampMin="0", Units="cm")) float RippleRadius = 245.f;
	UPROPERTY(EditAnywhere, Category=Light, meta=(ClampMin="0", Units="s")) float RippleSeconds = .38f;
	UPROPERTY(EditAnywhere, Category=Light, meta=(ClampMin="0", Units="s")) float PauseCueSeconds = .14f;
	UPROPERTY(EditAnywhere, Category=HUD, meta=(ClampMin="0", Units="s")) float LabelSeconds = .72f;

	UPROPERTY(EditAnywhere, Category=Camera) TObjectPtr<UCameraShakeAsset> Shake;
	UPROPERTY(EditAnywhere, Category=Camera, meta=(ClampMin="0")) float ShakeScale = .56f;
	UPROPERTY(EditAnywhere, Category=Camera, meta=(ClampMin="0", Units="deg")) float ZoomDegrees = 5.f;
	UPROPERTY(EditAnywhere, Category=Camera, meta=(ClampMin="0", Units="s")) float ZoomSeconds = .18f;
	UPROPERTY(EditAnywhere, Category=Controller, meta=(ClampMin="0", ClampMax="1")) float FistRumble = .48f;

	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> Metal;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> Thump;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> Ring;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> Shatter;
	UPROPERTY(EditAnywhere, Category=Audio) TObjectPtr<USoundBase> GunCatch;
};
