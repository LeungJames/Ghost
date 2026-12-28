#include "Training/GhostTrainingComponent.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostPartyProfile.h"
#include "Combat/GhostThreat.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"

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
	for (TActorIterator<AGhostCombatProjectile> It(GetWorld()); It; ++It)
		if (It->GetOwner() == &Enemy) Bolt = FMath::Min(Bolt, It->TimeToContact(*Hero));
	if (Bolt < 4.f)
	{
		const auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
		if (Party && Party->Profile) return Cue(TEXT("换人反射   E / D-PAD UP"), Bolt / Speed, Party->Profile->AssistWindow);
	}
	const auto* Combat = Enemy.Combat.Get();
	const auto* Set = Combat->CurrentSet();
	const auto* Move = Set ? Set->Find(Combat->CurrentMove()) : nullptr;
	if (!Move || Move->ID != CurrentAttack || Combat->IsFrozen()) return {};
	const float Frame = Combat->GetFrame();
	for (int32 I=0; I<Move->Hits.Num(); ++I)
	{
		const FGhostHitWindow& Hit = Move->Hits[I];
		if (Frame >= Hit.End + 1.f || Enemy.HitDetection->HasResolved(I, Hero.Get())) continue;
		if (Hit.Shape == EGhostHitShape::Spell && Hit.Spell == EGhostSpell::Bolt) break;
		const float Lead = (Hit.Start - Frame)/FMath::Max(1.f,Move->Rate * Move->FPS());
		if (Lead <= 0.f) return bGuided ? TEXT("攻击有效帧") : FString();
		if (Lead < .25f && Hit.Shape != EGhostHitShape::Spell &&
			!Enemy.HitDetection->WouldHit(*Set,*Move,I,Frame,*Hero))
			return bGuided ? TEXT("当前站位预计不会接触") : FString();
		if (!FGhostThreat::CanClash(Hit))
		{
			const auto* PlayerCombat = Hero->FindComponentByClass<UGhostCombatComponent>();
			const auto* PlayerSet = PlayerCombat ? PlayerCombat->SelectedSet() : nullptr;
			if (PlayerSet) return Cue(TEXT("完美闪避   Shift / B"), Lead / Speed, PlayerSet->PerfectDodge.WindowSeconds / Speed);
			break;
		}
		return Cue(Hit.Threat == EGhostThreatType::Blue ? TEXT("右 Shift / LB 格挡或换人") : TEXT("接触前按右 Shift / LB 弹反"),
			Lead / Speed, FGhostThreat::InstantSeconds);
	}
	return bGuided ? Setup.Cue : FString();
}
