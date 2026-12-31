#if WITH_DEV_AUTOMATION_TESTS

#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

namespace GhostPressureTests
{
class FScenario final : public IAutomationLatentCommand
{
public:
	FScenario(FAutomationTestBase& InTest,bool bAI) : Test(InTest), bCombo(bAI) {}

	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Player = PC ? PC->GetPawn() : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* Guard = Player ? Player->FindComponentByClass<UGhostGuardComponent>() : nullptr;
		auto* HP = Player ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		auto* Meter = Enemy ? Enemy->FindComponentByClass<UGhostPoiseComponent>() : nullptr;
		if (!Gym || !Enemy || !Hero || !Guard || !HP || !Meter || !Enemy->Combat->MoveSet)
		{
			Test.AddError(TEXT("Expected ordinary melee fighter and player in Lvl_CombatGym"));
			return true;
		}
		auto* Fighter = Enemy->Combat.Get();
		const double Now = World->GetTimeSeconds();
		auto Finish = [&]()
		{
			Hero->ReleaseGuard();
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			return true;
		};
		if (bStarted && Now-Start > 9.)
		{
			Test.AddError(FString::Printf(TEXT("Pressure timeout. %s / %s"), *Fighter->DebugString(),*Hero->DebugString()));
			return Finish();
		}
		if (!bStarted)
		{
			bStarted = true;
			bPassive = Enemy->IsPassive();
			Enemy->SetPassive(true);
			Gym->ResetGym();
			Fighter->SetMeleePoiseEnabled(true);
			Start = Now;
			Enemy->SetActorLocationAndRotation(Player->GetActorLocation()+FVector(108,0,-6),FRotator(0,180,0),
				false,nullptr,ETeleportType::TeleportPhysics);
			if (bCombo)
			{
				Hero->SubmitGuard();
				Enemy->SetPassive(false);
				return false;
			}
			auto* Fist = LoadObject<UGhostMoveSetDataAsset>(nullptr,TEXT("/Game/Combat/Data/DA_GauntletMoveSet.DA_GauntletMoveSet"));
			if (!Fist) { Test.AddError(TEXT("Missing fist moves")); return Finish(); }
			FGhostHitWindow Tap;
			Tap.Damage = 1.f;
			Tap.PoiseDamage = 1.f;
			Tap.HitStop = 0.f;
			Fighter->ReceiveHit(Player,Tap);
			Test.TestTrue(TEXT("The first neutral tap causes a short reaction"),Fighter->IsStunned());
			Fighter->InterruptMove();
			Tap.LaunchSpeed = 800.f;
			Fighter->ReceiveHit(Player,Tap);
			Test.TestTrue(TEXT("Repeated opening taps cannot juggle before a break"),
				Fighter->CurrentMove().IsNone() && !Enemy->GetCharacterMovement()->IsFalling());
			// Use the shipped hit windows (including per-move poise overrides).
			auto FourLights = [&](const UGhostMoveSetDataAsset* Set,TArray<FName> Names)
			{
				Fighter->ResetCombat();
				Enemy->Health->ResetHealth();
				Test.TestTrue(TEXT("Armored punch starts"), Fighter->TryStartMove(TEXT("Enemy.Punch")));
				for (int32 I=0; I<Names.Num(); ++I)
				{
					const auto* Move = Set->Find(Names[I]);
					if (!Move || Move->Hits.IsEmpty()) { Test.AddError(Names[I].ToString()); return; }
					Test.TestTrue(TEXT("Strike resolves"),Fighter->ReceiveHit(Player,Move->Hits[0]));
					Test.TestEqual(TEXT("Only the fourth light breaks"),Fighter->IsMeleeBroken(),I==3);
					if (I<3) Test.TestEqual(TEXT("Attack is not interrupted"),Fighter->CurrentMove(),FName(TEXT("Enemy.Punch")));
				}
				Test.TestTrue(TEXT("Break has a real reaction"), Fighter->CurrentMove()==TEXT("Enemy.PoiseBreak"));
				Test.TestTrue(TEXT("Initial opening"),FMath::IsNearlyEqual(Fighter->PressureLeft(),1.5f,.01f));
				Test.TestFalse(TEXT("No launch on the breaking hit"), Enemy->GetCharacterMovement()->IsFalling());
			};
			FourLights(Hero->MoveSet, {TEXT("Katana.Ground.Light01"),TEXT("Katana.Ground.Light02"),
				TEXT("Katana.Ground.Light03"),TEXT("Katana.Ground.Light04")});
			FourLights(Fist,{TEXT("Fist.JabL"),TEXT("Fist.JabR"),TEXT("Fist.Hook"),TEXT("Fist.Spin")});
			return false;
		}
		if (bCombo)
		{
			const auto Move = Fighter->CurrentMove();
			if (Move != Last && !Move.IsNone())
			{
				Last = Move;
				++Count;
				if (Move==TEXT("Enemy.FinishSlow") || Move==TEXT("Enemy.FinishFast")) ++Finishes;
				Test.AddInfo(FString::Printf(TEXT("Segment %d %s at %.3f, posture %.1f, range %.1f"),
					Count,*Move.ToString(),Now-Start,Guard->GetPosture(),Enemy->GetDistanceTo(Player)));
			}
			if (!Count || !Move.IsNone()) return false;
			Test.TestEqual(TEXT("Two guarded jabs and a finisher"),Count,3);
			Test.TestEqual(TEXT("Exactly one finisher"),Finishes,1);
			Test.TestEqual(TEXT("Repeated blocks select delayed finish"),Last,FName(TEXT("Enemy.FinishSlow")));
			Test.TestTrue(TEXT("No chip damage on held melee guard"),HP->Health==HP->MaxHealth);
			Test.TestTrue(TEXT("15 + 15 + 38 posture spent"),FMath::IsNearlyEqual(Guard->GetPosture(),32.f,.1f));
			return Finish();
		}
		const double Elapsed = Now-Start;
		if (Elapsed < 5.)
		{
			if (Elapsed < NextHit) return false;
			const float Before = Fighter->PressureLeft();
			FGhostHitWindow Tap;
			Tap.Damage = 1.f;
			Tap.Stun = .05f;
			Tap.HitStop = 0.f;
			Fighter->ReceiveHit(Player,Tap);
			const float Expected = FMath::Min(float(5.-Elapsed),FMath::Max(.9f,Before));
			Test.TestTrue(TEXT("Exact refresh floor and cap"), FMath::IsNearlyEqual(Expected,Fighter->PressureLeft(),.002f));
			NextHit += .5;
			return false;
		}
		Test.TestFalse(TEXT("The opening expires at five game seconds"), Fighter->IsMeleeBroken());
		if (!bCheckedLimit)
		{
			bCheckedLimit = true;
			FGhostHitWindow Late;
			Late.LaunchSpeed = 800.f;
			Late.Damage = 1.f;
			Late.PoiseDamage = 1.f;
			const float Before = Enemy->Health->Health;
			Fighter->ReceiveHit(Player,Late);
			Test.TestEqual(TEXT("The late hit still deals damage"),Enemy->Health->Health,Before-1.f);
			Test.TestTrue(TEXT("A late launcher cannot reopen the juggle"),
				!Fighter->IsMeleeBroken() && !Enemy->GetCharacterMovement()->IsFalling());
		}
		if (Fighter->IsBusy() || Meter->IsRecovering()) return false;
		Test.TestEqual(TEXT("Full poise after recovery"),Fighter->EnemyPoiseRatio(),1.f);
		FGhostHitWindow Lethal;
		Lethal.Damage = Enemy->Health->Health;
		Lethal.PoiseDamage = Meter->Maximum;
		Fighter->ReceiveHit(Player,Lethal);
		Test.TestTrue(TEXT("Lethal hit takes priority"),Enemy->Health->IsDead() && !Fighter->IsMeleeBroken());
		Test.TestTrue(TEXT("A direct hit without a contact still disperses the enemy"),
			Enemy->IsHidden() && !Enemy->GetActorEnableCollision());
		return Finish();
	}
private:
	FAutomationTestBase& Test;
	bool bCombo, bPassive = false, bStarted = false, bCheckedLimit = false;
	double Start = 0., NextHit = .2;
	int32 Count = 0, Finishes = 0;
	FName Last;
};

