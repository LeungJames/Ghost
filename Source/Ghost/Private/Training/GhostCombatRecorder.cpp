#include "Training/GhostCombatRecorder.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostThreat.h"
#include "Training/GhostGymGameMode.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameTime.h"
#include "Kismet/GameplayStatics.h"

UGhostCombatRecorder::UGhostCombatRecorder()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

UGhostCombatRecorder* UGhostCombatRecorder::Find(UGhostCombatComponent& Enemy)
{
	if (!Enemy.GetOwner()->IsA<AGhostEnemyCharacter>()) return nullptr;
	auto* World = Enemy.GetWorld();
	auto* Gym = World->GetAuthGameMode<AGhostGymGameMode>();
	auto* PC = World->GetFirstPlayerController();
	return Gym && !Gym->IsHorde() && PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<UGhostCombatRecorder>() : nullptr;
}

void UGhostCombatRecorder::ResetInputs()
{
	Attacks.Reset();
	ResetAt = GetWorld()->GetAudioTimeSeconds();
}

void UGhostCombatRecorder::Edge(FName Key,bool bEligible,bool bHeld,float Cooldown)
{
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (Edges.Num()>=512) Edges.RemoveAt(0,1,EAllowShrinking::No);
	Edges.Add({Key,Now,GFrameCounter,bEligible,bHeld,Cooldown});
	// Only annotate an already settled, unanswered contact. Never submit a command here.
	if (Exchanges.IsEmpty() || (Key!="X" && Key!="Y" && Key!="E")) return;
	auto& E = Exchanges.Last();
	if (E.At < ResetAt || E.Result!=EGhostRead::Hit || E.bHasEdge || E.LimitMs<=0.f ||
		Now <= E.At || Now-E.At>.2 || E.Reason!=TEXT("未检测到新的迎击输入")) return;
	E.bTimed = E.bHasEdge = true;
	E.Response = Key;
	E.ErrorMs = float((Now-E.At)*1000.);
	E.LeadMs = -E.ErrorMs;
	E.Reason = FString::Printf(TEXT("%s过晚 %.0f ms"),Key=="E" ? TEXT("换人") : TEXT("拼刀"), E.ErrorMs);
}

void UGhostCombatRecorder::BeginAttack(UGhostCombatComponent& Enemy)
{
	if (!Enemy.Active || Enemy.Active->Hits.IsEmpty()) return;
	auto* Recorder = Find(Enemy);
	if (!Recorder) return;
	auto& A = Recorder->Attacks.AddDefaulted_GetRef();
	A.Enemy = &Enemy;
	A.Serial = Enemy.AttackSerial;
	A.Set = Enemy.ActiveSet;
	A.Start = Enemy.GetWorld()->GetAudioTimeSeconds();
	A.Setup.Move = Enemy.CurrentMove();
	A.Setup.EnemyClass = Enemy.GetOwner()->GetClass();
	const AActor* Hero = Recorder->GetOwner();
	const FVector Offset = Enemy.GetOwner()->GetActorLocation()-Hero->GetActorLocation();
	A.Setup.Distance = Offset.Size2D();
	A.Setup.Angle = FMath::FindDeltaAngleDegrees(Offset.Rotation().Yaw,Hero->GetActorRotation().Yaw);
	if (auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>()) A.Setup.bMage = Party->IsMage();
	if (auto* Equipment = Hero->FindComponentByClass<UGhostEquipmentComponent>()) A.Setup.WeaponIndex = Equipment->SlotIndex();
}

void UGhostCombatRecorder::EndAttack(UGhostCombatComponent& Enemy)
{
	if (!Enemy.Active || Enemy.Active->Hits.IsEmpty() || Enemy.Frame < Enemy.Active->Hits.Last().End) return;
	const auto& H = Enemy.Active->Hits.Last();
	if (H.Shape == EGhostHitShape::Spell && H.Spell == EGhostSpell::Bolt) return;
	Resolve(Enemy,Enemy.AttackSerial,Enemy.Active->Hits.Num()-1,1.f,EGhostRead::Miss);
}

