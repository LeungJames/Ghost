#pragma once

#include "CoreMinimal.h"

enum class EGhostPartner : uint8 { Boxer, Rival };
enum class EGhostStage : uint8 { Auto, First, Second };
enum class EGhostBehavior : uint8 { Duel, Dummy, Defense, Offense, Fixed };
enum class EGhostIntensity : uint8 { Off, Low, Normal, High };
enum class EGhostEscape : uint8 { Off, Normal, Aggressive };
enum class EGhostTail : uint8 { Random, Quick, Slow };
enum class EGhostFinale : uint8 { Random, Blue, Red };
enum class EGhostStringEnd : uint8 { Normal, Red, Blue, Color, Mixed };
enum class EGhostPatternType : uint8 { Standard, Flurry, Eclipse, Mixed };

struct FGhostPattern
{
	FName Move;
	const TCHAR* Label;
	bool bLate = false;
	TArray<FName> FollowUps = {};
	EGhostPatternType Type = EGhostPatternType::Standard;
};

/** Per-world practice choices. The panel edits a copy until the user applies it. */
struct GHOST_API FGhostQuickTrainingSettings
{
	EGhostPartner Partner = EGhostPartner::Boxer;
	EGhostStage Stage = EGhostStage::Auto;
	EGhostBehavior Behavior = EGhostBehavior::Duel;
	EGhostIntensity Attack = EGhostIntensity::Normal;
	EGhostIntensity Defense = EGhostIntensity::Normal;
	EGhostIntensity Pursuit = EGhostIntensity::Normal;
	int32 Pattern = 0;
	bool bInfinite = false;
	bool bRealPoise = false;
	EGhostIntensity Flurries = EGhostIntensity::Normal;
	EGhostIntensity Waves = EGhostIntensity::Normal;
	EGhostEscape Escape = EGhostEscape::Normal;
	EGhostTail Tail = EGhostTail::Random;
	EGhostFinale Finale = EGhostFinale::Random;
	EGhostStringEnd StringEnd = EGhostStringEnd::Normal;
	bool bTailCue = false;

	bool IsRival() const { return Partner == EGhostPartner::Rival; }
	bool IsDefault() const;
	void Normalize();
	float RecoveryScale() const;
	float GuardWeight() const;
	FName FixedMove() const;
	FName FixedPunch(int32 Completed) const;
};

namespace GhostQuick
{
	GHOST_API TConstArrayView<FGhostPattern> Patterns(EGhostPartner Partner);
	GHOST_API bool SupportsTailVariant(FName Move);
	/** Null in the lab and outside the two practice maps. */
	GHOST_API const FGhostQuickTrainingSettings* Active(const UWorld* World);
	GHOST_API bool Assisted(const UWorld* World);
	GHOST_API bool Unlimited(const UWorld* World);
	GHOST_API bool Drilling(const UWorld* World);
}
