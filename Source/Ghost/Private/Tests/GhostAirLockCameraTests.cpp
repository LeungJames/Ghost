#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SceneView.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"
#include "UnrealClient.h"

namespace GhostAirLockCameraTests
{
// Project through the final perspective camera, including impact and shoulder
// modifiers. This also works without a scene viewport in a NullRHI client.
struct FVerticalMargins
{
	double Head = 1., Feet = 1.;

	void Sample(const ACharacter& Actor, const FMinimalViewInfo& POV, double ProjectionY)
	{
		const FVector Extent = FVector::UpVector * Actor.GetSimpleCollisionHalfHeight();
		auto Y = [&](const FVector& Point, double Behind)
		{
			const FVector Local = POV.Rotation.UnrotateVector(Point - POV.Location);
			if (Local.X <= 1. || ProjectionY <= 0.) return Behind;
			return .5 - .5 * ProjectionY * Local.Z / Local.X;
		};
		Head = FMath::Min(Head, Y(Actor.GetActorLocation() + Extent, -1.));
		Feet = FMath::Min(Feet, 1. - Y(Actor.GetActorLocation() - Extent, 2.));
	}
};

enum class EStep { Setup, Settle, Acquire, Launch, Flight, Recover, Align, Overhead, Finish };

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
		auto* Aim = Player ? Player->FindComponentByClass<UGhostTargetingComponent>() : nullptr;
		if (!Enemy || !Enemy->Combat || !Enemy->Health || !Hero || !Hero->MoveSet || !Aim ||
			!PC->PlayerCameraManager || !PC->GetLocalPlayer() || !World->GetMapName().EndsWith(TEXT("Lvl_EclipseRival")))
		{
			Test.AddError(TEXT("Expected the Eclipse rival gym, player and final camera"));
			return true;
		}

		const double Now = World->GetAudioTimeSeconds();
		const double Age = Now - Since;
		const auto& POV = PC->PlayerCameraManager->GetCameraCacheView();
		int32 W = 0, H = 0;
		PC->GetViewportSize(W,H);
		const double Aspect = !POV.bConstrainAspectRatio && W > 0 && H > 0 ? double(W) / H :
			POV.AspectRatio > 0.f ? double(POV.AspectRatio) : 16. / 9.;
		auto SamplePair = [&]()
		{
			// Verify against the engine's actual projection including the local
			// player's choice of axis, independently of the camera framing math.
			FMinimalViewInfo View = POV;
			FSceneViewProjectionData Data;
			const FIntRect Rect(0, 0, W > 0 ? W : 1280, H > 0 ? H : 720);
			Data.SetViewRectangle(Rect);
			FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(View,
				PC->GetLocalPlayer()->AspectRatioAxisConstraint, Rect, Data);
			PlayerMargins.Sample(*Player,POV,Data.ProjectionMatrix.M[1][1]);
			EnemyMargins.Sample(*Enemy,POV,Data.ProjectionMatrix.M[1][1]);
		};
		const double Distance = FVector::Dist(POV.Location, Player->GetActorLocation());
		const FVector Offset = Enemy->GetActorLocation() - Player->GetActorLocation();
		auto* Motion = Enemy->GetCharacterMovement();
		auto Enter = [&](EStep Next) { Step = Next; Since = Now; };
		auto Finish = [&]()
		{
			Hero->ReleaseLaunch();
			if (Step >= EStep::Overhead) Motion->SetMovementMode(MOVE_Walking);
			Gym->ResetGym();
			Enemy->SetPassive(bWasPassive);
			return true;
		};
		auto Capture = [&](const TCHAR* Stage)
		{
			if (bFrames) FScreenshotRequest::RequestScreenshot(
				FPaths::ProjectSavedDir() / TEXT("AirLock") / Stage, false, false);
		};
		if (Step != EStep::Setup && (Age > 5. || GetCurrentRunTime() > (bFilm ? 120. : 25.)))
		{
			Test.AddError(FString::Printf(TEXT("Air lock timeout at step %d: %s / %s, height %.1f, gap %.1f"),
				int32(Step), *Hero->DebugString(), *Enemy->Combat->DebugString(), Offset.Z, Offset.Size2D()));
			return Finish();
		}
		if (Step >= EStep::Acquire)
		{
			++LockedSamples;
			if (Aim->GetLockedTarget() != Enemy) ++LostLock;
			if (!Player->GetCharacterMovement()->IsMovingOnGround()) ++OffGround;
		}
		if (Step == EStep::Launch || Step == EStep::Flight || Step == EStep::Recover)
		{
			SamplePair();
			if (Offset.Z > Peak)
			{
				Peak = Offset.Z;
				PeakGap = Offset.Size2D();
				PeakPitch = POV.Rotation.Pitch;
				PeakFOV = POV.FOV;
				PeakDistance = Distance;
			}
		}

