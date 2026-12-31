#include "Feedback/GhostCombatTime.h"

#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCounterShiftSettings.h"
#include "Combat/GhostHealthComponent.h"
#include "Feedback/GhostCombatAudioBus.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GhostKillFeedback.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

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
	Until = GetWorld()->GetAudioTimeSeconds() + Span + Release;
	bApplied = true;
	// Muffle the shared buses for the whole beat. Audio time still advances, so
	// the same span used by the trailing pop keeps picture and mix in sync.
	if (auto* Audio = GetWorld()->GetSubsystem<UGhostCombatAudioBus>()) Audio->DuckSlowMotion(Span + Release);
}

void UGhostCombatTime::Request(UGhostCombatComponent& Hero, EBeat Event, float Scale, float Seconds, float ReleaseSeconds)
{
	const auto* Pawn = Cast<APawn>(Hero.GetOwner());
	if (!Pawn || !Pawn->IsLocallyControlled() || !Pawn->IsPlayerControlled() || Event < Beat) return;
	Clear();
	if (Seconds <= 0.f || Scale >= 1.f || Scale <= 0.f) return;
	Source = &Hero;
	Beat = Event;
	HoldRate = Factor = Scale;
	Duration = Seconds;
	Release = ReleaseSeconds;
	// A counter crosses the contact stop on a real-time clock. Waiting for
	// thaw here would leave the opening strike stuck in the slowest beat.
	if (!Hero.IsFrozen() || Event == EBeat::CounterShift) Apply();
}

void UGhostCombatTime::CounterShift(UGhostCombatComponent& Hero)
{
	using Timing = FGhostCounterShiftSettings;
	if (GhostFeedback::SlowMotion())
		Request(Hero, EBeat::CounterShift, Timing::WorldRate, Timing::Gather, Timing::Duration - Timing::Gather);
	else if (Source.Get() == &Hero && Beat == EBeat::Dodge) Clear();
}

void UGhostCombatTime::Dodge(UGhostCombatComponent& Hero, const FGhostPerfectDodgeSettings& Settings)
{
	Request(Hero, EBeat::Dodge, Settings.TimeDilation, Settings.SlowMoSeconds);
}

float UGhostCombatTime::Parry(UGhostCombatComponent& Hero, EGhostCutRole Cut, bool bStrong, bool bBreak)
{
	using C = EGhostCutRole;
	const bool bTail = Cut == C::Finisher || Cut == C::HeavyFinisher;
	const bool bQuick = Cut == C::Rapid || Cut == C::Accent;
	const float Stop = bBreak ? .145f : bQuick ? .030f : bTail ? .130f : bStrong ? .115f : .095f;
	Hero.Freeze(Stop);
	if (auto* Time = Hero.GetWorld()->GetSubsystem<UGhostCombatTime>(); Time && GhostFeedback::SlowMotion())
	{
		if (bBreak) Time->Request(Hero, EBeat::BreakParry, .18f, .30f, .16f);
		// Leave enough real time to counter after the defender's full backstep.
		else if (bTail) Time->Request(Hero, EBeat::Clash, .28f, .18f, .10f);
		else if (bStrong) Time->Request(Hero, EBeat::Clash, .40f, .14f, .08f);
		else if (!bQuick) Time->Request(Hero, EBeat::Clash, .55f, .14f, .08f);
	}
	return Stop;
}

void UGhostCombatTime::Broken(UGhostCombatComponent& Defender)
{
	auto* World = Defender.GetWorld();
	auto* Pawn = UGameplayStatics::GetPlayerPawn(World,0);
	auto* Hero = Pawn ? Pawn->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	if (!Hero || !Hero->Health || Hero->Health->IsDead()) return;
	const bool bPlayer = &Defender == Hero;
	const float Stop = bPlayer ? .11f : .135f;
	if (!bPlayer) Defender.Freeze(Stop);
	Hero->Freeze(Stop);
	if (auto* Time = World->GetSubsystem<UGhostCombatTime>(); Time && GhostFeedback::SlowMotion())
	{
		if (bPlayer) Time->Request(*Hero, EBeat::Shatter, .28f, .23f, .12f);
		else Time->Shatter(*Hero);
	}
}

