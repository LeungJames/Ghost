#pragma once

#include "CoreMinimal.h"
#include "GhostPerfectDodgeSettings.generated.h"

/** All durations use game time, including the interval under global time dilation. */
USTRUCT(BlueprintType)
struct GHOST_API FGhostPerfectDodgeSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s"))
	float WindowSeconds = .2f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s"))
	float InvulnerableSeconds = .5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0.01", ClampMax="1"))
	float TimeDilation = .4f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s"))
	float SlowMoSeconds = .1f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="deg"))
	float FOVBoost = 10.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s"))
	float FOVSeconds = .2f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s"))
	float EchoDelay = .1f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0", Units="s"))
	float EchoLifetime = 2.f;

	bool IsInWindow(float FramesUntilHit, float FramesPerSecond) const
	{
		// Account for sub-frame rounding at both boundaries of the attacker's montage.
		return WindowSeconds > 0.f && FramesPerSecond > 0.f && FramesUntilHit > UE_KINDA_SMALL_NUMBER
			&& FramesUntilHit <= WindowSeconds * FramesPerSecond + UE_KINDA_SMALL_NUMBER;
	}
};
