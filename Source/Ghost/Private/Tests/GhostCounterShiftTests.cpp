#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"
#include "UnrealClient.h"

namespace GhostCounterShiftTests
{
enum class EDefense { Dodge, Parry, Hold };
enum class EFollow { Light, Heavy, Launch, AirLaunch, Wait, Reset, NoShift, Wall, Side, Swap };
enum class EStep { Setup, Settle, Windup, Defend, Shift, Strike, Tail, Reset };

struct FTrial
{
	const TCHAR* Label;
	EGhostThreatType Threat;
	EDefense Defense;
	EFollow Follow;
};

// Use the training lessons' spacing. Let the real montage and travel run to contact
// so a missed attack can never pass as a successful defensive read.
static constexpr FTrial Trials[] = {
	{TEXT("Red"),         EGhostThreatType::Red,    EDefense::Dodge, EFollow::Light},
	{TEXT("Blue"),        EGhostThreatType::Blue,   EDefense::Parry, EFollow::Light},
	{TEXT("BlueWindow"),  EGhostThreatType::Blue,   EDefense::Parry, EFollow::Wait},
	{TEXT("RedLaunch"),   EGhostThreatType::Red,    EDefense::Dodge, EFollow::Launch},
	{TEXT("BlueLaunch"),  EGhostThreatType::Blue,   EDefense::Parry, EFollow::Launch},
	{TEXT("RedAir"),      EGhostThreatType::Red,    EDefense::Dodge, EFollow::AirLaunch},
	{TEXT("RedHeavy"),    EGhostThreatType::Red,    EDefense::Dodge, EFollow::Heavy},
	{TEXT("BlueHeavy"),   EGhostThreatType::Blue,   EDefense::Parry, EFollow::Heavy},
	{TEXT("BlueHold"),    EGhostThreatType::Blue,   EDefense::Hold,  EFollow::NoShift},
	{TEXT("NormalDodge"), EGhostThreatType::Normal, EDefense::Dodge, EFollow::NoShift},
	{TEXT("NormalParry"), EGhostThreatType::Normal, EDefense::Parry, EFollow::NoShift},
	{TEXT("RedWall"),     EGhostThreatType::Red,    EDefense::Dodge, EFollow::Wall},
	{TEXT("BlueWall"),    EGhostThreatType::Blue,   EDefense::Parry, EFollow::Wall},
	{TEXT("RedSide"),     EGhostThreatType::Red,    EDefense::Dodge, EFollow::Side},
	{TEXT("RedReset"),    EGhostThreatType::Red,    EDefense::Dodge, EFollow::Reset},
	{TEXT("BlueSwap"),    EGhostThreatType::Blue,   EDefense::Parry, EFollow::Swap}
};

class FGymScenario final : public IAutomationLatentCommand
{
public:
	explicit FGymScenario(FAutomationTestBase& InTest) : Test(InTest) {}

	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* HP = Player ? Player->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		auto* Guard = Player ? Player->FindComponentByClass<UGhostGuardComponent>() : nullptr;
		auto* Targeting = Player ? Player->FindComponentByClass<UGhostTargetingComponent>() : nullptr;
		if (!Enemy || !Enemy->Combat || !Enemy->Combat->MoveSet || !Enemy->Health ||
			!Hero || !Hero->MoveSet || !HP || !Guard || !Targeting || !PC->PlayerCameraManager || !Player->GetMesh())
		{
			ClearObstacle();
			Test.AddError(TEXT("Expected the Eclipse gym with the player and rival"));
			return true;
		}

