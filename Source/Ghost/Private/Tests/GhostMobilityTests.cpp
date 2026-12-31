#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/GhostAnimInstance.h"
#include "Animation/GhostBoneAnimInstance.h"
#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Framework/GhostPlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"
#include "UnrealClient.h"

// Deliver each physical edge once. Enhanced Input owns the hold, release and
// ordering with movement, even across ResetGym while two keys are still down.
class FGhostMobilityGym final : public IAutomationLatentCommand
{
	enum class ETrial { Hook, Tap, PadHold, KeyboardHold, Turn, Jump, ResetHeld, Lock };
	enum class EStep { Prepare, Ready, Hook, Run, Dodge, TapRecovery, Sprint, Fast, Release, Stop, Attack,
		Corner, Straight, Reverse, ExitPivot, FastStop, Settle, Jump, Flight, Land, Reset, Strafe, Guard };
	FAutomationTestBase& Test;
	ETrial Trial = ETrial::Hook;
	EStep Step = EStep::Prepare;
	TArray<FKey> Held;
	double Since = 0., PressedAt = 0.;
	bool bPassive = false;

public:
	explicit FGhostMobilityGym(FAutomationTestBase& InTest) : Test(InTest) {}

	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? Cast<AGhostPlayerController>(World->GetFirstPlayerController()) : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* Chain = Player ? Player->FindComponentByClass<UGhostGrappleComponent>() : nullptr;
		const auto* Anim = Player ? Cast<UGhostAnimInstance>(Player->GetMesh()->GetAnimInstance()) : nullptr;
		if (!Hero || !Enemy || !Enemy->Combat || !Chain || !Anim)
		{
			Test.AddError(TEXT("Mobility needs a combat gym, Ghost controller, grapple and locomotion instance"));
			return true;
		}

