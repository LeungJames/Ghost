#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraModifier.h"
#include "GhostPerfectDodgeCameraModifier.generated.h"

/** Adds a short pulse to the final view from either Gameplay Cameras or the spring arm. */
UCLASS()
class GHOST_API UGhostPerfectDodgeCameraModifier : public UCameraModifier
{
	GENERATED_BODY()

public:
	void Start(float Boost, float Seconds, float PeakFraction = .5f);
	void Stop();
	virtual bool ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV) override;

private:
	double StartTime = 0.;
	float FOVBoost = 0.f;
	float Duration = 0.f;
	float Peak = .5f;
};
