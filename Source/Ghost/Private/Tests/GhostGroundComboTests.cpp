#if WITH_DEV_AUTOMATION_TESTS

#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

namespace GhostGroundTests
{
using C = EGhostCommand;
using T = EGhostTechnique;
static const FName Openers[] = { TEXT("Katana.Ground.Light01"), TEXT("Fist.JabL"), TEXT("Axe.Light1") };
static UGhostMoveSetDataAsset* Equip(UGhostCombatComponent& Hero, int32 Index)
{
	for (int32 I = 0; I < 12; ++I)
	{
		auto* Set = Hero.SelectedSet();
		if (Set && Set->GroundLight == Openers[Index]) return Set;
		Hero.SelectWeaponSilently();
	}
	return nullptr;
}
static const FGhostBranch* Branch(const FGhostMoveDefinition& Move, C Input, T Technique)
{
	return Move.Branches.FindByPredicate([=](const FGhostBranch& B) { return B.Command == Input && B.Technique == Technique; });
}
}

// Drive the actual command and montage-start paths at exact source-frame boundaries.
// Contact is controlled here so both outcomes can be checked on every route without AI or geometry.
class FGhostComboRouteFixture final : public IAutomationLatentCommand
{
	FAutomationTestBase& Test;
	int32 Index = 0;
	bool bPassive = false;

public:
	explicit FGhostComboRouteFixture(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual bool Update() override
	{
		using namespace GhostGroundTests;
		auto* W = AutomationCommon::GetAnyGameWorld();
		auto* Gym = W ? W->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = W ? W->GetFirstPlayerController() : nullptr;
		auto* Hero = PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		if (!Hero || !Enemy) { Test.AddError(TEXT("Missing combo gym")); return true; }
		if (Index == 0)
		{
			bPassive = Enemy->IsPassive();
			Gym->ResetGym();
			Enemy->SetPassive(true);
		}
		auto Done = [&]()
		{
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			return true;
		};
		Hero->InterruptMove();
		Hero->ReleaseHeavy();
		Enemy->SetActorLocation(Hero->Character->GetActorLocation()+FVector(108,0,-6), false, nullptr, ETeleportType::TeleportPhysics);
		// First 108 cases cover all six beats, then 36 cases cover every ordered grip pair on beat two.
		const bool bCross = Index >= 108;
		const int32 Src = bCross ? (Index-108)/12 : Index/36;
		const int32 Dst = bCross ? (Src + 1 + (Index/6)%2)%3 : Src;
		const int32 Beat = bCross ? 2 : 1 + (Index/6)%6;
		const C Input = Index%3 == 1 ? C::Heavy : C::Light;
		const T Technique = Index%3 == 2 ? T::Pause : T::Normal;
		const bool bHit = (Index/3)%2 != 0;
		auto* Source = Equip(*Hero, Src);
		auto* Move = Source ? Source->LightAt(Beat) : nullptr;
		const auto* Edge = Move ? Branch(*Move,Input,Technique) : nullptr;
		if (!Edge || !Hero->StartMove(Source,Move->ID)) { Test.AddError(TEXT("Missing playable combo edge")); return Done(); }
		auto* Destination = Equip(*Hero,Dst);
		const auto* TargetMove = Destination ? Destination->LightAt(Beat) : nullptr;
		const auto* TargetEdge = TargetMove ? Branch(*TargetMove,Input,Technique) : nullptr;
		if (!TargetEdge) { Test.AddError(TEXT("Missing destination branch")); return Done(); }
		Hero->Frame = float(Edge->Start);
		Hero->bConfirmed = bHit;
		const uint32 Before = Hero->AttackSerial;
		Hero->SubmitCommand(Input);
		if (Hero->CurrentMove() != TargetEdge->Next || Hero->AttackSerial != Before+1)
			Test.AddError(FString::Printf(TEXT("Case %d, %s to %s hit=%d expected %s got %s"),
				Index, *Move->ID.ToString(),*Destination->GetName(),bHit,*TargetEdge->Next.ToString(),*Hero->CurrentMove().ToString()));
		if (++Index < 144) return false;

		for (int32 Grip=0; Grip<3; ++Grip)
		{
			Source = Equip(*Hero, Grip);
			for (C Key : {C::Light, C::Heavy})
			{
				const auto* Skill = Source->FindSkill(T::ForwardForward,C::Light,false);
				if (!Skill || !Hero->StartMove(Source,Skill->Move)) { Test.AddError(TEXT("Cannot start rush")); return Done(); }
				Hero->Frame = float(Hero->Active->LinkFrom);
				Equip(*Hero,(Grip+1)%3);
				Hero->SubmitCommand(Key);
				Test.TestEqual(TEXT("A whiffed rush cannot branch through a weapon swap"), Hero->CurrentMove(), Skill->Move);
				Hero->InterruptMove();
				Hero->ReleaseHeavy();
			}
		}
		Source = Equip(*Hero,0);
		Hero->StartMove(Source,Source->LightAt(2)->ID);
		Hero->FinishMove(false);
		auto* Fist = Equip(*Hero,1);
		Hero->SubmitCommand(C::Light);
		Test.TestEqual(TEXT("Short rest retains the next beat"), Hero->CurrentMove(), Fist->LightAt(3)->ID);
		Hero->Frame = float(Hero->Active->DodgeFrom);
		Hero->SubmitCommand(C::Dodge);
		Test.TestTrue(TEXT("Dodge cancels the swing"),Hero->Active && Hero->Active->Action == EGhostAction::Dodge);
		Hero->FinishMove(false);
		Hero->SubmitCommand(C::Light);
		Test.TestEqual(TEXT("After dodge resume fourth"),Hero->CurrentMove(),Fist->LightAt(4)->ID);
		Hero->FinishMove(false);
		Hero->ResumeUntil = W->GetTimeSeconds()-.1;
		Hero->SubmitCommand(C::Light);
		Test.TestEqual(TEXT("Expired progress resets"),Hero->CurrentMove(),Fist->GroundLight);
		return Done();
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostComboRouteTest,"Ghost.Combat.Combo.Routes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostComboRouteTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FGhostComboRouteFixture(*this));
	return true;
}

namespace GhostGroundTests
{
// No frame injection: real movement, buffered input, montage, contact and recovery.
class FPlayedChain final : public IAutomationLatentCommand
{
	FAutomationTestBase& Test;
	int32 Grip = -3, Count = 0;
	bool bStarted = false, bPassive = false, bPoise = false, bTapped = false, bContact = false;
	float MaxHP = 0, BeforeHP = 0;
	double Start = 0., FirstAxeContact = 0.;
	FName Last;
public:
	explicit FPlayedChain(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual bool Update() override
	{
		auto* W = AutomationCommon::GetAnyGameWorld();
		auto* Gym = W ? W->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = W ? W->GetFirstPlayerController() : nullptr;
		auto* Hero = PC && PC->GetPawn() ? PC->GetPawn()->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* HP = Enemy ? Enemy->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		if (!Hero || !HP || !Enemy->Combat) { Test.AddError(TEXT("Missing gym")); return true; }
		if (!bStarted)
		{
			bStarted = true;
			bPassive = Enemy->IsPassive();
			bPoise = Enemy->Combat->UsesMeleePoise();
			MaxHP = HP->MaxHealth;
			HP->MaxHealth = 5000;
			Enemy->SetPassive(true);
		}
		auto Finish = [&]()
		{
			HP->MaxHealth = MaxHP;
			Hero->ReleaseHeavy();
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			Enemy->Combat->SetMeleePoiseEnabled(bPoise);
			return true;
		};
		const double Now = W->GetTimeSeconds();
		if (!Count)
		{
			Gym->ResetGym();
			Enemy->Combat->SetMeleePoiseEnabled(false);
			Enemy->SetActorLocationAndRotation(PC->GetPawn()->GetActorLocation()+FVector(108,0,-6),
				FRotator(0,180,0),false,nullptr,ETeleportType::TeleportPhysics);
			if (!Equip(*Hero,FMath::Max(0,Grip))) { Test.AddError(TEXT("Weapon unavailable")); return Finish(); }
			Hero->SubmitCommand(Grip<0 ? C::Heavy : C::Light);
			Start = Now;
			BeforeHP = HP->Health;
			Last = Hero->CurrentMove();
			Count = 1;
			bTapped = bContact = false;
		}
		const double Gap = PC->GetPawn()->GetHorizontalDistanceTo(Enemy);
		if (Now-Start > 3.0 || GetCurrentRunTime() > 100.)
		{
			Test.AddError(FString::Printf(TEXT("Timeout %d/%d gap %.1f %s"), Grip,Count,Gap,*Hero->DebugString()));
			return Finish();
		}
		if (Grip < 0)
		{
			const float Hold[] = {.10f,.5f,.92f};
			const FName Expected[] = {TEXT("Katana.Ground.Heavy"), TEXT("Katana.Wave"), TEXT("Katana.FullWave")};
			if (Now-Start >= Hold[3+Grip]) Hero->ReleaseHeavy();
			if (Hero->CurrentMove() == Hero->SelectedSet()->WaveCharge) return false;
			if (!Test.TestEqual(TEXT("Charge release tier"),Hero->CurrentMove(),Expected[3+Grip])) return Finish();
			if (HP->Health >= BeforeHP) return false;
			Test.AddInfo(FString::Printf(TEXT("%s damaged target at f%.1f"),*Hero->CurrentMove().ToString(),Hero->GetFrame()));
			++Grip;
			Count=0;
			return false;
		}

		auto* Set = Hero->SelectedSet();
		if (Last != Hero->CurrentMove())
		{
			if (Count == 13 && Hero->CurrentMove().IsNone())
			{
				Test.TestTrue(TEXT("Thirteenth contact"), bContact);
				if (++Grip == 3) return Finish();
				Count = 0;
				return false;
			}
			if (!Test.TestTrue(FString::Printf(TEXT("Contact before leaving %s at %.1f cm"),*Last.ToString(),Gap),bContact))
				return Finish();
			Last = Hero->CurrentMove();
			Start = Now;
			BeforeHP = HP->Health;
			bTapped = bContact = false;
			++Count;
		}
		const auto* M = Set->Find(Last);
		if (!M || M->GroundBeat != (Count-1)%6+1 || Count>13)
		{
			Test.AddError(FString::Printf(TEXT("Wrong move %d/%d %s"),Grip,Count,*Hero->DebugString()));
			return Finish();
		}
		if (!bContact && HP->Health < BeforeHP)
		{
			bContact = true;
			Test.AddInfo(FString::Printf(TEXT("Contact %d %s frame=%.1f gap=%.1f time=%.3f"),Count,*Last.ToString(),Hero->GetFrame(),Gap,Now));
			if (Grip == 2)
			{
				const double First = M->SecondsTo(M->Hits[0].Start);
				Test.AddInfo(FString::Printf(TEXT("%s first live %.3f s, actual contact %.3f s"), *Last.ToString(),First,Now-Start));
				Test.TestTrue(TEXT("Axe contact follows the authored raise"),Now-Start >= First-.04 && Now-Start <= First+.135);
				if (Count == 1) FirstAxeContact = Now;
				if (Count == 7) Test.AddInfo(FString::Printf(TEXT("Axe six-hit cycle %.3f s"),Now-FirstAxeContact));
			}
		}
		const auto* Edge = Branch(*M,C::Light,T::Normal);
		if (!Edge) { Test.AddError(TEXT("Broken loop")); return Finish(); }
		if (Count<13 && !bTapped && Hero->GetFrame() >= Edge->Start - .085f*M->FPS()*M->Rate)
		{
			bTapped = true;
			Hero->SubmitCommand(C::Light);
		}
		return false;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostPlayedComboTest, "Ghost.Combat.Combo.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostPlayedComboTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostGroundTests::FPlayedChain(*this));
	return true;
}
#endif
