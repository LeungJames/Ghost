#pragma once

#include "CoreMinimal.h"

namespace GhostFeedback
{
	// Compare the same combat, animation, camera and quality settings in editor takes.
	inline bool SpatialImpacts()
	{
#if WITH_EDITOR
		static const bool Enabled = !FParse::Param(FCommandLine::Get(), TEXT("GhostFXLegacy"));
		return Enabled;
#else
		return true;
#endif
	}
}
