#if WITH_DEV_AUTOMATION_TESTS

#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Engine/World.h"
#include "Framework/GhostPlayerController.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

// Send key edges through the controller and IMC_Combat. Leave processing,
// attack collection and the end-of-input flush entirely to the game.
class FGhostMappedInputGym final : public IAutomationLatentCommand
{
	FAutomationTestBase& Test;
	enum class EStep { Prepare, Ready, Cut, Swap, Follow };
	EStep Step = EStep::Prepare;
	bool bPad = false, bPassive = false, bLight = false, bWheel = false;
	double Started = 0.;
public:
	explicit FGhostMappedInputGym(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? Cast<AGhostPlayerController>(World->GetFirstPlayerController()) : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		if (!Hero || !Enemy)
		{
			Test.AddError(TEXT("Missing gym, Ghost controller or hero"));
			return true;
		}
		const FKey Light = bPad ? EKeys::Gamepad_FaceButton_Left : EKeys::LeftMouseButton;
		const FKey Cycle = bPad ? EKeys::Gamepad_DPad_Right : EKeys::MouseScrollDown;
		auto Key = [PC](FKey Button, bool bDown)
		{
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(Button, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f));
		};
		if (bLight) { Key(Light, false); bLight = false; }
		if (bWheel) { Key(Cycle, false); bWheel = false; }
		auto Finish = [&]()
		{
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			return true;
		};
		const FName ID = Hero->CurrentMove();
		const double Now = World->GetTimeSeconds();
		if (Step != EStep::Prepare && Now - Started > 3.)
		{
			Test.AddError(FString::Printf(TEXT("Mapped %s + %s timed out in step %d, %s"),
				*Light.ToString(), *Cycle.ToString(), int32(Step), *Hero->DebugString()));
			return Finish();
		}
		switch (Step)
		{
		case EStep::Prepare:
			if (!bPad) bPassive = Enemy->IsPassive();
			Gym->ResetGym();
			Enemy->SetPassive(true);
			Enemy->SetActorLocation(Player->GetActorLocation() + FVector(1400,0,0));
			Started = Now;
			Step = EStep::Ready;
			break;
		case EStep::Ready:
			if (Now - Started < .08) break;
			Test.AddInfo(FString::Printf(TEXT("Mapped light %s, swap %s"), *Light.ToString(), *Cycle.ToString()));
			Key(Light, true);
			bLight = true;
			Step = EStep::Cut;
			break;
		case EStep::Cut:
			if (ID.IsNone()) break;
			if (ID != TEXT("Katana.Ground.Light01"))
			{
				Test.AddError(FString::Printf(TEXT("Expected an opening cut, got %s"), *ID.ToString()));
				return Finish();
			}
			if (Hero->GetFrame() < 7.f) break;
			// Opposite hardware edge orders, both within a single input pass.
			Key(bPad ? Cycle : Light, true);
			Key(bPad ? Light : Cycle, true);
			bLight = bWheel = true;
			Step = EStep::Swap;
			break;
		case EStep::Swap:
			if (ID == TEXT("Katana.Ground.Light01")) break;
			if (!Test.TestEqual(TEXT("Swap precedes the second light"), ID, FName(TEXT("Fist.Swap")))) return Finish();
			Step = EStep::Follow;
			break;
		case EStep::Follow:
			if (ID == TEXT("Fist.Swap")) break;
			if (!Test.TestEqual(TEXT("The same-frame light becomes the right jab"), ID, FName(TEXT("Fist.JabR"))) || bPad)
				return Finish();
			bPad = true;
			Step = EStep::Prepare;
			break;
		}
		return false;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostMappedInputTest, "Ghost.Combat.MappedInput.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostMappedInputTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FGhostMappedInputGym(*this));
	return true;
}

#endif
