#include "Training/GhostLabPanel.h"
#include "Training/GhostCombatRecorder.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostGymHUD.h"
#include "Training/GhostTrainingComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"

UGhostLabPanel::UGhostLabPanel()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.bTickEvenWhenPaused = true;
}

void UGhostLabPanel::BeginPlay()
{
	Super::BeginPlay();
	Lab = GetOwner()->FindComponentByClass<UGhostTrainingComponent>();
	Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>();
	Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
}

void UGhostLabPanel::EndPlay(const EEndPlayReason::Type Reason)
{
	if (bOwnPause && GetWorld() && !GetWorld()->bIsTearingDown) UGameplayStatics::SetGamePaused(this,false);
	Super::EndPlay(Reason);
}

void UGhostLabPanel::Toggle()
{
	if (bOpen)
	{
		bOpen = false;
		if (bOwnPause) UGameplayStatics::SetGamePaused(this,false);
		bOwnPause = false;
		return;
	}
	if (UGameplayStatics::IsGamePaused(this) || UGhostExecutionComponent::Occupied(GetOwner())) return;
	bOpen = bOwnPause = UGameplayStatics::SetGamePaused(this,true);
	Page = Recorder->Recent().IsEmpty() ? 1 : 0;
	Cursor = 0;
	Error.Reset();
}

void UGhostLabPanel::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (bQuick)
	{
		PollStick();
		return;
	}
	if (ViewDown>=0. && GetWorld()->GetRealTimeSeconds()-ViewDown >= .4)
	{
		ViewDown = -1.;
		SetComponentTickEnabled(false);
		Toggle();
	}
}

int32 UGhostLabPanel::Count() const
{
	switch (Page)
	{
	case 0: return FMath::Max(1,Recorder->Recent().Num());
	case 1: return int32(EGhostLesson::Count);
	case 2: return 16;
	default: return FMath::Clamp(Recorder->Inputs().Num(),1,10);
	}
}

void UGhostLabPanel::Adjust(int32 Direction)
{
	auto& O = Lab->Options;
	auto Step = [Direction](int32& I,int32 Size){ I = (I+Size+Direction)%Size; };
	if (Page!=2) return;
	switch (Cursor)
	{
	case 0: Step(O.Mode,4); break;
	case 1: Step(O.Health,3); break;
	case 2: Step(O.Distance,5); break;
	case 3: Step(O.Angle,3); break;
	case 4: Step(O.Speed,4); break;
	case 5: Step(O.Hint,4); break;
	case 6: Step(O.Variation,4); break;
	case 7: O.bFullCombo = !O.bFullCombo; break;
	case 8: O.bHeat = !O.bHeat; break;
	case 9: O.bParty = !O.bParty; break;
	case 10: O.bChain = !O.bChain; break;
	case 11: O.bFrames = !O.bFrames; break;
	case 12: O.bTraces = !O.bTraces; break;
	case 13: O.bResources = !O.bResources; break;
	case 14: Step(O.Drill,int32(EGhostLesson::Count)); break;
	case 15:
		// The training HUD lives here so no combat key has to carry it. Both the
		// gym HUD and the eclipse overlay own the same display mode.
		if (auto* PC = GetWorld()->GetFirstPlayerController())
			if (auto* Hud = Cast<AGhostGymHUD>(PC->GetHUD())) Hud->CycleMode(Direction);
		break;
	}
}

void UGhostLabPanel::Act(bool Demo)
{
	bool Started = false;
	if (Page==0)
	{
		const auto& History = Recorder->Recent();
		if (!History.IsValidIndex(History.Num()-1-Cursor)) return;
		const auto Event = History[History.Num()-1-Cursor];
		Started = Lab->StartRecent(Event,Demo);
	}
	else if (Page==1) Started = Lab->StartDrill(Cursor,Demo);
	else if (Page==2) Started = Demo ? Lab->StartDrill(Lab->Options.Drill,true) : Lab->StartFree();
	else return;
	if (Started) Toggle();
	else Error = TEXT("无法开始练习，请重置后重试");
}

