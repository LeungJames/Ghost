#include "Combat/Data/GhostMoveSetDataAsset.h"

#include "Animation/AnimSequence.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace GhostCombatAssets
{
	bool CreateSet(bool bEnemy);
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

	struct FMeleeStrike
	{
		FName ID;
		const TCHAR* Clip;
		FName Bone;
		int32 Start, HitStart, HitEnd, End;
		float Rate;
		float Distance, Delay, Travel;
		float Radius, Damage, Stun, Push;
		bool bFinisher;
	};

	// Source frames at 30 Hz. Chaining on HitEnd + 1 gives contacts at .36, .64 and 1.08 / 1.46 s.
	// Both finishers unwind the right shoulder after the left jab. The short
	// entry skips the hold. Right fist reaches 106 cm on source frame 34.
	static const FMeleeStrike MeleeStrikes[] = {
		{TEXT("Enemy.Fast1"), TEXT("MM_Attack_01"), TEXT("hand_r"),
			0, 11, 13, 27, 1.02f, 26, .13f, .20f, 24, 7, .12f, 6, false},
		{TEXT("Enemy.Fast2"), TEXT("MM_Attack_02"), TEXT("hand_l"),
			4, 13, 15, 27, 1.65f, 21, 0.f, .16f, 24, 7, .12f, 6, false},
		{TEXT("Enemy.FinishFast"), TEXT("MM_ChargedAttack"), TEXT("hand_r"),
			22, 33, 35, 48, .97f, 36, .10f, .24f, 27, 14, .30f, 30, true},
		{TEXT("Enemy.FinishSlow"), TEXT("MM_ChargedAttack"), TEXT("hand_r"),
			0, 33, 35, 53, 1.45f, 56, .48f, .24f, 28, 18, .35f, 40, true}
	};
	static const FName PoiseBreakID(TEXT("Enemy.PoiseBreak"));

	static UGhostCombatPresentationProfile* MeleeProfile(UGhostMoveSetDataAsset& Set,
		UGhostCombatPresentationProfile* Source, bool bFinisher)
	{
		// Own the cues inside the move set, leaving the shared Punch profile untouched.
		const FName Name = bFinisher ? TEXT("MeleeFinisher") : TEXT("MeleeRapid");
		if (auto* Existing = FindObjectFast<UGhostCombatPresentationProfile>(&Set, Name)) return Existing;
		auto* Profile = NewObject<UGhostCombatPresentationProfile>(&Set, Name, RF_Transactional, Source);
		auto& Cue = Profile->Cue;
		Cue.Weapon = EGhostWeaponFeel::Enemy;
		Cue.bRapid = !bFinisher;
		Cue.bHeavy = bFinisher;
		Cue.Stop = bFinisher ? .06f : .025f;
		Cue.FOV = bFinisher ? 2.8f : 1.f;
		Cue.Shake = bFinisher ? .8f : .28f;
		Cue.Strength = bFinisher ? 1.f : .65f;
		Cue.Rumble = bFinisher ? .48f : .2f;
		return Profile;
	}

	static bool InstallBoxerStance(UGhostMoveSetDataAsset& Set, bool& bDirty)
	{
		const FString Pack = TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/Volume2/");
		if (!Set.Idle || Set.Idle->GetFName() == TEXT("MM_Idle_Locked"))
		{
			Set.Idle = LoadObject<UAnimSequence>(nullptr, *(Pack + TEXT("idle03.idle03")));
			if (!Set.Idle) return false;
			bDirty = true;
		}
		if (!Set.ParryPose)
		{
			// Both fists are up at cheek height during recovery. Use only
			// the spine layer for the ready stance, never a timed guard.
			Set.ParryPose = GhostCombatAssets::Locked(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_ChargedAttack"));
			if (!Set.ParryPose) return false;
			Set.ParryFrame = 45;
			bDirty = true;
		}
		static const TCHAR* Directions[] = { TEXT("Front"), TEXT("FrontRight"), TEXT("Right"), TEXT("BackRight"),
			TEXT("Back"), TEXT("BackLeft"), TEXT("Left"), TEXT("FrontLeft") };
		for (const bool bRun : {false, true})
		{
			auto& Clips = bRun ? Set.Run : Set.Walk;
			if (Clips.IsEmpty()) Clips.SetNum(UE_ARRAY_COUNT(Directions));
			if (Clips.Num() != UE_ARRAY_COUNT(Directions)) return false;
			for (int32 I = 0; I < Clips.Num(); ++I)
			{
				if (Clips[I] && !Clips[I]->GetName().StartsWith(TEXT("MF_Unarmed_"))) continue;
				const FString Name = FString(bRun ? TEXT("Strafe_Run_") : TEXT("Strafe_Walk_")) + Directions[I];
				Clips[I] = LoadObject<UAnimSequence>(nullptr, *(Pack + Name + TEXT(".") + Name));
				if (!Clips[I] || Clips[I]->GetSkeleton() != Set.Idle->GetSkeleton()) return false;
				bDirty = true;
			}
		}
		return true;
	}

	static bool InstallMeleePressure(UGhostMoveSetDataAsset& Set)
	{
		const int32 OriginalCount = Set.Moves.Num();
		const auto* Punch = Set.Find(TEXT("Enemy.Punch"));
		if (!Punch || Punch->Hits.IsEmpty()) return false;
		bool bDirty = false;
		if (!InstallBoxerStance(Set, bDirty)) return false;
		// Appending moves can reallocate the array containing Punch.
		const auto Template = Punch->Hits[0];
		const auto SwingSound = Punch->Effects.Sound;
		for (const auto& Row : MeleeStrikes)
		{
			if (auto* Existing = Set.Moves.FindByPredicate([&Row](const auto& M){ return M.ID == Row.ID; }))
			{
				// The old third strike began mid-kick, well before its left
				// hand trace. Only replace that stock clip and its source keys.
				if (Row.ID != TEXT("Enemy.FinishFast") || !Existing->Animation ||
					Existing->Animation->GetFName() != TEXT("MM_Attack_03_Locked") || Existing->Hits.Num() != 1) continue;
				Existing->Animation = GhostCombatAssets::Locked(
					FString(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/")) + Row.Clip);
				Existing->StartFrame = Row.Start;
				Existing->EndFrame = Row.End;
				Existing->Effects.SoundFrame = Row.HitStart - 3;
				auto& Hit = Existing->Hits[0];
				Hit.Bone = Row.Bone;
				Hit.Start = Row.HitStart;
				Hit.End = Row.HitEnd;
				Hit.SwingSide = 1.f;
				bDirty = true;
				continue;
			}
			auto& Move = Set.Moves.AddDefaulted_GetRef();
			Move.ID = Row.ID;
			Move.Animation = GhostCombatAssets::Locked(
				FString(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/")) + Row.Clip);
			Move.StartFrame = Row.Start;
			Move.EndFrame = Row.End;
			Move.Rate = Row.Rate;
			Move.BlendIn = Row.bFinisher ? .075f : .045f;
			Move.Distance = Row.Distance;
			Move.TravelDelay = Row.Delay;
			Move.TravelSeconds = Row.Travel;
			Move.Effects.Sound = SwingSound;
			Move.Effects.SoundFrame = Row.HitStart - 3;
			Move.Effects.Pitch = Row.bFinisher ? .88f : 1.1f;

			auto& Hit = Move.Hits.AddDefaulted_GetRef();
			Hit.Shape = EGhostHitShape::Fist;
			Hit.Bone = Row.Bone;
			Hit.Start = Row.HitStart;
			Hit.End = Row.HitEnd;
			Hit.Radius = Row.Radius;
			Hit.Damage = Row.Damage;
			Hit.Stun = Row.Stun;
			Hit.bMeleeFinisher = Row.bFinisher;
			Hit.GuardCostOverride = Row.bFinisher ? 38.f : 15.f;
			Hit.Reaction.PushDistance = Row.Push;
			Hit.Reaction.PushSeconds = Row.bFinisher ? .14f : .08f;
			Hit.Reaction.Type = Row.bFinisher ? EGhostReactionType::Heavy :
				Row.Bone == TEXT("hand_l") ? EGhostReactionType::LightRight : EGhostReactionType::LightLeft;
			Hit.Shake = Template.Shake;
			Hit.Impact = Template.Impact;
			Hit.SwingSide = Row.Bone == TEXT("hand_l") ? -1.f : 1.f;
			Hit.Presentation = MeleeProfile(Set, Template.Presentation.Get(), Row.bFinisher);
			Hit.HitStop = Hit.Presentation->Cue.Stop;
		}
		if (!Set.Find(PoiseBreakID))
		{
			auto& Move = Set.Moves.AddDefaulted_GetRef();
			Move.ID = PoiseBreakID;
			Move.Action = EGhostAction::Reaction;
			Move.Animation = GhostCombatAssets::Locked(TEXT("/Game/Katana/Animations/08_Hit/03_Hit_Large/AS_Hit_Large_F_Seq"));
			Move.BlendIn = .02f;
			Move.BlendOut = .09f;
			if (Move.Animation && Move.FPS() > 0.f)
			{
				Move.EndFrame = FMath::Min(Move.Animation->GetNumberOfSampledKeys() - 1, FMath::RoundToInt(Move.FPS() * .65f));
				Move.Rate = Move.EndFrame / (Move.FPS() * .6f);
			}
		}
		if (!Validate(&Set) || ((bDirty || OriginalCount != Set.Moves.Num()) && !GhostCombatAssets::Save(&Set)))
		{
			Set.Moves.SetNum(OriginalCount);
			return false;
		}
		UE_LOG(LogTemp, Display, TEXT("Melee pressure %s: %d moves added"), *Set.GetName(), Set.Moves.Num() - OriginalCount);
		return true;
	}

	static bool Mage(UGhostMoveSetDataAsset& Set, const FGhostHitWindow& TemplateHit)
	{
		Set.DisplayName = TEXT("Ember");
		Set.Moves.RemoveAll([](const auto& Move)
		{
			for (const auto& Strike : MeleeStrikes)
				if (Move.ID == Strike.ID) return true;
			return Move.ID == TEXT("Enemy.Punch") || Move.ID == PoiseBreakID;
		});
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
			bool bDirty = false;
			if (!InstallBoxerStance(*Set, bDirty)) return false;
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

bool BuildGhostMeleePressure()
{
	// Bootstrap just these two data assets. BuildGhostHorde also installs maps and the mage.
	if (!GhostCombatAssets::CreateSet(true)) return false;
	auto* Boxer = LoadObject<UGhostMoveSetDataAsset>(nullptr,
		TEXT("/Game/Combat/Data/DA_UnarmedEnemyMoveSet.DA_UnarmedEnemyMoveSet"));
	if (!Boxer || !GhostHordeAssets::Build(*Boxer, false)) return false;
	auto* Melee = LoadObject<UGhostMoveSetDataAsset>(nullptr,
		TEXT("/Game/Combat/Data/DA_HordeMeleeMoveSet.DA_HordeMeleeMoveSet"));
	return Melee && GhostHordeAssets::InstallMeleePressure(*Boxer) && GhostHordeAssets::InstallMeleePressure(*Melee);
}

bool BuildGhostHordeMoves()
{
	const auto* Boxer = LoadObject<UGhostMoveSetDataAsset>(nullptr,
		TEXT("/Game/Combat/Data/DA_UnarmedEnemyMoveSet.DA_UnarmedEnemyMoveSet"));
	return Boxer && GhostHordeAssets::Build(*Boxer,false) && GhostHordeAssets::Build(*Boxer,true);
}
