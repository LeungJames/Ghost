#include "Training/GhostCombatRecorder.h"
#include "AI/GhostRivalProfile.h"
#include "Feedback/GhostGuardFeedbackProfile.h"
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

void UGhostCombatRecorder::Edge(FName Key,bool bEligible,bool bHeld,float Cooldown,bool bWaiting)
{
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (Edges.Num()>=512) Edges.RemoveAt(0,1,EAllowShrinking::No);
	Edges.Add({Key,Now,GFrameCounter,bEligible,bHeld,Cooldown,bWaiting});
	// Only annotate an already settled, unanswered contact. Never submit a command here.
	if (Exchanges.IsEmpty() || (Key!="E" && Key!="LB")) return;
	auto& E = Exchanges.Last();
	if (E.At < ResetAt || E.Result!=EGhostRead::Hit || E.bHasEdge || E.LimitMs<=0.f ||
		Now <= E.At || Now-E.At>.2 || !E.bAcceptLatePress || (E.bProjectile && !E.bWave && Key!="E")) return;
	E.bTimed = E.bHasEdge = true;
	E.Response = Key;
	E.ErrorMs = float((Now-E.At)*1000.);
	E.LeadMs = -E.ErrorMs;
	E.Reason = FString::Printf(TEXT("%s过晚 %.0f ms"),Key=="E" ? TEXT("换人") : TEXT("格挡"), E.ErrorMs);
}

void UGhostCombatRecorder::BeginAttack(UGhostCombatComponent& Enemy)
{
	if (!Enemy.Active || Enemy.Active->Hits.IsEmpty()) return;
	auto* Recorder = Find(Enemy);
	if (!Recorder) return;
	auto& A = Recorder->Attacks.AddDefaulted_GetRef();
	A.Enemy = &Enemy;
	A.Serial = Enemy.AttackSerial;
	A.Setup.Serial = A.Serial;
	A.Set = Enemy.ActiveSet;
	A.Start = Enemy.GetWorld()->GetAudioTimeSeconds();
	A.Setup.Move = Enemy.CurrentMove();
	// A shared red/blue tail has no parent ID. Inherit the exact opening pose
	// only across adjacent, authored attack instances on the same fighter.
	const auto* Profile = Cast<UGhostRivalProfile>(A.Set.Get());
	if (Profile && Recorder->Attacks.Num() >= 2)
	{
		const FAttack& Previous = Recorder->Attacks.Last(1);
		const FName From = Previous.Setup.Move;
		const auto* Branch = Profile->Finisher(From);
		const bool bRush = From == TEXT("Rival.Tempest") && A.Setup.Move == TEXT("Rival.TempestRush");
		if (const auto* PriorMove = Profile->Find(From); PriorMove && Previous.Enemy == A.Enemy &&
			Previous.Set == A.Set && Previous.Serial + 1 == A.Serial && (bRush || (Branch && Branch->Next(From) == A.Setup.Move)))
		{
			A.Setup = Previous.Setup;
			A.Setup.Serial = A.Serial;
			A.Setup.Opener = Previous.Setup.ReplayMove();
			A.Setup.Move = Enemy.CurrentMove();
			A.Setup.LeadInWindows += PriorMove->Hits.Num();
			return;
		}
	}
	A.Setup.EnemyClass = Enemy.GetOwner()->GetClass();
	const AActor* Hero = Recorder->GetOwner();
	const FVector Offset = Enemy.GetOwner()->GetActorLocation()-Hero->GetActorLocation();
	A.Setup.Distance = Offset.Size2D();
	A.Setup.Angle = FMath::FindDeltaAngleDegrees(Offset.Rotation().Yaw,Hero->GetActorRotation().Yaw);
	if (auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>()) A.Setup.bMage = Party->IsMage();
	if (const auto* Equipment = Hero->FindComponentByClass<UGhostEquipmentComponent>())
	{
		A.Setup.WeaponIndex = Equipment->SlotIndex();
		A.Setup.ReserveIndex = Equipment->ReserveSlotIndex();
	}
}

void UGhostCombatRecorder::EndAttack(UGhostCombatComponent& Enemy)
{
	if (!Enemy.Active || Enemy.Active->Hits.IsEmpty() || Enemy.Frame < Enemy.Active->Hits.Last().End) return;
	const auto& H = Enemy.Active->Hits.Last();
	if (H.Shape == EGhostHitShape::Wave || (H.Shape == EGhostHitShape::Spell && H.Spell == EGhostSpell::Bolt)) return;
	Resolve(Enemy,Enemy.AttackSerial,Enemy.Active->Hits.Num()-1,1.f,EGhostRead::Miss);
}

