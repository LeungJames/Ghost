#include "Training/GhostTrainingComponent.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostEncoreComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Feedback/GhostCombatTime.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Training/GhostCombatRecorder.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostLabPanel.h"

UGhostTrainingComponent::UGhostTrainingComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostTrainingComponent::BeginPlay()
{
	Super::BeginPlay();
	Hero = Cast<ACharacter>(GetOwner());
	Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
	if (!Hero.IsValid() || !Gym.IsValid() || Gym->IsHorde()) return;
	const FString Map = UGameplayStatics::GetCurrentLevelName(this, true);
	bQuickGym = Map == TEXT("Lvl_CombatGym") || Map == TEXT("Lvl_EclipseGym");
	Gym->OnGymReset.AddUObject(this, &UGhostTrainingComponent::Place);
	if (auto* Recorder = Hero->FindComponentByClass<UGhostCombatRecorder>())
	{
		Recorder->OnExchange.AddUObject(this, &UGhostTrainingComponent::OnExchange);
		Recorder->OnWaveReturn.AddUObject(this, &UGhostTrainingComponent::OnWaveReturn);
	}
}

void UGhostTrainingComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Gym.IsValid()) Gym->OnGymReset.RemoveAll(this);
	if (auto* Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>())
	{
		Recorder->OnExchange.RemoveAll(this);
		Recorder->OnWaveReturn.RemoveAll(this);
	}
	if (IsActive() && GetWorld())
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->SetTrainingSpeed(1.f);
	Super::EndPlay(Reason);
}

FString UGhostTrainingComponent::DrillName(int32 Index)
{
	const auto& Data = GetDefault<UGhostTrainingScenario>()->Drills;
	return Data.IsValidIndex(Index) ? Data[Index].Label : FString();
}

bool UGhostTrainingComponent::StartDrill(int32 Index, bool bDemo)
{
	const auto& Data = Lessons && Lessons->Drills.IsValidIndex(Index) ? Lessons->Drills : GetDefault<UGhostTrainingScenario>()->Drills;
	if (!Data.IsValidIndex(Index) || Index >= int32(EGhostLesson::Count)) return false;
	Options.Drill = Index;
	return Start(Data[Index], EGhostLesson(Index), nullptr, bDemo);
}

bool UGhostTrainingComponent::StartRecent(const FGhostExchange& Event, bool bDemo)
{
	if (Event.Move.IsNone() || !Event.EnemyClass) return false;
	FGhostDefenseDrill Drill;
	Drill.Opponent = Event.EnemyClass;
	Drill.Move = Event.ReplayMove();
	Drill.Gap = Event.Distance;
	Drill.Label = GhostLabUI::Name(Drill.Move);
	const auto& Data = Lessons ? Lessons->Drills : GetDefault<UGhostTrainingScenario>()->Drills;
	const FName CueMove = Event.Move == TEXT("Rival.Quick") ? FName(TEXT("Rival.Delay")) :
		Event.Move == TEXT("Rival.ReturnR") ? FName(TEXT("Rival.ReturnL")) : Event.Move;
	if (const auto* Matched = Data.FindByPredicate([CueMove](const auto& Row){ return Row.Move == CueMove; }))
		Drill.Cue = Matched->Cue;
	if (Event.Move == TEXT("Rival.TailRed")) Drill.Cue = TEXT("先防住前段，红光跳劈落下前完美闪避");
	if (Event.Move == TEXT("Rival.TailBlue")) Drill.Cue = TEXT("先防住前段，蓝光拔斩前松开再按防御");
	// The recorded move includes the exact speed branch. Never roll a new branch here.
	return Start(Drill, EGhostLesson::Count, &Event, bDemo);
}

