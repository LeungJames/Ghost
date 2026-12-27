#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "GhostGymHUD.generated.h"

class AGhostGymGameMode;

UCLASS()
class GHOST_API AGhostGymHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
	virtual void ShowDebugInfo(float& YL, float& YPos) override;
protected:
	void DrawLock(const APawn& Player, float Unit);
	void DrawClash(const APawn& Player, float Unit);
	void DrawParty(const APawn& Player, float Unit, float Left, float Top);
};

UCLASS()
class GHOST_API AGhostEclipseHUD : public AGhostGymHUD
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void DrawHUD() override;

	enum class EMode : uint8 { Full, Compact, Hidden };
	EMode GetDisplayMode() const { return Mode; }

private:
	struct FMeter
	{
		float Value = 1.f;
		float Trail = 1.f;
		double HoldUntil = 0.;
		void Update(float Ratio, double Now, float Delta);
	};
	void ResetDisplay();
	void DrawFormation(const AGhostGymGameMode& Gym, const APawn& Hero, float Unit);

	EMode Mode = EMode::Full;
	FMeter PlayerMeter, EnemyMeter;
	double HintStart = 0.;
	uint64 LastUpdateFrame = 0;
};
