#include "AI/GhostBossMoveSet.h"

#if WITH_EDITOR
#include "Animation/AnimInstance.h"
#include "Misc/DataValidation.h"

EDataValidationResult UGhostBossMoveSet::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	if (!AnimClass || !Idle || Walk.IsEmpty() || Run.IsEmpty() || Attacks.IsEmpty())
	{
		Context.AddError(FText::FromString(TEXT("Boss requires locomotion, an animation class and attack choices.")));
		Result = EDataValidationResult::Invalid;
	}
	TSet<FName> Seen;
	for (const auto& Choice : Attacks)
	{
		const auto* Move = Find(Choice.MoveID);
		if (!Move || Move->bAir || Move->Hits.IsEmpty() || Seen.Contains(Choice.MoveID)
			|| Choice.MaxRange <= Choice.MinRange || Choice.MinRange < 0.f || Choice.Cooldown < 0.f || Choice.Recovery < 0.f)
		{
			Context.AddError(FText::FromString(FString::Printf(TEXT("Invalid boss attack choice %s"), *Choice.MoveID.ToString())));
			Result = EDataValidationResult::Invalid;
		}
		Seen.Add(Choice.MoveID);
	}
	return Result;
}
#endif
