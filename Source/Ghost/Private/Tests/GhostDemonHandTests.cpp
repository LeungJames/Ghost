#if WITH_DEV_AUTOMATION_TESTS

#include "Characters/GhostCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

namespace GhostDemonHandTests
{
enum class ECase { Chase, Drift, Strafe, Guard, Rear, Stagger, Reset, Count };
enum class EStep { Prepare, Settle, Cast, Follow };

class FScenario final : public IAutomationLatentCommand
{
public:
	explicit FScenario(FAutomationTestBase& InTest) : Test(InTest) {}

	virtual bool Update() override
	{
		UWorld* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Moon = Gym ? Cast<AGhostRivalCharacter>(Gym->GetEnemy()) : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Hero = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hand = Hero ? Hero->FindComponentByClass<UGhostGrappleComponent>() : nullptr;
		auto* Aim = Hero ? Hero->FindComponentByClass<UGhostTargetingComponent>() : nullptr;
		auto* Fighter = Hero ? Hero->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		if (!Moon || !Moon->Combat || !Moon->Health || !Hand || !Fighter || !Aim)
		{
			Test.AddError(TEXT("Demon hand requires the Eclipse rival gym"));
			return true;
		}

		const double Now = World->GetTimeSeconds();
		const bool bChase = Trial == ECase::Chase || Trial == ECase::Drift || Trial == ECase::Strafe;
		auto Finish = [&]()
		{
			Gym->ResetGym();
			Moon->SetPassive(bWasPassive);
			return true;
		};
		auto Fail = [&](const TCHAR* Message)
		{
			Test.AddError(FString::Printf(TEXT("Hand trial %d stage %d: %s (%s / %s)"), int32(Trial), int32(Step),
				Message, *Fighter->DebugString(), *Moon->Combat->DebugString()));
			return Finish();
		};
		auto Next = [&]()
		{
			Step = EStep::Prepare;
			Trial = static_cast<ECase>(int32(Trial)+1);
			return Trial == ECase::Count ? Finish() : false;
		};
		if (Step != EStep::Prepare && (Now-Start > 5. || GetCurrentRunTime() > 40.))
			return Fail(TEXT("Timed out"));

		switch (Step)
		{
		case EStep::Prepare:
			if (Trial == ECase::Chase) bWasPassive = Moon->IsPassive();
			Gym->ResetGym();
			Moon->SetPassive(true);
			// Turn the whole duel away from world X. Rear is opposite the target
			// bearing, independent of the camera's orbiting shoulder.
			Hero->SetActorLocationAndRotation(FVector(0,-220,Hero->GetSimpleCollisionHalfHeight()+2.f),FRotator(0,90,0),
				false,nullptr,ETeleportType::TeleportPhysics);
			Moon->SetActorLocationAndRotation(FVector(0,220,Moon->GetSimpleCollisionHalfHeight()+2.f),
				FRotator(0,Trial == ECase::Rear ? 90 : -90,0),false,nullptr,ETeleportType::TeleportPhysics);
			PC->SetControlRotation(FRotator(-10,65,0));
			if (Aim->GetLockedTarget()) Aim->ToggleLock();
			Aim->ToggleLock();
			if (Aim->GetLockedTarget() != Moon) return Fail(TEXT("Could not lock Moon"));
			bBlocked = bBuffered = false;
			bAirborne = bGroundCut = false;
			PeakHeight = FrozenTime = 0.;
			FirstTravel = -1.;
			Start = Now;
			Step = EStep::Settle;
			break;

		case EStep::Settle:
		{
			if (Now-Start < .25 || Moon->IsDrawing()) break;
			if (Trial == ECase::Stagger)
			{
				FGhostHitWindow Hit;
				Hit.Stun = .52f;
				Hit.Damage = 1.f;
				Hit.HitStop = 0.f;
				if (!Moon->Combat->ReceiveHit(Hero,Hit) || !Moon->Combat->IsStunned())
					return Fail(TEXT("Could not open Moon's guard with a hit"));
			}
			InitialHealth = Moon->Health->Health;
			Origin = Hero->GetActorLocation();
			Anchor = Moon->GetActorLocation();
			const float Forward = Trial == ECase::Drift ? -.24f : bChase ? 0.f : -1.f;
			const float Right = Trial == ECase::Strafe ? 1.f : 0.f;
			Hero->DoMove(Right,Forward);
			const FVector Input = Hero->GetCombatDirection()*FVector2D(Right,Forward).Size();
			if (!Hand->TryLaunch(Input) || Hand->IsReelingSelf() != bChase)
				return Fail(TEXT("Wrong branch for the stick sample"));
			Hero->DoMove(0.f,0.f);
			if (Hand->TryLaunch(-Input)) return Fail(TEXT("An overlapping cast started"));
			Start = Now;
			Step = EStep::Cast;
			break;
		}

		case EStep::Cast:
		{
			if (Trial == ECase::Reset && Now-Start > .08)
			{
				Gym->ResetGym();
				if (Hand->Pulling() || Hand->AirSpent() || Hand->Cooldown() > 0.f || Hand->IsDeflected())
					return Fail(TEXT("Gym reset left a cast, deflection or resource behind"));
				return Next();
			}
			if (Aim->GetLockedTarget() != Moon) return Fail(TEXT("Lost the rival during the cast"));
			// Measure only this cast. Neither local hit stop nor the following
			// light's impact should make a fast hand appear late at a low tick rate.
			if (Hand->Pulling() && Fighter->IsFrozen()) FrozenTime += World->GetDeltaSeconds();
			const double Age = Now - Start - FrozenTime;
			const double Tick = FMath::Clamp(double(World->GetDeltaSeconds()),1./120.,1./30.);
			const double Travel = FVector::Dist2D(Hero->GetActorLocation(),Origin);
			const double Pulled = FVector::Dist2D(Moon->GetActorLocation(),Anchor);
			if (FirstTravel < 0. && (bChase ? Travel : Pulled) > 3.) FirstTravel = Age;
			const double Rise = Hero->GetActorLocation().Z - Origin.Z;
			PeakHeight = FMath::Max(PeakHeight,Rise);
			if (bChase)
				bAirborne |= Hero->GetCharacterMovement()->IsFalling() && Rise > 20.;
			else if ((Trial == ECase::Rear || Trial == ECase::Stagger) &&
				(!Hero->GetCharacterMovement()->IsMovingOnGround() || !Moon->GetCharacterMovement()->IsMovingOnGround() ||
				 FMath::Abs(Rise) > 4. || FMath::Abs(Moon->GetActorLocation().Z-Anchor.Z) > 4.))
				return Fail(TEXT("A grounded recall lifted the caster or Moon"));
			bBlocked |= Hand->IsDeflected();
			if (Hand->Pulling())
			{
				if (Hand->IsReelingSelf() != bChase) return Fail(TEXT("Neutral return changed cast intent"));
				if (bBuffered && !Fighter->CurrentMove().IsNone())
					return Fail(TEXT("The buffered light interrupted the hand before arrival"));
				if (!bBuffered && Hand->CanBufferAttack())
				{
					if (Trial == ECase::Guard) return Fail(TEXT("A deflection offered a free attack"));
					Fighter->SubmitCommand(EGhostCommand::Light);
					bBuffered = true;
				}
				break;
			}
			const double Gap = Hero->GetHorizontalDistanceTo(Moon);
			Test.AddInfo(FString::Printf(TEXT("Demon hand %d: hero %.1f, Moon %.1f, gap %.1f, blocked %d, peak %.1f, response %.3f, arrival %.3f"),
				int32(Trial),Travel,Pulled,Gap,bBlocked,PeakHeight,FirstTravel,Age));
			if (Trial == ECase::Guard)
			{
				if (!bBlocked || Pulled > 25. || Gap < 350. || Moon->Health->Health != InitialHealth)
					return Fail(TEXT("A prepared rival must repel a frontal recall without taking damage"));
				return Next();
			}
			if (bBlocked || !bBuffered || Gap > 170. || (bChase ? Travel : Pulled) < 245. ||
				(bChase ? Pulled : Travel) > 50. || Hero->GetCharacterMovement()->IsFalling())
				return Fail(TEXT("Expected one grounded displacement and a legal attack window"));
			if (bChase && (!bAirborne || !Hero->GetCharacterMovement()->IsMovingOnGround() || FMath::Abs(Rise) > 4.))
				return Fail(TEXT("A ground chase must leave the floor and land before its follow-up"));
			// 440 cm initial separation. Allow a tick for discretized travel,
			// retaining enough precision to catch the old 465/445 ms timing.
			if (FirstTravel < .10-Tick || FirstTravel > .24+Tick ||
				FMath::Abs(Age-(bChase ? .385 : .365)) > .025+Tick)
				return Fail(TEXT("The hand moved or arrived outside its response window"));
			if (Hand->IsDeflected() || Hand->IsReelingSelf()) return Fail(TEXT("Stale hand state after release"));
			Arrived = Now;
			Step = EStep::Follow;
			[[fallthrough]];
		}

		case EStep::Follow:
			if (!bGroundCut)
			{
				if (Fighter->CurrentMove().IsNone() && Now-Arrived < .055) break;
				const auto* Set = Fighter->SelectedSet();
				if (!Set || Fighter->CurrentMove() != Set->GroundLight || !Hero->GetCharacterMovement()->IsMovingOnGround())
					return Fail(TEXT("Buffered light did not immediately open the ground combo after arrival"));
				bGroundCut = true;
			}
			if (Moon->Health->Health < InitialHealth) return Next();
			break;
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	ECase Trial = ECase::Chase;
	EStep Step = EStep::Prepare;
	FVector Origin = FVector::ZeroVector, Anchor = FVector::ZeroVector;
	double Start = 0.;
	double PeakHeight = 0., FirstTravel = -1., FrozenTime = 0., Arrived = 0.;
	float InitialHealth = 0.f;
	bool bWasPassive = false, bBlocked = false, bBuffered = false;
	bool bAirborne = false, bGroundCut = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostDemonHandTest, "Ghost.Combat.DemonHand.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostDemonHandTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_EclipseRival"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostDemonHandTests::FScenario(*this));
	return true;
}

#endif
