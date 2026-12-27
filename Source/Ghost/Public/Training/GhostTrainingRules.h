#pragma once
#include "Training/GhostTrainingComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

namespace GhostPractice
{
	inline const FGhostTrainingOptions* Active(const UWorld* World)
	{
		const auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		const auto* Training = Pawn ? Pawn->FindComponentByClass<UGhostTrainingComponent>() : nullptr;
		return Training && Training->IsActive() ? &Training->Settings() : nullptr;
	}
}
