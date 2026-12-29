#pragma once

#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostThreat.h"

namespace GhostMelee
{
	inline const FName Fast1(TEXT("Enemy.Fast1"));
	inline const FName Fast2(TEXT("Enemy.Fast2"));
	inline const FName FinishFast(TEXT("Enemy.FinishFast"));
	inline const FName FinishSlow(TEXT("Enemy.FinishSlow"));
	inline const FName Lunge(TEXT("Enemy.Lunge"));

	inline bool CanLink(FName ID)
	{
		return ID == Fast1 || ID == Fast2 || ID == Lunge;
	}

	inline bool IsFinisher(const FGhostMoveDefinition& Move)
	{
		return !Move.Hits.IsEmpty() && Move.Hits.Last().bMeleeFinisher && FGhostThreat::CanClash(Move.Hits.Last());
	}

	// Distances include both capsule radii. A backing target can still be
	// reached by the step in either finisher after leaving short jab range.
	constexpr double JabReach = 155.;
	constexpr double FinishReach = 195.;
	constexpr double LungeReach = 310.;
	using FChoices = TArray<FName, TInlineAllocator<3>>;

	inline FChoices Choices(FName Current, int32 Step, EGhostMeleeOutcome Outcome, bool bPreviousBlock,
		bool bHolding, float PoiseRatio, double Distance)
	{
		FChoices Moves;
		if (!CanLink(Current) || Step < 1 || Step >= 4 || Distance > LungeReach) return Moves;
		const bool bCanAdd = Step < 3 && PoiseRatio > .35f;
		if (Distance > FinishReach)
		{
			// Only the horde set has this longer advancing strike.
			if (bCanAdd && Current != Lunge) Moves.Add(Lunge);
			return Moves;
		}
		const bool bHit = Outcome == EGhostMeleeOutcome::Hit;
		const bool bBlocked = Outcome == EGhostMeleeOutcome::Block;
		const bool bMiss = Outcome == EGhostMeleeOutcome::Miss || Outcome == EGhostMeleeOutcome::None;
		if (bCanAdd && Distance <= JabReach && !bMiss && (Step == 1 || bHit))
			Moves.Add(Current == Fast1 ? Fast2 : Fast1);
		const bool bSlow = (bBlocked && (bPreviousBlock || bHolding)) || Distance > JabReach;
		Moves.Add(bSlow ? FinishSlow : FinishFast);
		Moves.Add(bSlow ? FinishFast : FinishSlow);
		return Moves;
	}
}
