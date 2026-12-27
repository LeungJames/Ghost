#include "AI/GhostBossMoveSet.h"
#include "Animation/AnimSequence.h"
#include "Combat/GhostThreat.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DataValidation.h"

namespace GhostCombatAssets
{
	bool Save(UObject* Asset);
	UAnimSequence* Locked(const FString& Source);
}

namespace GhostThreatAssets
{
using T = EGhostThreatType;
using M = FGhostMoveDefinition;

// Add only missing variations. Never overwrite designer edits or replace shared presentation profiles.
struct FUpgrade
{
	UGhostMoveSetDataAsset* Set;
	bool bDirty = false;

	explicit FUpgrade(const TCHAR* Label)
	{
		const FString Name = FString::Printf(TEXT("DA_%sMoveSet"),Label);
		Set = LoadObject<UGhostMoveSetDataAsset>(nullptr,*(TEXT("/Game/Combat/Data/") + Name + TEXT(".") + Name));
	}

	bool Save() const
	{
		FDataValidationContext Context;
		if (!Set || Set->IsDataValid(Context) != EDataValidationResult::Valid)
		{
			for (const auto& Issue : Context.GetIssues())
				UE_LOG(LogTemp,Error,TEXT("Threats %s"), *Issue.Message.ToString());
			return false;
		}
		return !bDirty || GhostCombatAssets::Save(Set);
	}

	bool Variant(FName Source, FName ID, T Color, bool bMixed = false)
	{
		if (!Set) return false;
		const auto* Original = Set->Find(Source);
		if (!Original || Original->Hits.Num() != (bMixed ? 2 : 1) || Original->FPS() <= 0.f) return false;
		if (!Set->Find(ID))
		{
			M Move = *Original;
			Move.ID = ID;
			for (int32 I = 0; I < Move.Hits.Num(); ++I)
			{
				auto& H = Move.Hits[I];
				H.Threat = I == 0 ? Color : T::Red;
				H.bCanBeClashed = H.Threat == T::Blue;
			}
			// Retain the exact contact poses. Only their approach cadence changes.
			const float Windup = (Move.Hits[0].Start - Move.StartFrame) / Move.FPS();
			if (Windup <= 0.f) return false;
			const float Seconds = FMath::Clamp(Windup / Move.Rate, .64f, FGhostThreat::WarningSeconds);
			const float Rate = Windup / Seconds;
			if (Source == TEXT("Enemy.Lunge"))
			{
				// Coil before lunging, rather than walking through the full tell.
				Move.TravelDelay = Seconds - Move.TravelSeconds - .035f;
			}
			else
			{
				Move.TravelDelay *= Move.Rate / Rate;
				Move.TravelSeconds *= Move.Rate / Rate;
			}
			Move.Rate = Rate;
			Set->Moves.Add(MoveTemp(Move));
			bDirty = true;
		}
		const M* Installed = Set->Find(ID);
		if (!Installed || Installed->Hits.Num() != (bMixed ? 2 : 1) || Installed->Hits[0].Threat != Color ||
			(bMixed && Installed->Hits[1].Threat != T::Red)) return false;
		if (auto* Boss = Cast<UGhostBossMoveSet>(Set))
		{
			if (Boss->Attacks.ContainsByPredicate([ID](const auto& A){return A.MoveID == ID;})) return true;
			const auto* Base = Boss->Attacks.FindByPredicate([Source](const auto& A){return A.MoveID == Source;});
			if (!Base) return false;
			auto Attack = *Base;
			Attack.MoveID = ID;
			Attack.bFirstPhaseOnly = !Base->bSecondPhaseOnly;
			Attack.Cooldown = FGhostThreat::BossCooldown;
			Boss->Attacks.Add(Attack);
			bDirty = true;
		}
		return true;
	}

	bool Reaction(FName ID, UAnimSequence* Clip, float Seconds, FName FollowUp = NAME_None)
	{
		if (Set->Find(ID)) return true;
		if (!Clip || Clip->GetNumberOfSampledKeys() < 4) return false;
		auto& Move = Set->Moves.AddDefaulted_GetRef();
		Move.Action = EGhostAction::Reaction;
		Move.ID = ID;
		Move.Animation = Clip;
		Move.EndFrame = Clip->GetNumberOfSampledKeys()-3;
		Move.Rate = Move.EndFrame / (Move.FPS()*Seconds);
		Move.BlendIn = .055f;
		Move.BlendOut = .1f;
		Move.FollowUp = FollowUp;
		bDirty = true;
		return true;
	}

