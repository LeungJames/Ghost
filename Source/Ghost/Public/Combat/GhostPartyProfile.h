#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GhostPartyProfile.generated.h"

class UGhostMoveSetDataAsset;
class UGhostLoadoutDataAsset;
class UMaterialInterface;
class UNiagaraSystem;
class USoundBase;

USTRUCT(BlueprintType)
struct GHOST_API FGhostAssistMoves
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) TObjectPtr<UGhostMoveSetDataAsset> Set;
	UPROPERTY(EditAnywhere) FName Ground;
	UPROPERTY(EditAnywhere) FName Air;
	UPROPERTY(EditAnywhere) FName Ranged;
	UPROPERTY(EditAnywhere) FName AirRanged;
	UPROPERTY(EditAnywhere, meta=(ClampMin="0", Units="cm")) float Approach = 0.f;

	FName Select(bool bProjectile, bool bAir) const
	{
		return bProjectile ? (bAir ? AirRanged : Ranged) : (bAir ? Air : Ground);
	}
};

/** Both fighters use the same Quinn skeleton, capsule and health. */
UCLASS(BlueprintType)
class GHOST_API UGhostPartyProfile : public UDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category=Fighter) TObjectPtr<UGhostMoveSetDataAsset> Mage;
	UPROPERTY(EditAnywhere, Category=Fighter) TObjectPtr<UGhostLoadoutDataAsset> MageLoadout;
	UPROPERTY(EditAnywhere, Category=Fighter) FLinearColor Armor = FLinearColor(.82f, .85f, .98f);
	UPROPERTY(EditAnywhere, Category=Fighter) FLinearColor Torso = FLinearColor(.115f, .018f, .25f);
	UPROPERTY(EditAnywhere, Category=Switch, meta=(ClampMin=".45", Units="s")) float SwitchCooldown = 5.f;
	UPROPERTY(EditAnywhere, Category=Switch, meta=(ClampMin="0", Units="cm")) float SideDistance = 132.f;
	UPROPERTY(EditAnywhere, Category=Switch) TObjectPtr<UNiagaraSystem> SwitchFX;
	UPROPERTY(EditAnywhere, Category=Switch) TObjectPtr<UMaterialInterface> Echo;
	UPROPERTY(EditAnywhere, Category=Switch) TObjectPtr<USoundBase> SwitchSound;
	UPROPERTY(EditAnywhere, Category=Assist, meta=(TitleProperty="Ground")) TArray<FGhostAssistMoves> Assists;
	UPROPERTY(EditAnywhere, Category=Assist, meta=(ClampMin=".45", Units="s")) float AssistCooldown = 3.f;
	UPROPERTY(EditAnywhere, Category=Assist, meta=(ClampMin="0", Units="s")) float AssistWindow = .15f;
	UPROPERTY(EditAnywhere, Category=Assist, meta=(ClampMin="0", ClampMax="180", Units="deg")) float HalfAngle = 60.f;
	UPROPERTY(EditAnywhere, Category=Assist, meta=(ClampMin="0", Units="s")) float HitStop = .11f;
	UPROPERTY(EditAnywhere, Category=Assist, meta=(ClampMin="0", Units="s")) float Stun = .65f;
	UPROPERTY(EditAnywhere, Category=Assist, meta=(ClampMin="0")) float PoiseDamage = 25.f;
	/** Horizontal center-to-center spacing after a ranged assist. */
	UPROPERTY(EditAnywhere, Category="Assist|Spacing", meta=(ClampMin="0", Units="cm")) float AssistRange = 400.f;
	UPROPERTY(EditAnywhere, Category="Assist|Spacing", meta=(ClampMin="0", Units="cm")) float GroundRetreat = 310.f;
	UPROPERTY(EditAnywhere, Category="Assist|Spacing", meta=(ClampMin="0", Units="cm")) float AirRetreat = 250.f;
	UPROPERTY(EditAnywhere, Category="Assist|Spacing", meta=(ClampMin="0.01", Units="s")) float RetreatSeconds = .26f;
	UPROPERTY(EditAnywhere, Category=Assist) TObjectPtr<UNiagaraSystem> AssistFX;
	UPROPERTY(EditAnywhere, Category=Assist) TObjectPtr<USoundBase> AssistSound;
};
