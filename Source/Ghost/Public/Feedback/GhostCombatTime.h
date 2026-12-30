#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GhostCombatTime.generated.h"

class UGhostCombatComponent;
enum class EGhostCutRole : uint8;
struct FGhostResolvedHit;
struct FGhostPerfectDodgeSettings;

/** One owner of world dilation per fight. Local animation stops remain on the fighters. */
UCLASS()
class GHOST_API UGhostCombatTime final : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	void Impact(UGhostCombatComponent& Hero, const FGhostResolvedHit& Result);
	void Execution(UGhostCombatComponent& Hero);
	void Assist(UGhostCombatComponent& Hero, bool bShatter);
	void Shatter(UGhostCombatComponent& Hero);
	static float Parry(UGhostCombatComponent& Hero, EGhostCutRole Cut, bool bStrong, bool bBreak = false);
	static void Broken(UGhostCombatComponent& Defender);
	void Counter(const UGhostCombatComponent& Hero);
	void CounterShift(UGhostCombatComponent& Hero, float Seconds);
	void Dodge(UGhostCombatComponent& Hero, const FGhostPerfectDodgeSettings& Settings);
	void Cancel(const AActor* Owner);
	void SetTrainingSpeed(float Speed);
	virtual void Deinitialize() override;
	virtual void Tick(float Delta) override;
	virtual TStatId GetStatId() const override;
	float Rate() const { return bApplied ? Factor : 1.f; }

private:
	enum class EBeat : uint8 { None, Heavy, Dodge, Clash, Assist, Shatter, BreakParry, CounterShift, Kill, Execution };
	EBeat Beat = EBeat::None;
	TWeakObjectPtr<UGhostCombatComponent> Source;
	float TrainingRate = 1.f, TrainingBase = 1.f;
	float Original = 1.f, Applied = 1.f, Factor = 1.f, Duration = 0.f;
	float HoldRate = 1.f, Release = 0.f;
	double Until = 0.;
	bool bApplied = false;
	void Request(UGhostCombatComponent& Hero, EBeat Event, float Scale, float Seconds, float ReleaseSeconds = 0.f);
	void Apply();
	void Clear();
};
