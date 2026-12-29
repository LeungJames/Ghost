#include "Feedback/GhostCombatAudioBus.h"

#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatAudioProfile.h"
#include "Feedback/GhostCombatTime.h"
#include "GameFramework/Pawn.h"
#include "Ghost/Ghost.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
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

void UGhostCombatAudioBus::PrimeCombatSounds(UWorld& World)
{
	// Wait until the pawn has initialized its loadout. A cold on-demand
	// decode can otherwise start with a silent 4800-sample PCM block.
	if (World.IsNetMode(NM_DedicatedServer) || !World.GetAudioDeviceRaw())
	{
		bPrimed = true;
		return;
	}
	auto* Player = UGameplayStatics::GetPlayerPawn(&World, 0);
	if (!Player || !Player->HasActorBegunPlay()) return;
	bPrimed = true;
	const auto* Gear = Player->FindComponentByClass<UGhostEquipmentComponent>();
	if (!Gear) return;
	EnsureProfile();
	TSet<USoundBase*> Sounds;
	using L = EGhostFoley;
	if (Bank)
		for (L Kind : {L::ImpactMetal, L::ImpactBone, L::ImpactFlesh, L::ImpactBody, L::ImpactSub,
			L::ImpactRoom, L::ImpactVault, L::ImpactDive, L::ImpactRupture})
			if (const auto* Layer = Bank->Layers.Find(Kind))
				for (const auto& Wave : Layer->Variations)
					if (Wave) Sounds.Add(Wave.Get());
	// An axe landing can play the same transient as a swing and a contact.
	// Prime both routes together, once per unique wave, to avoid a late echo.
	auto Collect = [&Sounds](const UGhostMoveSetDataAsset* Set)
	{
		if (!Set) return;
		for (const auto& Move : Set->Moves)
		{
			if (Move.Effects.Sound) Sounds.Add(Move.Effects.Sound.Get());
			for (const auto& Hit : Move.Hits)
			{
				if (Hit.ShotSound) Sounds.Add(Hit.ShotSound.Get());
				if (Hit.Impact && Hit.Impact->Sound) Sounds.Add(Hit.Impact->Sound.Get());
			}
		}
	};
	Collect(Gear->Selected());
	if (Gear->Loadout)
	{
		Collect(Gear->Loadout->Ranged.Get());
		for (const auto& Set : Gear->Loadout->AdditionalMelee) Collect(Set.Get());
	}
	for (auto* Wave : Sounds) UGameplayStatics::PrimeSound(Wave);
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogGhost, Display, TEXT("GHOST_PRIME frame=%llu sounds=%d"), GFrameCounter, Sounds.Num());
#endif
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
	FollowRate();
	const double Now = World->GetAudioTimeSeconds();
	SlowUntil = FMath::Max(SlowUntil,Now+FMath::Max(Seconds,.05f));
}

void UGhostCombatAudioBus::FollowRate()
{
	const auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>();
	if (!Time) return;
	// Pitch follows the combat clock, including its eased release. A sublinear
	// curve retains the bite of a metal transient even during a 0.3x kill.
	const float Pitch = FMath::Pow(FMath::Clamp(Time->Rate(),.2f,1.f),.38f);
	if (FMath::IsNearlyEqual(LastPitch,Pitch,.018f)) return;
	const float Fade = LastPitch==1.f ? .039f : .014f;
	LastPitch = Pitch;
	for (const auto& Entry : SlowActive->SoundClassEffects)
	{
		auto* Class = Entry.SoundClassObject.Get();
		if (!Class || (Class!=Bank->CombatClass.Get() && Class!=Bank->FoleyClass.Get())) continue;
		UGameplayStatics::SetSoundMixClassOverride(this,SlowActive,Class,Entry.VolumeAdjuster,
			Pitch*Entry.PitchAdjuster,Fade,Entry.bApplyToChildren);
	}
	if (FParse::Param(FCommandLine::Get(),TEXT("GhostAudioLog")))
		UE_LOG(LogGhost,Display,TEXT("GHOST_PITCH frame=%llu rate=%.3f pitch=%.3f"),GFrameCounter,Time->Rate(),Pitch);
}