		const auto& Trial = Trials[Index];
		const bool bRed = Trial.Threat == EGhostThreatType::Red;
		const bool bBlue = Trial.Threat == EGhostThreatType::Blue;
		const bool bLocked = bBlue && Trial.Follow == EFollow::Light;
		const bool bFilmTrial = bFilm && Trial.Follow == EFollow::Light;
		const bool bWait = Trial.Follow == EFollow::Wait || Trial.Follow == EFollow::Side;
		const bool bSwap = Trial.Follow == EFollow::Swap;
		const bool bAirLaunch = Trial.Follow == EFollow::AirLaunch;
		using C = EGhostCommand;
		const C Command = Trial.Follow == EFollow::Heavy ? C::Heavy :
			Trial.Follow == EFollow::Launch || bAirLaunch ? C::Launch : C::Light;
		auto IsFollowUp = [&]()
		{
			const auto* Set = Hero->CurrentSet();
			const FName Current = Hero->CurrentMove();
			if (!Set || Current.IsNone()) return false;
			if (bSwap) return Set == Hero->SelectedSet() && Current == SwapLight;
			if (Command == C::Light) return Current == Set->GroundLight;
			if (Command == C::Launch) return Current == Set->Launcher;
			const auto* Counter = Set->FindSkill(EGhostTechnique::Counter, C::Heavy, false);
			return Counter && (Current == Counter->Move || Current == Counter->Alternate);
		};
		const FName Attack(bRed ? TEXT("Rival.Fall") : bBlue ? TEXT("Rival.Mirror") : TEXT("Rival.Delay"));
		const auto* Move = Enemy->Combat->MoveSet->Find(Attack);
		const double Now = World->GetAudioTimeSeconds();
		const double Age = Now - Since;
		const bool bHidden = Player->IsHidden() || Player->GetMesh()->bHiddenInGame || !Player->GetMesh()->IsVisible();
		auto Enter = [&](EStep Next)
		{
			Step = Next;
			Since = Now;
		};
		auto Finish = [&]()
		{
			ClearObstacle();
			Hero->ReleaseGuard();
			if (++Index < int32(UE_ARRAY_COUNT(Trials)))
			{
				Enter(EStep::Setup);
				return false;
			}
			Gym->ResetGym();
			Enemy->SetPassive(bWasPassive);
			if (bSwap) Test.TestTrue(TEXT("Reset restores the original grip"), Hero->SelectedSet() == Hero->MoveSet.Get());
			return true;
		};
		auto Fail = [&](const TCHAR* Reason)
		{
			Test.AddError(FString::Printf(TEXT("%s step %d at %.3fs: %s. Hero %s, rival %s, gap %.1f"),
				Trial.Label, int32(Step), Age, Reason, *Hero->DebugString(), *Enemy->Combat->DebugString(),
				FVector::Dist2D(Player->GetActorLocation(), Enemy->GetActorLocation())));
			return Finish();
		};
		auto Capture = [&](const TCHAR* Phase)
		{
			if (!bCapture || Trial.Follow != EFollow::Light) return;
			const FString File = FString::Printf(TEXT("%s-%s.png"), Trial.Label, Phase);
			const FString Path = FPaths::ProjectSavedDir() / TEXT("CounterShift") / File;
			// UE accepts one screenshot per frame. With both flags the film owns
			// that request, and we duplicate its marked frames after the tail.
			if (bFilmTrial) Stills.Emplace(FilmPath(Trial.Label), Path);
			else FScreenshotRequest::RequestScreenshot(Path, false, false);
		};
		if (Step != EStep::Setup && (Age > 3. || GetCurrentRunTime() > (bFilm ? 180. : 50.))) return Fail(TEXT("Timed out"));
		if (bLocked && (Step == EStep::Defend || Step == EStep::Shift || Step == EStep::Strike))
		{
			if (Targeting->GetLockedTarget() != Enemy)
				return Fail(TEXT("Shift dropped the lock on the rival"));
			const double Yaw = PC->PlayerCameraManager->GetCameraRotation().Yaw;
			PeakYaw = FMath::Max(PeakYaw, FMath::Abs(FRotator::NormalizeAxis(Yaw - LastYaw)));
			LastYaw = Yaw;
			if (PeakYaw > 120.) return Fail(TEXT("Lock-on camera flipped in one frame"));
		}

