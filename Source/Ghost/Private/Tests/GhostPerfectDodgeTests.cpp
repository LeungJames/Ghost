#if WITH_DEV_AUTOMATION_TESTS

#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Training/GhostGymGameMode.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Animation/AnimInstance.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/BoxComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostDodgeWindowTest, "Ghost.Combat.PerfectDodge.Window",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostDodgeWindowTest::RunTest(const FString&)
{
	FGhostPerfectDodgeSettings Settings;
	TestFalse(TEXT("Before the window"), Settings.IsInWindow(6.01f, 30));
	TestTrue(TEXT("Exactly 200 ms"), Settings.IsInWindow(6, 30));
	TestTrue(TEXT("Double playback speed"), Settings.IsInWindow(12, 60));
	TestTrue(TEXT("Last subframe"), Settings.IsInWindow(.01f, 30));
	TestFalse(TEXT("Hit already active"), Settings.IsInWindow(0, 30));
	TestFalse(TEXT("Past hit"), Settings.IsInWindow(-1, 30));
	TestFalse(TEXT("Paused attack"), Settings.IsInWindow(1, 0));
	Settings.WindowSeconds = 0;
	TestFalse(TEXT("Disabled"), Settings.IsInWindow(1, 30));
	return true;
}

namespace GhostDodgeTests
{
enum class EStep
{
	Setup, Misses, Windup, Dodge, Recovery, Multiple, CheckEvaded, CheckHit, CheckDeath,
	Cancel, Heavy, FirstLight, SecondLight, Launcher, Chase, Slam, CheckCombo, WaitForAI, CheckInput, Finish
};

/** Run against the actual gym pawns, animation assets, collision, camera and reset path. */
class FGymScenario final : public IAutomationLatentCommand
{
public:
	FGymScenario(FAutomationTestBase& InTest, FString InMap) : Test(InTest), Map(MoveTemp(InMap)) {}

