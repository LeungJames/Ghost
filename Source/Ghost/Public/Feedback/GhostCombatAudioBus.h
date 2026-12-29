#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GhostCombatAudioBus.generated.h"

class USoundMix;
class UAudioComponent;
class UGhostCombatAudioProfile;

/**
 * One owner of the combat mix for the local world. Slow motion, executions and
 * decisive contacts duck the shared buses through authored USoundMix assets so
 * the accent stays on top without touching individual voices.
 */
UCLASS()
class GHOST_API UGhostCombatAudioBus final : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Deinitialize() override;
	virtual void Tick(float Delta) override;
	virtual TStatId GetStatId() const override;

	/** Sustained duck for the duration of a local slow-motion beat. */
	void DuckSlowMotion(float Seconds);
	void EndSlowMotion();
	/** Duck while a finisher plays. */
	void DuckExecution(float Seconds);
	void ExecutionBeat(float SecondsToKill, FVector At);
	void EndExecution();
	/** Short duck under a decisive hit. Repeated calls inside the same beat are ignored. */
	void DuckAccent(float Strength = 1.f);
	void EndAccent();
	UGhostCombatAudioProfile* Profile();

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void PrimeCombatSounds(UWorld& World);
	void EnsureProfile();
	void Push(TObjectPtr<USoundMix>& Slot, USoundMix* Mix);
	void Pop(TObjectPtr<USoundMix>& Slot);
	void FollowRate();
	void ExecutionSilence(bool bHold);

	UPROPERTY(Transient) TObjectPtr<UGhostCombatAudioProfile> Bank;
	UPROPERTY(Transient) TObjectPtr<USoundMix> SlowActive;
	UPROPERTY(Transient) TObjectPtr<USoundMix> ExecutionActive;
	UPROPERTY(Transient) TObjectPtr<USoundMix> AccentActive;
	enum class EExecutionPhase : uint8 { Lead, Dive, Silence, Burst };
	EExecutionPhase Phase = EExecutionPhase::Lead;
	TWeakObjectPtr<UAudioComponent> Dive;
	float LastPitch = 1.f;
	double SlowUntil = 0.;
	double ExecutionUntil = 0.;
	double AccentUntil = 0.;
	bool bWarned = false;
	bool bPrimed = false;
};
