#include "Combat/Data/GhostMoveSetDataAsset.h"

#include "Animation/AnimSequence.h"
#include "HAL/IConsoleManager.h"

namespace GhostCombatAssets
{
	UAnimSequence* Locked(const FString& Source);
	bool Save(UObject* Asset);
}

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

struct FAirResponse
{
	EType Type;
	FName ID;
	const TCHAR* Source;
	const TCHAR* Legacy;
	int32 First, Last;
	float Seconds;
};

static bool InstallAir(UGhostMoveSetDataAsset& Set, bool& bDirty)
{
	// Play through the main recoil and part of the recovery. The remaining
	// return to neutral belongs to the next contact or the airborne base pose.
	static const FAirResponse Rows[] = {
		{EType::Air, TEXT("Enemy.Hit.Air"), TEXT("02_Hit_Air/AS_Hit_Air_F_Seq"), TEXT("Front_Lgt_03"), 1, 28, .35f},
		{EType::AirLeft, TEXT("Enemy.Hit.AirLeft"), TEXT("02_Hit_Air/AS_Hit_Air_L_Seq"), nullptr, 1, 28, .35f},
		{EType::AirRight, TEXT("Enemy.Hit.AirRight"), TEXT("02_Hit_Air/AS_Hit_Air_R_Seq"), nullptr, 1, 28, .35f},
		// The latter half of this take includes a second, baked-in descent.
		{EType::Launch, TEXT("Enemy.Hit.Launch"), TEXT("04_Hit_Large_To_Air/AS_Hit_Air_Large_To_Air_Seq"), TEXT("Back_Med_01"), 0, 16, .35f}
	};
	for (const auto& Row : Rows)
	{
		const FName* Bound = Set.Reactions.Moves.Find(Row.Type);
		const FName ID = Bound ? *Bound : Row.ID;
		auto* Move = Set.Moves.FindByPredicate([ID](const auto& M) { return M.ID == ID; });
		if ((Bound && !Move) || (Move && (Move->Action != EGhostAction::Reaction || !Move->Animation)))
		{
			UE_LOG(LogTemp, Error, TEXT("AirReactions %s invalid reaction %s"), *Set.GetName(), *ID.ToString());
			return false;
		}

		// Migrate only the two original rifle overlays on their original IDs.
		// User-authored mappings, replacement clips and tuned timings survive reruns.
		const bool bLegacy = Move && ID == Row.ID && Row.Legacy && Move->Animation->GetPathName() ==
			FString::Printf(TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_%s.MM_HitReact_%s"),
				Row.Legacy, Row.Legacy);
		if (!Move || bLegacy)
		{
			auto* Clip = GhostCombatAssets::Locked(FString(TEXT("/Game/Katana/Animations/08_Hit/")) + Row.Source);
			if (!Clip || Clip->GetNumberOfSampledKeys() <= Row.Last || Clip->GetSamplingFrameRate() != FFrameRate(60,1))
			{
				UE_LOG(LogTemp, Error, TEXT("AirReactions invalid source or frame range: %s"), Row.Source);
				return false;
			}
			if (!Move)
			{
				Move = &Set.Moves.AddDefaulted_GetRef();
				Move->ID = ID;
				Move->Action = EGhostAction::Reaction;
			}
			Move->Animation = Clip;
			Move->bAir = true;
			Move->StartFrame = Row.First;
			Move->EndFrame = Row.Last;
			Move->Rate = (Row.Last - Row.First) / (Move->FPS() * Row.Seconds);
			Move->BlendIn = Row.Type == EType::Launch ? .05f : .075f;
			Move->BlendOut = Row.Type == EType::Launch ? .16f : .115f;
			bDirty = true;
		}
		if (!Move->bAir || Move->Animation->GetAdditiveAnimType() != AAT_None ||
			Move->Animation->bEnableRootMotion || !Move->Animation->bForceRootLock)
		{
			UE_LOG(LogTemp, Error, TEXT("AirReactions %s needs a locked full-body air reaction for %s (%s)"),
				*Set.GetName(), *ID.ToString(), *Move->Animation->GetName());
			return false;
		}
		if (!Bound)
		{
			Set.Reactions.Moves.Add(Row.Type, ID);
			bDirty = true;
		}
	}
	if (Set.AirHit.IsNone())
	{
		Set.AirHit = Set.Reactions.Moves.FindChecked(EType::Air);
		bDirty = true;
	}
	return true;
}

// Horde and rival profiles copied the boxer's reactions when created. Existing
// profiles must be upgraded separately, without rebuilding maps or attacks.
static bool UpgradeAir()
{
	TArray<UGhostMoveSetDataAsset*> Changed;
	for (const TCHAR* Name : {TEXT("UnarmedEnemy"), TEXT("HordeMelee"), TEXT("HordeMage"), TEXT("Rival")})
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet.DA_%sMoveSet"), Name, Name);
		auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr, *Path);
		bool bDirty = false;
		if (!Set || !InstallAir(*Set, bDirty)) return false;
		TArray<FText> Errors;
		if (!Set->CheckMoves(Errors))
		{
			for (const auto& Error : Errors) UE_LOG(LogTemp, Error, TEXT("AirReactions %s"), *Error.ToString());
			return false;
		}
		UE_LOG(LogTemp, Display, TEXT("AirReactions %s dirty=%d"), Name, bDirty);
		if (bDirty) Changed.Add(Set);
	}
	for (auto* Set : Changed)
		if (!GhostCombatAssets::Save(Set)) return false;
	return true;
}

static FAutoConsoleCommand AirCommand(TEXT("Ghost.BuildAirReactions"),
	TEXT("Upgrade airborne reactions on the boxer, horde melee, horde mage and rival move sets"),
	FConsoleCommandDelegate::CreateLambda([] {
		const bool bOK = UpgradeAir();
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildAirReactions %s"), bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));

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
	bool bAirChanged = false;
	if (!AddResponse(*Enemy, EType::LightLeft, TEXT("Enemy.Hit.LightLeft"), TEXT("Front_Med_01"), 12, 1.2f, false)
		|| !AddResponse(*Enemy, EType::LightRight, TEXT("Enemy.Hit.LightRight"), TEXT("Front_Med_02"), 14, 1.3f, false)
		|| !AddResponse(*Enemy, EType::Medium, TEXT("Enemy.Hit.Medium"), TEXT("Front_Lgt_02"), 15, 1.2f, false)
		|| !AddResponse(*Enemy, EType::Heavy, TEXT("Enemy.Hit.Heavy"), TEXT("Front_Hvy_01"), 16, 1.1f, true)
		|| !InstallAir(*Enemy, bAirChanged)
		|| !AddResponse(*Enemy, EType::Slam, TEXT("Enemy.Hit.Slam"), TEXT("Front_Hvy_01"), 16, 1.f, true))
	{
		return false;
	}
	if (Enemy->GroundHit.IsNone()) Enemy->GroundHit = Enemy->Reactions.Moves.FindChecked(EType::LightLeft);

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