/** Exercise the real authored timing, including contact at minimum melee range. */
class FLiveDefense final : public IAutomationLatentCommand
{
public:
	explicit FLiveDefense(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Player = PC ? PC->GetPawn() : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* Guard = Player ? Player->FindComponentByClass<UGhostGuardComponent>() : nullptr;
		auto* HP = Player ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		if (!Hero || !Enemy || !Guard || !HP || !Enemy->Combat->MoveSet)
		{
			Test.AddError(TEXT("Expected the gym and a loaded sparring partner"));
			return true;
		}
		auto* Foe = Enemy->Combat.Get();
		const double Now = World->GetTimeSeconds();
		if (Start < 0.)
		{
			if (Trial == 0) bPassive = Enemy->IsPassive();
			Enemy->SetPassive(true);
			Gym->ResetGym();
			Foe->SetMeleePoiseEnabled(true);
			const double Range = Trial == 0 ? 82. : Trial == 3 ? 130. : Trial == 4 ? 154. : 108.;
			Enemy->SetActorLocationAndRotation(Player->GetActorLocation()+FVector(Range,0,-6),
				FRotator(0,180,0),false,nullptr,ETeleportType::TeleportPhysics);
			Start = Now;
			bPressed = false;
			if (Trial == 0 || Trial >= 3) Test.TestTrue(TEXT("Play a natural fast finisher"), Foe->TryStartMove(TEXT("Enemy.FinishFast")));
			else
			{
				if (Trial == 1) Hero->SubmitGuard();
				Enemy->SetPassive(false);
			}
			return false;
		}
		const auto* Move = Foe->MoveSet->Find(Foe->CurrentMove());
		if (Now - Start > 4.)
		{
			Test.AddError(FString::Printf(TEXT("Defense case %d timed out, posture %.1f, distance %.1f. %s"),
				Trial,Guard->GetPosture(),Enemy->GetDistanceTo(Player),*Foe->DebugString()));
		}
		else if (Trial == 2)
		{
			if (!bPressed && HP->Health < HP->MaxHealth && !Hero->IsBusy())
			{
				Hero->SubmitGuard();
				bPressed = Guard->IsHolding();
			}
			if (!bPressed || !Move || Move->ID!=TEXT("Enemy.Fast2") || Foe->LastMeleeOutcome()==EGhostMeleeOutcome::None)
				return false;
			Test.TestTrue(TEXT("The second jab can be defended after taking the first"),
				HP->Health == HP->MaxHealth-7.f && (Foe->LastMeleeOutcome()==EGhostMeleeOutcome::Block ||
					Foe->LastMeleeOutcome()==EGhostMeleeOutcome::Parry));
		}
		else if (!Foe->IsMeleeBroken())
		{
			if (!bPressed && Move && !Move->Hits.IsEmpty() && Move->Hits[0].bMeleeFinisher &&
				(Move->Hits[0].Start-Foe->GetFrame())/(Move->Rate*Move->FPS()) < .068f)
			{
				if (Trial==1) Test.TestEqual(TEXT("Two jabs were blocked"),Guard->GetPosture(),70.f);
				Test.AddInfo(FString::Printf(TEXT("Live parry %s, range %.1f, frame %.1f"),
					*Move->ID.ToString(),Enemy->GetDistanceTo(Player),Foe->GetFrame()));
				Hero->ReleaseGuard();
				Hero->SubmitGuard();
				bPressed = true;
			}
			return false;
		}
		else
		{
			Test.TestTrue(TEXT("The live finisher is parried without damage"),
				bPressed && Hero->CanCounter() && HP->Health == HP->MaxHealth);
			Test.TestEqual(TEXT("The finisher costs no posture on parry"),Guard->GetPosture(),Trial==1 ? 70.f : 100.f);
		}
		Hero->ReleaseGuard();
		Gym->ResetGym();
		Start = -1.;
		if (++Trial < 5) return false;
		Enemy->SetPassive(bPassive);
		return true;
	}
private:
	FAutomationTestBase& Test;
	double Start = -1.;
	int32 Trial = 0;
	bool bPressed = false, bPassive = false;
};