bool UGhostTrainingComponent::StartFree()
{
	static constexpr float Gaps[] = {150.f, 300.f, 500.f, 800.f, 1000.f};
	FGhostDefenseDrill Free;
	EGhostLesson ID = EGhostLesson::Count;
	if (Options.Mode == 2) Free.Opponent = AGhostRivalCharacter::StaticClass();
	if (Options.Mode == 3)
	{
		const auto& Data = Lessons && Lessons->Drills.IsValidIndex(Options.Drill) ?
			Lessons->Drills : GetDefault<UGhostTrainingScenario>()->Drills;
		if (!Data.IsValidIndex(Options.Drill) || Options.Drill >= int32(EGhostLesson::Count)) return false;
		ID = EGhostLesson(Options.Drill);
		Free = Data[Options.Drill];
	}
	// Fixed attacks started from the sandbox honour custom positioning and health.
	Free.Gap = Gaps[FMath::Clamp(Options.Distance, 0, 4)];
	return Start(Free, ID, nullptr, false, true);
}

UGhostTrainingComponent::FLoadout UGhostTrainingComponent::CaptureLoadout() const
{
	const auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
	const auto* Rack = Hero->FindComponentByClass<UGhostEquipmentComponent>();
	return { Party && Party->IsMage(), Rack ? Rack->SlotIndex() : 0,
		Rack ? Rack->ReserveSlotIndex() : 0 };
}

void UGhostTrainingComponent::ConfigureQuick(bool bResetResistance)
{
	auto* Enemy = Gym->GetEnemy();
	if (!Enemy) return;
	const bool bDummy = Quick.Behavior == EGhostBehavior::Dummy;
	const bool bDefense = Quick.Behavior == EGhostBehavior::Defense;
	auto* Combat = Enemy->Combat.Get();
	if (bDummy || bDefense)
	{
		if (!Combat->IsStunned() && Enemy->GetCharacterMovement()->IsMovingOnGround())
			if (auto* AI = Enemy->GetController()) AI->StopMovement();
		const auto* Move = Combat->MoveSet ? Combat->MoveSet->Find(Combat->CurrentMove()) : nullptr;
		if (!Combat->IsStunned() && (Combat->IsChasingMiss() || (Move && !Move->Hits.IsEmpty())))
			Combat->InterruptMove();
	}
	if (Quick.GuardWeight() == 0.f && Combat->CurrentMove() == TEXT("Rival.Guard"))
		Combat->InterruptMove();
	Enemy->SetPassive(bDummy);
	if (bResetResistance)
	{
		Combat->SetMeleePoiseEnabled(!bDummy || Quick.bRealPoise);
		if (auto* Guard = Enemy->FindComponentByClass<UGhostGuardComponent>()) Guard->Reset();
	}
}

bool UGhostTrainingComponent::ApplyQuick(FGhostQuickTrainingSettings Settings)
{
	if (!bQuickGym || !Gym.IsValid() || !Hero.IsValid() || IsActive() || Gym->bExecuting ||
		!Gym->GetEnemy() || !Gym->AliveCount()) return false;
	Settings.Normalize();
	const bool bReplace = Quick.Partner != Settings.Partner;
	const bool bRestart = bReplace || Quick.Stage != Settings.Stage;
	if (bReplace && !Gym->UseTrainingEnemy(Settings.IsRival() ? AGhostRivalCharacter::StaticClass() : nullptr))
		return false;
	const bool bMode = Quick.Behavior != Settings.Behavior;
	if (!bRestart && (bMode || (Settings.Behavior == EGhostBehavior::Fixed && Quick.Pattern != Settings.Pattern)))
		Gym->GetEnemy()->Combat->RetireFollowUps();
	const bool bDummy = Settings.Behavior == EGhostBehavior::Dummy;
	const bool bResistance = (bMode && (bDummy || Quick.Behavior == EGhostBehavior::Dummy)) ||
		(bDummy && Quick.bRealPoise != Settings.bRealPoise);
	Quick = Settings;
	if (!bDummy) LastActiveBehavior = Quick.Behavior;
	if (!Quick.IsDefault())
		if (auto* Encore = Hero->FindComponentByClass<UGhostEncoreComponent>(); Encore && (Encore->IsRunning() || Encore->IsArmed()))
			Encore->Toggle();
	if (bRestart) ResetQuick();
	else if (bMode || bResistance) ConfigureQuick(bResistance);
	return true;
}

