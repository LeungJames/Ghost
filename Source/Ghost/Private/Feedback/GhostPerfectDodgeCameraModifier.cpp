#include "Feedback/GhostPerfectDodgeCameraModifier.h"

#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"

void UGhostPerfectDodgeCameraModifier::Start(float Boost, float Seconds, float PeakFraction)
{
	StartTime = GetWorld()->GetTimeSeconds();
	FOVBoost = Boost;
	Duration = Seconds;
	Peak = FMath::Clamp(PeakFraction, .01f, .99f);
}

void UGhostPerfectDodgeCameraModifier::Stop()
{
	if (IsValid(CameraOwner))
	{
		CameraOwner->RemoveCameraModifier(this);
		AddedToCamera(nullptr); // Unbind the camera manager's destruction delegate.
	}
}

bool UGhostPerfectDodgeCameraModifier::ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV)
{
	// Sample world time once per view. Blending two view targets must not advance the pulse twice.
	if (Duration > 0.f && GetWorld())
	{
		const float Progress = float((GetWorld()->GetTimeSeconds() - StartTime) / Duration);
		const float Phase = Progress < Peak ? Progress / Peak : (1.f - Progress) / (1.f - Peak);
		const float Weight = FMath::SmoothStep(0.f, 1.f, Phase);
		InOutPOV.FOV = FMath::Clamp(InOutPOV.FOV + FOVBoost * Weight, 1.f, 179.f);
	}
	return false;
}