class FSpecialOpponent final : public IAutomationLatentCommand
{
public:
	FSpecialOpponent(FAutomationTestBase& InTest,bool bIsBoss) : Test(InTest), bBoss(bIsBoss) {}
	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		if (!Enemy || !Enemy->Combat)
		{
			Test.AddError(TEXT("Expected the arena's special opponent"));
			return true;
		}
		auto* Combat = Enemy->Combat.Get();
		Combat->SetMeleePoiseEnabled(true);
		Test.TestFalse(TEXT("Ordinary melee rules cannot override a special opponent"),Combat->UsesMeleePoise());
		if (bBoss)
		{
			auto* Boss = Cast<AGhostBossCharacter>(Enemy);
			if (!Boss || !Boss->Poise) { Test.AddError(TEXT("Missing boss poise")); return true; }
			Test.TestTrue(TEXT("Boss armor remains active"),Combat->HasAttackArmor() && Combat->ResistsControl());
			FGhostHitWindow Hit;
			Hit.PoiseDamage = Boss->Poise->Maximum;
			Combat->ReceiveHit(nullptr,Hit);
			Test.TestTrue(TEXT("Boss still breaks into its own reaction"),
				Boss->Poise->IsBroken() && Combat->CurrentMove() == Boss->Poise->BreakMove);
			const float Left = Boss->Poise->TimeLeft();
			Combat->ReceiveHit(nullptr,Hit);
			Test.TestEqual(TEXT("Boss duration remains fixed"),Boss->Poise->TimeLeft(),Left);
			Test.TestFalse(TEXT("No ordinary follow-up on boss"),Combat->IsMeleeBroken());
		}
		else
		{
			auto* Rival = Cast<AGhostRivalCharacter>(Enemy);
			Test.TestTrue(TEXT("Duelist retains only its own guard system"),
				Rival && Rival->Guard && !Rival->FindComponentByClass<UGhostPoiseComponent>());
		}
		Gym->ResetGym();
		return true;
	}
private:
	FAutomationTestBase& Test;
	bool bBoss;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostPressureTimerTest, "Ghost.Combat.Poise.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FGhostPressureTimerTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostPressureTests::FScenario(*this,false));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostEnemyComboTest, "Ghost.Combat.EnemyCombo.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FGhostEnemyComboTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostPressureTests::FScenario(*this,true));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostMeleeDefenseTest, "Ghost.Combat.EnemyCombo.LiveDefense",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FGhostMeleeDefenseTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostPressureTests::FLiveDefense(*this));
	return true;
}
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FGhostPressureSpecialTest, "Ghost.Combat.Poise.Compatibility",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
void FGhostPressureSpecialTest::GetTests(TArray<FString>& Names,TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("Lvl_EclipseBoss"), TEXT("Lvl_EclipseRival")})
	{
		Names.Add(Name);
		Commands.Add(FString(TEXT("/Game/Combat/Maps/"))+Name);
	}
}
bool FGhostPressureSpecialTest::RunTest(const FString& Map)
{
	if (!AutomationOpenMap(Map)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostPressureTests::FSpecialOpponent(*this,Map.EndsWith(TEXT("Boss"))));
	return true;
}
#endif
