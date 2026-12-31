#include "AI/GhostRivalBrain.h"
#include "AI/GhostRivalProfile.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostQuickTraining.h"

namespace GhostDuelAI
{
	static bool Evasive(FName ID)
	{
		return ID == TEXT("Rival.StepL") || ID == TEXT("Rival.StepR") || ID == TEXT("Rival.Retreat") ||
			ID == TEXT("Rival.EscapeBack") || ID == TEXT("Rival.EscapeLeft") || ID == TEXT("Rival.EscapeRight");
	}

	static bool Special(FName ID)
	{
		return ID == TEXT("Rival.Mirror") || ID == TEXT("Rival.Fall");
	}

	static bool PressureEnabled(const AGhostRivalCharacter& Rival)
	{
		const auto* S = GhostQuick::Active(Rival.GetWorld());
		return !Rival.IsPassive() && (!S || (S->Behavior == EGhostBehavior::Duel && S->Escape != EGhostEscape::Off));
	}

	static float Weight(EGhostIntensity Intensity)
	{
		switch (Intensity)
		{
		case EGhostIntensity::Off: return 0.f;
		case EGhostIntensity::Low: return .45f;
		case EGhostIntensity::High: return 1.65f;
		default: return 1.f;
		}
	}

	static bool LongString(FName ID)
	{
		return ID == TEXT("Rival.Stream") || ID == TEXT("Rival.Eclipse");
	}
}

void FGhostRivalBrain::Reset()
{
	*this = FGhostRivalBrain();
	bNextSlow = FMath::RandBool();
	EndingRoll = FMath::FRand();
}

void FGhostRivalBrain::FPressure::Fade(const UGhostRivalProfile& Profile,double Now)
{
	const double Since = FMath::Max(Updated, LastHit + Profile.RelaxAfter);
	Score = FMath::Max(0.f, Score - float(FMath::Max(0., Now - Since)) * Profile.ReliefPerSecond);
	Updated = Now;
}

void FGhostRivalBrain::RegisterHit(const AGhostRivalCharacter& Rival,const FGhostResolvedHit& Hit,double Now)
{
	if (Hit.Contact.Victim.Get() != &Rival || Hit.bKilled || !GhostDuelAI::PressureEnabled(Rival)) return;
	const auto* Profile = Cast<UGhostRivalProfile>(Rival.Combat->MoveSet.Get());
	if (!Profile) return;

	// Count resolved contacts, including actual hits at the practice health floor.
	// Guard chip, whiffs and queued actions never enter this delegate.
	int32 Prior = 0;
	for (const auto& Seen : Pressure.Contacts)
	{
		if (Seen.Attack != Hit.AttackSerial) continue;
		if (Seen.Window == Hit.Contact.HitIndex) return;
		++Prior;
	}
	if (Pressure.Contacts.Num() >= 48) Pressure.Contacts.RemoveAt(0,1,EAllowShrinking::No);
	Pressure.Contacts.Add({Hit.AttackSerial,Hit.Contact.HitIndex});
	Pressure.Fade(*Profile,Now);
	const auto& Cue = Hit.Cue;
	const bool bShot = Hit.bRanged || Cue.Weapon == EGhostWeaponFeel::Gun;
	float Amount = 1.f;
	if (Cue.bCharged || Cue.bCounter) Amount = 3.f;
	else if (Cue.bLaunch || Cue.bSlam) Amount = 2.f;
	else if (bShot)
	{
		Pressure.Shots.RemoveAll([Now](double At) { return At <= Now - 1.; });
		if (Pressure.Shots.Num() >= 6) return;
		Pressure.Shots.Add(Now);
		Amount = .25f;
	}
	else if (Cue.bRapid || Prior > 0)
	{
		if (Prior >= 5) return;
		Amount = .4f;
	}
	else if (Cue.bHeavy) Amount = 2.f;
	Pressure.Score += Amount;
	Pressure.LastHit = Now;
}

