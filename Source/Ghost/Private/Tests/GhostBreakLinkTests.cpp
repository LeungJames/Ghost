#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimInstance.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

namespace GhostBreakLinkTests
{
enum class EStep { Setup, FirstBreak, Opener, Pause, Heavy, SwapBreak, Launch, Parry, Resume, Block, Release, Finish };

class FGymScenario final : public IAutomationLatentCommand
{
public:
	explicit FGymScenario(FAutomationTestBase& InTest) : Test(InTest) {}

	virtual bool Update() override
	{
		UWorld* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* Guard = Player ? Player->FindComponentByClass<UGhostGuardComponent>() : nullptr;
		auto* HP = Player ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		if (!World || !World->GetMapName().EndsWith(TEXT("Lvl_CombatGym")) || !Enemy || !Enemy->Combat ||
			!Enemy->Combat->MoveSet || !Hero || !Hero->MoveSet || !Guard || !HP)
		{
			Test.AddError(TEXT("Expected the combat gym, player and sparring partner"));
			return true;
		}
		const double Now = World->GetTimeSeconds();
		auto Cleanup = [&]()
		{
			Gym->ResetGym();
			Enemy->SetPassive(bWasPassive);
			Enemy->Combat->SetMeleePoiseEnabled(bHadPoise);
			return true;
		};
		if (Step != EStep::Setup && (Now - Started > 8. || GetCurrentRunTime() > 60.))
		{
			Test.AddError(FString::Printf(TEXT("Break-link timeout at step %d: %s / %s"), int32(Step),
				*Hero->DebugString(), *Enemy->Combat->DebugString()));
			return Cleanup();
		}
		auto Advance = [&]()
		{
			Step = static_cast<EStep>(int32(Step) + 1);
			Started = Now;
		};
		auto Prepare = [&]()
		{
			Gym->ResetGym();
			Enemy->Combat->SetMeleePoiseEnabled(true);
			Enemy->SetActorLocationAndRotation(Player->GetActorLocation() + FVector(108,0,-6), FRotator(0,180,0),
				false, nullptr, ETeleportType::TeleportPhysics);
		};
		auto StartFinisher = [&]()
		{
			Prepare();
			auto* Poise = Enemy->FindComponentByClass<UGhostPoiseComponent>();
			if (!Test.TestNotNull(TEXT("The partner has melee poise"), Poise)) return false;
			// Prime the meter, then exercise the real trace, hit stop and input paths.
			FGhostHitWindow Chip;
			Chip.PoiseDamage = Poise->Maximum - 1.f;
			Test.TestFalse(TEXT("Priming leaves the target standing"), Poise->Apply(Chip));
			return Test.TestTrue(TEXT("Start fourth katana light"), Hero->TryStartMove(TEXT("Katana.Ground.Light04")));
		};
		auto Punch = [&]()
		{
			if (!Test.TestTrue(TEXT("Start the partner's punch"),
				Enemy->Combat->TryStartMove(Enemy->Combat->MoveSet->GroundLight))) return false;
			if (auto* Anim = Enemy->GetMesh()->GetAnimInstance())
				Anim->Montage_SetPosition(Anim->GetCurrentActiveMontage(), 10.f/30.f);
			return true;
		};
		using C = EGhostCommand;
		switch (Step)
		{
		case EStep::Setup:
			bWasPassive = Enemy->IsPassive();
			bHadPoise = Enemy->Combat->UsesMeleePoise();
			Enemy->SetPassive(true);
			if (!StartFinisher()) return Cleanup();
			Advance();
			break;
		case EStep::FirstBreak:
			if (!Enemy->Combat->IsMeleeBroken()) break;
			Test.TestTrue(TEXT("The fourth light breaks before its normal link"), Hero->GetFrame() < 26.f);
			Hero->SubmitCommand(C::Light);
			Advance();
			break;
		case EStep::Opener:
			if (Hero->IsFrozen() || Hero->CurrentMove() != TEXT("Katana.Ground.Light05")) break;
			Test.TestTrue(TEXT("The target is still broken"), Enemy->Combat->IsMeleeBroken());
			Hero->SubmitCommand(C::Launch);
			Test.TestEqual(TEXT("A second cancel must wait for the move's link frame"),
				Hero->CurrentMove(), FName(TEXT("Katana.Ground.Light05")));
			Hero->ReleaseLaunch();
			if (!StartFinisher()) return Cleanup();
			Advance();
			break;
		case EStep::Pause:
		{
			if (!Enemy->Combat->IsMeleeBroken() || Hero->IsFrozen()) break;
			const auto* Fourth = Hero->MoveSet->LightAt(4);
			const auto* Pause = Fourth ? Fourth->Branches.FindByPredicate([](const auto& B)
				{ return B.Technique == EGhostTechnique::Pause; }) : nullptr;
			if (!Test.TestNotNull(TEXT("Fourth light has a pause route"),Pause)) return Cleanup();
			if (Hero->GetFrame() < Pause->Start) break;
			Hero->SubmitCommand(C::Light);
			Test.TestEqual(TEXT("Waiting through break retains the pause choice"),Hero->CurrentMove(),Pause->Next);
			if (!StartFinisher()) return Cleanup();
			Advance();
			break;
		}
		case EStep::Heavy:
			if (!Enemy->Combat->IsMeleeBroken() || Hero->IsFrozen()) break;
			Hero->SubmitCommand(C::Heavy);
			Test.TestEqual(TEXT("An early heavy uses the fourth light's branch"),Hero->CurrentMove(),
				FName(TEXT("Katana.Ground.StrongCut")));
			Hero->ReleaseHeavy();
			if (!StartFinisher()) return Cleanup();
			Advance();
			break;
		case EStep::SwapBreak:
			if (!Enemy->Combat->IsMeleeBroken()) break;
			for (int32 I = 0; I < 12 && Hero->SelectedSet() && Hero->SelectedSet()->Launcher != TEXT("Fist.Launcher"); ++I)
				Hero->CycleWeapon();
			if (!Test.TestTrue(TEXT("The gauntlets are available"),
				Hero->SelectedSet() && Hero->SelectedSet()->Launcher == TEXT("Fist.Launcher"))) return Cleanup();
			Hero->SubmitCommand(C::Launch);
			Advance();
			break;
		case EStep::Launch:
			if (Hero->CurrentMove() == Hero->SelectedSet()->GroundSwap && !Hero->CurrentMove().IsNone())
				bSawSwap = true;
			if (!bLaunched && Hero->CurrentMove() == TEXT("Fist.Launcher"))
			{
				Test.TestTrue(TEXT("Buffered launch waits for the independent gauntlet strike"), bSawSwap);
				bLaunched = true;
			}
			if (!Enemy->GetCharacterMovement()->IsFalling()) break;
			Test.TestTrue(TEXT("Switching weapons preserves the one launcher entry"), bLaunched);
			Hero->ReleaseLaunch();
			Prepare();
			Advance();
			break;
		case EStep::Parry:
		case EStep::Release:
			if (!Hero->CanCounter())
			{
				if (Enemy->Combat->IsBusy()) break;
				Prepare();
				if (!Punch()) return Cleanup();
				Hero->SubmitGuard();
				break;
			}
			Test.TestTrue(TEXT("Parrying preserves the held button"), Hero->IsGuardHeld());
			if (Step == EStep::Release) Hero->ReleaseGuard();
			Advance();
			break;
		case EStep::Resume:
			if (Hero->IsFrozen() || Enemy->Combat->IsFrozen()) break;
			Test.TestTrue(TEXT("Holding through the parry restores ordinary defense"), Guard->IsHolding());
			Enemy->Combat->InterruptMove();
			if (!Punch()) return Cleanup();
			Advance();
			break;
		case EStep::Block:
			if (Guard->GetPosture() >= 100.f && Enemy->Combat->IsBusy()) break;
			Test.TestTrue(TEXT("The next punch spends posture instead of parrying again"), Guard->GetPosture() < 100.f);
			Test.TestEqual(TEXT("The follow-up punch is blocked"), HP->Health, HP->MaxHealth);
			Hero->ReleaseGuard();
			Prepare();
			Advance();
			break;
		case EStep::Finish:
			if (Hero->IsFrozen()) break;
			Test.TestFalse(TEXT("Releasing during parry prevents auto-guard"), Guard->IsHolding() || Hero->IsGuardHeld());
			return Cleanup();
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	EStep Step = EStep::Setup;
	double Started = 0.;
	bool bWasPassive = false, bHadPoise = false, bLaunched = false, bSawSwap = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostBreakLinkGymTest, "Ghost.Combat.BreakLink.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostBreakLinkGymTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostBreakLinkTests::FGymScenario(*this));
	return true;
}

#endif
