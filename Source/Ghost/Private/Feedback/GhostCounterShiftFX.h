#pragma once

#include "CoreMinimal.h"

class ACharacter;
struct FGhostShiftPath;

namespace GhostCounterShiftFX
{
	// World-space capsule centres and quadratic control point. The combat
	// timeline owns the teleport, visibility and when control is returned.
	bool Play(ACharacter& Hero, const FGhostShiftPath& Path, bool bRed, FVector Contact);
	void Cancel(ACharacter& Hero);
}