void UGhostCombatRecorder::Contact(UGhostCombatComponent& Enemy,uint32 Serial,int32 Window,float Fraction,
	bool bApplied,const FGhostGuardResult& Guard,FVector Velocity)
{
	using O = EGhostGuardOutcome;
	EGhostRead Outcome = bApplied ? EGhostRead::Hit : EGhostRead::Evade;
	if (Guard.Outcome == O::Block) Outcome = EGhostRead::Block;
	else if (Guard.Outcome == O::Break) Outcome = EGhostRead::Break;
	else if (Guard.Outcome == O::Lethal) Outcome = EGhostRead::Hit;
	Resolve(Enemy,Serial,Window,Fraction,Outcome,0.f,0.f,Guard.PostureBefore-Guard.PostureAfter,Velocity);
}

void UGhostCombatRecorder::WaveReturned(UGhostCombatComponent& Enemy,uint32 Serial,int32 Window,float Strain)
{
	auto* Recorder = Find(Enemy);
	if (!Recorder) return;
	// The caster may be in a new attack. Amend the reflected cut, never the latest exchange.
	const int32 Index = Recorder->Exchanges.FindLastByPredicate([&](const FGhostExchange& E)
	{
		return E.bWave && E.Serial == Serial && E.Window == Window && E.At >= Recorder->ResetAt &&
			(E.Result == EGhostRead::Meet || E.Result == EGhostRead::Assist);
	});
	if (Index == INDEX_NONE) return;
	auto& E = Recorder->Exchanges[Index];
	if (E.bReturnResolved) return;
	E.bReturnResolved = true;
	E.ReturnedStrain = Strain;
	E.Reason += Strain > 0.f ? FString::Printf(TEXT(" · 残月架势 -%.0f"), Strain) : TEXT(" · 反射未命中");
	Recorder->OnWaveReturn.Broadcast(E);
}

void UGhostCombatRecorder::Resolve(UGhostCombatComponent& Enemy,uint32 Serial,int32 Window,float Fraction,
	EGhostRead Outcome,float ForecastSeconds,float DodgeLimit,float PostureSpent,FVector Velocity)
{
	auto* Recorder = Find(Enemy);
	if (!Recorder) return;
	const int32 Index = Recorder->Attacks.FindLastByPredicate([&](const FAttack& Row){
		return Row.Enemy.Get()==&Enemy && Row.Serial==Serial;
	});
	if (Index == INDEX_NONE) return;
	auto* A = &Recorder->Attacks[Index];
	if (Outcome==EGhostRead::Miss) Recorder->FinishEvades(*A,true);
	if (A->Spent.Contains(Window) ||
		(Outcome==EGhostRead::Evade && A->PendingEvades.Contains(Window))) return;
	Recorder->Record(*A,Window,Fraction,Outcome,ForecastSeconds,DodgeLimit,PostureSpent,Velocity);
}

