#include "Combat/Data/GhostMoveSetDataAsset.h"

#include "Animation/AnimSequence.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace GhostCombatAssets
{
	UAnimSequence* Locked(const FString& Source);
	bool Save(UObject* Asset);
}

namespace GhostHordeAssets
{
	static UAnimSequence* Clip(const TCHAR* Name)
	{
		return GhostCombatAssets::Locked(FString(TEXT("/Game/AnimationPacks/EvilMagician/Animations/EM_")) + Name);
	}

	static bool Validate(UGhostMoveSetDataAsset* Set)
	{
		if (!Set) return false;
		TArray<FText> Errors;
		if (Set->CheckMoves(Errors)) return true;
		for (const auto& Error : Errors)
			UE_LOG(LogTemp, Error, TEXT("%s: %s"), *Set->GetName(), *Error.ToString());
		return false;
	}

	static bool Mage(UGhostMoveSetDataAsset& Set, const FGhostHitWindow& TemplateHit)
	{
		Set.DisplayName = TEXT("Ember");
		Set.Moves.RemoveAll([](const auto& Move){ return Move.ID == TEXT("Enemy.Punch"); });
		Set.GroundLight = TEXT("Enemy.Mage.Bolt");
		Set.Idle = Clip(TEXT("Idle"));
		Set.Walk.Init(Clip(TEXT("Walk")),8);
		Set.Run.Init(Clip(TEXT("Run")),8);
		if (!Set.Idle || !Set.Walk[0] || !Set.Run[0]) return false;
		for (auto& Move : Set.Moves)
			if (Move.ID == Set.Reactions.Moves.FindRef(EGhostReactionType::Death))
			{
				Move.Animation = Clip(TEXT("Death"));
				Move.StartFrame = 0;
				Move.EndFrame = 84;
			}
		auto CastSpell = [&](FName ID, const TCHAR* Sequence, int32 End, const TArray<int32>& Frames, float Damage)
			-> FGhostMoveDefinition&
		{
			auto& Move = Set.Moves.AddDefaulted_GetRef();
			Move.ID = ID;
			Move.Animation = Clip(Sequence);
			Move.EndFrame = End;
			for (const int32 Frame : Frames)
			{
				auto& Hit = Move.Hits.Add_GetRef(TemplateHit);
				Hit.Shape = EGhostHitShape::Spell;
				Hit.Bone = TEXT("hand_r");
				Hit.Spell = EGhostSpell::Bolt;
				Hit.ProjectileSpeed = 1100.f;
				Hit.Start = Hit.End = Frame;
				Hit.Damage = Damage;
				Hit.Radius = 16.f;
				Hit.bCanClash = false;
				Hit.bCanBeClashed = true;
				Hit.bLowStagger = Frames.Num() > 1;
				Hit.HitStop = .02f;
				Hit.Stun = Hit.bLowStagger ? .07f : .24f;
				Hit.Reaction.PushDistance = Hit.bLowStagger ? 5.f : 24.f;
			}
			return Move;
		};
		CastSpell(Set.GroundLight, TEXT("RangeAttack"), 50, {30}, 10.f);
		CastSpell(TEXT("Enemy.Mage.Volley1"), TEXT("Attack01"), 37, {16,23}, 5.f);
		CastSpell(TEXT("Enemy.Mage.Volley2"), TEXT("Attack02"), 44, {19,27}, 5.f);
		CastSpell(TEXT("Enemy.Mage.Volley3"), TEXT("Attack03"), 61, {25,34,43}, 4.f);
		auto& Blast = CastSpell(TEXT("Enemy.Mage.Blast"), TEXT("Special"), 66, {43}, 14.f).Hits[0];
		Blast.Spell = EGhostSpell::Blast;
		Blast.BlastRadius = 220.f;
		Blast.Reaction.Type = EGhostReactionType::Heavy;
		Blast.Reaction.PushDistance = 95.f;
		auto& Push = CastSpell(TEXT("Enemy.Mage.Push"), TEXT("Attack03"), 40, {20}, 9.f).Hits[0];
		Push.Shape = EGhostHitShape::Impact;
		Push.OriginOffset = FVector(48,0,75);
		Push.Radius = 190.f;
		Push.Reaction.Type = EGhostReactionType::Heavy;
		Push.Reaction.PushDistance = 175.f;
		Push.Reaction.PushSeconds = .18f;
		return true;
	}

	static bool Build(const UGhostMoveSetDataAsset& Template, bool bMage)
	{
		const FString Name = bMage ? TEXT("DA_HordeMageMoveSet") : TEXT("DA_HordeMeleeMoveSet");
		const FString Path = TEXT("/Game/Combat/Data/") + Name;
		if (FPackageName::DoesPackageExist(Path))
			return Validate(LoadObject<UGhostMoveSetDataAsset>(nullptr,*(Path + TEXT(".") + Name)));
		const auto* Punch = Template.Find(TEXT("Enemy.Punch"));
		if (!Punch || Punch->Hits.IsEmpty()) return false;
		auto* Set = DuplicateObject<UGhostMoveSetDataAsset>(&Template,CreatePackage(*Path),*Name);
		if (!Set) return false;
		Set->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		// Keep the boxer's full set of reactions and presentation references in both variants.
		if (bMage)
		{
			if (!Mage(*Set,Punch->Hits[0])) return false;
		}
		else
		{
			const FString Base = TEXT("/Game/Characters/Mannequins/Anims/Unarmed/");
			Set->Idle = GhostCombatAssets::Locked(Base + TEXT("MM_Idle"));
			if (!Set->Idle) return false;
			Set->Walk.Reset();
			Set->Run.Reset();
			for (const TCHAR* Dir : {TEXT("Fwd"), TEXT("Fwd_Right"), TEXT("Right"), TEXT("Bwd_Right"),
				TEXT("Bwd"), TEXT("Bwd_Left"), TEXT("Left"), TEXT("Fwd_Left")})
			{
				Set->Walk.Add(GhostCombatAssets::Locked(Base + TEXT("Walk/MF_Unarmed_Walk_") + Dir));
				Set->Run.Add(GhostCombatAssets::Locked(Base + TEXT("Jog/MF_Unarmed_Jog_") + Dir));
			}
			auto& Lunge = Set->Moves.Add_GetRef(*Punch);
			Lunge.ID = TEXT("Enemy.Lunge");
			Lunge.Distance = 190.f;
			Lunge.TravelDelay = .10f;
			Lunge.TravelSeconds = .21f;
			Lunge.Hits[0].Damage = 13.f;
		}
		return Validate(Set) && GhostCombatAssets::Save(Set);
	}
}

bool BuildGhostHordeMoves()
{
	const auto* Boxer = LoadObject<UGhostMoveSetDataAsset>(nullptr,
		TEXT("/Game/Combat/Data/DA_UnarmedEnemyMoveSet.DA_UnarmedEnemyMoveSet"));
	return Boxer && GhostHordeAssets::Build(*Boxer,false) && GhostHordeAssets::Build(*Boxer,true);
}
