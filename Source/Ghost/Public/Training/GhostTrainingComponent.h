#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Training/GhostTrainingScenario.h"
#include "Training/GhostQuickTraining.h"
#include "GhostTrainingComponent.generated.h"

class AGhostGymGameMode;
class ACharacter;
class UGhostHealthComponent;
struct FGhostExchange;

/** The panel edits a draft. None of these settings are applied before an explicit start. */
struct GHOST_API FGhostTrainingOptions
{
	int32 Mode = 0;      // AI, dummy, guard, selected drill
	int32 Health = 0;    // normal, unlimited, restore after pressure ends
	int32 Distance = 1;  // 150, 300, 500, 800, 1000 cm
	int32 Angle = 0;     // facing, side, back
	int32 Speed = 3;     // 25, 50, 75, 100 %
	int32 Hint = 0;      // guided, pulse, unassisted, blind
	int32 Variation = 1; // quick, delayed, mix, mixed delay
	int32 Drill = 0;
	bool bFullCombo = false;
	bool bHeat = false;
	bool bParty = false;
	bool bChain = false;
	bool bFrames = false;
	bool bTraces = false;
	bool bResources = false;
};

/** Repeated attempts use the normal attack timeline, collision and input path. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostTrainingComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostTrainingComponent();
	bool SupportsQuick() const { return bQuickGym; }
	const FGhostQuickTrainingSettings& QuickSettings() const { return Quick; }
	bool ApplyQuick(FGhostQuickTrainingSettings Settings);
	void ResetQuick();
	void ToggleQuickDummy();
	FGhostTrainingOptions Options;
	const FGhostTrainingOptions& Settings() const { return Applied; }
	bool StartDrill(int32 Index, bool bDemo = false);
	bool StartRecent(const FGhostExchange& Event, bool bDemo = false);
	bool StartFree();
	bool Retry();
	void Stop();
	bool IsActive() const { return Phase != EStage::Inactive; }
	bool IsDrilling() const { return IsActive() && Phase != EStage::Free; }
	bool IsDemo() const { return bShowing; }
	static FString DrillName(int32 Index);
	FString Status() const;
	FString Statistics() const;
	FString Hint() const;
	int32 Attempts() const { return Results.Num(); }
	int32 Streak() const { return Consecutive; }
	FName Attack() const { return CurrentAttack; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	enum class EStage : uint8 { Inactive, Free, Ready, Guard, Attacking, Respond, Review };
	struct FAttempt
	{
		bool bSuccess = false;
		bool bTimed = false;
		float Error = 0.f;
	};
	/** One attempt per sequence, even when several reflected waves are still in flight. */
	struct FSequenceRead
	{
		int32 Expected = 0, Seen = 0, Reflected = 0, Returned = 0, Landed = 0;
		FAttempt Result;
		FString Failure;
	};
	FSequenceRead Sequence;
	struct FRestore
	{
		UGhostHealthComponent* Life = nullptr;
		float Last = 0.f;
		double ReadyAt = 0.;
		void Update(double Now);
	};
	struct FLoadout
	{
		bool bMage = false;
		int32 Active = 0;
		int32 Reserve = 0;
	};
	UPROPERTY(EditDefaultsOnly, Category=Training) TObjectPtr<UGhostTrainingScenario> Lessons;
	UPROPERTY(Transient) FGhostDefenseDrill Setup;
	TWeakObjectPtr<AGhostGymGameMode> Gym;
	TWeakObjectPtr<AGhostEnemyCharacter> Fighter;
	TWeakObjectPtr<ACharacter> Hero;
	FGhostTrainingOptions Applied;
	FGhostQuickTrainingSettings Quick;
	EGhostBehavior LastActiveBehavior = EGhostBehavior::Duel;
	bool bQuickGym = false;
	void ConfigureQuick(bool bResetResistance);
	FLoadout CaptureLoadout() const;
	EStage Phase = EStage::Inactive;
	EGhostLesson Lesson = EGhostLesson::Count;
	FName CurrentAttack;
	FString Outcome;
	TArray<FAttempt> Results;
	FRestore Life[2];
	int32 Consecutive = 0;
	int32 Window = INDEX_NONE;
	FLoadout OriginalLoadout;
	FLoadout PracticeLoadout;
	float Angle = 0.f;
	bool bShowing = false;
	bool bRestorePassive = false;
	bool bSweepDefended = false;
	bool bBlocked = false;
	double Until = 0.;
	double RestingAt = 0.;
	double ResultAt = -1.;
	double LastActiveAt = 0.;
	bool Start(const FGhostDefenseDrill& Drill, EGhostLesson ID, const FGhostExchange* Exchange, bool bDemo, bool bFree = false);
	void Place();
	void ApplyLoadout(const FLoadout& Loadout);
	void OnExchange(const FGhostExchange& Exchange);
	bool IsSequence() const;
	bool MatchesAttack(FName Move) const;
	void OnSequenceCut(const FGhostExchange& Exchange);
	void OnWaveReturn(const FGhostExchange& Exchange);
	void CheckSequence();
	void OnBlocked(bool bLeft);
	void Review(const FString& Reason, const FAttempt* Attempt);
	bool Launch(FName Move);
	void ObserveAttack();
};