void UGhostTrainingComponent::ResetQuick()
{
	if (!bQuickGym || !Gym.IsValid() || !Hero.IsValid() || IsActive() || Gym->bExecuting) return;
	const auto Loadout = CaptureLoadout();
	Gym->ResetGym();
	ApplyLoadout(Loadout);
}

void UGhostTrainingComponent::ToggleQuickDummy()
{
	auto Next = Quick;
	Next.Behavior = Quick.Behavior == EGhostBehavior::Dummy ? LastActiveBehavior : EGhostBehavior::Dummy;
	ApplyQuick(Next);
}

bool UGhostTrainingComponent::Start(const FGhostDefenseDrill& Drill, EGhostLesson ID,
	const FGhostExchange* Exchange, bool bDemo, bool bFree)
{
	if (!Hero.IsValid() || !Gym.IsValid() || Gym->IsHorde() || Gym->bExecuting) return false;
	// Replacing the partner may retire its exchange record. Capture the snapshot first.
	const FLoadout Current = CaptureLoadout();
	const FLoadout Next = Exchange ?
		FLoadout{ Exchange->bMage, Exchange->WeaponIndex, Exchange->ReserveIndex } : Current;
	const int32 Hit = Exchange ? Exchange->Window : INDEX_NONE;
	const FName Selected = Exchange ? Exchange->Move : NAME_None;
	const float Facing = Exchange ? Exchange->Angle : (bFree ? FMath::Clamp(Options.Angle,0,2)*90.f : 0.f);
	const bool bPassive = IsActive() ? bRestorePassive : Gym->IsPassive();
	if (!Gym->UseTrainingEnemy(Drill.Opponent)) return false;
	if (!IsActive()) OriginalLoadout = Current;
	if (Fighter.IsValid())
		if (auto* Guard = Fighter->FindComponentByClass<UGhostGuardComponent>()) Guard->OnBlocked.RemoveAll(this);
	Fighter = Gym->GetEnemy();
	Applied = Options;
	Phase = Drill.Move.IsNone() ? EStage::Free : EStage::Ready;
	bRestorePassive = bPassive;
	if (!Fighter.IsValid() || !Fighter->Combat->MoveSet ||
		(!Drill.Move.IsNone() && !Fighter->Combat->MoveSet->Find(Drill.Move)))
	{
		Stop();
		return false;
	}
	Setup = Drill;
	RecordedMove = Selected;
	Lesson = ID;
	Window = Hit;
	Angle = Facing;
	PracticeLoadout = Next;
	bShowing = bDemo;
	if (IsDrilling())
	{
		Applied.Mode = 3;
		if (!bFree) Applied.Health = 1;
		if (auto* Guard = Fighter->FindComponentByClass<UGhostGuardComponent>())
			Guard->OnBlocked.AddUObject(this, &UGhostTrainingComponent::OnBlocked);
	}
	Consecutive = 0;
	Results.Reset();
	SetComponentTickEnabled(true);
	return Retry();
}

void UGhostTrainingComponent::Stop()
{
	if (!IsActive()) return;
	Phase = EStage::Inactive;
	bShowing = false;
	Applied = {};
	CurrentAttack = NAME_None;
	RecordedMove = NAME_None;
	SetComponentTickEnabled(false);
	if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->SetTrainingSpeed(1.f);
	if (Fighter.IsValid())
		if (auto* Guard = Fighter->FindComponentByClass<UGhostGuardComponent>()) Guard->OnBlocked.RemoveAll(this);
	Fighter.Reset();
	if (!Gym.IsValid()) return;
	Gym->UseTrainingEnemy(bQuickGym && Quick.IsRival() ? AGhostRivalCharacter::StaticClass() : nullptr);
	if (auto* Original = Gym->GetEnemy()) Original->Combat->SetMeleePoiseEnabled(true);
	Gym->ResetGym();
	ApplyLoadout(OriginalLoadout);
	if (auto* Original = Gym->GetEnemy()) Original->SetPassive(bRestorePassive);
}

bool UGhostTrainingComponent::Retry()
{
	if (!IsActive() || !Gym.IsValid() || !Hero.IsValid() || !Fighter.IsValid()) return false;
	Gym->ResetGym();
	return true;
}