void FGhostRivalBrain::RegisterDeflection(const AGhostRivalCharacter& Rival,double Now)
{
	const auto* Profile = Cast<UGhostRivalProfile>(Rival.Combat->MoveSet.Get());
	if (!Profile || !GhostDuelAI::PressureEnabled(Rival)) return;
	Pressure.Fade(*Profile,Now);
	Pressure.Score += 2.f;
	Pressure.LastHit = Now;
}

FName FGhostRivalBrain::Escape(const AGhostRivalCharacter& Rival,const UGhostRivalProfile& Profile,
	const APawn& Target,double Now) const
{
	// StateTree only asks for a fresh action when the previous one has
	// finished. Never cancel an ongoing reaction, launch, or knockdown.
	if (Now < EscapeReady || Now < EvadeReady || Rival.Combat->IsBusy() || Rival.Guard->IsBroken() ||
		!Rival.GetCharacterMovement()->IsMovingOnGround() || !GhostDuelAI::PressureEnabled(Rival))
		return NAME_None;
	const auto& Step = Rival.IsSecondPhase() ? Profile.SecondEscape : Profile.FirstEscape;
	const auto* S = GhostQuick::Active(Rival.GetWorld());
	const bool bHigh = S && S->Escape == EGhostEscape::Aggressive;
	if (Pressure.Score + UE_KINDA_SMALL_NUMBER < Step.Pressure * (bHigh ? .7f : 1.f)) return NAME_None;
	FRandomStream Random(1817 + Sequence*71);
	if (!bHigh && Random.FRand() >= Step.Chance) return NAME_None;

	// Probe the capsule before committing. The step itself also checks the floor
	// every frame, so a moving obstruction cannot push the duelist off a ledge.
	const FVector Here = Rival.GetActorLocation();
	const FVector Back = (Here - Target.GetActorLocation()).GetSafeNormal2D();
	const FVector Side = FVector::CrossProduct(Back,FVector::UpVector);
	const FVector FirstSide = Side * (Random.FRand() < .5f ? -1. : 1.);
	auto Clear = [&](FVector Axis)
	{
		const auto Shape = FCollisionShape::MakeCapsule(Rival.GetSimpleCollisionRadius()-1.f,
			Rival.GetSimpleCollisionHalfHeight()-2.f);
		FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostEscapeSpace),false,&Rival);
		return !Rival.GetWorld()->SweepTestByChannel(Here,Here+Axis*Step.ShortStep,FQuat::Identity,ECC_Pawn,Shape,Params);
	};
	const bool bBack = Clear(Back);
	if (bBack && Random.FRand() < .48f) return TEXT("Rival.EscapeBack");
	for (const FVector& Axis : {FirstSide,-FirstSide})
	{
		if (Clear(Axis)) return Axis.Dot(Side) > 0. ? TEXT("Rival.EscapeRight") : TEXT("Rival.EscapeLeft");
	}
	return bBack ? FName(TEXT("Rival.EscapeBack")) : NAME_None;
}

