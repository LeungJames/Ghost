#include "Feedback/GhostCombatTime.h"

#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Feedback/GhostCombatAudioBus.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/WorldSettings.h"

TStatId UGhostCombatTime::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGhostCombatTime, STATGROUP_Tickables);
}

void UGhostCombatTime::Clear()
{
	if (bApplied)
	{
		auto* World = GetWorld();
		auto* Settings = World ? World->GetWorldSettings() : nullptr;
		if (Settings && Settings->TimeDilation == Applied) Settings->SetTimeDilation(Original);
	}
	if (auto* Audio = GetWorld() ? GetWorld()->GetSubsystem<UGhostCombatAudioBus>() : nullptr) Audio->EndSlowMotion();
	bApplied = false;
	Beat = EBeat::None;
	Source.Reset();
}

void UGhostCombatTime::Cancel(const AActor* Owner)
{
	if (Source.IsValid() && Source->GetOwner() == Owner) Clear();
}

void UGhostCombatTime::SetTrainingSpeed(float Speed)
{
	Clear();
	if (!GetWorld() || !GetWorld()->GetWorldSettings()) return;
	auto* Settings = GetWorld()->GetWorldSettings();
	if (TrainingRate == 1.f && Speed == 1.f) return;
	if (TrainingRate == 1.f) TrainingBase = Settings->TimeDilation;
	TrainingRate = FMath::Clamp(Speed, .25f, 1.f);
	Settings->SetTimeDilation(TrainingBase * TrainingRate);
}

void UGhostCombatTime::Deinitialize()
{
	SetTrainingSpeed(1.f);
	Super::Deinitialize();
}

void UGhostCombatTime::Apply()
{
	auto* Settings = GetWorld()->GetWorldSettings();
	Original = Settings->TimeDilation;
	Applied = Settings->SetTimeDilation(Original * Factor);
	// Audio time advances in real seconds, excluding pauses. Dodge is authored in game seconds,
	// so both the beat and its duck must be stretched by the same dilation.
	const float Span = Beat == EBeat::Dodge
		? Duration / FMath::Max(.01f, Settings->GetEffectiveTimeDilation()) : Duration;
	Until = GetWorld()->GetAudioTimeSeconds() + Span;
	bApplied = true;
	// Muffle the shared buses for the whole beat. Audio time still advances, so
	// the same span used by the trailing pop keeps picture and mix in sync.
	if (auto* Audio = GetWorld()->GetSubsystem<UGhostCombatAudioBus>()) Audio->DuckSlowMotion(Span);
}

void UGhostCombatTime::Request(UGhostCombatComponent& Hero, EBeat Event, float Scale, float Seconds)
{
	const auto* Pawn = Cast<APawn>(Hero.GetOwner());
	if (!Pawn || !Pawn->IsLocallyControlled() || !Pawn->IsPlayerControlled() || Event < Beat) return;
	Clear();
	if (Seconds <= 0.f || Scale >= 1.f || Scale <= 0.f) return;
	Source = &Hero;
	Beat = Event;
	Factor = Scale;
	Duration = Seconds;
	if (!Hero.IsFrozen()) Apply();
}

void UGhostCombatTime::Dodge(UGhostCombatComponent& Hero, const FGhostPerfectDodgeSettings& Settings)
{
	Request(Hero, EBeat::Dodge, Settings.TimeDilation, Settings.SlowMoSeconds);
}

void UGhostCombatTime::Clash(UGhostCombatComponent& Hero, bool bShatter, bool bParry)
{
	if (bShatter && GhostFeedback::SlowMotion()) Request(Hero, EBeat::Shatter, .35f, .2f);
	else if (bParry && GhostFeedback::SlowMotion()) Request(Hero, EBeat::Clash, .75f, .14f);
	else Request(Hero, EBeat::Clash, 1.f, 0.f);
}

void UGhostCombatTime::Counter(const UGhostCombatComponent& Hero)
{
	if (Beat == EBeat::Clash && Source.Get() == &Hero) Clear();
}

void UGhostCombatTime::Impact(UGhostCombatComponent& Hero, const FGhostResolvedHit& Hit)
{
	if (!GhostFeedback::SlowMotion()) return;
	if (Hit.bKilled) Request(Hero, EBeat::Kill, Hit.Cue.SlowRate, Hit.Cue.SlowSeconds);
	else if (Hit.bBrokePoise) Request(Hero, EBeat::Shatter, .35f, .2f);
	else if (Hit.bFirstInWindow && Hit.Cue.SlowSeconds > 0.f)
		Request(Hero, EBeat::Heavy, Hit.Cue.SlowRate, Hit.Cue.SlowSeconds);
}

void UGhostCombatTime::Tick(float Delta)
{
	Super::Tick(Delta);
	if (Beat == EBeat::None) return;
	const auto* Pawn = Source.IsValid() ? Cast<APawn>(Source->GetOwner()) : nullptr;
	const auto* Health = Pawn ? Pawn->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	if (!Health || Health->IsDead() || !Pawn->IsLocallyControlled() || !Pawn->IsPlayerControlled() ||
		(Beat != EBeat::Dodge && !GhostFeedback::SlowMotion()))
	{
		Clear();
		return;
	}
	if (!bApplied)
	{
		if (!Source->IsFrozen()) Apply();
	}
	else if (GetWorld()->GetWorldSettings()->TimeDilation != Applied || GetWorld()->GetAudioTimeSeconds() + 1.e-6 >= Until)
		Clear();
}