void UGhostCombatAudioBus::EndSlowMotion()
{
	if (SlowActive)
	{
		UGameplayStatics::ClearSoundMixClassOverride(this,SlowActive,Bank->CombatClass,.068f);
		UGameplayStatics::ClearSoundMixClassOverride(this,SlowActive,Bank->FoleyClass,.068f);
	}
	LastPitch = 1.f;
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

void UGhostCombatAudioBus::ExecutionSilence(bool bHold)
{
	for (auto* Class : {Bank->CombatClass.Get(),Bank->FoleyClass.Get(),Bank->AmbienceClass.Get()})
	{
		if (!Class) continue;
		if (bHold) UGameplayStatics::SetSoundMixClassOverride(this,ExecutionActive,Class,0.f,1.f,.012f);
		else UGameplayStatics::ClearSoundMixClassOverride(this,ExecutionActive,Class,.023f);
	}
	LogBusChange(TEXT("silence"),bHold ? TEXT("start") : TEXT("end"));
}

void UGhostCombatAudioBus::ExecutionBeat(float SecondsToKill, FVector At)
{
	if (!ExecutionActive) return;
	// The estimate from DuckExecution is only a fallback. A cinematic slow
	// beat or training speed may prolong the actual scene.
	ExecutionUntil = FMath::Max(ExecutionUntil,GetWorld()->GetAudioTimeSeconds()+.25);
	if (Phase==EExecutionPhase::Burst || SecondsToKill>.46f) return;

	const bool bKill = SecondsToKill<=0.f;
	if (SecondsToKill<=.12f)
	{
		if (Dive.IsValid()) Dive->FadeOut(.009f,0.f);
		Dive.Reset();
		if (!bKill)
		{
			if (Phase!=EExecutionPhase::Silence) ExecutionSilence(true);
			Phase = EExecutionPhase::Silence;
			return;
		}
		if (Phase==EExecutionPhase::Silence) ExecutionSilence(false);
	}
	else if (Phase!=EExecutionPhase::Lead) return;

	Phase = bKill ? EExecutionPhase::Burst : EExecutionPhase::Dive;
	const auto* Family = Bank->Layers.Find(bKill ? EGhostFoley::ImpactRupture : EGhostFoley::ImpactDive);
	if (!Family || Family->Variations.IsEmpty()) return;
	auto* Wave = Family->Variations[0].Get();
	if (!Wave) return;
	const float Gain = (bKill ? 1.13f : .73f)*Family->Gain*Bank->Gain;
	const float Offset = bKill ? 0.f : .46f-SecondsToKill;
	auto* Voice = UGameplayStatics::SpawnSoundAtLocation(this,Wave,At,FRotator::ZeroRotator,Gain,1.f,Offset);
	if (!bKill) Dive = Voice;
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(),TEXT("GhostAudioLog")))
		UE_LOG(LogTemp,Display,TEXT("GHOST_SFX frame=%llu id=%s volume=%.3f pitch=1.000 offset=%.4f"),
			GFrameCounter,*Wave->GetName(),Gain,Offset);
#endif
}

void UGhostCombatAudioBus::EndExecution()
{
	if (Dive.IsValid()) Dive->FadeOut(.012f,0.f);
	Dive.Reset();
	if (Phase==EExecutionPhase::Silence) ExecutionSilence(false);
	Phase = EExecutionPhase::Lead;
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
	if (!bPrimed && GetWorld()) PrimeCombatSounds(*GetWorld());
	if (!SlowActive && !ExecutionActive && !AccentActive) return;
	auto* World = GetWorld();
	if (!World) return;
	const double Now = World->GetAudioTimeSeconds();
	if (SlowActive && Now >= SlowUntil) EndSlowMotion();
	else if (SlowActive) FollowRate();
	if (ExecutionActive && Now >= ExecutionUntil) EndExecution();
	if (AccentActive && Now >= AccentUntil) EndAccent();
}

void UGhostCombatAudioBus::Deinitialize()
{
	EndSlowMotion();
	EndExecution();
	EndAccent();
	Super::Deinitialize();
}