void FGhostRivalBrain::Observe(const AGhostRivalCharacter& Rival,const UGhostRivalProfile& Profile,double Now)
{
	if (!GhostDuelAI::PressureEnabled(Rival)) Pressure = {};
	else Pressure.Fade(Profile,Now);
	if (Now < NextSample) return;
	NextSample = Now+.045;
	const double Oldest = Now-Profile.Memory;
	History.RemoveAll([Oldest](const FEvent& E){return E.At < Oldest;});
	Sight.RemoveAll([Now](const FSight& Sample){return Sample.At < Now-.55;});
	auto* Hero = UGameplayStatics::GetPlayerCharacter(&Rival,0);
	if (!Hero || Rival.IsPassive() || Rival.Health->IsDead())
	{
		History.Reset();
		Sight.Reset();
		PreviousAction = NAME_None;
		return;
	}
	const FVector Here = Rival.GetActorLocation(), There = Hero->GetActorLocation();
	const FVector Delta = There-Here;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostRivalSight),false,&Rival);
	Query.AddIgnoredActor(Hero);
	if (Delta.SizeSquared2D() > FMath::Square(1650.) || Delta.Dot(Rival.GetActorForwardVector()) < 0. ||
		Rival.GetWorld()->LineTraceTestByChannel(Rival.GetPawnViewLocation(),There,ECC_Visibility,Query)) return;
	if (Focus.Get() != Hero)
	{
		History.Reset();
		Sight.Reset();
		PreviousAction = NAME_None;
		Focus = Hero;
	}

	const auto* C = Hero->FindComponentByClass<UGhostCombatComponent>();
	if (!C) return;
	const auto* Set = C->CurrentSet();
	const auto* Move = Set ? Set->Find(C->CurrentMove()) : nullptr;
	const auto* Own = Profile.Find(Rival.Combat->CurrentMove());
	const bool bTrading = Own && (!Own->Hits.IsEmpty() || Own->Action == EGhostAction::Reaction);
	if (bWasTrading && !bTrading) LastExchange = Now;
	bWasTrading = bTrading;
	const FVector Speed = Hero->GetVelocity();
	const bool bAir = Hero->GetCharacterMovement()->IsFalling();
	const FVector Away = Delta.GetSafeNormal2D();
	const bool bContinuous = !Sight.IsEmpty() && Now-Sight.Last().At < .14;
	auto Register = [&](EHint Hint) { History.Add({Now,Hint}); };
	if (bAir && (!bContinuous || !Sight.Last().bAir)) Register(EHint::Air);
	if (bContinuous)
	{
		const FVector Travel = There-Sight.Last().Position;
		const double Side = FVector::CrossProduct(Away,Travel).Z;
		if (Delta.Size2D() < 310. && FMath::Abs(Side)>11. && FMath::Abs(Side)>FMath::Abs(Away.Dot(Travel)))
			Register(EHint::Circle);
		// A visible high-speed approach is measured in space, including the
		// pre-attack travel that takes place before a strike ID is published.
		if (-Travel.Dot(Away) > (Now-Sight.Last().At)*800. &&
			!History.ContainsByPredicate([Now](const FEvent& E){return E.Hint==EHint::Rush && Now-E.At < .6;}))
			Register(EHint::Rush);
	}
	Sight.Add({Now,There,Speed,bAir});
	const bool bNew = Move && (PreviousAction != Move->ID || C->GetFrame()+1.f < PreviousFrame);
	PreviousAction = C->CurrentMove();
	PreviousFrame = C->GetFrame();
	if (!Move) return;
	if (bNew)
	{
		if (Move->GroundBeat || Move->ID == Set->GroundLight) Register(EHint::Light);
		if (Move->Action == EGhostAction::Launcher && !bAir) Register(EHint::Air);
		if (Move->Action == EGhostAction::Charge) Register(EHint::Charge);
		if (Move->Action == EGhostAction::Shoot || (!Move->Hits.IsEmpty() &&
			Move->Hits[0].Shape == EGhostHitShape::Spell)) Register(EHint::Ranged);
		if (Move->Action == EGhostAction::Dodge)
		{
			DodgeOrigin = There;
			bSideObserved = false;
			if (Own && !Own->Hits.IsEmpty() && Rival.Combat->GetFrame() < Own->Hits[0].Start-.24f*Own->FPS()*Own->Rate)
				Register(EHint::EarlyDodge);
		}
	}
	if (Move->Action == EGhostAction::Dodge && !bSideObserved)
	{
		const double Side = FVector::CrossProduct(Away,There-DodgeOrigin).Z;
		if (FMath::Abs(Side)>35.)
		{
			Register(Side>0. ? EHint::DodgeR : EHint::DodgeL);
			bSideObserved = true;
		}
	}
}