void UGhostCombatRecorder::Resolve(UGhostCombatComponent& Enemy,uint32 Serial,int32 Window,float Fraction,
	EGhostRead Outcome,float ForecastSeconds,float DodgeLimit)
{
	auto* Recorder = Find(Enemy);
	if (!Recorder) return;
	const int32 Index = Recorder->Attacks.FindLastByPredicate([&](const FAttack& Row){
		return Row.Enemy.Get()==&Enemy && Row.Serial==Serial;
	});
	if (Index == INDEX_NONE) return;
	auto* A = &Recorder->Attacks[Index];
	if (A->Spent.Contains(Window) || (Outcome==EGhostRead::Miss && !A->Spent.IsEmpty())) return;
	Recorder->Record(*A,Window,Fraction,Outcome,ForecastSeconds,DodgeLimit);
}

void UGhostCombatRecorder::Record(FAttack& Attack,int32 Window,float Fraction,EGhostRead Outcome,float ForecastSeconds,float DodgeLimit)
{
	const auto* Move = Attack.Set.IsValid() ? Attack.Set->Find(Attack.Setup.Move) : nullptr;
	if (!Attack.Enemy.IsValid() || !Move || !Move->Hits.IsValidIndex(Window)) return;
	Attack.Spent.Add(Window);
	const auto& Hit = Move->Hits[Window];
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const float Tail = GetWorld()->GetTime().GetDeltaRealTimeSeconds()*(1.f-FMath::Clamp(Fraction,0.f,1.f));
	FGhostExchange E = Attack.Setup;
	E.Window = Window;
	E.At = Now-Tail;
	E.Result = Outcome;
	E.bSuccess = Outcome==EGhostRead::Dodge || Outcome==EGhostRead::Clash || Outcome==EGhostRead::Meet || Outcome==EGhostRead::Assist;
	// Reconstruct the same fractional pose used by GuardWindow. Project the
	// authored span at the pre-impact rate, excluding subsequent hit stop.
	auto Pose = [Fraction](const UGhostCombatComponent& C)
	{
		return C.SampleTick == GFrameCounter ? FMath::Lerp(C.SampleStart,C.Frame,Fraction) : C.Frame;
	};
	const float Speed = FMath::Max(.001f,UGameplayStatics::GetGlobalTimeDilation(this));
	if (Outcome!=EGhostRead::Dodge && Hit.Shape!=EGhostHitShape::Spell &&
		Attack.Enemy->AttackSerial==Attack.Serial && Attack.Enemy->Active==Move)
	{
		const float Unit = 1000.f/(Speed*Move->FPS()*Move->Rate);
		E.ActiveBeginMs = (Hit.Start-Pose(*Attack.Enemy))*Unit;
		E.ActiveMs = (Hit.End+1.f-Hit.Start)*Unit;
	}
	if (const auto* Hero = GetOwner()->FindComponentByClass<UGhostCombatComponent>(); Hero && Hero->Active && !Hero->IsFrozen())
	{
		const float Frame = Pose(*Hero);
		for (const auto& H : Hero->Active->Hits)
		{
			if (!H.bCanClash || !FGhostThreat::CanClash(H) || Frame < H.Start || Frame >= H.End + 1.f) continue;
			const float Unit = 1000.f/(Speed*Hero->Active->FPS()*Hero->Active->Rate);
			E.PlayerBeginMs = (H.Start-Frame)*Unit;
			E.PlayerActiveMs = (H.End+1.f-H.Start)*Unit;
			break;
		}
	}
	E.StartMs = (E.At-Attack.Start)*1000.;
	const FVector Toward = (Attack.Enemy->GetOwner()->GetActorLocation()-GetOwner()->GetActorLocation()).GetSafeNormal2D();
	E.Facing = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Toward.Dot(GetOwner()->GetActorForwardVector()),-1.,1.)));
	const bool bBolt = Hit.Shape==EGhostHitShape::Spell && Hit.Spell==EGhostSpell::Bolt;
	const bool bRed = Hit.Threat==EGhostThreatType::Red;
	const bool bBlue = Hit.Threat==EGhostThreatType::Blue;
	const bool bMelee = FGhostThreat::CanClash(Hit);
	const int32 Last = Edges.FindLastByPredicate([&](const auto& P){
		const bool bKey = P.Key=="X" || P.Key=="Y" || P.Key=="E" || P.Key=="SHIFT";
		if (!bKey || P.At<ResetAt || Now-P.At>.75 || P.At<Attack.Start-.15) return false;
		if (Outcome==EGhostRead::Assist) return P.Key=="E";
		if (Outcome==EGhostRead::Dodge) return P.Key=="SHIFT";
		if (Outcome==EGhostRead::Meet) return P.Key=="X" || P.Key=="Y";
		return true;
	});
	const auto* Press = Last == INDEX_NONE ? nullptr : &Edges[Last];
	if (Press)
	{
		E.Response = Press->Key;
		E.bHasEdge = true;
		E.LeadMs = float((E.At-Press->At)*1000.);
		if (Press->Frame==GFrameCounter && (Press->Key=="X" || Press->Key=="Y")) E.LeadMs = 0.f;
	}
	if (bMelee || bBolt) E.LimitMs = FGhostThreat::InstantSeconds*1000.f;
	if (Outcome==EGhostRead::Miss) E.Reason = TEXT("挥空 · 未发生有效接触");
	else if (Outcome==EGhostRead::Evade) E.Reason = TEXT("普通闪避 · 未触发完美防御");
	else if (Outcome==EGhostRead::Dodge)
	{
		E.LimitMs = DodgeLimit*1000.f;
		E.LeadMs = ForecastSeconds*1000.f;
		E.bTimed = true;
		E.Reason = FString::Printf(TEXT("完美闪避 · 预计 %.0f ms 后进入危险帧"),E.LeadMs);
	}
	else if (Outcome==EGhostRead::Clash) E.Reason = TEXT("拼刀成功 · 双方有效帧重叠");
	else if (E.bSuccess)
	{
		E.bTimed = E.bHasEdge;
		E.Reason = Outcome==EGhostRead::Assist ? TEXT("完美换人") : TEXT("瞬时拼刀");
		if (E.bTimed) E.Reason += FString::Printf(TEXT(" · 提前 %.0f ms"),E.LeadMs);
	}
	else if (bRed) E.Reason = TEXT("红光 · 需要完美闪避");
	else if (bBlue && E.Response=="SHIFT") E.Reason = TEXT("蓝光 · 需要拼刀或完美换人");
	else if (!bMelee && !bBolt) E.Reason = TEXT("范围攻击 · 无法拼刀");
	else if (bBolt && E.Response!="E") E.Reason = TEXT("飞弹 · 需完美换人反射或躲开");
	else if (E.Response=="SHIFT") E.Reason = TEXT("起闪未化解本次接触");
	else if (!Press) E.Reason = TEXT("未检测到新的迎击输入");
	else if (Press->Cooldown>0.f) E.Reason = FString::Printf(TEXT("换人冷却 · 剩余 %.2f 秒"),Press->Cooldown);
	else if (Press->bHeld) E.Reason = TEXT("持续按住 · 缺少新输入");
	else if (!bBolt && E.Facing>60.f+.01f) E.Reason = FString::Printf(TEXT("朝向偏差 %.0f° · 上限 60°"),E.Facing);
	else if (!Press->bEligible) E.Reason = TEXT("当前动作不可迎击");
	else if (E.LeadMs>E.LimitMs)
	{
		E.ErrorMs = E.LimitMs-E.LeadMs;
		E.bTimed = true;
		E.Reason = FString::Printf(TEXT("%s过早 %.0f ms"),E.Response=="E" ? TEXT("换人") : TEXT("拼刀"),-E.ErrorMs);
	}
	else E.Reason = TEXT("接触时防御未生效");
	if (Exchanges.Num()==10) Exchanges.RemoveAt(0,1,EAllowShrinking::No);
	Exchanges.Add(E);
	OnExchange.Broadcast(E);
}

void UGhostCombatRecorder::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	const double Cut = GetWorld()->GetAudioTimeSeconds()-20.;
	Edges.RemoveAll([Cut](const auto& P){return P.At<Cut;});
	Attacks.RemoveAll([Cut](const auto& A){return A.Start<Cut || !A.Enemy.IsValid();});
}
