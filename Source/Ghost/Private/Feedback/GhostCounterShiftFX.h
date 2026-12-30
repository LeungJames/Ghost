#pragma once

#include "CoreMinimal.h"

class ACharacter;

namespace GhostCounterShiftFX
{
	// World-space capsule centres and quadratic control point. The combat
	// timeline owns the teleport, visibility and when control is returned.
	void Play(ACharacter& Hero, const FVector& Start, const FVector& End, const FVector& Control, bool bRed, float Seconds);
	void Cancel(ACharacter& Hero);
}
