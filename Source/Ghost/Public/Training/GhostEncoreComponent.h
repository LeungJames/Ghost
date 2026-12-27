#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostEffects.h"
#include "GameFramework/SaveGame.h"
#include "GhostEncoreComponent.generated.h"

class UCanvas;
class UGhostCombatComponent;
struct FGhostResolvedHit;

/** One local record per arena. Splits compare matching points in the two runs. */
UCLASS()
class UGhostEncoreRecord final : public USaveGame
{
	GENERATED_BODY()
public:
	UPROPERTY() int32 Score = 0;
	UPROPERTY() TArray<int32> Splits;
};

/** Optional score attack. Observes resolved combat events, never directs the fight. */
UCLASS()
class GHOST_API UGhostEncoreComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostEncoreComponent();
	void Toggle();
	bool IsArmed() const { return State == EPhase::Armed; }
	bool IsRunning() const { return State == EPhase::Playing; }
	int32 Points() const { return Run.Score; }
	int32 Chain() const { return Run.Streak; }
	int32 Rank() const { return Run.Tier; }
	int32 Best() const { return Record ? Record->Score : 0; }
	void Draw(UCanvas& Canvas, float Unit) const;

protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick TickType, FActorComponentTickFunction* Tick) override;

private:
	enum class EPhase : uint8 { Off, Armed, Playing, Results };
	static constexpr double Seconds = 60.;
	static constexpr double LinkTime = 3.;
	static constexpr int32 Voices = 6;
	static constexpr int32 Tiers = 7;
	static constexpr int32 Thresholds[Tiers] = {0,160,400,720,1100,1640,2400};

	struct FRun
	{
		double Start = 0., Last = -10., Rise = -10., End = -20., Assist = -10., Alignment = -10.;
		int32 Score = 0, Streak = 0, Longest = 0, Peak = 0, Tier = 0, Momentum = 0;
		int32 Hits = 0, DamageTaken = 0, Defenses = 0, Gain = 0;
		uint8 Lit = 0;
		int32 Previous = INDEX_NONE;
		bool bRecord = false;
		FString Callout;
		TArray<int32> Splits;
		TArray<FName> Recent;
		TSet<uint64> Windows;
		// Each second contributes the colors of the weapons that actually connected.
		uint8 Trace[60] = {};
	};
	FRun Run;
	EPhase State = EPhase::Off;
	UPROPERTY(Transient) TObjectPtr<UGhostEncoreRecord> Record;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	FString Slot;
	void Unbind();
	void AdvanceClock(double Now);
	void Finish(double Now);
	void Reward(int32 Value, const TCHAR* Label, double Now);
	void Defend(const TCHAR* Label);
	void Hit(const FGhostResolvedHit& Result);
	UFUNCTION() void Hurt(AActor* Other, float Damage);
	UFUNCTION() void ResetChain();
	UFUNCTION() void Parry(const FGhostHitContext& Contact);
	UFUNCTION() void Dodge();
};
