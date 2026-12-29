#pragma once

#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Misc/PackageName.h"
#include "Sound/SoundBase.h"

namespace GhostCombatAssets
{
	bool Save(UObject* Asset);
	UAnimSequence* Locked(const FString& Source);
}

namespace GhostSkillAssets
{
using C = EGhostCommand;
using E = EGhostAction;
using T = EGhostTechnique;
using R = EGhostReactionType;
using FMove = FGhostMoveDefinition;
using FHit = FGhostHitWindow;

template<class AssetType>
AssetType* Load(const FString& Path)
{
	return LoadObject<AssetType>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

// Moves, branch bindings and entry inputs are seeded independently. Re-running the
// generator leaves authored poses, windows, destinations and tuning untouched.
class FBuilder
{
public:
	explicit FBuilder(UGhostMoveSetDataAsset& Target) : Set(Target) {}

	FMove* Add(FName ID, E Action, bool bAir, int32 First, int32 Last, int32 Cancel, float Rate = 1.f)
	{
		if (Set.Find(ID)) return nullptr;
		auto& M = Set.Moves.AddDefaulted_GetRef();
		M.ID = ID;
		M.Action = Action;
		M.bAir = bAir;
		M.StartFrame = First;
		M.EndFrame = Last;
		M.DodgeFrom = M.LinkFrom = Cancel;
		M.Rate = Rate;
		M.BlendIn = .045f;
		bChanged = true;
		return &M;
	}

	void Branch(FName From, C Command, FName Next, int32 Start, int32 End, T Technique = T::Normal, bool bRequireHit = false)
	{
		auto* M = Set.Moves.FindByPredicate([From](const FMove& Move) { return Move.ID == From; });
		if (!M)
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot attach skill to missing move %s"), *From.ToString());
			bValid = false;
			return;
		}
		if (M->Branches.ContainsByPredicate([&](const FGhostBranch& B)
			{ return B.Command == Command && B.Technique == Technique; })) return;
		auto& B = M->Branches.AddDefaulted_GetRef();
		B.Command = Command;
		B.Next = Next;
		B.Start = Start;
		B.End = End;
		B.Technique = Technique;
		B.Priority = Technique == T::Pause ? 10 : 0;
		B.bRequireHit = bRequireHit;
		bChanged = true;
	}

	void Entry(T Technique, C Command, bool bAir, FName Move, FName Alternate = NAME_None)
	{
		if (Set.FindSkill(Technique, Command, bAir)) return;
		auto& Skill = Set.Skills.AddDefaulted_GetRef();
		Skill.Technique = Technique;
		Skill.Command = Command;
		Skill.bAir = bAir;
		Skill.Move = Move;
		Skill.Alternate = Alternate;
		bChanged = true;
	}

	void Sound(FMove& M, const TCHAR* Cue, int32 Frame, float Pitch = 1.f)
	{
		M.Effects.Sound = Load<USoundBase>(FString(TEXT("/Game/Combat/Audio/S_")) + Cue);
		M.Effects.SoundFrame = FMath::Max(M.StartFrame, Frame);
		M.Effects.Pitch = Pitch;
		if (!M.Effects.Sound) bValid = false;
	}

	FHit& Hit(FMove& M, int32 First, int32 Last, float Damage, float Poise, float Stop,
		const TCHAR* Profile, const TCHAR* Camera = nullptr)
	{
		auto& H = M.Hits.AddDefaulted_GetRef();
		H.Start = First;
		H.End = Last;
		H.Damage = Damage;
		H.PoiseDamage = Poise;
		H.HitStop = Stop;
		H.Stun = .5f;
		H.bCanClash = M.Hits.Num() == 1;
		H.Impact = Load<UGhostImpactProfile>(FString(TEXT("/Game/Combat/Data/DA_Impact")) + Profile);
		H.Shake = Load<UCameraShakeAsset>(TEXT("/Game/Combat/Camera/CS_GhostImpact"));
		H.ShakeScale = FMath::Clamp(Stop * 9.f, .15f, 1.f);
		H.Reaction.Type = M.bAir ? R::Air : Damage >= 25.f ? R::Heavy : R::Medium;
		if (Camera) H.Modifier = Load<UCameraRigAsset>(FString(TEXT("/Game/Combat/Camera/CR_Ghost")) + Camera);
		if (!H.Impact || !H.Shake || (Camera && !H.Modifier)) bValid = false;
		return H;
	}

	void Slam(FMove& M, int32 First, int32 Last, float Damage, float Poise, float Radius)
	{
		auto& H = Hit(M, First, Last, Damage, Poise, .095f, TEXT("Slam"), TEXT("Slam"));
		H.Shape = EGhostHitShape::Impact;
		H.bCanClash = H.bCanBeClashed = false;
		H.Reaction.Type = R::Slam;
		H.Radius = Radius;
		H.Knockback = 460.f;
		M.BlendIn = .025f;
	}

	bool IsValid() const { return bValid; }
	bool Changed() const { return bChanged; }
	bool Finish(bool bUpgrade = false) const
	{
		TArray<FText> Errors;
		if (!Set.CheckMoves(Errors) || !bValid)
		{
			for (const FText& Error : Errors) UE_LOG(LogTemp, Error, TEXT("%s"), *Error.ToString());
			UE_LOG(LogTemp, Error, TEXT("Failed to configure skills for %s"), *Set.GetName());
			return false;
		}
		return (!bChanged && !bUpgrade) || GhostCombatAssets::Save(&Set);
	}

private:
	UGhostMoveSetDataAsset& Set;
	bool bChanged = false;
	bool bValid = true;
};
}