	bool Knockdown()
	{
		const FString Folder = TEXT("/Game/Katana/Animations/08_Hit/07_Knock_Down/AS_Knock_Down_");
		return Reaction(TEXT("Enemy.Knockdown"),GhostCombatAssets::Locked(Folder + TEXT("Start_Seq")),.74f,TEXT("Enemy.GetUp")) &&
			Reaction(TEXT("Enemy.GetUp"),GhostCombatAssets::Locked(Folder + TEXT("End_Seq")),.72f);
	}

	bool Counter(bool bAir)
	{
		if (!Set) return false;
		const FName ID = bAir ? TEXT("Mage.Counter.Air") : TEXT("Mage.Counter");
		if (!Set->Find(ID))
		{
			const auto* Source = Set->Find(TEXT("Mage.Thunder"));
			if (!Source || Source->Hits.Num() != 1) return false;
			M Move = *Source;
			Move.ID = ID;
			Move.Action = bAir ? EGhostAction::AirStrike : EGhostAction::Strike;
			Move.bAir = bAir;
			Move.Branches.Reset();
			Move.Rate = 1.65f;
			auto& Hit = Move.Hits[0];
			Hit.Spell = EGhostSpell::Nova;
			Hit.BlastRadius = 285.f;
			Hit.Damage = 34.f;
			Hit.PoiseDamage = 16.f;
			Hit.PresentationScale = 1.35f;
			Hit.Reaction.Type = EGhostReactionType::Heavy;
			Hit.Reaction.PushDistance = 105.f;
			Hit.Reaction.PushSeconds = .19f;
			Set->Moves.Add(MoveTemp(Move));
			bDirty = true;
		}
		const auto* Existing = Set->FindSkill(EGhostTechnique::Counter, EGhostCommand::Heavy, bAir);
		if (Existing) return Existing->Move == ID;
		auto& Skill = Set->Skills.AddDefaulted_GetRef();
		Skill.Command = EGhostCommand::Heavy;
		Skill.Technique = EGhostTechnique::Counter;
		Skill.bAir = bAir;
		Skill.Move = ID;
		bDirty = true;
		return true;
	}
};

static bool Build()
{
	FUpgrade Boss(TEXT("Boss")), Melee(TEXT("HordeMelee")), Ranged(TEXT("HordeMage")), Mage(TEXT("Mage"));
	if (!Boss.Set || !Melee.Set || !Ranged.Set || !Mage.Set) return false;
	const auto* Stagger = Boss.Set->Find(TEXT("Boss.Stagger"));
	if (!Stagger || !Boss.Reaction(TEXT("Boss.OffBalance"),Stagger->Animation,1.8f)) return false;
	return Boss.Variant(TEXT("Boss.Swing"),TEXT("Boss.Swing.Blue"),T::Blue) &&
		Boss.Variant(TEXT("Boss.RunningAOE"),TEXT("Boss.RunningAOE.Red"),T::Red) &&
		Boss.Variant(TEXT("Boss.SwingAndSlam"),TEXT("Boss.SwingAndSlam.BlueRed"),T::Blue,true) &&
		Melee.Variant(TEXT("Enemy.Lunge"),TEXT("Enemy.Lunge.Blue"),T::Blue) && Melee.Knockdown() &&
		Ranged.Variant(TEXT("Enemy.Mage.Blast"),TEXT("Enemy.Mage.Blast.Red"),T::Red) && Ranged.Knockdown() &&
		Mage.Counter(false) && Mage.Counter(true) && Boss.Save() && Melee.Save() && Ranged.Save() && Mage.Save();
}

static FAutoConsoleCommand Command(TEXT("Ghost.BuildThreats"),
	TEXT("Upgrade existing boss, crowd and staff move sets with precision defense variants."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool bOK = Build();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildThreats %s"),bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));
}