void UGhostTrainingComponent::ApplyLoadout(const FLoadout& Loadout)
{
	if (!Hero.IsValid()) return;
	if (auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>(); Party && Party->IsMage() != Loadout.bMage)
		Party->SetFighter(Loadout.bMage);
	if (auto* Rack = Hero->FindComponentByClass<UGhostEquipmentComponent>())
		Rack->RestoreSelection(Loadout.Active,Loadout.Reserve);
}

void UGhostTrainingComponent::Place()
{
	if (!IsActive() && bQuickGym && !Quick.IsDefault()) ConfigureQuick(true);
	if (!IsActive() || !Fighter.IsValid() || !Hero.IsValid()) return;
	auto* Enemy = Fighter.Get();
	auto* Player = Hero.Get();
	const float Speed = bShowing ? FMath::Min(Applied.Speed + 1, 2)*.25f : (Applied.Speed + 1)*.25f;
	if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>())
		Time->SetTrainingSpeed(FMath::Clamp(Speed, .25f, 1.f));
	Enemy->Combat->SetMeleePoiseEnabled(!IsDrilling() && Applied.Mode == 0);
	Enemy->SetPassive(Applied.Mode != 0);
	ApplyLoadout(PracticeLoadout);
	// Rebase near a clear patch at the arena center. Preserve relative orientation,
	// but never place a recorded near-wall exchange inside a barrier or the other capsule.
	const float Clearance = Player->GetSimpleCollisionRadius() + Enemy->GetSimpleCollisionRadius() + 2.f;
	Setup.Gap = FMath::Clamp(Setup.Gap, Clearance, Gym->GetHalfExtent()*1.5f);
	const FVector Start(-.5f*Setup.Gap,0,Player->GetSimpleCollisionHalfHeight()+2.f);
	const FVector End(.5f*Setup.Gap,0,Enemy->GetSimpleCollisionHalfHeight()+2.f);
	Player->SetActorLocationAndRotation(Start,FRotator(0,Angle,0),false,nullptr,ETeleportType::TeleportPhysics);
	Enemy->SetActorLocationAndRotation(End,FRotator(0,180,0),false,nullptr,ETeleportType::TeleportPhysics);
	if (auto* Controller = Player->GetController())
		Controller->SetControlRotation(FRotator(-10,Setup.Gap >= 500.f ? -15.f : -28.f,0));
	Life[0] = {Player->FindComponentByClass<UGhostHealthComponent>()};
	Life[1] = {Enemy->Health.Get()};
	for (auto& Pool : Life)
		if (Pool.Life) Pool.Last = Pool.Life->Health;
	Outcome.Reset();
	Sequence = {};
	bSweepDefended = bBlocked = false;
	ResultAt = -1.;
	const double Now = GetWorld()->GetTimeSeconds();
	Until = Now;
	CurrentAttack = Setup.Move;
	if (!IsDrilling()) return;
	Phase = EStage::Ready;
	const int32 Variant = Applied.Hint == 3 ? 3 : Applied.Variation;
	if (Lesson == EGhostLesson::Timing)
	{
		const bool bQuick = Variant == 0 || (Variant >= 2 && FMath::RandBool());
		CurrentAttack = bQuick ? TEXT("Rival.Quick") : TEXT("Rival.Delay");
	}
	if (IsSequence())
	{
		if (GhostQuick::SupportsTailVariant(Setup.Move) &&
			(Variant == 1 || (Variant >= 2 && FMath::RandBool())))
			CurrentAttack = FName(*(Setup.Move.ToString() + TEXT("Slow")));
		const auto* Set = Enemy->Combat->MoveSet.Get();
		if (const auto* StartMove = Set->Find(CurrentAttack)) Sequence.Expected = StartMove->Hits.Num();
		if (Lesson == EGhostLesson::WaveRush)
			if (const auto* Rush = Set->Find(TEXT("Rival.TempestRush"))) Sequence.Expected += Rush->Hits.Num();
	}
	Until += .8 + (Variant == 3 ? FMath::FRandRange(.05f,.85f) : 0.f);
}

