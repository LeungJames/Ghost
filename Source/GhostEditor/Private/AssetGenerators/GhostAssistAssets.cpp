#include "GhostSkillBuilder.h"
#include "Combat/GhostPartyProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "NiagaraSystem.h"

namespace GhostAssistAssets
{
using namespace GhostSkillAssets;

enum class EStyle { Sword, Gauntlet, Mage };

static bool Install(UGhostMoveSetDataAsset& Set, const FGhostAssistMoves& Row, EStyle Style)
{
	const bool bMage = Style == EStyle::Mage, bSword = Style == EStyle::Sword;
	const auto* Source = Set.Find(bMage ? TEXT("Mage.Storm") : bSword ? TEXT("Katana.Ground.Flurry") : TEXT("Fist.Breaker"));
	if (!Source || Source->Hits.Num() < (bSword ? 3 : 1)) return false;
	// Copy calibrated effects and animation markers before adding moves can grow Set.Moves.
	const FMove Base = *Source;
	FHit Gravity;
	if (bMage)
	{
		const auto* Well = Set.Find(TEXT("Mage.Gravity"));
		if (!Well || Well->Hits.IsEmpty()) return false;
		Gravity = Well->Hits[0];
	}
	FBuilder Builder(Set);
	for (bool bAir : {false, true})
	{
		for (bool bProjectile : {false, true})
		{
			const FName ID = Row.Select(bProjectile, bAir);
			const int32 Last = bMage ? 32 : bSword ? (bProjectile ? 21 : 28) : 59;
			// Strike + bAir chooses the airborne montage without spending or restoring AirHits.
			auto* M = Builder.Add(ID, E::Strike, bAir, Base.StartFrame, Last, -1, bSword ? 1.12f : 1.35f);
			if (!M) continue;
			M->Animation = Base.Animation;
			M->bUninterruptible = true;
			M->DrawFrame = bSword ? M->StartFrame : -1;
			M->Effects = Base.Effects;
			M->Effects.End = FMath::Min(M->Effects.End, Last);
			M->Effects.bEcho = !bProjectile && !bMage;
			if (bMage)
			{
				Gravity.Start = Gravity.End = 4;
				Gravity.BlastRadius = 450.f;
				Gravity.bLowStagger = true;
				Gravity.Damage = 8.f;
				M->Hits.Add(Gravity);
				auto& Thunder = M->Hits.Add_GetRef(Base.Hits[0]);
				Thunder.Start = Thunder.End = 17;
				Thunder.BlastRadius = 275.f;
				Thunder.Damage = 38.f;
				Thunder.PoiseDamage = 17.f;
			}
			else if (bProjectile)
			{
				auto& Wave = M->Hits.Add_GetRef(Base.Hits[0]);
				Wave.Shape = EGhostHitShape::Spell;
				Wave.Spell = EGhostSpell::Blast;
				Wave.End = Wave.Start;
				Wave.BlastRadius = bSword ? 170.f : 205.f;
				Wave.Damage = 42.f;
				Wave.PoiseDamage = 18.f;
				Wave.Knockback = 0.f;
				Wave.Reaction.PushDistance = 75.f;
				Wave.Reaction.PushSeconds = .15f;
			}
			else if (bSword)
			{
				for (int32 I = 0; I < 3; ++I)
				{
					auto& Hit = M->Hits.Add_GetRef(Base.Hits[I]);
					Hit.Damage = I == 2 ? 21.f : 12.f;
					Hit.PoiseDamage = I == 2 ? 10.f : 4.f;
					Hit.Stun = .35f;
					Hit.Radius = FMath::Max(Hit.Radius, 31.f);
					Hit.Reaction.PushDistance = I == 2 ? 90.f : 0.f;
					Hit.Reaction.PushSeconds = .16f;
					Hit.PresentationScale = I == 2 ? 1.9f : 1.1f;
				}
			}
			else
			{
				Builder.Slam(*M, 43, 45, 48, 24, 220);
				auto& Quake = M->Hits.Last();
				Quake.Presentation = Load<UGhostCombatPresentationProfile>(TEXT("/Game/Combat/Feedback/DA_GauntletSlam"));
				Quake.OriginOffset = FVector(55, 0, 8);
				Quake.Reaction.PushDistance = 120.f;
				Quake.Reaction.PushSeconds = .18f;
				if (!Quake.Presentation) return false;
			}
			for (auto& H : M->Hits) H.bCanClash = H.bCanBeClashed = false;
		}
	}
	return Builder.Finish();
}

static bool InstallAll(UGhostPartyProfile& Profile)
{
	bool bChanged = false;
	if (!Profile.AssistFX)
	{
		Profile.AssistFX = Load<UNiagaraSystem>(TEXT("/Game/Combat/FX/Niagara/NS_Assist"));
		bChanged = true;
	}
	if (!Profile.AssistSound)
	{
		Profile.AssistSound = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_ClashMetal"));
		bChanged = true;
	}
	if (!Profile.AssistFX || !Profile.AssistSound || Profile.AssistWindow < 0.f || Profile.AssistCooldown < .45f) return false;
	auto Seed = [&](UGhostMoveSetDataAsset* Set, EStyle Style, const FString& Name, const FString& Wave, float Gap)
	{
		if (!Set) return false;
		auto* Row = Profile.Assists.FindByPredicate([Set](const auto& Entry) { return Entry.Set == Set; });
		if (!Row)
		{
			Row = &Profile.Assists.AddDefaulted_GetRef();
			Row->Set = Set;
			Row->Ground = FName(*Name);
			Row->Air = FName(*(Name + TEXT(".Air")));
			Row->Ranged = FName(*Wave);
			Row->AirRanged = FName(*(Wave + TEXT(".Air")));
			Row->Approach = Gap;
			bChanged = true;
		}
		return Install(*Set, *Row, Style);
	};
	auto* Sword = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
	auto* Fist = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_GauntletMoveSet"));
	if (!Seed(Sword, EStyle::Sword, TEXT("Katana.Assist.Dawn"), TEXT("Katana.Assist.Wave"), 210.f) ||
		!Seed(Fist, EStyle::Gauntlet, TEXT("Fist.Assist.Quake"), TEXT("Fist.Assist.Wave"), 125.f) ||
		!Seed(Profile.Mage, EStyle::Mage, TEXT("Mage.Assist.Storm"), TEXT("Mage.Assist.Storm"), 0.f)) return false;
	for (const auto& Row : Profile.Assists)
	{
		for (bool bAir : {false, true})
			for (bool bProjectile : {false, true})
			{
				const auto* M = Row.Set ? Row.Set->Find(Row.Select(bProjectile, bAir)) : nullptr;
				if (!M || M->bAir != bAir || !M->bUninterruptible || M->Hits.IsEmpty() ||
					M->Hits.ContainsByPredicate([](const auto& H) { return H.bCanClash || H.bCanBeClashed; }))
					return false;
			}
	}
	return !bChanged || GhostCombatAssets::Save(&Profile);
}
}

bool BuildGhostAssists()
{
	auto* Profile = GhostSkillAssets::Load<UGhostPartyProfile>(TEXT("/Game/Combat/Data/DA_Party"));
	return Profile && GhostAssistAssets::InstallAll(*Profile);
}