void UGhostCombatRecorder::Record(FAttack& Attack,int32 Window,float Fraction,EGhostRead Outcome,float ForecastSeconds,float DodgeLimit,
	float PostureSpent,FVector Velocity)
{
	const auto* Move = Attack.Set.IsValid() ? Attack.Set->Find(Attack.Setup.Move) : nullptr;
	if (!Attack.Enemy.IsValid() || !Move || !Move->Hits.IsValidIndex(Window)) return;
	const auto& Hit = Move->Hits[Window];
	if (Outcome == EGhostRead::Miss && !Attack.Spent.IsEmpty() && Hit.Shape != EGhostHitShape::Wave &&
		Hit.Cut == EGhostCutRole::Normal) return;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const float Tail = GetWorld()->GetTime().GetDeltaRealTimeSeconds()*(1.f-FMath::Clamp(Fraction,0.f,1.f));
	FGhostExchange E = Attack.Setup;
	E.Window = Window;
	E.bWave = Hit.Shape == EGhostHitShape::Wave;
	E.At = Now-Tail;
	E.Result = Outcome;
	E.PostureSpent = PostureSpent;
	const bool bGuard = Outcome==EGhostRead::Block || Outcome==EGhostRead::Break;
	E.bSuccess = Outcome==EGhostRead::Dodge || Outcome==EGhostRead::Meet || Outcome==EGhostRead::Assist;
	// Sample the pose at the actual contact time. Project the
	// authored span at the pre-impact rate, excluding subsequent hit stop.
	auto Pose = [Fraction](const UGhostCombatComponent& C)
	{
		return C.SampleTick == GFrameCounter ? FMath::Lerp(C.SampleStart,C.Frame,Fraction) : C.Frame;
	};
	const float Speed = FMath::Max(.001f,UGameplayStatics::GetGlobalTimeDilation(this));
	const auto* Playing = Attack.Enemy->Active;
	if (Outcome!=EGhostRead::Dodge && !E.bWave && Hit.Shape!=EGhostHitShape::Spell && Playing &&
		Attack.Enemy->AttackSerial==Attack.Serial && Playing->ID==Attack.Setup.Move && Playing->Hits.IsValidIndex(Window))
	{
		const auto& Live = Playing->Hits[Window];
		const float Unit = 1000.f/(Speed*Playing->FPS()*Playing->Rate);
		E.ActiveBeginMs = (Live.Start-Pose(*Attack.Enemy))*Unit;
		E.ActiveMs = (Live.End+1.f-Live.Start)*Unit;
	}
	if (const auto* Hero = GetOwner()->FindComponentByClass<UGhostCombatComponent>(); Hero && Hero->Active && !Hero->IsFrozen())
	{
		const float Frame = Pose(*Hero);
		for (const auto& H : Hero->Active->Hits)
		{
			if (Frame < H.Start || Frame >= H.End + 1.f) continue;
			const float Unit = 1000.f/(Speed*Hero->Active->FPS()*Hero->Active->Rate);
			E.PlayerBeginMs = (H.Start-Frame)*Unit;
			E.PlayerActiveMs = (H.End+1.f-H.Start)*Unit;
			break;
		}
	}
	E.StartMs = (E.At-Attack.Start)*1000.;
	const FVector Toward = E.bWave ? -Velocity.GetSafeNormal2D() :
		(Attack.Enemy->GetOwner()->GetActorLocation()-GetOwner()->GetActorLocation()).GetSafeNormal2D();
	E.Facing = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Toward.Dot(GetOwner()->GetActorForwardVector()),-1.,1.)));
	const bool bBolt = Hit.Shape==EGhostHitShape::Spell && Hit.Spell==EGhostSpell::Bolt;
	const bool bRed = Hit.Threat==EGhostThreatType::Red;
	const bool bBlue = Hit.Threat==EGhostThreatType::Blue;
	const bool bParryable = E.bWave || FGhostThreat::CanClash(Hit);
	const int32 Last = Edges.FindLastByPredicate([&](const auto& P){
		if (Outcome==EGhostRead::Meet || bGuard)
		{
			// Returning to a held stance is not another timing attempt.
			if (bGuard && !Exchanges.IsEmpty() && Exchanges.Last().At >= P.At) return false;
			return P.Key=="LB" && P.bEligible && P.At>=ResetAt && Now-P.At<.75;
		}
		const bool bKey = P.Key=="E" || P.Key=="SHIFT" || P.Key=="LB";
		if (!bKey || P.At<ResetAt || Now-P.At>.75 || P.At<Attack.Start-.15) return false;
		if (Outcome==EGhostRead::Assist) return P.Key=="E";
		if (Outcome==EGhostRead::Dodge) return P.Key=="SHIFT";
		return true;
	});
	const auto* Press = Last == INDEX_NONE ? nullptr : &Edges[Last];
	if (Press)
	{
		E.Response = Press->Key;
		E.bHasEdge = true;
		E.LeadMs = float((E.At-Press->At)*1000.);
		if (Press->Frame==GFrameCounter && Press->Key=="LB") E.LeadMs = 0.f;
	}
	E.bProjectile = bBolt || E.bWave;
	E.bAcceptLatePress = Outcome==EGhostRead::Hit && !Press && (bParryable || bBolt);
	if (bParryable || bBolt) E.LimitMs = FGhostThreat::InstantSeconds*1000.f;
	if (Outcome==EGhostRead::Miss) E.Reason = TEXT("挥空 · 未发生有效接触");
	else if (bGuard)
	{
		E.Reason = FString::Printf(TEXT("%s · 架势 -%.0f"),Outcome==EGhostRead::Break ?
			TEXT("架势破防") : TEXT("普通格挡"),PostureSpent);
		if (bParryable && E.Facing>60.01f) E.Reason += FString::Printf(TEXT(" · 朝向 %.0f°"),E.Facing);
		else if (bParryable && Press && E.LeadMs > E.LimitMs)
		{
			E.ErrorMs = E.LimitMs-E.LeadMs;
			E.bTimed = true;
			E.Reason += FString::Printf(TEXT(" · 弹反过早 %.0f ms"),-E.ErrorMs);
		}
	}
	else if (Outcome==EGhostRead::Evade) E.Reason = TEXT("普通闪避 · 未触发完美防御");
	else if (Outcome==EGhostRead::Dodge)
	{
		E.LimitMs = DodgeLimit*1000.f/Speed;
		E.LeadMs = ForecastSeconds*1000.f/Speed;
		E.bTimed = true;
		E.Reason = FString::Printf(TEXT("完美闪避 · 预计 %.0f ms 后进入危险帧"),E.LeadMs);
	}
	else if (E.bSuccess)
	{
		E.bTimed = E.bHasEdge;
		E.Reason = Outcome==EGhostRead::Assist ? TEXT("完美换人") : TEXT("完美弹反");
		if (E.bWave) E.Reason = Outcome==EGhostRead::Assist ? TEXT("换人反射") : TEXT("弹反剑气");
		else if (Outcome == EGhostRead::Meet)
		{
			if (Hit.IsFlurryCut()) E.Reason = TEXT("连斩中段弹反");
			if (Hit.IsDecisive()) E.Reason = TEXT("尾刀弹反");
		}
		if (E.bTimed) E.Reason += FString::Printf(TEXT(" · 提前 %.0f ms"),E.LeadMs);
	}
	else if (bRed) E.Reason = TEXT("红光 · 需要完美闪避");
	else if (bBlue && E.Response=="SHIFT") E.Reason = TEXT("蓝光 · 需要格挡或完美换人");
	else if (!bParryable && !bBolt) E.Reason = TEXT("范围攻击 · 无法弹反");
	else if (bBolt && E.Response!="E") E.Reason = TEXT("飞弹 · 需完美换人反射或躲开");
	else if (E.Response=="SHIFT") E.Reason = TEXT("起闪未化解本次接触");
	else if (!Press) E.Reason = TEXT("未检测到新的迎击输入");
	else if (Press->Cooldown>0.f) E.Reason = FString::Printf(TEXT("换人冷却 · 剩余 %.2f 秒"),Press->Cooldown);
	else if (Press->bHeld) E.Reason = TEXT("持续按住 · 缺少新输入");
	else if (!bBolt && E.Facing>60.f+.01f) E.Reason = FString::Printf(TEXT("朝向偏差 %.0f° · 上限 60°"),E.Facing);
	else if (!Press->bEligible) E.Reason = TEXT("当前动作不可迎击");
	else if (Press->bWaiting) E.Reason = TEXT("防御已预按 · 发力段尚未结束");
	else if (E.LeadMs>E.LimitMs)
	{
		E.ErrorMs = E.LimitMs-E.LeadMs;
		E.bTimed = true;
		E.Reason = FString::Printf(TEXT("%s过早 %.0f ms"),E.Response=="E" ? TEXT("换人") : TEXT("格挡"),-E.ErrorMs);
	}
	else E.Reason = TEXT("接触时防御未生效");
	// Melee can stay live after grazing an invulnerable capsule. A subsequent
	// real hit must take precedence without changing combat's own spent set.
	if (Outcome==EGhostRead::Evade && !E.bWave && Hit.Shape!=EGhostHitShape::Spell)
	{
		Attack.PendingEvades.Add(Window,MoveTemp(E));
		return;
	}
	Attack.PendingEvades.Remove(Window);
	Attack.Spent.Add(Window);
	Publish(E);
}