FGhostRivalBrain::FDecision FGhostRivalBrain::Evaluate(const AGhostRivalCharacter& Rival,
	const UGhostRivalProfile& Profile, const APawn& Target,double Now) const
{
	using namespace GhostDuelAI;
	const float Gap = Rival.GetHorizontalDistanceTo(&Target);
	const bool bLate = Rival.IsSecondPhase();
	const auto* Settings = GhostQuick::Active(Rival.GetWorld());
	const float GuardBias = Settings ? Settings->GuardWeight() : 1.f;
	using E = EGhostRivalSequence;
	auto FamilyBias = [Settings](EGhostRivalSequence Family)
	{
		if (!Settings) return 1.f;
		if (Family == E::Flurry || Family == E::Finale) return GhostDuelAI::Weight(Settings->Flurries);
		if (Family == E::Barrage || Family == E::Hybrid) return GhostDuelAI::Weight(Settings->Waves);
		return 1.f;
	};
	auto Eligible = [&](const FGhostRivalChoice& Choice)
	{
		if (FamilyBias(Choice.Sequence) <= 0.f || !CanAnswer(Choice,Now)) return false;
		if (bLastLongString && LongString(Choice.ID)) return false;
		if (Choice.ID == TEXT("Rival.Guard") && GuardBias <= 0.f) return false;
		if (Settings && Settings->Behavior == EGhostBehavior::Offense &&
			(Evasive(Choice.ID) || Choice.ID == TEXT("Rival.Feint"))) return false;
		return (!Choice.bLate || bLate) && Gap >= Choice.NearRange && Gap <= Choice.FarRange;
	};

	// Seed only by completed commitments. StateTree conditions and tasks can query
	// between frames without changing the decision odds or spending observations.
	FRandomStream Random(5179+Sequence*3571);
	const double ReadAt = Now-FMath::Clamp(Profile.ReactionDelay,.18f,.25f);
	const FSight* Seen = nullptr;
	for (const auto& Sample : Sight) if (Sample.At <= ReadAt) Seen = &Sample;
	if (Focus.Get() == &Target && Seen && ReadAt-Seen->At <= .16 &&
		Random.FRand() < FMath::Clamp(Profile.ReadChance,0.f,.65f))
	{
		int32 Count[int32(EHint::Count)] = {};
		for (const auto& Event : History)
			if (Event.At >= Now-Profile.Memory && Event.At <= ReadAt) ++Count[int32(Event.Hint)];
		FDecision Read;
		auto Match = [&](EHint Hint,int32 Times,FName ID,float Lead=0.f)
		{
			if (!Read.Move.IsNone() || Count[int32(Hint)] < Times || (Hint==LastRead && RepeatCount>=2)) return;
			const auto* Choice = Profile.Choice(ID);
			if (Choice && Eligible(*Choice)) Read = {ID,Hint,Lead};
		};
		if (Seen->bAir)
		{
			if (Seen->Speed.Z < 0.) Match(EHint::Air,1,TEXT("Rival.Fall"));
			Match(EHint::Air,1,TEXT("Rival.Rise"));
		}
		Match(EHint::EarlyDodge,2,TEXT("Rival.Feint"));
		Match(EHint::EarlyDodge,2,TEXT("Rival.Delay"));
		Match(EHint::EarlyDodge,2,TEXT("Rival.Mirage"));
		Match(EHint::Charge,2,TEXT("Rival.Rush"));
		Match(EHint::Charge,2,TEXT("Rival.Twins"));
		Match(EHint::Charge,2,TEXT("Rival.StepR"));
		Match(EHint::DodgeR,2,TEXT("Rival.Double"),20.f);
		Match(EHint::DodgeL,2,TEXT("Rival.Double"),-20.f);
		Match(EHint::DodgeR,2,TEXT("Rival.Mirror"),16.f);
		Match(EHint::DodgeL,2,TEXT("Rival.Mirror"),-16.f);
		Match(EHint::Circle,6,TEXT("Rival.Retreat"));
		Match(EHint::Rush,2,TEXT("Rival.Guard"));
		Match(EHint::Rush,2,TEXT("Rival.Retreat"));
		Match(EHint::Light,2,TEXT("Rival.Guard"));
		Match(EHint::Air,2,TEXT("Rival.Rise"));
		Match(EHint::Ranged,3,TEXT("Rival.Tempest"));
		Match(EHint::Ranged,3,TEXT("Rival.Rush"));
		Match(EHint::Ranged,3,TEXT("Rival.Crescent"));
		Match(EHint::Ranged,3,TEXT("Rival.StepL"));
		if (!Read.Move.IsNone()) return Read;
	}

	FName Pick;
	float Weight = 0.f;
	for (const auto& Choice : Profile.Attacks)
	{
		if (!Eligible(Choice)) continue;
		const float Factor = Choice.ID == LastChoice ? .12f : Special(Choice.ID) ? 2.25f : 1.f;
		// An observed close exchange biases the next decision, never a live strike.
		const bool bPressure = Seen && Seen->At >= LastExchange && Now - LastExchange < 1.25 &&
			FVector::Dist2D(Seen->Position,Rival.GetActorLocation()) < 205.;
		const float Bias = Choice.ID == TEXT("Rival.Guard") ? GuardBias * (bPressure ? 2.4f : 1.f) : 1.f;
		const float Score = Choice.Weight * Factor * Bias * FamilyBias(Choice.Sequence);
		Weight += Score;
		if (Random.FRand()*Weight < Score) Pick = Choice.ID;
	}
	return {Pick};
}