		switch (Step)
		{
		case EStep::Setup:
		{
			if (!Index)
			{
				bWasPassive = Enemy->IsPassive();
				if (bCapture) IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir() / TEXT("CounterShift")), true);
				if (bFilm) IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir() / TEXT("CounterShift/Film")), true);
			}
			Gym->ResetGym();
			Enemy->SetPassive(true);
			if (!Move || Move->Hits.IsEmpty() || Move->Hits[0].Threat != Trial.Threat)
				return Fail(TEXT("Unexpected rival move or threat type"));
			const float HalfGap = bRed ? 165.f : bBlue ? 185.f : 115.f;
			Player->SetActorLocationAndRotation(FVector(-HalfGap, 0, Player->GetSimpleCollisionHalfHeight() + 2.f),
				FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
			Enemy->SetActorLocationAndRotation(FVector(HalfGap, 0, Enemy->GetSimpleCollisionHalfHeight() + 2.f),
				FRotator(0,180,0), false, nullptr, ETeleportType::TeleportPhysics);
			PC->SetControlRotation(FRotator(-10,-28,0));
			bRead = bSawHidden = bOrdered = bStarted = false;
			FilmIndex = FrameIndex = 0;
			Stills.Reset();
			Enter(EStep::Settle);
			break;
		}
		case EStep::Settle:
			if (Age < .2) break;
			if (bHidden || Hero->IsCounterShifting() || !Player->GetCharacterMovement()->IsMovingOnGround())
				return Fail(TEXT("Expected a visible grounded player after reset"));
			if (bLocked)
			{
				Targeting->ToggleLock();
				if (Targeting->GetLockedTarget() != Enemy) return Fail(TEXT("Could not lock the rival"));
			}
			if (!Enemy->Combat->TryStartMove(Attack)) return Fail(TEXT("Rival could not start the attack"));
			Enemy->AttackStarted(Attack);
			if (Trial.Defense == EDefense::Hold) Hero->SubmitGuard();
			Enter(EStep::Windup);
			break;
		case EStep::Windup:
		{
			if (Enemy->Combat->CurrentMove() != Attack) return Fail(TEXT("Rival lost its windup"));
			const float Lead = Move->SecondsTo(Move->Hits[0].Start) - Move->SecondsTo(Enemy->Combat->GetFrame());
			if (Lead > (Trial.Defense == EDefense::Dodge ? .085f : .045f)) break;
			AttackForward = Enemy->GetActorForwardVector().GetSafeNormal2D();
			Test.AddInfo(FString::Printf(TEXT("%s %s F%.1f, lead %.0f ms, gap %.1f"), Trial.Label,
				*Attack.ToString(), Enemy->Combat->GetFrame(), Lead*1000.f,
				FVector::Dist2D(Player->GetActorLocation(), Enemy->GetActorLocation())));
			Capture(TEXT("00-Read"));
			if (bLocked) LastYaw = PC->PlayerCameraManager->GetCameraRotation().Yaw;
			const bool bWall = Trial.Follow == EFollow::Wall;
			if (bWall || Trial.Follow == EFollow::Side)
			{
				// The blue dash still has travel left at the guard edge. Follow
				// the rival until contact, keeping the wall owned by the gym.
				auto* Box = NewObject<UBoxComponent>(Gym);
				Box->SetupAttachment(Enemy->GetRootComponent());
				Box->SetBoxExtent(FVector(10, bWall ? 250 : 10, 180));
				Box->SetRelativeLocation(FVector(bWall ? -52. : -105., 0, 0));
				Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
				Box->SetCollisionResponseToAllChannels(ECR_Block);
				Box->RegisterComponent();
				Obstacle = Box;
			}
			if (bAirLaunch)
			{
				Player->AddActorWorldOffset(FVector::UpVector * 80.);
				Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
			}
			const FVector Before = Player->GetActorLocation();
			if (Trial.Defense == EDefense::Dodge) Hero->SubmitCommand(EGhostCommand::Dodge);
			else if (Trial.Defense == EDefense::Parry) Hero->SubmitGuard();
			bRead = Hero->IsPerfectDodging();
			if (bWall)
			{
				if (Hero->IsCounterShifting() || FVector::Dist2D(Before, Player->GetActorLocation()) > 1.)
					return Fail(TEXT("Blocked defense teleported on input"));
				bRead = bRead && Hero->CanCounter();
			}
			Enter(EStep::Defend);
			break;
		}
		case EStep::Defend:
			if (HP->Health < HP->MaxHealth) return Fail(TEXT("Defense took damage"));
			if (Trial.Follow == EFollow::Wall)
			{
				// A normal backstep or parry recoil remains legal. Crossing the
				// attacker or starting a concealed transfer does not.
				if (Hero->IsCounterShifting() || bHidden ||
					AttackForward.Dot(Player->GetActorLocation() - Enemy->GetActorLocation()) <= 0.)
					return Fail(TEXT("Crossed the attacker despite a blocked rear arc"));
				bRead |= Hero->CanCounter() && (!bRed || Hero->IsPerfectDodging());
				if (Age < .55) break;
				if (!bRead) return Fail(TEXT("Blocked defense lost the perfect read or counter window"));
				return Finish();
			}
			if (Trial.Follow == EFollow::NoShift)
			{
				if (Hero->IsCounterShifting() || bHidden) return Fail(TEXT("Unexpected shift on a control trial"));
				if (Trial.Defense == EDefense::Hold)
				{
					if (Hero->CanCounter()) return Fail(TEXT("Held guard counted as a parry"));
					bRead |= Guard->GetPosture() < 100.f;
				}
				else bRead |= Trial.Defense == EDefense::Dodge ? Hero->IsPerfectDodging() : Hero->CanCounter();
				if (Age < .65) break;
				if (!bRead) return Fail(TEXT("Control did not resolve its block, perfect dodge or parry"));
				return Finish();
			}
			if (!Hero->IsCounterShifting())
			{
				if (Age > .5) return Fail(TEXT("Expected counter shift after successful defense"));
				break;
			}
			if (Hero->IsRedCounterShift() != bRed || Hero->CounterShiftTarget() != Enemy)
				return Fail(TEXT("Shift chose the wrong defense or attacker"));
			if (GhostFeedback::SlowMotion() && UGameplayStatics::GetGlobalTimeDilation(World) > .3f)
				return Fail(TEXT("Expected slow motion at the start of the shift"));
			// A player can tap heavy before letting go of the parry button.
			if (Trial.Defense == EDefense::Parry && Command != C::Heavy) Hero->ReleaseGuard();
			if (bSwap)
			{
				// Separate input passes: the original grip has already buffered its
				// counter before a later wheel edge and explicit light replace it.
				if (!Hero->CanCounter() || Hero->SelectedSet() != Hero->MoveSet.Get() ||
					!Hero->MoveSet->FindSkill(EGhostTechnique::Counter, C::Heavy, false))
					return Fail(TEXT("Expected the original grip's heavy counter"));
				Hero->QueuePlayerAttack(C::Heavy);
				Hero->FlushPlayerAttack();
				Hero->ReleaseHeavy();
			}
			EnemyHealth = Enemy->Health->Health;
			bSawHidden = bHidden;
			Capture(TEXT("01-Depart"));
			Enter(EStep::Shift);
			break;
		case EStep::Shift:
			if (Hero->IsCounterShifting())
			{
				bSawHidden |= bHidden;
				if (FrameIndex == 0 && Age >= .055) { Capture(TEXT("02-Cross")); ++FrameIndex; }
				else if (FrameIndex == 1 && Age >= .115) { Capture(TEXT("03-Mid")); ++FrameIndex; }
				else if (FrameIndex == 2 && Age >= .185) { Capture(TEXT("04-Arrive")); ++FrameIndex; }
				if (!bOrdered && bHidden && (bAirLaunch || Age >= .075) && !bWait)
				{
					if (bAirLaunch && !Player->GetCharacterMovement()->IsFalling())
						return Fail(TEXT("Expected to queue the launcher before touching ground"));
					if (bSwap)
					{
						Hero->CycleWeapon(1);
						const auto* NewSet = Hero->SelectedSet();
						if (!NewSet || NewSet == Hero->MoveSet.Get() || NewSet->GroundLight.IsNone())
							return Fail(TEXT("Wheel failed to select a different weapon with a light attack"));
						SwapLight = NewSet->GroundLight;
						Test.AddInfo(FString::Printf(TEXT("BlueSwap replacing heavy counter with %s"), *SwapLight.ToString()));
					}
					Test.AddInfo(FString::Printf(TEXT("%s queued input at %.0f ms (%.2f)"),
						Trial.Label, Age*1000., Hero->CounterShiftAlpha()));
					Hero->QueuePlayerAttack(Command);
					Hero->FlushPlayerAttack();
					if (Command == C::Heavy) Hero->ReleaseHeavy();
					if (Command == C::Launch) Hero->ReleaseLaunch();
					bOrdered = true;
					if (Trial.Follow == EFollow::Reset)
					{
						Gym->ResetGym();
						Enemy->SetPassive(true);
						ResetLocation = Player->GetActorLocation();
						Enter(EStep::Reset);
						break;
					}
				}
				if (IsFollowUp() || (bSwap && !Hero->CurrentMove().IsNone())) return Fail(TEXT("Attack fired during transit"));
				break;
			}
			else
			{
				const FVector Offset = Player->GetActorLocation() - Enemy->GetActorLocation();
				const double Behind = AttackForward.Dot(Offset.GetSafeNormal2D());
				const double Aim = Player->GetActorForwardVector().Dot(-Offset.GetSafeNormal2D());
				Test.AddInfo(FString::Printf(TEXT("%s arrived in %.0f ms, gap %.1f, rear dot %.2f, aim %.2f, move %s"),
					Trial.Label, Age*1000., Offset.Size2D(), Behind, Aim, *Hero->CurrentMove().ToString()));
				Capture(TEXT("05-Land"));
				if (!bSawHidden || bHidden || !Player->GetActorEnableCollision() || Age < .14 || Age > .5)
					return Fail(TEXT("Incorrect shift duration, visibility or collision"));
				if (Behind > (Trial.Follow == EFollow::Side ? -.25 : -.5) || Aim < .8)
					return Fail(TEXT("Expected a landing behind and facing the attacker"));
				if (Trial.Follow == EFollow::Side && Behind < -.95)
					return Fail(TEXT("Did not divert around the blocked rear center"));
				if (HP->Health < HP->MaxHealth) return Fail(TEXT("Lost health during the shift"));
				if (bWait)
				{
					if (!Hero->CanCounter()) return Fail(TEXT("No counter window on arrival"));
					return Finish();
				}
				if (!bOrdered) return Fail(TEXT("No hidden interval for the buffered attack"));
				bStarted = IsFollowUp();
				if (!bStarted) return Fail(TEXT("Buffered attack did not start on the first frame after transit"));
				Enter(EStep::Strike);
			}
			break;
		case EStep::Strike:
			bStarted |= IsFollowUp();
			if (bStarted && Enemy->Health->Health < EnemyHealth)
			{
				Test.AddInfo(FString::Printf(TEXT("%s buffered attack hit the rival after %.0f ms"), Trial.Label, Age*1000.));
				if (bLocked) Test.AddInfo(FString::Printf(TEXT("Lock-on peak yaw step %.1f degrees"), PeakYaw));
				Capture(TEXT("06-Hit"));
				if (!bFilmTrial) return Finish();
				Enter(EStep::Tail);
				break;
			}
			if (Age > 1.) return Fail(bStarted ? TEXT("Attack missed the rival") : TEXT("Buffered attack was lost or changed"));
			break;
		case EStep::Tail:
			if (Age < .3) break;
			for (const auto& Still : Stills)
				if (IFileManager::Get().Copy(*Still.Value, *Still.Key) != COPY_OK)
					return Fail(TEXT("Failed to save marked frame from film"));
			Test.AddInfo(FString::Printf(TEXT("%s film: %d frames"), Trial.Label, FilmIndex));
			return Finish();
		case EStep::Reset:
			if (Hero->IsCounterShifting() || Hero->CanCounter() || bHidden || !Player->GetActorEnableCollision() ||
				!Hero->CurrentMove().IsNone() || FVector::Dist2D(ResetLocation, Player->GetActorLocation()) > 2.)
				return Fail(TEXT("Reset left a shift, buffered move or delayed teleport"));
			if (Age < .6) break;
			if (!FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(World),1.f))
				return Fail(TEXT("Slow motion survived reset"));
			return Finish();
		}
		if (bFilmTrial && Step != EStep::Setup && Step != EStep::Settle)
		{
			FScreenshotRequest::RequestScreenshot(FilmPath(Trial.Label), false, false);
			++FilmIndex;
		}
		return false;
	}

