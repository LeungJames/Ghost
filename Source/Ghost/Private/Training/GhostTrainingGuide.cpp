#include "Training/GhostTrainingComponent.h"

#include "AI/GhostRivalProfile.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostPartyProfile.h"
#include "Combat/GhostThreat.h"
#include "Training/GhostCombatRecorder.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"

bool UGhostTrainingComponent::IsSequence() const
{
	return Lesson >= EGhostLesson::HoldTail && Lesson < EGhostLesson::Count;
}

bool UGhostTrainingComponent::MatchesAttack(FName Move) const
{
	if (Move.IsNone()) return false;
	if (Move == CurrentAttack || Move == RecordedMove) return true;
	if (Lesson == EGhostLesson::WaveRush) return Move == TEXT("Rival.TempestRush");
	if (RecordedMove.IsNone() || CurrentAttack == RecordedMove || !Fighter.IsValid()) return false;
	// A recorded Tempest tail passes through a separate dash montage.
	const auto* Profile = Cast<UGhostRivalProfile>(Fighter->Combat->MoveSet.Get());
	const auto* Branch = Profile ? Profile->Finisher(CurrentAttack) : nullptr;
	return Branch && Branch->Next(CurrentAttack) == Move;
}

void UGhostTrainingComponent::OnSequenceCut(const FGhostExchange& Event)
{
	const auto* Move = Fighter.IsValid() ? Fighter->Combat->MoveSet->Find(Event.Move) : nullptr;
	if (!Move || !Move->Hits.IsValidIndex(Event.Window)) return;
	++Sequence.Seen;
	const auto& Hit = Move->Hits[Event.Window];
	const bool bMustParry = Hit.IsDecisive() || Lesson == EGhostLesson::AllParries;
	const bool bParry = Event.Result == EGhostRead::Meet;
	const bool bReflected = Event.bWave && (bParry || Event.Result == EGhostRead::Assist);
	if (bReflected) ++Sequence.Reflected;
	const bool bCorrect = Event.bWave ? bReflected : bParry || (!bMustParry && Event.Result == EGhostRead::Block);
	if (Sequence.Failure.IsEmpty())
	{
		Sequence.Result = {bCorrect, Event.bTimed, Event.ErrorMs};
		if (!bCorrect)
		{
			const TCHAR* Goal = Event.bWave ? TEXT("需反射") : bMustParry ? TEXT("需弹反") : TEXT("需防住");
			Sequence.Failure = FString::Printf(TEXT("第 %d 段%s · %s"), Sequence.Seen, Goal, *Event.Reason);
		}
	}
	CheckSequence();
}

void UGhostTrainingComponent::OnWaveReturn(const FGhostExchange& Event)
{
	if (Phase != EStage::Attacking || !IsSequence() || Event.Move != CurrentAttack) return;
	++Sequence.Returned;
	if (Event.ReturnedStrain > 0.f) ++Sequence.Landed;
	else if (Lesson == EGhostLesson::WaveVolley && Sequence.Failure.IsEmpty())
	{
		Sequence.Failure = FString::Printf(TEXT("第 %d 道已反射，但没有命中残月"),Event.Window+1);
		Sequence.Result = {};
	}
	CheckSequence();
}

void UGhostTrainingComponent::CheckSequence()
{
	if (Sequence.Seen < Sequence.Expected || Sequence.Returned < Sequence.Reflected) return;
	Sequence.Result.bSuccess = Sequence.Failure.IsEmpty();
	FString Line = Sequence.Failure;
	if (Sequence.Result.bSuccess)
	{
		Line = Lesson == EGhostLesson::WaveVolley ?
			FString::Printf(TEXT("剑气回击命中  %d / %d"),Sequence.Landed,Sequence.Expected) :
			FString::Printf(TEXT("整套拆解成功  %d / %d   ·   尾刀弹反"),Sequence.Seen,Sequence.Expected);
	}
	Review(Line,&Sequence.Result);
}

FString UGhostTrainingComponent::Status() const
{
	if (!IsActive()) return {};
	static const TCHAR* Free[] = { TEXT("自由对决"), TEXT("木桩"), TEXT("持续架刀") };
	const FString Title = IsDrilling() ? Setup.Label : Free[FMath::Clamp(Applied.Mode,0,2)];
	const FString Mode = bShowing ? TEXT("示范") : Phase == EStage::Ready ?
		TEXT("准备") : Phase == EStage::Respond ? TEXT("反击") : Phase == EStage::Review ? TEXT("复盘") : TEXT("训练");
	const float Speed = bShowing ? FMath::Min(Applied.Speed + 1, 2)*.25f : (Applied.Speed + 1)*.25f;
	return FString::Printf(TEXT("%s  ·  %s     场中 %.0f cm    %.0f°    %.0f%%"), *Mode, *Title, Setup.Gap, Angle, Speed*100.f);
}