bool FGhostRivalBrain::CanAnswer(const FGhostRivalChoice& Choice,double Now) const
{
	using E = EGhostRivalSequence;
	if ((GhostDuelAI::Evasive(Choice.ID) && Now < EvadeReady) ||
		(GhostDuelAI::Special(Choice.ID) && Now < SpecialReady)) return false;
	if (Choice.Sequence == E::Finale && (Now < FinaleReady || Now < SpecialReady)) return false;
	if ((Choice.Sequence == E::Finale || Choice.Sequence == E::Flurry) && Now < FlurryReady) return false;
	if ((Choice.Sequence == E::Barrage || Choice.Sequence == E::Hybrid) && Now < WaveReady) return false;
	const double* Time = Used.Find(Choice.ID);
	return !Time || Now-*Time >= Choice.Cooldown;
}

FName FGhostRivalBrain::Variant(const UGhostRivalProfile& Profile,const FGhostRivalChoice& Choice,
	bool bSecond,double Now,const FGhostQuickTrainingSettings* Settings) const
{
	const bool bFixed = Settings && Settings->Behavior == EGhostBehavior::Fixed;
	// A fixed drill can rehearse a specific tail every time. Free duels
	// fall back to the original quick/slow mix while threats cool down.
	if (const auto* F = Profile.Finisher(Choice.ID); F && (bFixed || Now >= SpecialReady))
	{
		switch (bFixed ? Settings->StringEnd : EGhostStringEnd::Mixed)
		{
		case EGhostStringEnd::Red: return F->Red;
		case EGhostStringEnd::Blue: return F->Blue;
		case EGhostStringEnd::Color: return EndingRoll < .5f ? F->Blue : F->Red;
		case EGhostStringEnd::Mixed:
		{
			const float Chance = bSecond ? Profile.SecondFinisherChance : Profile.FirstFinisherChance;
			if (EndingRoll < Chance) return EndingRoll < Chance*.5f ? F->Blue : F->Red;
			break;
		}
		case EGhostStringEnd::Normal: break;
		}
	}
	if (Choice.Slow.IsNone()) return Choice.ID;
	if (bFixed && Settings->Tail != EGhostTail::Random)
		return Settings->Tail == EGhostTail::Slow ? Choice.Slow : Choice.ID;
	// Repeated condition queries cannot flip the result while turning.
	return bNextSlow ? Choice.Slow : Choice.ID;
}

FName FGhostRivalBrain::Choose(const AGhostRivalCharacter& Rival,const UGhostRivalProfile& Profile,
	const APawn& Target,double Now) const
{
	const FName Evade = Escape(Rival,Profile,Target,Now);
	if (!Evade.IsNone() && Profile.Find(Evade)) return Evade;
	const auto* Choice = Profile.Choice(Evaluate(Rival,Profile,Target,Now).Move);
	return Choice ? Variant(Profile,*Choice,Rival.IsSecondPhase(),Now) : NAME_None;
}

