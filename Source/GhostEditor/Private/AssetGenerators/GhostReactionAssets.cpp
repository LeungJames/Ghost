#include "Combat/Data/GhostMoveSetDataAsset.h"

#include "Animation/AnimSequence.h"

namespace GhostCombatAssets { UAnimSequence* Locked(const FString& Source); }

namespace GhostReactionAssets
{
using EType = EGhostReactionType;

// Keep the mannequin's additive tracks intact. The DefaultSlot blends them over ABP_Unarmed.
static bool AddResponse(UGhostMoveSetDataAsset& Set, EType Type, FName ID, const TCHAR* Clip,
	int32 EndFrame, float Rate, bool bAir)
{
	if (const FName* Existing = Set.Reactions.Moves.Find(Type))
	{
		const auto* Move = Set.Find(*Existing);
		return Move && Move->Action == EGhostAction::Reaction;
	}

	if (const auto* Existing = Set.Find(ID))
	{
		if (Existing->Action != EGhostAction::Reaction) return false;
	}
	else
	{
		const FString Path = FString::Printf(TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_%s.MM_HitReact_%s"), Clip, Clip);
		auto* Sequence = LoadObject<UAnimSequence>(nullptr, *Path);
		if (!Sequence || Sequence->GetAdditiveAnimType() != AAT_LocalSpaceBase || !Sequence->IsValidAdditive())
		{
			UE_LOG(LogTemp, Error, TEXT("Missing or invalid additive hit response %s"), *Path);
			return false;
		}
		auto& Move = Set.Moves.AddDefaulted_GetRef();
		Move.ID = ID;
		Move.Action = EGhostAction::Reaction;
		Move.Animation = Sequence;
		Move.bAir = bAir;
		Move.StartFrame = 1;
		Move.EndFrame = EndFrame;
		Move.Rate = Rate;
		Move.BlendIn = .02f;
		Move.BlendOut = .07f;
	}
	Set.Reactions.Moves.Add(Type, ID);
	return true;
}

bool Configure(UGhostMoveSetDataAsset* Hero, UGhostMoveSetDataAsset* Enemy)
{
	if (!Hero || !Enemy) return false;
	for (auto* Set : {Hero,Enemy})
	{
		if (Set->Reactions.Moves.Contains(EType::Death)) continue;
		auto* Death = GhostCombatAssets::Locked(TEXT("/Game/Katana/Animations/08_Hit/03_Hit_Large/AS_Hit_Large_Death_Seq"));
		if (!Death) return false;
		auto& Move = Set->Moves.AddDefaulted_GetRef();
		Move.Action = EGhostAction::Reaction;
		Move.ID = Set == Hero ? TEXT("Katana.Hit.Death") : TEXT("Enemy.Hit.Death");
		Move.Animation = Death;
		Move.EndFrame = Death->GetNumberOfSampledKeys() - 1;
		Move.BlendIn = .025f;
		Set->Reactions.Moves.Add(EType::Death, Move.ID);
	}
	// These two takes twist the shoulders in opposite directions during the opening frames.
	if (!AddResponse(*Enemy, EType::LightLeft, TEXT("Enemy.Hit.LightLeft"), TEXT("Front_Med_01"), 12, 1.2f, false)
		|| !AddResponse(*Enemy, EType::LightRight, TEXT("Enemy.Hit.LightRight"), TEXT("Front_Med_02"), 14, 1.3f, false)
		|| !AddResponse(*Enemy, EType::Medium, TEXT("Enemy.Hit.Medium"), TEXT("Front_Lgt_02"), 15, 1.2f, false)
		|| !AddResponse(*Enemy, EType::Heavy, TEXT("Enemy.Hit.Heavy"), TEXT("Front_Hvy_01"), 16, 1.1f, true)
		|| !AddResponse(*Enemy, EType::Launch, TEXT("Enemy.Hit.Launch"), TEXT("Back_Med_01"), 16, 1.1f, true)
		|| !AddResponse(*Enemy, EType::Air, TEXT("Enemy.Hit.Air"), TEXT("Front_Lgt_03"), 13, 1.25f, true)
		|| !AddResponse(*Enemy, EType::Slam, TEXT("Enemy.Hit.Slam"), TEXT("Front_Hvy_01"), 16, 1.f, true))
	{
		return false;
	}
	if (Enemy->GroundHit.IsNone()) Enemy->GroundHit = Enemy->Reactions.Moves.FindChecked(EType::LightLeft);
	if (Enemy->AirHit.IsNone()) Enemy->AirHit = Enemy->Reactions.Moves.FindChecked(EType::Air);

	auto Tag = [Hero](FName ID, EType Type, float Distance = 0.f, float Seconds = .1f)
	{
		auto* Move = Hero->Moves.FindByPredicate([ID](const auto& Entry) { return Entry.ID == ID; });
		if (!Move || Move->Hits.IsEmpty())
		{
			UE_LOG(LogTemp, Error, TEXT("Missing hit window for %s"), *ID.ToString());
			return false;
		}
		for (auto& Hit : Move->Hits)
		{
			if (Hit.Reaction.Type != EType::Default) continue;
			Hit.Reaction.Type = Type;
			Hit.Reaction.PushDistance = Distance;
			Hit.Reaction.PushSeconds = Seconds;
		}
		return true;
	};
	return Tag(TEXT("Katana.Ground.Light01"), EType::LightLeft, 12.f, .09f)
		&& Tag(TEXT("Katana.Ground.Light02"), EType::LightRight, 16.f, .10f)
		&& Tag(TEXT("Katana.Ground.Light03"), EType::Medium, 22.f, .12f)
		&& Tag(TEXT("Katana.Ground.Light04"), EType::Heavy)
		&& Tag(TEXT("Katana.Ground.Heavy"), EType::Heavy)
		&& Tag(TEXT("Katana.Ground.Finisher"), EType::Heavy)
		&& Tag(TEXT("Katana.Ground.Launcher"), EType::Launch)
		&& Tag(TEXT("Katana.Air.Light01"), EType::Air)
		&& Tag(TEXT("Katana.Air.Light02"), EType::Air)
		&& Tag(TEXT("Katana.Air.Light03"), EType::Air)
		&& Tag(TEXT("Katana.Air.DiveLand"), EType::Slam);
}
}