void UGhostTrainingComponent::FRestore::Update(double Now)
{
	if (!IsValid(Life) || Life->IsDead()) return;
	if (Life->Health < Last) ReadyAt = Now + 1.5;
	if (Life->Health < Life->MaxHealth && Now >= ReadyAt) Life->ResetHealth();
	Last = Life->Health;
}

bool UGhostTrainingComponent::Launch(FName Move)
{
	AGhostEnemyCharacter& Enemy = *Fighter;
	if (Enemy.Combat->IsStunned() || Enemy.Combat->IsFrozen() || !Enemy.GetCharacterMovement()->IsMovingOnGround())
		return false;
	if (!Enemy.Combat->TryStartMove(Move)) return false;
	Enemy.AttackStarted(Move);
	return true;
}

void UGhostTrainingComponent::OnBlocked(bool bLeft)
{
	if (Phase != EStage::Guard || bBlocked) return;
	bBlocked = true;
	CurrentAttack = bLeft ? TEXT("Rival.ReturnL") : TEXT("Rival.ReturnR");
	Until = GetWorld()->GetTimeSeconds() + .2;
}

void UGhostTrainingComponent::Review(const FString& Reason, const FAttempt* Attempt)
{
	Outcome = Reason;
	const bool bSuccess = Attempt && Attempt->bSuccess;
	if (!bShowing && Attempt)
	{
		if (Results.Num() >= 10) Results.RemoveAt(0);
		Results.Add(*Attempt);
		Consecutive = bSuccess ? Consecutive + 1 : 0;
	}
	Phase = bSuccess && !bShowing ? EStage::Respond : EStage::Review;
	RestingAt = GetWorld()->GetTimeSeconds() + .8;
	Until = GetWorld()->GetTimeSeconds() + (Phase == EStage::Respond ? 3. : 1.2);
}

void UGhostTrainingComponent::OnExchange(const FGhostExchange& Event)
{
	if (Phase != EStage::Attacking || !MatchesAttack(Event.Move)) return;
	// A recorded tail is graded at its actual local window, never on the
	// matching index of the opening flurry or an outbound wave.
	if (!RecordedMove.IsNone() && (Event.Move != RecordedMove || Event.ReplayMove() != CurrentAttack)) return;
	if (IsSequence())
	{
		OnSequenceCut(Event);
		return;
	}
	if (Event.Result == EGhostRead::Miss) return;
	if (Window != INDEX_NONE && Event.Window != Window)
	{
		// A later window of a multi-cut move can only be practised after its lead-in.
		if (!Event.bSuccess && Event.Window < Window && Event.Result != EGhostRead::Block &&
			Event.Result != EGhostRead::Evade)
			Review(TEXT("先通过前一段，再练指定命中段"),nullptr);
		return;
	}
	if (Lesson == EGhostLesson::Sweep && Event.Window == 0 && Event.bSuccess)
	{
		bSweepDefended = true;
		return;
	}
	FAttempt Attempt{ Event.bSuccess, Event.bTimed, Event.ErrorMs };
	FString Reason = Event.Reason;
	if (Lesson == EGhostLesson::Clash && Event.bSuccess && Event.Result != EGhostRead::Meet)
	{
		Attempt.bSuccess = false;
		Reason = TEXT("本轮练习弹反，请在接触前按右 Shift / LB");
	}
	if (Lesson == EGhostLesson::Reflect && Event.Result != EGhostRead::Assist && Event.bSuccess)
	{
		Attempt.bSuccess = false;
		Reason = TEXT("本轮目标是反射，请在弹体命中前换人");
	}
	if (Lesson == EGhostLesson::Sweep && !bSweepDefended && Event.Window > 0 && Event.bSuccess)
	{
		Attempt.bSuccess = false;
		Reason = TEXT("砸地应对成功，横扫未完成");
	}
	if (Event.Result == EGhostRead::Hit) ResultAt = Event.At;
	Review(Reason, &Attempt);
}

