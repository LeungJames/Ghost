#include "Feedback/GhostCombatAudioBus.h"

#include "Engine/World.h"
#include "Feedback/GhostCombatAudioProfile.h"
#include "Ghost/Ghost.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "Sound/SoundMix.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	void LogBusChange(const TCHAR* Bus, const TCHAR* Action)
	{
		static const bool bLog = FParse::Param(FCommandLine::Get(),TEXT("GhostAudioLog"));
		if (bLog) UE_LOG(LogGhost,Display,TEXT("GHOST_BUS frame=%llu bus=%s action=%s"),GFrameCounter,Bus,Action);
	}
}

TStatId UGhostCombatAudioBus::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGhostCombatAudioBus, STATGROUP_Tickables);
}

bool UGhostCombatAudioBus::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGhostCombatAudioBus::EnsureProfile()
{
	if (Bank || bWarned) return;
	const TCHAR* Path = TEXT("/Game/Combat/Data/DA_CombatAudio.DA_CombatAudio");
	if (FPackageName::DoesPackageExist(TEXT("/Game/Combat/Data/DA_CombatAudio")))
		Bank = LoadObject<UGhostCombatAudioProfile>(nullptr,Path);
	if (!Bank)
	{
		bWarned = true;
		UE_LOG(LogGhost,Warning,TEXT("Combat audio profile %s is missing; run Ghost.BuildCombatAudioBus. Bus ducking is disabled."),Path);
	}
	else if (!Bank->SlowMotionDuck || !Bank->ExecutionDuck || !Bank->AccentDuck)
	{
		bWarned = true;
		UE_LOG(LogGhost,Warning,TEXT("%s has no ducking mixes; run Ghost.BuildCombatAudioBus."),Path);
	}
}

UGhostCombatAudioProfile* UGhostCombatAudioBus::Profile()
{
	EnsureProfile();
	return Bank;
}

void UGhostCombatAudioBus::Push(TObjectPtr<USoundMix>& Slot, USoundMix* Mix)
{
	if (!Mix || Slot == Mix) return;
	Pop(Slot);
	UGameplayStatics::PushSoundMixModifier(this,Mix);
	Slot = Mix;
	LogBusChange(Slot == SlowActive ? TEXT("slow") : Slot == AccentActive ? TEXT("accent") : TEXT("execution"),TEXT("start"));
}

void UGhostCombatAudioBus::Pop(TObjectPtr<USoundMix>& Slot)
{
	if (!Slot) return;
	UGameplayStatics::PopSoundMixModifier(this,Slot);
	LogBusChange(Slot == SlowActive ? TEXT("slow") : Slot == AccentActive ? TEXT("accent") : TEXT("execution"),TEXT("end"));
	Slot = nullptr;
}

void UGhostCombatAudioBus::DuckSlowMotion(float Seconds)
{
	EnsureProfile();
	auto* World = GetWorld();
	if (!World || !Bank || !Bank->SlowMotionDuck || World->IsNetMode(NM_DedicatedServer)) return;
	Push(SlowActive,Bank->SlowMotionDuck);
	const double Now = World->GetAudioTimeSeconds();
	SlowUntil = FMath::Max(SlowUntil,Now+FMath::Max(Seconds,.05f));
}

void UGhostCombatAudioBus::EndSlowMotion()
{
	Pop(SlowActive);
	SlowUntil = 0.;
}

void UGhostCombatAudioBus::DuckExecution(float Seconds)
{
	EnsureProfile();
	auto* World = GetWorld();
	if (!World || !Bank || !Bank->ExecutionDuck || World->IsNetMode(NM_DedicatedServer)) return;
	Push(ExecutionActive,Bank->ExecutionDuck);
	const double Now = World->GetAudioTimeSeconds();
	ExecutionUntil = FMath::Max(ExecutionUntil,Now+FMath::Max(Seconds,.05f));
}

void UGhostCombatAudioBus::EndExecution()
{
	Pop(ExecutionActive);
	ExecutionUntil = 0.;
}

void UGhostCombatAudioBus::DuckAccent(float Strength)
{
	EnsureProfile();
	auto* World = GetWorld();
	if (!World || !Bank || !Bank->AccentDuck || World->IsNetMode(NM_DedicatedServer)) return;
	const double Now = World->GetAudioTimeSeconds();
	if (Now < AccentUntil) return;
	// Own the removal like the other ducks. The authored asset length is only the
	// intended accent length, never the thing that takes the mix back off the buses.
	Push(AccentActive,Bank->AccentDuck);
	const float Held = Bank->AccentDuck->Duration > 0.f ? Bank->AccentDuck->Duration : .22f;
	AccentUntil = Now + Held*FMath::Clamp(Strength,.25f,1.f);
}

void UGhostCombatAudioBus::EndAccent()
{
	Pop(AccentActive);
	AccentUntil = 0.;
}

void UGhostCombatAudioBus::Tick(float Delta)
{
	Super::Tick(Delta);
	if (!SlowActive && !ExecutionActive && !AccentActive) return;
	auto* World = GetWorld();
	if (!World) return;
	const double Now = World->GetAudioTimeSeconds();
	if (SlowActive && Now >= SlowUntil) EndSlowMotion();
	if (ExecutionActive && Now >= ExecutionUntil) EndExecution();
	if (AccentActive && Now >= AccentUntil) EndAccent();
}

void UGhostCombatAudioBus::Deinitialize()
{
	Pop(SlowActive);
	Pop(ExecutionActive);
	Pop(AccentActive);
	AccentUntil = SlowUntil = ExecutionUntil = 0.;
	Super::Deinitialize();
}
