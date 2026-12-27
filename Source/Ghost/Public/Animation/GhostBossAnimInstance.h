#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "GhostBossAnimInstance.generated.h"

/** Sword idle is the graph's base pose. Attacks and reactions take over the movement slot. */
UCLASS(Blueprintable)
class GHOST_API UGhostBossAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

private:
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> Gait;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> Clip;
};