void UGhostTrainingComponent::ObserveAttack()
{
	// A projectile may still be travelling after its cast montage has finished.
	const double Now = GetWorld()->GetTimeSeconds();
	if (MatchesAttack(Fighter->Combat->CurrentMove())) { LastActiveAt = Now; return; }
	for (TActorIterator<AGhostCombatProjectile> It(GetWorld()); It; ++It)
	{
		const bool bReturning = It->IsSwordWave() && It->GetOwner() == Hero.Get() && Sequence.Returned < Sequence.Reflected;
		if (bReturning || (It->GetOwner() == Fighter.Get() && It->IsEnemyBoltInFlight())) { LastActiveAt = Now; return; }
	}
	// Let the contact subsystem consume the final sample before recording a miss.
	if (Now < LastActiveAt + .1) return;
	if (IsSequence() && Sequence.Seen > 0)
	{
		Sequence.Result.bSuccess = false;
		Review(Sequence.Failure.IsEmpty() ? TEXT("连续攻势被中断，未完成整组练习") : Sequence.Failure, &Sequence.Result);
	}
	else if (bSweepDefended)
	{
		const FAttempt Attempt{ false, false, 0.f };
		Review(TEXT("已拆横扫，砸地未接触"), &Attempt);
	}
	else Review(TEXT("未发生有效接触，本次不计成绩"),nullptr);
}

void UGhostTrainingComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (!IsActive()) return;
	if (!Fighter.IsValid() || !Hero.IsValid() || !Gym.IsValid()) { Stop(); return; }
	if (Gym->bExecuting || UGhostExecutionComponent::Occupied(Hero.Get())) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (Applied.Health == 2)
		for (auto& Pool : Life) Pool.Update(Now);
	switch (Phase)
	{
	case EStage::Free:
		if (Applied.Mode == 2 && !Fighter->Combat->IsBusy() && !Fighter->GetCharacterMovement()->IsFalling())
			Launch(TEXT("Rival.Guard"));
		return;

	case EStage::Ready:
		if (Now < Until) return;
		if (Lesson == EGhostLesson::Riposte)
		{
			if (!Launch(TEXT("Rival.Guard"))) { Review(TEXT("起手被打断"), nullptr); return; }
			Phase = EStage::Guard;
			// Permit the unprompted return for observation, even if no cut was offered.
			Until = Now + 1.18;
			return;
		}
		[[fallthrough]];
	case EStage::Guard:
		if (Now < Until) return;
		if ((Phase == EStage::Guard && Fighter->Combat->CurrentMove() != TEXT("Rival.Guard") && !bBlocked)
			|| !Launch(CurrentAttack))
		{
			Review(TEXT("起手被打断"), nullptr);
			return;
		}
		Phase = EStage::Attacking;
		LastActiveAt = Now;
		break;

	case EStage::Attacking:
		ObserveAttack();
		break;

	case EStage::Respond:
		if (Applied.bFullCombo)
		{
			const auto* Combat = Hero->FindComponentByClass<UGhostCombatComponent>();
			if (Fighter->Combat->IsBusy() || (Combat && Combat->IsBusy()) ||
				Fighter->GetCharacterMovement()->IsFalling() || Hero->GetCharacterMovement()->IsFalling())
				RestingAt = Now + .65;
			if (Now < RestingAt) return;
		}
		else if (Now < Until) return;
		Phase = EStage::Review;
		Until = Now + 1.2;
		break;

	case EStage::Review:
		// A late input can explain the last hit. It must never alter its outcome.
		if (ResultAt >= 0.)
		{
			if (const auto* Recorder = Hero->FindComponentByClass<UGhostCombatRecorder>())
				for (const auto& Exchange : Recorder->Recent())
					if (Exchange.At == ResultAt && Exchange.Move == (RecordedMove.IsNone() ? CurrentAttack : RecordedMove) && Exchange.bTimed)
					{
						Outcome = Exchange.Reason;
						if (!bShowing && Results.Num())
						{
							Results.Last().bTimed = true;
							Results.Last().Error = Exchange.ErrorMs;
						}
						ResultAt = -1.;
						break;
					}
		}
		if (Now >= Until)
		{
			// A demonstration is a single ungraded pass followed by normal-speed practice.
			if (bShowing)
			{
				bShowing = false;
				Applied.Speed = 3;
			}
			Retry();
		}
		break;

	default:
		break;
	}
}