FString UGhostTrainingComponent::Statistics() const
{
	if (!IsDrilling()) return {};
	if (bShowing) return TEXT("演示不计成绩，下一轮恢复正常速度");
	const int32 Count = Results.Num();
	if (IsSequence() && Phase == EStage::Attacking)
	{
		if (Lesson == EGhostLesson::WaveVolley)
			return FString::Printf(TEXT("已反射 %d / %d    回击命中 %d"),Sequence.Reflected,Sequence.Expected,Sequence.Landed);
		return FString::Printf(TEXT("已过招 %d / %d    连续成功 %d"),Sequence.Seen,Sequence.Expected,Consecutive);
	}
	if (Count == 0) return TEXT("本轮尚无成绩");
	int32 Success = 0, Timed = 0;
	float Error = 0.f;
	for (const auto& Attempt : Results)
	{
		if (Attempt.bSuccess) ++Success;
		if (Attempt.bTimed) { ++Timed; Error += FMath::Abs(Attempt.Error); }
	}
	FString Line = FString::Printf(TEXT("最近 %d 次    %d/%d    %.0f%%    连续成功 %d"), Count, Success, Count, 100.f*Success/Count, Consecutive);
	if (Timed) Line += FString::Printf(TEXT("    平均偏差 %.0f ms"), Error/Timed);
	return Line;
}

FString UGhostTrainingComponent::Hint() const
{
	if (!IsDrilling() || !Fighter.IsValid() || !Hero.IsValid()) return {};
	if (Phase == EStage::Review || Phase == EStage::Respond) return Outcome;
	const bool bGuided = bShowing || Applied.Hint == 0;
	if (!bGuided && Applied.Hint != 1) return {};
	if (Phase == EStage::Guard) return bGuided ? TEXT("轻击试探架刀，准备迎击") : FString();
	if (Phase == EStage::Ready) return bGuided ? Setup.Cue : FString();

	// World time drives weapon poses and perfect dodge. Tap and assist windows run
	// in unscaled seconds, even in a slow demonstration.
	const float Speed = FMath::Max(.0001f, UGameplayStatics::GetGlobalTimeDilation(this));
	const AGhostEnemyCharacter& Enemy = *Fighter;
	auto Cue = [bGuided](const TCHAR* Prompt, float Remaining, float Limit) -> FString
	{
		if (!bGuided) return Remaining > Limit || Remaining < Limit - .08f ? FString() : FString(Prompt);
		if (Remaining > Limit)
			return FString::Printf(TEXT("%s   ·   约 %.0f ms 后进入窗口"), Prompt, (Remaining-Limit)*1000.f);
		return FString::Printf(TEXT("%s   ·   现在"), Prompt);
	};
	float Bolt = BIG_NUMBER;
	bool bWave = false;
	for (TActorIterator<AGhostCombatProjectile> It(GetWorld()); It; ++It)
	{
		if (It->GetOwner() != &Enemy || !It->IsEnemyBoltInFlight()) continue;
		const float ETA = It->TimeToContact(*Hero);
		if (ETA < Bolt)
		{
			Bolt = ETA;
			bWave = It->IsSwordWave();
		}
	}
	if (Bolt < 4.f)
	{
		if (bWave) return Cue(TEXT("弹反剑气   右 Shift / LB"), Bolt / Speed, FGhostThreat::InstantSeconds);
		const auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
		if (Party && Party->Profile) return Cue(TEXT("换人反射   E / D-PAD UP"), Bolt / Speed, Party->Profile->AssistWindow);
	}
	const auto* Combat = Enemy.Combat.Get();
	const auto* Set = Combat->CurrentSet();
	const auto* Move = Set ? Set->Find(Combat->CurrentMove()) : nullptr;
	if (!Move || !MatchesAttack(Move->ID) || Combat->IsFrozen()) return {};
	const float Frame = Combat->GetFrame();
	for (int32 I=0; I<Move->Hits.Num(); ++I)
	{
		const FGhostHitWindow& Hit = Move->Hits[I];
		if (Frame >= Hit.End + 1.f || Enemy.HitDetection->HasResolved(I, Hero.Get())) continue;
		if (Hit.Shape == EGhostHitShape::Wave || (Hit.Shape == EGhostHitShape::Spell && Hit.Spell == EGhostSpell::Bolt)) break;
		const float Lead = Move->SecondsTo(Hit.Start) - Move->SecondsTo(Frame);
		if (Lead <= 0.f) return bGuided ? TEXT("攻击有效帧") : FString();
		if (Lead < .25f && Hit.Shape != EGhostHitShape::Spell &&
			!Enemy.HitDetection->WouldHit(*Set,*Move,I,Frame,*Hero))
			return bGuided ? TEXT("当前站位预计不会接触") : FString();
		if (!FGhostThreat::CanClash(Hit))
		{
			const auto* PlayerCombat = Hero->FindComponentByClass<UGhostCombatComponent>();
			const auto* PlayerSet = PlayerCombat ? PlayerCombat->SelectedSet() : nullptr;
			if (PlayerSet) return Cue(TEXT("完美闪避   左 Shift / RB"), Lead / Speed, PlayerSet->PerfectDodge.WindowSeconds / Speed);
			break;
		}
		if (Hit.IsFlurryCut() && ((IsSequence() && Lesson != EGhostLesson::AllParries) ||
			(!RecordedMove.IsNone() && RecordedMove != Move->ID)))
			return bGuided ? TEXT("按住防御   ·   留意最后一刀") : FString();
		return Cue(Hit.Threat == EGhostThreatType::Blue ? TEXT("右 Shift / LB 格挡或换人") :
			Hit.IsDecisive() ? TEXT("尾刀   ·   松开再按右 Shift / LB") : TEXT("接触前按右 Shift / LB 弹反"),
			Lead / Speed, FGhostThreat::InstantSeconds);
	}
	return bGuided ? Setup.Cue : FString();
}