	virtual bool Update() override
	{
		UWorld* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* HP = Player ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		if (!Enemy || !Hero || !HP || !Hero->MoveSet || !Enemy->Combat->MoveSet ||
			!PC->PlayerCameraManager || !Map.EndsWith(World->GetMapName()))
		{
			Test.AddError(TEXT("Expected the requested gym, player, camera and sparring partner"));
			return true;
		}
		const double Now = World->GetTimeSeconds();
		const double Elapsed = Now - StepStart;
		if (Step != EStep::Setup && (Elapsed > 4. || GetCurrentRunTime() > 60.))
		{
			Test.AddError(FString::Printf(TEXT("Timeout at step %d: %s"), int32(Step), *Hero->DebugString()));
			Gym->ResetGym();
			return true;
		}
		auto Advance = [&]()
		{
			Step = static_cast<EStep>(int32(Step) + 1);
			StepStart = Now;
		};
		auto Prepare = [&]()
		{
			Gym->ResetGym();
			Enemy->SetActorLocationAndRotation(Player->GetActorLocation() + FVector(108,0,-6), FRotator(0,180,0),
				false, nullptr, ETeleportType::TeleportPhysics);
		};
		auto Punch = [&](AGhostEnemyCharacter* Attacker, float Frame = 0.f)
		{
			auto* Combat = Attacker->Combat.Get();
			if (!Test.TestTrue(TEXT("Start real punch"), Combat->TryStartMove(Combat->MoveSet->GroundLight))) return;
			auto* Anim = Attacker->GetMesh()->GetAnimInstance();
			if (Frame > 0.f) Anim->Montage_SetPosition(Anim->GetCurrentActiveMontage(), Frame / 30.f);
		};
		auto VisibleEchoes = [&]()
		{
			TInlineComponentArray<UPoseableMeshComponent*> Poses(Player);
			return Poses.FilterByPredicate([](const auto* Pose){ return Pose->IsVisible(); }).Num();
		};
		auto Dodge = [&](const TCHAR* Label, bool bExpected)
		{
			Hero->SubmitCommand(EGhostCommand::Dodge);
			Test.TestTrue(TEXT("Dodge started"), Hero->CurrentMove().ToString().Contains(TEXT(".Dodge.")));
			Test.TestEqual(Label, Hero->IsPerfectDodging(), bExpected);
		};

		using C = EGhostCommand;
		switch (Step)
		{
		case EStep::Setup:
			Test.AddInfo(FString::Printf(TEXT("Gym %s, timestep %.6f"), *World->GetMapName(), World->GetDeltaSeconds()));
			Enemy->SetPassive(true);
			Prepare();
			Advance();
			break;
		case EStep::Misses:
		{
			if (Elapsed < .2) break;
			Dodge(TEXT("Idle target"), false);
			Prepare();
			Punch(Enemy);
			Dodge(TEXT("Too early"), false);
			Prepare();
			Punch(Enemy, 11);
			Dodge(TEXT("Too late"), false);
			Prepare();
			Enemy->SetActorRotation(FRotator::ZeroRotator);
			Punch(Enemy, 8);
			Dodge(TEXT("Facing away"), false);
			Prepare();
			Enemy->AddActorWorldOffset(FVector(350,0,0));
			Punch(Enemy, 8);
			Dodge(TEXT("Out of range"), false);
			Prepare();
			auto* Wall = NewObject<UBoxComponent>(Gym);
			Wall->SetBoxExtent(FVector(2,100,150));
			Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
			Wall->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
			Wall->SetWorldLocation(Player->GetActorLocation() + FVector(54,0,0));
			Wall->RegisterComponent();
			Punch(Enemy, 8);
			Dodge(TEXT("Occluded"), false);
			Wall->DestroyComponent();
			Prepare();
			Punch(Enemy);
			Advance();
			break;
		}
		case EStep::Windup:
			if (Enemy->Combat->GetFrame() < 7.f) break;
			BaseFOV = PC->PlayerCameraManager->GetFOVAngle();
			Dodge(TEXT("Real windup"), true);
			Test.TestTrue(TEXT("Dilation applied"), FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(World), .4f));
			Advance();
			break;
		case EStep::Dodge:
			PeakFOV = FMath::Max(PeakFOV, PC->PlayerCameraManager->GetFOVAngle());
			if (Elapsed < .21) break;
			Test.TestTrue(TEXT("FOV pulse"), PeakFOV > BaseFOV + 6.f);
			Test.TestTrue(TEXT("Dilation recovered"), FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(World), 1.f));
			Test.TestFalse(TEXT("Perfect protection past ordinary i-frames"), Hero->ReceiveHit(Enemy, FGhostHitWindow{}));
			Advance();
			break;
		case EStep::Recovery:
			if (Elapsed < .35) break;
			Test.TestFalse(TEXT("Dodge finished"), Hero->IsPerfectDodging());
			Test.TestEqual(TEXT("No damage"), HP->Health, HP->MaxHealth);
			Test.TestEqual(TEXT("One long echo"), VisibleEchoes(), 1);
			Test.TestTrue(TEXT("FOV recovered"), FMath::IsNearlyEqual(PC->PlayerCameraManager->GetFOVAngle(), BaseFOV, .1f));
			Prepare();
			Test.TestEqual(TEXT("Reset clears echo"), VisibleEchoes(), 0);
			Advance();
			break;
		case EStep::Multiple:
		{
			auto* Other = World->SpawnActor<AGhostEnemyCharacter>(Player->GetActorLocation() - FVector(108,0,6), FRotator::ZeroRotator);
			if (!Test.TestNotNull(TEXT("Second enemy"), Other)) return true;
			Second = Other;
			Other->SetPassive(true);
			Punch(Other, 7);
			Punch(Enemy, 7);
			UGameplayStatics::SetGlobalTimeDilation(World, .8f);
			Dodge(TEXT("Two incoming attacks"), true);
			// Stay in both sweeps with no invulnerability. Both windows must already be consumed.
			Hero->InterruptMove();
			Test.TestTrue(TEXT("Restore previous time"), FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(World), .8f));
			UGameplayStatics::SetGlobalTimeDilation(World, 1.f);
			Advance();
			break;
		}
		case EStep::CheckEvaded:
			if (Elapsed < .6) break;
			Test.TestEqual(TEXT("No late hits from either attacker"), HP->Health, HP->MaxHealth);
			Test.TestEqual(TEXT("Interrupted echo cancelled"), VisibleEchoes(), 0);
			if (Second.IsValid()) Second->Destroy();
			Prepare();
			Punch(Enemy);
			Advance();
			break;
		case EStep::CheckHit:
			if (Elapsed < .8) break;
			Test.TestEqual(TEXT("Next punch deals damage once"), HP->Health, HP->MaxHealth - 10.f);
			Prepare();
			Punch(Enemy, 8);
			Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
			Dodge(TEXT("Air dodge"), true);
			Hero->InterruptMove();
			Hero->SubmitCommand(C::Dodge);
			Test.TestTrue(TEXT("No second air dodge"), Hero->CurrentMove().IsNone());
			Prepare();
			Punch(Enemy, 8);
			Dodge(TEXT("Reset mid-effect"), true);
			Prepare();
			Test.TestTrue(TEXT("Reset restores time"), FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(World), 1.f));
			Test.TestFalse(TEXT("Reset ends perfect dodge"), Hero->IsPerfectDodging());
			Punch(Enemy, 8);
			Dodge(TEXT("Death during dodge"), true);
			HP->TakeHit(HP->MaxHealth);
			Advance();
			break;
		case EStep::CheckDeath:
			if (Elapsed < .05) break;
			Test.TestFalse(TEXT("Death ends dodge"), Hero->IsPerfectDodging());
			Test.TestTrue(TEXT("Death restores time"), FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(World), 1.f));
			Prepare();
			Enemy->AddActorWorldOffset(FVector(500,0,0));
			Hero->SubmitCommand(C::Light);
			Advance();
			break;
		case EStep::Cancel:
			if (Hero->GetFrame() < 10.f) break;
			Hero->SubmitCommand(C::Dodge);
			Test.TestEqual(TEXT("Cancel waits for DodgeFrom"), Hero->CurrentMove(), Hero->MoveSet->GroundLight);
			Advance();
			break;
		case EStep::Heavy:
		{
			const FName Move = Hero->CurrentMove();
			if (Move.ToString().Contains(TEXT(".Dodge.")))
			{
				bCancelPlayed = true;
				const auto* Definition = Hero->MoveSet->Find(Move);
				// Ordinary i-frames are authored in animation frames. Read the same clock
				// the hit rejection reads, so 30 and 60 FPS reach the same verdict.
				if (Definition && Hero->GetFrame() - Definition->StartFrame <
					Definition->InvulnerableSeconds * Definition->FPS() * Definition->Rate) break;
			}
			else if (!bCancelPlayed) break;
			Test.TestTrue(TEXT("Buffered cancel executed"), bCancelPlayed);
			Test.TestTrue(TEXT("Ordinary protection expires after 150 ms"), Hero->ReceiveHit(Enemy, FGhostHitWindow{}));
			Prepare();
			Hero->SubmitCommand(C::Heavy);
			Hero->ReleaseHeavy();
			Advance();
			break;
		}
		case EStep::FirstLight:
			if (Elapsed < 1.2) break;
			Test.TestTrue(TEXT("Heavy connected"), Enemy->Health->Health < Enemy->Health->MaxHealth);
			Prepare();
			// The sparring partner now resists launch until its poise breaks. Set up that
			// opening through the normal hit path without contributing to the combo damage.
			if (const auto* Poise = Enemy->FindComponentByClass<UGhostPoiseComponent>())
			{
				FGhostHitWindow Opener;
				Opener.Damage = 0.f;
				Opener.PoiseDamage = Poise->Maximum;
				Enemy->Combat->ReceiveHit(Player, Opener);
				Test.TestTrue(TEXT("Launcher drill starts in a poise break"), Enemy->Combat->IsMeleeBroken());
				Test.TestEqual(TEXT("Opener leaves HP intact"), Enemy->Health->Health, Enemy->Health->MaxHealth);
			}
			Hero->SubmitCommand(C::Light);
			Advance();
			break;
		case EStep::SecondLight:
			if (Hero->GetFrame() < 22.f) break;
			Hero->SubmitCommand(C::Light);
			Test.TestEqual(TEXT("Light chain"), Hero->CurrentMove(), FName(TEXT("Katana.Ground.Light02")));
			Advance();
			break;
		case EStep::Launcher:
			if (Hero->GetFrame() < 23.f) break;
			Hero->SubmitCommand(C::Heavy);
			Test.TestEqual(TEXT("Launcher"), Hero->CurrentMove(), FName(TEXT("Katana.Ground.Launcher")));
			Advance();
			break;
		case EStep::Chase:
			if (Hero->CurrentMove() != TEXT("Katana.Air.Rise") || Hero->GetFrame() < 25.f) break;
			Hero->ReleaseHeavy();
			Hero->SubmitCommand(C::Heavy);
			Test.TestEqual(TEXT("Dive after chase"), Hero->CurrentMove(), Hero->MoveSet->AirHeavy);
			Advance();
			break;
		case EStep::Slam:
			if (Hero->CurrentMove() != TEXT("Katana.Air.DiveLand")) break;
			Advance();
			break;
		case EStep::CheckCombo:
			if (Elapsed < .4) break;
			Test.TestTrue(TEXT("Two lights, launcher and slam all connected"), Enemy->Health->Health <= Enemy->Health->MaxHealth - 95.f);
			Gym->ResetGym();
			Enemy->SetPassive(false);
			Advance();
			break;
		case EStep::WaitForAI:
			if (Enemy->Combat->CurrentMove().IsNone() || Enemy->Combat->CurrentMove() != Enemy->SelectAttack(*Player, false) ||
				Enemy->Combat->GetFrame() < 6.f) break;
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.f));
			Advance();
			break;
		case EStep::CheckInput:
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Released, 0.f));
			Test.TestTrue(TEXT("Shift dodges StateTree punch"), Hero->IsPerfectDodging());
			Enemy->SetPassive(true);
			Advance();
			break;
		case EStep::Finish:
			if (Elapsed < 2.2) break;
			Test.TestEqual(TEXT("Long echo expired"), VisibleEchoes(), 0);
			Test.TestEqual(TEXT("Player finished unhurt"), HP->Health, HP->MaxHealth);
			Gym->ResetGym();
			Enemy->SetPassive(false);
			return true;
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	FString Map;
	EStep Step = EStep::Setup;
	double StepStart = 0;
	float BaseFOV = 0, PeakFOV = 0;
	bool bCancelPlayed = false;
	TWeakObjectPtr<AGhostEnemyCharacter> Second;
};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FGhostDodgeGymTest, "Ghost.Combat.PerfectDodge.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

void FGhostDodgeGymTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("Lvl_CombatGym"), TEXT("Lvl_EclipseGym")})
	{
		Names.Add(Name);
		Commands.Add(FString(TEXT("/Game/Combat/Maps/")) + Name);
	}
}

bool FGhostDodgeGymTest::RunTest(const FString& Map)
{
	if (!AutomationOpenMap(Map)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostDodgeTests::FGymScenario(*this, Map));
	return true;
}

namespace GhostGuardTests
{
enum class EStep { Setup, Raised, Blocked, Lowered, Parry, Counter, Finish };

/** The defense button alone guards and parries. Attack keys no longer open the window. */
class FGymScenario final : public IAutomationLatentCommand
{
public:
	FGymScenario(FAutomationTestBase& InTest, FString InMap) : Test(InTest), Map(MoveTemp(InMap)) {}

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
		if (!Enemy || !Hero || !Guard || !HP || !Hero->MoveSet || !Enemy->Combat->MoveSet)
		{
			Test.AddError(TEXT("Expected the gym, player, guard and sparring partner"));
			return true;
		}
		const double Now = World->GetTimeSeconds();
		const double Elapsed = Now - StepStart;
		// A parry attempt may need several retries to land inside the 150 ms window.
		const double Limit = Step == EStep::Parry ? 12. : 4.;
		if (Step != EStep::Setup && (Elapsed > Limit || GetCurrentRunTime() > 90.))
		{
			Test.AddError(FString::Printf(TEXT("Timeout at step %d: %s"), int32(Step), *Hero->DebugString()));
			Gym->ResetGym();
			return true;
		}
		auto Advance = [&]()
		{
			Step = static_cast<EStep>(int32(Step) + 1);
			StepStart = Now;
		};
		auto Prepare = [&]()
		{
			Gym->ResetGym();
			Enemy->SetActorLocationAndRotation(Player->GetActorLocation() + FVector(108,0,-6), FRotator(0,180,0),
				false, nullptr, ETeleportType::TeleportPhysics);
		};
		auto Punch = [&](float Frame = 0.f)
		{
			auto* Combat = Enemy->Combat.Get();
			if (!Test.TestTrue(TEXT("Start real punch"), Combat->TryStartMove(Combat->MoveSet->GroundLight))) return;
			if (Frame > 0.f)
				if (auto* Anim = Enemy->GetMesh()->GetAnimInstance())
					Anim->Montage_SetPosition(Anim->GetCurrentActiveMontage(), Frame / 30.f);
		};
		auto Button = [&](EInputEvent Event)
		{
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftShoulder, Event, Event == IE_Pressed ? 1.f : 0.f));
		};

		switch (Step)
		{
		case EStep::Setup:
			Test.AddInfo(FString::Printf(TEXT("Guard gym %s"), *World->GetMapName()));
			Enemy->SetPassive(true);
			Prepare();
			Button(IE_Pressed);
			Advance();
			break;
		case EStep::Raised:
			if (Elapsed < .1) break;
			Test.TestTrue(TEXT("Left shoulder raises the stance"), Guard->IsHolding());
			Test.TestTrue(TEXT("Combat tracks the held defense"), Hero->IsGuardHeld());
			Test.TestTrue(TEXT("Nothing is playing a move while guarding"), Hero->CurrentMove().IsNone());
			Punch();
			Advance();
			break;
		case EStep::Blocked:
			if (Elapsed < 1.2) break;
			Test.TestEqual(TEXT("A held guard takes no damage"), HP->Health, HP->MaxHealth);
			Test.TestTrue(TEXT("The block spends posture"), Guard->GetPosture() < 100.f);
			Button(IE_Released);
			Advance();
			break;
		case EStep::Lowered:
			if (Elapsed < .1) break;
			Test.TestFalse(TEXT("Releasing the button lowers the stance"), Guard->IsHolding());
			Test.TestFalse(TEXT("The defense edge is gone"), Hero->IsGuardHeld());
			Prepare();
			Advance();
			break;
		case EStep::Parry:
			if (Hero->CanCounter())
			{
				Test.TestTrue(TEXT("The instant window opens the counter"), true);
				Test.TestTrue(TEXT("A parry freezes or staggers the attacker"),
					Enemy->Combat->IsFrozen() || Enemy->Combat->IsStunned());
				Advance();
				break;
			}
			// Wait for the current swing to resolve before judging the press.
			if (Enemy->Combat->IsBusy()) break;
			if (++Tries > 6)
			{
				Test.AddError(FString::Printf(TEXT("Expected a parry: %s"), *Hero->DebugString()));
				Gym->ResetGym();
				return true;
			}
			// Jump to the frame before the active window and press in the same frame.
			Prepare();
			Punch(10.f);
			Hero->ReleaseGuard();
			Hero->SubmitGuard();
			break;
		case EStep::Counter:
			if (!bOrdered)
			{
				Hero->SubmitCommand(EGhostCommand::Heavy);
				bOrdered = true;
			}
			if (Hero->CurrentMove().ToString().Contains(TEXT("Counter")))
			{
				Test.TestTrue(TEXT("Heavy answers the parry with a counter"), true);
				Test.TestFalse(TEXT("The counter consumes the window"), Hero->CanCounter());
				Advance();
				break;
			}
			if (Elapsed > 1.2)
			{
				Test.AddError(FString::Printf(TEXT("Expected a counter: %s"), *Hero->DebugString()));
				Gym->ResetGym();
				return true;
			}
			break;
		case EStep::Finish:
			if (Elapsed < .6) break;
			Gym->ResetGym();
			Enemy->SetPassive(false);
			return true;
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	FString Map;
	EStep Step = EStep::Setup;
	double StepStart = 0;
	int32 Tries = 0;
	bool bOrdered = false;
};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FGhostGuardGymTest, "Ghost.Combat.Guard.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

void FGhostGuardGymTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("Lvl_CombatGym")})
	{
		Names.Add(Name);
		Commands.Add(FString(TEXT("/Game/Combat/Maps/")) + Name);
	}
}

bool FGhostGuardGymTest::RunTest(const FString& Map)
{
	if (!AutomationOpenMap(Map)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostGuardTests::FGymScenario(*this, Map));
	return true;
}

#endif