void FGhostRivalBrain::SpecialStarted(const UGhostRivalProfile& Profile,bool bSecond,double Now)
{
	SpecialReady = Now + (bSecond ? Profile.SecondSpecialCooldown : Profile.FirstSpecialCooldown);
}

void FGhostRivalBrain::Commit(AGhostRivalCharacter& Rival,FName ID,double Now)
{
	const auto* Profile = Cast<UGhostRivalProfile>(Rival.Combat->MoveSet.Get());
	if (!Profile) return;
	const auto* Choice = Profile->Choice(ID);
	if (Choice) ID = Choice->ID;
	const auto* Player = UGameplayStatics::GetPlayerPawn(&Rival,0);
	FDecision Decision;
	if (Player && Choice) Decision = Evaluate(Rival,*Profile,*Player,Now);
	const EHint Read = Decision.Move==ID ? Decision.Response : EHint::None;
	Rival.WindupTurnRate = 160.f;
	float YawDelta = Read!=EHint::None ? Decision.Anticipation : 0.f;
	if (Read==EHint::Air && ID==TEXT("Rival.Fall"))
	{
		// Project an observed descent once. The real fighter can change course after this.
		for (const auto& Sample : Sight)
		{
			if (Sample.At > Now-Profile->ReactionDelay || Sample.Speed.Z>=0.) continue;
			const double Height = FMath::Max(0.,Sample.Position.Z-Rival.GetActorLocation().Z);
			const double Gravity = FMath::Max(1.,-double(Rival.GetWorld()->GetGravityZ()));
			const double T = (Sample.Speed.Z+FMath::Sqrt(Sample.Speed.Z*Sample.Speed.Z+2.*Gravity*Height))/Gravity;
			const FVector Aim = Sample.Position+(Sample.Speed*T).GetClampedToMaxSize2D(165.);
			YawDelta = FMath::Clamp(FMath::FindDeltaAngleDegrees(Rival.GetActorRotation().Yaw,
				(Aim-Rival.GetActorLocation()).Rotation().Yaw),-22.,22.);
		}
	}
	if (!FMath::IsNearlyZero(YawDelta))
	{
		Rival.WindupTurnRate = 0.f;
		Rival.SetActorRotation(FRotator(0.,Rival.GetActorRotation().Yaw+YawDelta,0.));
	}
	LastChoice = ID;
	Used.Add(ID,Now);
	if (Choice)
	{
		using E = EGhostRivalSequence;
		bLastLongString = GhostDuelAI::LongString(ID);
		if (Choice->Sequence == E::Finale || Choice->Sequence == E::Flurry)
			FlurryReady = Now + (Rival.IsSecondPhase() ? Profile->SecondFlurryCooldown : Profile->FirstFlurryCooldown);
		if (Choice->Sequence == E::Barrage || Choice->Sequence == E::Hybrid)
			WaveReady = Now + Profile->WaveCooldown;
		if (Choice->Sequence == E::Finale) FinaleReady = Now + Profile->FinaleCooldown;
	}
	if (ID == TEXT("Rival.EscapeBack") || ID == TEXT("Rival.EscapeLeft") || ID == TEXT("Rival.EscapeRight"))
	{
		Pressure = {};
		const auto& Step = Rival.IsSecondPhase() ? Profile->SecondEscape : Profile->FirstEscape;
		EscapeReady = Now + Step.Cooldown;
	}
	if (GhostDuelAI::Evasive(ID)) EvadeReady = Now+2.5;
	if (GhostDuelAI::Special(ID)) SpecialStarted(*Profile,Rival.IsSecondPhase(),Now);
	RepeatCount = Read==LastRead ? FMath::Min(RepeatCount+1,2) : 1;
	LastRead = Read;
	bNextSlow = FMath::RandBool();
	EndingRoll = FMath::FRand();
	++Sequence;
}