void UGhostCombatRecorder::FinishEvades(FAttack& Attack,bool bForce)
{
	const auto* Enemy = Attack.Enemy.Get();
	for (auto It=Attack.PendingEvades.CreateIterator();It;++It)
	{
		if (!bForce && Enemy && Enemy->Active && Enemy->AttackSerial==Attack.Serial &&
			Enemy->Active->Hits.IsValidIndex(It.Key()) && Enemy->Frame<Enemy->Active->Hits[It.Key()].End+1.f)
			continue;
		Attack.Spent.Add(It.Key());
		Publish(It.Value());
		It.RemoveCurrent();
	}
}

void UGhostCombatRecorder::Publish(const FGhostExchange& E)
{
	if (Exchanges.Num()==10) Exchanges.RemoveAt(0,1,EAllowShrinking::No);
	Exchanges.Add(E);
	OnExchange.Broadcast(E);
}

void UGhostCombatRecorder::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	for (auto& A : Attacks)
	{
		if (!A.PendingEvades.IsEmpty()) FinishEvades(A,false);
		const auto* Enemy = A.Enemy.Get();
		if (!Enemy || !Enemy->Active || Enemy->AttackSerial != A.Serial) continue;
		// Only close a window once the contact tick has run. Projectiles finish on their own sweep.
		for (int32 I=0; I<Enemy->Active->Hits.Num(); ++I)
		{
			const auto& H = Enemy->Active->Hits[I];
			if (H.Shape != EGhostHitShape::Wave && H.Cut != EGhostCutRole::Normal &&
				Enemy->Frame >= H.End + 1.f && !A.Spent.Contains(I))
				Record(A,I,1.f,EGhostRead::Miss,0.f,0.f,0.f);
		}
	}
	const double Cut = GetWorld()->GetAudioTimeSeconds()-20.;
	Edges.RemoveAll([Cut](const auto& P){return P.At<Cut;});
	Attacks.RemoveAll([Cut](const auto& A){return A.Start<Cut || !A.Enemy.IsValid();});
}
