#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostPartyProfile.generated.h"

class UGhostMoveSetDataAsset;
class UMaterialInterface;
class UNiagaraSystem;
class USoundBase;

/** Both fighters use the same Quinn skeleton, capsule and health. */
UCLASS(BlueprintType)
class GHOST_API UGhostPartyProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category=Fighter) TObjectPtr<UGhostMoveSetDataAsset> Mage;
	UPROPERTY(EditAnywhere, Category=Fighter) FLinearColor Armor = FLinearColor(.82f, .85f, .98f);
	UPROPERTY(EditAnywhere, Category=Fighter) FLinearColor Torso = FLinearColor(.115f, .018f, .25f);
	UPROPERTY(EditAnywhere, Category=Switch, meta=(ClampMin=".45", Units="s")) float SwitchCooldown = 5.f;
	UPROPERTY(EditAnywhere, Category=Switch, meta=(ClampMin="0", Units="cm")) float SideDistance = 132.f;
	UPROPERTY(EditAnywhere, Category=Switch) TObjectPtr<UNiagaraSystem> SwitchFX;
	UPROPERTY(EditAnywhere, Category=Switch) TObjectPtr<UMaterialInterface> Echo;
	UPROPERTY(EditAnywhere, Category=Switch) TObjectPtr<USoundBase> SwitchSound;
};
