// Copyright Epic Games, Inc. All Rights Reserved.


#include "Framework/GhostPlayerController.h"
#include "Combat/GhostCombatComponent.h"
#include "Training/GhostLabPanel.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "InputMappingContext.h"
#include "Blueprint/UserWidget.h"
#include "Ghost/Ghost.h"
#include "Widgets/Input/SVirtualJoystick.h"

bool AGhostPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	if (GetPawn())
		if (auto* Panel = GetPawn()->FindComponentByClass<UGhostLabPanel>(); Panel && Panel->Handle(Params.Key, Params.Event, Params.AmountDepressed))
			return true;
	return Super::InputKey(Params);
}

void AGhostPlayerController::PostProcessInput(const float DeltaTime, const bool bGamePaused)
{
	Super::PostProcessInput(DeltaTime, bGamePaused);
	if (GetPawn() && !bGamePaused)
		if (auto* Combat = GetPawn()->FindComponentByClass<UGhostCombatComponent>()) Combat->FlushPlayerAttack();
}

void AGhostPlayerController::BeginPlay()
{
	Super::BeginPlay();

	// only spawn touch controls on local player controllers
	if (IsLocalPlayerController() && ShouldUseTouchControls())
	{
		// spawn the mobile controls widget
		MobileControlsWidget = CreateWidget<UUserWidget>(this, MobileControlsWidgetClass);

		if (MobileControlsWidget)
		{
			// add the controls to the player screen
			MobileControlsWidget->AddToPlayerScreen(0);

		} else {

			UE_LOG(LogGhost, Error, TEXT("Could not spawn mobile controls widget."));

		}

	}
}

void AGhostPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	// only add IMCs for local player controllers
	if (IsLocalPlayerController())
	{
		// Add Input Mapping Contexts
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(GetLocalPlayer()))
		{
			for (UInputMappingContext* CurrentContext : DefaultMappingContexts)
			{
				Subsystem->AddMappingContext(CurrentContext, 0);
			}

			// only add these IMCs if we're not using mobile touch input
			if (!ShouldUseTouchControls())
			{
				for (UInputMappingContext* CurrentContext : MobileExcludedMappingContexts)
				{
					Subsystem->AddMappingContext(CurrentContext, 0);
				}
			}
		}
	}
}

bool AGhostPlayerController::ShouldUseTouchControls() const
{
	// are we on a mobile platform? Should we force touch?
	return SVirtualJoystick::ShouldDisplayTouchInterface() || bForceTouchControls;
}
