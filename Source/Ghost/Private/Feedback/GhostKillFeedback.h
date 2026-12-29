#pragma once

#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Training/GhostGymGameMode.h"

namespace GhostFeedback
{
	enum class EKillBeat : uint8 { None, MidFight, Finish, Invalid };

	// Damage is already committed when both consumers run. The last victim in
	// a sweep can upgrade the same window, even when it was a detached cast.
	inline EKillBeat KillBeat(const AActor& Hero, const FGhostResolvedHit& Hit)
	{
		if (!Hit.bKilled) return EKillBeat::None;
		if (!IsValid(Hit.Contact.Attacker.Get()) || !IsValid(Hit.Contact.Victim.Get())) return EKillBeat::Invalid;
		const auto* Gym = Hero.GetWorld()->GetAuthGameMode<AGhostGymGameMode>();
		if (Hit.Contact.Attacker.Get() == &Hero && Gym && Gym->IsHorde() && Gym->AliveCount() > 0)
			return EKillBeat::MidFight;
		return EKillBeat::Finish;
	}
}