private:
	void ClearObstacle()
	{
		if (Obstacle.IsValid()) Obstacle->DestroyComponent();
		Obstacle.Reset();
	}

	FString FilmPath(const TCHAR* Label) const
	{
		return FPaths::ProjectSavedDir() / TEXT("CounterShift/Film") / FString::Printf(TEXT("%s-%04d.png"), Label, FilmIndex);
	}

	FAutomationTestBase& Test;
	const bool bCapture = FParse::Param(FCommandLine::Get(), TEXT("GhostCounterFrames"));
	const bool bFilm = FParse::Param(FCommandLine::Get(), TEXT("GhostCounterFilm"));
	TWeakObjectPtr<UBoxComponent> Obstacle;
	TArray<TPair<FString, FString>> Stills;
	EStep Step = EStep::Setup;
	int32 Index = 0, FrameIndex = 0, FilmIndex = 0;
	FName SwapLight = NAME_None;
	double Since = 0.;
	double LastYaw = 0., PeakYaw = 0.;
	float EnemyHealth = 0.f;
	FVector AttackForward = FVector::ZeroVector, ResetLocation = FVector::ZeroVector;
	bool bWasPassive = false, bRead = false, bSawHidden = false, bOrdered = false, bStarted = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostCounterShiftGymTest, "Ghost.Combat.CounterShift.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostCounterShiftGymTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_EclipseRival"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostCounterShiftTests::FGymScenario(*this));
	return true;
}

#endif
