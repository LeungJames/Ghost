#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;
class UMaterialInterface;

namespace GhostRivalArmor
{
	enum EFinish : uint8 { Lacquer, Iron, Steel, Pearl, Count };
	void Fit(USkeletalMeshComponent& Body, UStaticMeshComponent& Sword, UStaticMeshComponent& Sheath,
		const TArray<TObjectPtr<UMaterialInterface>>& Finishes);
}