		const double Now = World->GetAudioTimeSeconds();
		const double Age = Now - Since;
		const double Speed = Player->GetVelocity().Size2D();
		const FName Move = Hero->CurrentMove();
		const bool bDodge = Move.ToString().Contains(TEXT(".Dodge."));
		const bool bRunning = !Player->IsSprinting() && !Hero->IsBusy() && FMath::Abs(Speed - 425.) < 20.;
		const FKey Action = Trial == ETrial::Hook ? EKeys::Gamepad_FaceButton_Right :
			Trial == ETrial::KeyboardHold ? EKeys::LeftShift : EKeys::Gamepad_RightShoulder;
		auto Key = [&](FKey Button, bool bDown)
		{
			if (bDown) Held.AddUnique(Button);
			else Held.Remove(Button);
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(Button, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f));
		};
		auto ReleaseAll = [&]()
		{
			while (!Held.IsEmpty()) Key(Held.Last(), false);
		};
		auto State = [&]()
		{
			return FString::Printf(TEXT("%s trial=%d step=%d stepMs=%.1f keyMs=%.1f speed=%.1f max=%.1f sprint=%d move=%s clip=%s gait=%d"),
				*Action.ToString(), int32(Trial), int32(Step), Age*1000., (Now-PressedAt)*1000., Speed,
				Player->GetCharacterMovement()->MaxWalkSpeed, int32(Player->IsSprinting()), *Move.ToString(),
				*Anim->ActiveClip.ToString(), int32(Anim->LocomotionState));
		};
		auto Log = [&](const TCHAR* Message)
		{
			Test.AddInfo(FString::Printf(TEXT("Mobility %s: %s"), Message, *State()));
		};
		static const bool bFrames = FParse::Param(FCommandLine::Get(), TEXT("GhostMobilityFrames"));
		if (bFrames && (Trial == ETrial::Turn || Trial == ETrial::Jump || Step == EStep::Hook))
		{
			const int32 Frame = FMath::RoundToInt(Age * 60.);
			if (Trial == ETrial::Turn)
			{
				auto* Mesh = Player->GetMesh();
				const auto Offset = Mesh->GetBoneLocation(TEXT("pelvis")) - Player->GetActorLocation();
				const auto Root = Mesh->GetBoneLocation(TEXT("root")) - Mesh->GetComponentLocation();
				Test.AddInfo(FString::Printf(TEXT("Travel %d.%02d %s offset=%.1f root=%.1f view=%.1f FOV=%.1f"),
					int32(Step), Frame, *Anim->ActiveClip.ToString(), Offset.Size2D(), Root.Size2D(),
					FVector::Dist2D(PC->PlayerCameraManager->GetCameraLocation(), Player->GetActorLocation()), PC->PlayerCameraManager->GetFOVAngle()));
			}
			if (Frame == 1 || Frame == 6 || Frame == 13 || Frame == 23)
			{
				const FString File = FString::Printf(TEXT("Step%d-%02d-%02d.png"), int32(Trial), int32(Step), Frame);
				FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("Mobility") / File, false, false);
			}
		}
		auto Finish = [&]()
		{
			ReleaseAll();
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			return true;
		};
		auto Fail = [&](const TCHAR* Message)
		{
			Test.AddError(FString::Printf(TEXT("Mobility %s: %s"), Message, *State()));
			return Finish();
		};
		auto Enter = [&](EStep Next) { Step = Next; Since = Now; };
		auto NextTrial = [&](ETrial Next)
		{
			ReleaseAll();
			Trial = Next;
			Enter(EStep::Prepare);
		};
		if (Step != EStep::Prepare && Age > 2.) return Fail(TEXT("timed out"));
		switch (Step)
		{
		case EStep::Prepare:
			if (Trial == ETrial::Hook)
			{
				bPassive = Enemy->IsPassive();
				if (!Cast<UGhostBoneAnimInstance>(Player->GetMesh()->GetPostProcessInstance()))
					return Fail(TEXT("movement balance has no post-process instance"));
			}
			Gym->ResetGym();
			Enemy->SetPassive(true);
			// Exercise B with the unmodified opening camera and opponent.
			if (Trial != ETrial::Hook)
			{
				PC->SetControlRotation(FRotator(-8,0,0));
				Enemy->SetActorLocation(Player->GetActorLocation() + (Trial == ETrial::Lock ? FVector(1300,0,0) : FVector(0,950,0)));
				if (Trial == ETrial::Lock) Key(EKeys::Gamepad_RightThumbstick, true);
			}
			Enter(EStep::Ready);
			break;
		case EStep::Ready:
			if (Age < .12 || !Player->GetCharacterMovement()->IsMovingOnGround()) break;
			if (Trial == ETrial::Hook)
			{
				PressedAt = Now;
				Key(Action, true);
				Enter(EStep::Hook);
			}
			else
			{
				Key(EKeys::W, true);
				Enter(EStep::Run);
			}
			break;
		case EStep::Hook:
			if (bDodge || Player->IsSprinting()) return Fail(TEXT("B triggered dodge or sprint"));
			if (!Chain->Pulling()) break;
			Log(TEXT("B launched the hook"));
			NextTrial(ETrial::Tap);
			break;
		case EStep::Run:
			if (Player->IsSprinting()) return Fail(TEXT("W alone entered sprint"));
			if (!bRunning) break;
			PressedAt = Now;
			Key(Action, true);
			Enter(EStep::Dodge);
			break;
		case EStep::Dodge:
			if (Chain->Pulling() || Player->IsSprinting()) return Fail(TEXT("expected a dodge first"));
			if (Age > .12 + World->GetDeltaSeconds()) return Fail(TEXT("dodge waited for a hold"));
			if (!bDodge) break;
			Log(TEXT("dodge began"));
			if (Trial == ETrial::Tap)
			{
				Key(Action, false);
				Enter(EStep::TapRecovery);
			}
			else Enter(EStep::Sprint);
			break;
		case EStep::TapRecovery:
			if (Player->IsSprinting()) return Fail(TEXT("tap latched sprint while W stayed down"));
			if (Age < .7 || !bRunning) break;
			Log(TEXT("tap returned to ordinary run"));
			NextTrial(ETrial::PadHold);
			break;
		case EStep::Sprint:
			if (Now - PressedAt > .55 + World->GetDeltaSeconds()) return Fail(TEXT("late sprint handoff"));
			if (!Player->IsSprinting()) break;
			if (Now - PressedAt < .22) return Fail(TEXT("sprint began before the hold threshold"));
			if (Anim->ActiveClip != TEXT("AS_Dodge_to_Run_Fast_F_0_Seq_Locked")) return Fail(TEXT("missing dodge-to-run"));
			Log(TEXT("hold entered sprint"));
			Enter(EStep::Fast);
			break;
		case EStep::Fast:
			if (!Player->IsSprinting()) return Fail(TEXT("lost sprint with both keys held"));
			if (FVector::Dist2D(Player->GetMesh()->GetBoneLocation(TEXT("root")), Player->GetMesh()->GetComponentLocation()) > 3.)
				return Fail(TEXT("transition moved the skeleton off its capsule"));
			if (Age < .26 || FMath::Abs(Speed - 720.) > 25.) break;
			if (Anim->ActiveClip != TEXT("AS_Run_Fast_Loop_Seq")) return Fail(TEXT("missing fast loop"));
			if (Anim->TravelBalance().Lean.X < 3. || Anim->TravelBalance().Shift.Z >= 0.)
				return Fail(TEXT("missing forward weight shift"));
			Log(TEXT("at sprint speed"));
			if (Trial == ETrial::Turn || Trial == ETrial::Jump || Trial == ETrial::Lock)
			{
				Key(EKeys::W, false);
				Key(EKeys::D, true);
				Enter(Trial == ETrial::Lock ? EStep::Strafe : EStep::Corner);
			}
			else if (Trial == ETrial::ResetHeld)
			{
				Gym->ResetGym();
				if (Player->IsSprinting()) return Fail(TEXT("ResetGym left sprint active"));
				Enter(EStep::Reset);
			}
			else
			{
				Key(Action, false);
				Enter(EStep::Release);
			}
			break;
		case EStep::Release:
			if (bDodge) return Fail(TEXT("release fired a second dodge"));
			if (Age < .15 || !bRunning) break;
			Log(TEXT("release restored ordinary run"));
			if (Trial == ETrial::KeyboardHold) NextTrial(ETrial::Turn);
			else
			{
				Key(EKeys::W, false);
				Enter(EStep::Stop);
			}
			break;
		case EStep::Stop:
			if (Anim->LocomotionState != EGhostLocomotionState::Stop) break;
			Log(TEXT("stop began"));
			Key(EKeys::LeftMouseButton, true);
			Enter(EStep::Attack);
			break;
		case EStep::Attack:
			if (Age > .12 + World->GetDeltaSeconds()) return Fail(TEXT("stop blocked the attack"));
			if (Move.IsNone()) break;
			if (Move != TEXT("Katana.Ground.Light01")) return Fail(TEXT("unexpected attack out of stop"));
			Log(TEXT("light interrupted stop"));
			NextTrial(ETrial::KeyboardHold);
			break;
		case EStep::Corner:
			if (Anim->ActiveClip != TEXT("AS_Run_Fast_Lean_R_Loop_Seq") || Anim->TravelBalance().Twist < 2.f) break;
			Log(TEXT("banked right"));
			Enter(EStep::Straight);
			break;
		case EStep::Straight:
			if (Speed < 690. || Player->GetActorForwardVector().Y < .98 || Anim->TravelBalance().Lean.Y < 2.) break;
			if (Trial == ETrial::Jump)
			{
				Key(EKeys::Gamepad_FaceButton_Bottom, true);
				Enter(EStep::Jump);
				break;
			}
			Key(EKeys::D, false);
			Key(EKeys::A, true);
			Enter(EStep::Reverse);
			break;
		case EStep::Reverse:
			if (Anim->LocomotionState != EGhostLocomotionState::Pivot) break;
			if (!Anim->ActiveClip.ToString().StartsWith(TEXT("AS_Run_Fast_Turn_"))) return Fail(TEXT("missing pivot"));
			Log(TEXT("pivoted"));
			Enter(EStep::ExitPivot);
			break;
		case EStep::ExitPivot:
			if (Anim->LocomotionState != EGhostLocomotionState::Loop || Speed < 690. || Player->GetActorForwardVector().Y > -.98) break;
			Key(EKeys::A, false);
			Enter(EStep::FastStop);
			break;
		case EStep::FastStop:
			if (Anim->ActiveClip != TEXT("AS_Run_Fast_Stop_Seq")) break;
			if (Player->IsSprinting() || Speed < 100.) return Fail(TEXT("late braking plant"));
			Log(TEXT("fast stop began"));
			Enter(EStep::Settle);
			break;
		case EStep::Settle:
			if (Age < .7 || Speed > 2. || Anim->LocomotionState != EGhostLocomotionState::Idle) break;
			if (Player->GetActorForwardVector().Y > -.98) return Fail(TEXT("braking rotated back to camera"));
			Log(TEXT("stopped on last heading"));
			NextTrial(ETrial::Jump);
			break;
		case EStep::Jump:
			if (!Player->GetCharacterMovement()->IsFalling()) break;
			Key(EKeys::Gamepad_FaceButton_Bottom, false);
			Log(TEXT("jumped on last heading"));
			Enter(EStep::Flight);
			break;
		case EStep::Flight:
			if (Player->GetActorForwardVector().Y < .97) return Fail(TEXT("jump snapped toward camera"));
			if (!Player->GetCharacterMovement()->IsMovingOnGround()) break;
			if (Anim->ActiveClip != TEXT("AS_Jump_to_Run_Fast_F_0_Seq")) return Fail(TEXT("missing fast landing"));
			Log(TEXT("landed at speed"));
			Enter(EStep::Land);
			break;
		case EStep::Land:
			if (Age < .13 && Anim->LocomotionState != EGhostLocomotionState::Land) return Fail(TEXT("lost landing"));
			if (Anim->LocomotionState == EGhostLocomotionState::Start) return Fail(TEXT("restarted after landing"));
			if (Anim->ActiveClip != TEXT("AS_Run_Fast_Loop_Seq")) break;
			NextTrial(ETrial::ResetHeld);
			break;
		case EStep::Reset:
			if (Player->IsSprinting() || bDodge) return Fail(TEXT("held input reactivated after ResetGym"));
			if (Age < .7) break;
			Log(TEXT("reset stayed clear without a new key press"));
			NextTrial(ETrial::Lock);
			break;
		case EStep::Strafe:
			if (Age < .38) break;
			if (Player->FindComponentByClass<UGhostTargetingComponent>()->GetLockedTarget() != Enemy ||
				!Player->IsSprinting() || Speed < 640. || Player->GetActorForwardVector().Dot(
					(Enemy->GetActorLocation()-Player->GetActorLocation()).GetSafeNormal2D()) < .95 ||
				Anim->ActiveClip == TEXT("AS_Run_Fast_Loop_Seq")) return Fail(TEXT("lost locked strafe"));
			Log(TEXT("sprinted around lock"));
			Key(EKeys::Gamepad_LeftShoulder, true);
			Enter(EStep::Guard);
			break;
		case EStep::Guard:
			if (Age < .32) break;
			if (!Player->FindComponentByClass<UGhostGuardComponent>()->IsHolding() || Speed > 210. || Player->IsSprinting())
				return Fail(TEXT("guard did not take sprint priority"));
			Log(TEXT("guard took over"));
			return Finish();
		}
		return false;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostMobilityTest, "Ghost.Combat.Mobility.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostMobilityTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FGhostMobilityGym(*this));
	return true;
}

#endif
