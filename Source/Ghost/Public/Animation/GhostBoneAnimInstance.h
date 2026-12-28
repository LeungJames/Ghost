#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "GhostBoneAnimInstance.generated.h"

class UGhostBoneImpactComponent;
class UGhostGuardReactionComponent;

/** Parent of the pass-through post-process graph. The main AnimBP owns all gameplay animation. */
UCLASS(Transient, Blueprintable)
class GHOST_API UGhostBoneAnimInstance : public UAnimInstance
{
	GENERATED_BODY()
public:
	static bool CanApply(UClass* AnimClass, const USkeleton* Skeleton);
	virtual void NativeInitializeAnimation() override;
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;

private:
	friend struct FGhostBoneAnimProxy;
	friend class UGhostBoneImpactComponent;
	UPROPERTY(Transient) TObjectPtr<UGhostBoneImpactComponent> Impact;
	UPROPERTY(Transient) TObjectPtr<UGhostGuardReactionComponent> GuardReaction;
	TMap<FName, FTransform> BeforeImpact;
};
