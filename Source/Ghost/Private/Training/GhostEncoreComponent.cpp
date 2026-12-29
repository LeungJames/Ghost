#include "Training/GhostEncoreComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Training/GhostQuickTraining.h"

#include "Algo/Count.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"

namespace GhostEncore
{
static int32 Voice(EGhostWeaponFeel Weapon)
{
	using W = EGhostWeaponFeel;
	switch (Weapon)
	{
	case W::Katana:
	case W::Ember: return 0;
	case W::Fist: return 1;
	case W::Axe: return 2;
	case W::Gun: return 3;
	case W::Mage: return 4;
	case W::Orbit: return 5;
	default: return INDEX_NONE;
	}
}

// Offscreen automation must never claim a player's record.
static bool Practice()
{
	return FParse::Param(FCommandLine::Get(),TEXT("GhostEncorePractice")) ||
		FParse::Param(FCommandLine::Get(),TEXT("nullrhi"));
}
}

UGhostEncoreComponent::UGhostEncoreComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostEncoreComponent::Toggle()
{
	if (IsRunning() || IsArmed())
	{
		Unbind();
		State = EPhase::Off;
		SetComponentTickEnabled(false);
		return;
	}

	if (GhostPractice::Active(GetWorld()) || GhostQuick::Assisted(GetWorld())) return;
	Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (!Combat) return;
	if (!Record)
	{
		Slot = TEXT("Ghost_Encore_") + UGameplayStatics::GetCurrentLevelName(this,true);
		if (!GhostEncore::Practice() && UGameplayStatics::DoesSaveGameExist(Slot,0))
			Record = Cast<UGhostEncoreRecord>(UGameplayStatics::LoadGameFromSlot(Slot,0));
		if (!Record) Record = NewObject<UGhostEncoreRecord>(this);
	}
	Run = {};
	State = EPhase::Armed;
	SetComponentTickEnabled(false);
	Combat->OnResolvedHit.AddUObject(this,&UGhostEncoreComponent::Hit);
	Combat->OnReceivedHit.AddUniqueDynamic(this,&UGhostEncoreComponent::Hurt);
	Combat->OnCombatReset.AddUniqueDynamic(this,&UGhostEncoreComponent::ResetChain);
	Combat->OnPerfectClash.AddUniqueDynamic(this,&UGhostEncoreComponent::Parry);
	Combat->OnPerfectDodge.AddUniqueDynamic(this,&UGhostEncoreComponent::Dodge);
}

void UGhostEncoreComponent::Unbind()
{
	if (!IsValid(Combat)) return;
	Combat->OnResolvedHit.RemoveAll(this);
	Combat->OnReceivedHit.RemoveDynamic(this,&UGhostEncoreComponent::Hurt);
	Combat->OnCombatReset.RemoveDynamic(this,&UGhostEncoreComponent::ResetChain);
	Combat->OnPerfectClash.RemoveDynamic(this,&UGhostEncoreComponent::Parry);
	Combat->OnPerfectDodge.RemoveDynamic(this,&UGhostEncoreComponent::Dodge);
	Combat = nullptr;
}

void UGhostEncoreComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Unbind();
	Super::EndPlay(Reason);
}

void UGhostEncoreComponent::ResetChain()
{
	if (GhostPractice::Active(GetWorld()) || GhostQuick::Assisted(GetWorld()))
	{
		Unbind();
		State = EPhase::Off;
		SetComponentTickEnabled(false);
		return;
	}
	if (!IsRunning()) return;
	Run.Streak = Run.Tier = Run.Momentum = 0;
	Run.Last = Run.Rise = -10.;
	Run.Previous = INDEX_NONE;
	Run.Recent.Reset();
}

void UGhostEncoreComponent::Hurt(AActor*, float Damage)
{
	if (!IsRunning() || Damage <= 0.f) return;
	AdvanceClock(GetWorld()->GetAudioTimeSeconds());
	if (!IsRunning()) return;
	++Run.DamageTaken;
	ResetChain();
}

void UGhostEncoreComponent::Finish(double Now)
{
	State = EPhase::Results;
	Run.End = Now;
	Unbind();
	if (Run.Score <= Best()) return;
	Record->Score = Run.Score;
	Record->Splits = Run.Splits;
	Run.bRecord = true;
	if (!GhostEncore::Practice() && !UGameplayStatics::SaveGameToSlot(Record,Slot,0))
		UE_LOG(LogTemp,Warning,TEXT("Could not save the Encore record for %s"),*Slot);
}

void UGhostEncoreComponent::AdvanceClock(double Now)
{
	while (Run.Splits.Num()<12 && Now-Run.Start >= (Run.Splits.Num()+1)*5.)
		Run.Splits.Add(Run.Score);
	if (Now-Run.Start>=Seconds) Finish(Now);
	else if (Run.Momentum && Now-Run.Last>=LinkTime) ResetChain();
}

void UGhostEncoreComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (State == EPhase::Results)
	{
		if (Now-Run.End>=12.)
		{
			State = EPhase::Off;
			SetComponentTickEnabled(false);
		}
		return;
	}
	if (!IsRunning()) return;
	AdvanceClock(Now);
	if (!IsRunning()) return;
	if (const auto* Party = GetOwner()->FindComponentByClass<UGhostPartyComponent>())
	{
		const float Age = Party->AssistAge();
		const double At = Now-Age;
		if (Age>=0.f && Age<.3f && At>=Run.Start && At-Run.Assist>1.)
		{
			Run.Assist = At;
			Defend(TEXT("PERFECT ASSIST"));
		}
	}
}

void UGhostEncoreComponent::Reward(int32 Value,const TCHAR* Label,double Now)
{
	Run.Last = Now;
	Run.Callout = Label;
	Run.Momentum += Value;
	Run.Gain = Value*(4+Run.Tier)/4;
	Run.Score += Run.Gain;
	while (Run.Tier+1<Tiers && Run.Momentum>=Thresholds[Run.Tier+1])
	{
		++Run.Tier;
		Run.Rise = Now;
	}
	Run.Peak = FMath::Max(Run.Peak,Run.Tier);
}

void UGhostEncoreComponent::Defend(const TCHAR* Label)
{
	if (!IsRunning()) return;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	AdvanceClock(Now);
	if (!IsRunning()) return;
	++Run.Defenses;
	Reward(180,Label,Now);
}

void UGhostEncoreComponent::Dodge() { Defend(TEXT("PERFECT DODGE")); }
void UGhostEncoreComponent::Parry(const FGhostHitContext&) { Defend(TEXT("PERFECT PARRY")); }

void UGhostEncoreComponent::Hit(const FGhostResolvedHit& Result)
{
	const auto& Contact = Result.Contact;
	if (Contact.Attacker!=GetOwner() || !Result.bFirstInWindow) return;
	// Returned enemy bolts borrow the mage's impact effect and share a sentinel serial.
	// The assist and the entering fighter's real counter have their own rewards.
	if (Contact.MoveID == TEXT("Assist.Reflection")) return;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (IsArmed())
	{
		State = EPhase::Playing;
		Run.Start = Now;
		SetComponentTickEnabled(true);
	}
	if (!IsRunning()) return;
	AdvanceClock(Now);
	if (!IsRunning()) return;
	const uint64 Key = (uint64(Result.AttackSerial)<<32) | uint32(Contact.HitIndex);
	if (Run.Windows.Contains(Key)) return;
	Run.Windows.Add(Key);
	++Run.Hits;
	Run.Longest = FMath::Max(Run.Longest,++Run.Streak);

	const auto& Cue = Result.Cue;
	const int32 Index = GhostEncore::Voice(Cue.Weapon);
	const bool bChange = Index>=0 && Run.Previous>=0 && Run.Previous!=Index;
	bool bAligned = false;
	if (Index>=0)
	{
		const uint8 Bit = uint8(1u<<Index);
		bAligned = !(Run.Lit&Bit) && (Run.Lit|Bit)==(1<<Voices)-1;
		Run.Lit |= Bit;
		Run.Trace[FMath::Clamp(int32(Now-Run.Start),0,59)] |= Bit;
		Run.Previous = Index;
	}

	// Fast repeat windows still count as hits, but cycling through techniques earns more.
	const int32 Count = int32(Algo::Count(Run.Recent,Contact.MoveID));
	if (Run.Recent.Num()>=6) Run.Recent.RemoveAt(0,1,EAllowShrinking::No);
	Run.Recent.Add(Contact.MoveID);
	const auto* Hero = Cast<ACharacter>(GetOwner());
	const bool bAir = Hero && Hero->GetCharacterMovement()->IsFalling();
	const bool bGun = Cue.Weapon==EGhostWeaponFeel::Gun;
	const bool bBurst = Result.WoundStacks>0;
	int32 Value = (bGun ? 26 : Cue.bHeavy ? 88 : 64) + (bAir ? 30 : 0) + Result.Ignition*24;
	Value += Cue.bCharged || Cue.bCounter || Cue.bSlam ? 65 : Cue.bLaunch ? 45 : 0;
	Value = FMath::Max(6,Value/(1+2*Count));
	Value += (bChange ? 95 : 0) + Result.WoundStacks*65;
	Value += Result.bKilled ? 110 : Result.bBrokePoise ? 140 : 0;
	const TCHAR* Name = bAligned ? TEXT("TOTAL ECLIPSE") : bBurst ? TEXT("RUPTURE") :
		Result.bBrokePoise ? TEXT("ARMOR BREAK") : Result.bKilled ? TEXT("FINISH") :
		Cue.bCounter ? TEXT("RIPOSTE") : bChange ? TEXT("RELAY") : Cue.bSlam ? TEXT("DOWNFALL") :
		Result.Ignition ? TEXT("IGNITION") : Cue.bCharged ? TEXT("OVERDRIVE") :
		Cue.bLaunch ? TEXT("LIFT") : bAir ? TEXT("AIRBORNE") : Cue.bRapid ? TEXT("BARRAGE") :
		Count ? TEXT("REPEAT") : TEXT("STRIKE");
	Reward(Value,Name,Now);
	if (bAligned)
	{
		Run.Alignment = Now;
		Run.Score += 1200;
		Run.Gain += 1200;
	}
}