void UGhostCombatTime::Shatter(UGhostCombatComponent& Hero)
{
	if (GhostFeedback::SlowMotion() && Beat != EBeat::Shatter) Request(Hero, EBeat::Shatter, .20f, .28f, .15f);
}

void UGhostCombatTime::Assist(UGhostCombatComponent& Hero, bool bShatter)
{
	if (bShatter) Shatter(Hero);
	else if (GhostFeedback::SlowMotion()) Request(Hero, EBeat::Assist, .35f, .18f);
}

void UGhostCombatTime::Counter(const UGhostCombatComponent& Hero)
{
	if (Beat != EBeat::Clash || Source.Get() != &Hero) return;
	// A buffered riposte can start on thaw, before the time subsystem ticks.
	// Preserve the first beat of contact, then release early without a speed cut.
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const float Age = bApplied ? float(Now-Until)+Duration+Release : 0.f;
	if (Age >= Duration) return;
	Duration = FMath::Max(Age,.08f);
	Release = .06f;
	if (bApplied) Until = Now + Duration - Age + Release;
}

void UGhostCombatTime::Execution(UGhostCombatComponent& Hero)
{
	// Choreographed executions keep their original timing, including mid-wave.
	if (GhostFeedback::SlowMotion()) Request(Hero, EBeat::Execution, .30f, .60f, .20f);
}

void UGhostCombatTime::Impact(UGhostCombatComponent& Hero, const FGhostResolvedHit& Hit)
{
	if (!GhostFeedback::SlowMotion() || !IsValid(Hero.GetOwner())) return;
	const auto Kill = GhostFeedback::KillBeat(*Hero.GetOwner(), Hit);
	if (Kill == GhostFeedback::EKillBeat::Invalid) return;
	const bool bFinish = Kill == GhostFeedback::EKillBeat::Finish;
	// A later victim in a sweep may upgrade the beat, but must not restart it.
	if (!Hit.bFirstInWindow && Beat >= (bFinish ? EBeat::Kill : EBeat::Shatter)) return;
	const auto& Cue = Hit.Cue;
	if (bFinish)
	{
#if !UE_BUILD_SHIPPING
		if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
			UE_LOG(LogTemp, Display, TEXT("GHOST_KILL_SLOW frame=%llu id=%s serial=%u window=%d"),
				GFrameCounter, *Hit.Contact.MoveID.ToString(), Hit.AttackSerial, Hit.Contact.HitIndex);
#endif
		Request(Hero, EBeat::Kill, .30f, .60f, .20f);
	}
	else if (Hit.bBrokePoise) Shatter(Hero);
	else if (Hit.bFirstInWindow && (Cue.bHeavy || Cue.bCharged || Cue.bSlam || Cue.bCounter || Cue.SlowSeconds > 0.f))
	{
		// Some early profiles mark a heavy hit but only author local hit stop.
		const float Minimum = Cue.bCharged ? .20f : Cue.bSlam ? .18f : Cue.bCounter ? .15f : .12f;
		const float Seconds = FMath::Clamp(Cue.SlowSeconds, Minimum, .20f);
		Request(Hero, EBeat::Heavy, Cue.SlowRate < 1.f ? Cue.SlowRate : .60f, Seconds);
	}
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
	else
	{
		auto* Settings = GetWorld()->GetWorldSettings();
		const float Left = float(Until - GetWorld()->GetAudioTimeSeconds());
		if (Settings->TimeDilation != Applied || Left <= 1.e-6f)
			Clear();
		else if (Left < Release)
		{
			// Ease to the speed that was active before the hit, including training speed.
			Factor = FMath::Lerp(1.f, HoldRate, FMath::SmoothStep(0.f, Release, Left));
			Applied = Settings->SetTimeDilation(Original * Factor);
		}
	}
}
