#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "GhostGymHUD.generated.h"

UCLASS()
class GHOST_API AGhostGymHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
	virtual void ShowDebugInfo(float& YL, float& YPos) override;
};