		switch (Step)
		{
		case EStep::Setup:
			bWasPassive = Enemy->IsPassive();
			Gym->ResetGym();
			Enemy->SetPassive(true);
			if (bFrames || bFilm) IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir() / TEXT("AirLock/Film")), true);
			// Approach from behind. A ready rival can brace against frontal
			// launchers, which would exercise guard resistance instead of framing.
			Player->SetActorLocationAndRotation(FVector(-55,0,Player->GetSimpleCollisionHalfHeight()+2.f),
				FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
			Enemy->SetActorLocationAndRotation(FVector(55,0,Enemy->GetSimpleCollisionHalfHeight()+2.f),
				FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
			PC->SetControlRotation(FRotator(-12,-32,0));
			Enter(EStep::Settle);
			break;
		case EStep::Settle:
			if (Age < .2) break;
			Aim->ToggleLock();
			if (!Test.TestTrue(TEXT("Acquire the grounded rival"), Aim->GetLockedTarget() == Enemy)) return Finish();
			Enter(EStep::Acquire);
			break;
		case EStep::Acquire:
			if (Age < .9) break;
			BasePitch = POV.Rotation.Pitch;
			BaseFOV = POV.FOV;
			BaseDistance = Distance;
			Test.AddInfo(FString::Printf(TEXT("AirLock ground aspect %.3f (%dx%d), gap %.1f, pitch %.1f FOV %.1f distance %.1f"),
				Aspect,W,H,Offset.Size2D(),BasePitch,BaseFOV,BaseDistance));
			Capture(TEXT("00-Locked.png"));
			Hero->SubmitCommand(EGhostCommand::Launch);
			Hero->ReleaseLaunch(); // A held launcher would take the player into a chase.
			if (!Test.TestEqual(TEXT("Start the katana launcher"), Hero->CurrentMove(), FName(TEXT("Katana.Ground.Launcher"))))
				return Finish();
			Enter(EStep::Launch);
			break;
		case EStep::Launch:
			if (!Motion->IsFalling() || Motion->Velocity.Z <= 0.) break;
			if (!Test.TestTrue(TEXT("The launcher hit the locked rival"), Enemy->Health->Health < Enemy->Health->MaxHealth))
				return Finish();
			Capture(TEXT("01-Contact.png"));
			Enter(EStep::Flight);
			break;
		case EStep::Flight:
			++AirSamples;
			if (Motion->IsMovingOnGround())
			{
				Capture(TEXT("05-Landed.png"));
				Test.AddInfo(FString::Printf(TEXT("AirLock flight %.3fs, %d samples, peak %.1f cm, gap at peak %.1f cm, pitch %.1f FOV %.1f distance %.1f"),
					Age,AirSamples,Peak,PeakGap,PeakPitch,PeakFOV,PeakDistance));
				Enter(EStep::Recover);
			}
			else if (!bRising && Offset.Z > 140.)
			{
				bRising = true;
				Capture(TEXT("02-Rising.png"));
			}
			else if (bRising && !bApex && Motion->Velocity.Z <= 0.)
			{
				bApex = true;
				Capture(TEXT("03-Apex.png"));
			}
			else if (bApex && !bDescending && Offset.Z < Peak * .55)
			{
				bDescending = true;
				Capture(TEXT("04-Falling.png"));
			}
			break;
		case EStep::Recover:
			if (Age < 1.) break;
			Capture(TEXT("06-Recovered.png"));
			if (bFilm) Test.AddInfo(FString::Printf(TEXT("AirLock film: %d frames"), FilmIndex));
			Test.AddInfo(FString::Printf(TEXT("AirLock minimum vertical margins: hero head %.4f feet %.4f, rival head %.4f feet %.4f; lost lock %d/%d, hero off ground %d"),
				PlayerMargins.Head,PlayerMargins.Feet,EnemyMargins.Head,EnemyMargins.Feet,LostLock,LockedSamples,OffGround));
			Test.AddInfo(FString::Printf(TEXT("AirLock recovered pitch %.1f FOV %.1f distance %.1f, final gap %.1f cm"),
				POV.Rotation.Pitch,POV.FOV,Distance,Offset.Size2D()));
			Test.TestTrue(TEXT("Close launch reached its apex and descended"), bDescending && AirSamples >= 6 && Peak >= 180. && PeakGap < 160.);
			Test.TestEqual(TEXT("The same target stayed locked"), LostLock, 0);
			Test.TestEqual(TEXT("Player stayed grounded"), OffGround, 0);
			Test.TestTrue(TEXT("Locked rival's head stayed below the top edge"), EnemyMargins.Head >= 0.);
			Test.TestTrue(TEXT("Locked rival's feet stayed above the bottom edge"), EnemyMargins.Feet >= 0.);
			Test.TestTrue(TEXT("Grounded player's head and feet stayed in frame"), PlayerMargins.Head >= 0. && PlayerMargins.Feet >= 0.);
			Test.TestTrue(TEXT("Rival and camera returned to ground framing"), Motion->IsMovingOnGround() && FMath::Abs(Offset.Z) < 10. &&
				FMath::Abs(FRotator::NormalizeAxis(POV.Rotation.Pitch-BasePitch)) < 4. &&
				FMath::Abs(POV.FOV-BaseFOV) < 3. && FMath::Abs(Distance-BaseDistance) < 35.);
			Enter(EStep::Align);
			break;
		case EStep::Align:
			// The ordinary launcher leaves a horizontal gap. Also hold the rival
			// directly overhead, where the lock has no horizontal bearing.
			Motion->StopMovementImmediately();
			Motion->DisableMovement();
			Enemy->SetActorLocation(Player->GetActorLocation()+FVector::UpVector*Peak,false,nullptr,ETeleportType::TeleportPhysics);
			CameraYaw = POV.Rotation.Yaw;
			Enter(EStep::Overhead);
			break;
		case EStep::Overhead:
			YawChange = FMath::Max(YawChange, FMath::Abs(FRotator::NormalizeAxis(POV.Rotation.Yaw-CameraYaw)));
			if (Age < .45) break;
			Capture(TEXT("07-Overhead.png"));
			Test.AddInfo(FString::Printf(TEXT("AirLock overhead gap %.1f cm, peak yaw drift %.2f degrees"), Offset.Size2D(), YawChange));
			Test.TestTrue(TEXT("A target directly above the hero does not spin the camera"),
				Offset.Size2D() < 1. && Offset.Z > 180. && Aim->GetLockedTarget() == Enemy && YawChange < 3.);
			SamplePair();
			Test.TestTrue(TEXT("Overhead target and hero fit together"), EnemyMargins.Head >= 0. && PlayerMargins.Feet >= 0.);
			Enter(EStep::Finish);
			break;
		case EStep::Finish:
			return Finish();
		}
		if (bFilm && ((Step == EStep::Acquire && Age > .55) || (Step >= EStep::Launch && Step <= EStep::Recover)))
		{
			const FString File = FString::Printf(TEXT("AirLock/Film/Camera-%04d.png"), FilmIndex++);
			FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / File, false, false);
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	const bool bFilm = FParse::Param(FCommandLine::Get(),TEXT("GhostAirLockFilm"));
	const bool bFrames = !bFilm && FParse::Param(FCommandLine::Get(),TEXT("GhostAirLockFrames"));
	int32 FilmIndex = 0;
	EStep Step = EStep::Setup;
	FVerticalMargins PlayerMargins, EnemyMargins;
	double Since = 0., BasePitch = 0., BaseFOV = 0., BaseDistance = 0.;
	double Peak = 0., PeakGap = 0., PeakPitch = 0., PeakFOV = 0., PeakDistance = 0.;
	double CameraYaw = 0., YawChange = 0.;
	int32 LockedSamples = 0, LostLock = 0, OffGround = 0, AirSamples = 0;
	bool bWasPassive = false, bRising = false, bApex = false, bDescending = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostAirLockCameraGymTest, "Ghost.Combat.AirLockCamera.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostAirLockCameraGymTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_EclipseRival"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostAirLockCameraTests::FGymScenario(*this));
	return true;
}

#endif