bool UGhostLabPanel::Handle(FKey Key, EInputEvent Event, float Amount)
{
	if (!Gym.IsValid() || Gym->IsHorde() || !Lab || !Recorder) return false;
	const bool Press = Event==IE_Pressed;
	// A button used to dismiss the menu can still send repeats and a release
	// after the world resumes. Don't leak any of that press to Enhanced Input.
	if (Event == IE_Released && MenuKeys.Remove(Key)) return true;
	if (Event == IE_Repeat && MenuKeys.Contains(Key)) return true;
	if (Press) MenuKeys.Remove(Key);
	if (Event == IE_Axis && (Key == EKeys::Gamepad_LeftX || Key == EKeys::Gamepad_LeftY))
	{
		(Key == EKeys::Gamepad_LeftX ? Stick.X : Stick.Y) = Amount;
		if (Stick.GetAbsMax() <= .25)
		{
			bStickHeld = false;
			StickStep = FIntPoint::ZeroValue;
		}
		if (bQuick || bStickHeld) return true;
	}
	if (bQuick || (!bOpen && (Key == EKeys::P || Key == EKeys::Gamepad_Special_Right) &&
		Lab->SupportsQuick() && !Lab->IsActive()))
	{
		if (Press)
		{
			MenuKeys.Add(Key);
			bGamepad = Key.IsGamepadKey();
			if (bQuick) QuickKey(Key);
			else OpenQuick();
		}
		return true;
	}
	if (!bOpen && Key == EKeys::H && Lab->SupportsQuick())
	{
		if (Press)
			if (auto* PC = GetWorld()->GetFirstPlayerController())
				if (auto* HUD = Cast<AGhostGymHUD>(PC->GetHUD())) HUD->ToggleTrainingOverlay();
		return true;
	}
	if (Key==EKeys::Gamepad_Special_Left)
	{
		if (Press)
		{
			if (bOpen) Toggle();
			else { ViewDown = GetWorld()->GetRealTimeSeconds(); SetComponentTickEnabled(true); }
		}
		else if (Event==IE_Released && ViewDown>=0.)
		{
			const bool Long = GetWorld()->GetRealTimeSeconds()-ViewDown>=.4;
			ViewDown = -1.;
			SetComponentTickEnabled(false);
			if (Long) Toggle();
			else if (Lab->SupportsQuick() && !Lab->IsActive()) Lab->ToggleQuickDummy();
			else if (!Lab->IsDrilling()) Gym->ToggleEnemy();
		}
		return true;
	}
	if (Key==EKeys::I)
	{
		if (Press) Toggle();
		return true;
	}
	if (!bOpen) return false;
	if (!Press && Event!=IE_Repeat) return Event!=IE_Released;
	Error.Reset();
	if (Press && (Key==EKeys::BackSpace || Key==EKeys::Gamepad_FaceButton_Right)) Toggle();
	else if (Press && (Key==EKeys::R || Key==EKeys::Gamepad_Special_Right))
	{
		if (!Lab->Retry()) Gym->ResetGym();
		Toggle();
	}
	else if (Press && (Key==EKeys::F || Key==EKeys::Gamepad_FaceButton_Top))
	{
		Lab->Stop();
		Toggle();
	}
	else if (Press && (Key==EKeys::Enter || Key==EKeys::Gamepad_FaceButton_Bottom)) Act(false);
	else if (Press && (Key==EKeys::D || Key==EKeys::Gamepad_FaceButton_Left)) Act(true);
	else if (Key==EKeys::Tab || Key==EKeys::Gamepad_RightShoulder || Key==EKeys::Gamepad_LeftShoulder)
	{
		// LB/RB also raise/ignite in combat. While the panel is open the game is
		// paused, so the same buttons are reused as page keys by design.
		if (Press) { Page=(Page+(Key==EKeys::Gamepad_LeftShoulder?3:1))%4; Cursor=0; }
	}
	else if (Key==EKeys::Up || Key==EKeys::Gamepad_DPad_Up || Key==EKeys::MouseScrollUp) Cursor=(Cursor+Count()-1)%Count();
	else if (Key==EKeys::Down || Key==EKeys::Gamepad_DPad_Down || Key==EKeys::MouseScrollDown) Cursor=(Cursor+1)%Count();
	else if (Key==EKeys::Left || Key==EKeys::Gamepad_DPad_Left) Adjust(-1);
	else if (Key==EKeys::Right || Key==EKeys::Gamepad_DPad_Right) Adjust(1);
	return true;
}
