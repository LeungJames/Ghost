#include "GhostSkillBuilder.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostPartyProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"

namespace GhostBriarAssets
{
using namespace GhostSkillAssets;

static FName Rename(FName ID)
{
	const FString Key = ID.ToString();
	return Key.StartsWith(TEXT("Mage.")) ? FName(*(TEXT("Briar.")+Key.Mid(5))) : ID;
}

static UGhostCombatPresentationProfile* Profile(const TCHAR* Suffix, bool bHeavy, bool bRapid)
{
	const FString Name = FString(TEXT("DA_Briar"))+Suffix;
	const FString Path = TEXT("/Game/Combat/Data/")+Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UGhostCombatPresentationProfile>(Path);
	auto* Asset = NewObject<UGhostCombatPresentationProfile>(CreatePackage(*Path),FName(*Name),
		RF_Public|RF_Standalone|RF_Transactional);
	auto& Cue = Asset->Cue;
	Cue.Weapon = EGhostWeaponFeel::Briar;
	Cue.Tint = FLinearColor(.055f,1.f,.29f);
	Cue.bHeavy = bHeavy;
	Cue.bRapid = bRapid;
	Cue.Stop = bRapid ? 0.f : bHeavy ? .075f : .025f;
	Cue.FOV = bRapid ? .25f : bHeavy ? -5.f : -1.5f;
	Cue.Shake = bRapid ? .16f : bHeavy ? .95f : .36f;
	Cue.Strength = bRapid ? .52f : bHeavy ? 1.15f : .85f;
	Cue.Rumble = bHeavy ? .64f : .22f;
	Cue.FlashSeconds = bHeavy ? .082f : .044f;
	return GhostCombatAssets::Save(Asset) ? Asset : nullptr;
}

// Seed a separate move graph from the calibrated Witch casts. Keep its authored
// windows, follow-ups and input bindings editable independently thereafter.
static bool Install(UGhostMoveSetDataAsset& Set)
{
	using S = EGhostSpell;
	auto* Seed = Profile(TEXT("Seed"),false,false);
	auto* Thorn = Profile(TEXT("Thorn"),false,true);
	auto* Harvest = Profile(TEXT("Harvest"),true,false);
	if (!Seed || !Thorn || !Harvest) return false;
	Set.Parts.Reset();
	Set.DisplayName = TEXT("BRIAR");
	Set.bBriar = true;
	Set.Style.Tint = Seed->Cue.Tint;
	for (auto* ID : {&Set.GroundLight,&Set.GroundHeavy,&Set.AirLight,&Set.AirHeavy,&Set.GroundFire,&Set.AirFire,
		&Set.Launcher,&Set.GroundHit,&Set.AirHit}) *ID = Rename(*ID);
	for (auto* List : {&Set.GroundDodges,&Set.AirDodges})
		for (auto& ID : *List) ID = Rename(ID);
	for (auto& Skill : Set.Skills)
	{
		Skill.Move = Rename(Skill.Move);
		Skill.Alternate = Rename(Skill.Alternate);
	}
	for (auto& Item : Set.Reactions.Moves) Item.Value = Rename(Item.Value);
	for (auto& M : Set.Moves)
	{
		M.ID = Rename(M.ID);
		M.TapMove = Rename(M.TapMove);
		M.FollowUp = Rename(M.FollowUp);
		for (auto& Branch : M.Branches) Branch.Next = Rename(Branch.Next);
		const bool bCombo = M.ID == TEXT("Briar.Light1") || M.ID == TEXT("Briar.Light2") || M.ID == TEXT("Briar.Light3")
			|| M.ID == TEXT("Briar.Air1") || M.ID == TEXT("Briar.Air2") || M.ID == TEXT("Briar.Air3")
			|| M.ID == TEXT("Briar.Leap") || M.ID == TEXT("Briar.AirGravity");
		const bool bVolley = M.Action == E::Shoot || M.ID == TEXT("Briar.Rain") || M.ID == TEXT("Briar.Volley");
		const bool bReap = M.ID == TEXT("Briar.Thunder") || M.ID == TEXT("Briar.Storm") || M.ID == TEXT("Briar.Chain")
			|| M.ID == TEXT("Briar.Gravity") || M.Action == E::DiveLand;
		for (auto& H : M.Hits)
		{
			if (H.Shape != EGhostHitShape::Spell) continue;
			const bool bSeed = bCombo || (!bReap && M.bUninterruptible && H.Spell == S::Gravity);
			H.Spell = bSeed ? S::Seed : bReap ? S::Harvest : H.Spell == S::Nova ? S::Nova : S::Thorn;
			H.Presentation = bVolley ? Thorn : bReap || M.bUninterruptible ? Harvest : Seed;
			H.Impact = nullptr;
			H.HitStop = H.Presentation->Cue.Stop;
			if (bSeed) { H.Damage *= .8f; H.BlastRadius = 0; }
			if (M.ID == TEXT("Briar.Thunder")) { H.Damage = 26.f; H.PoiseDamage = 10.f; H.BlastRadius = 160.f; }
			if (M.ID == TEXT("Briar.Gravity")) { H.Damage = 22.f; H.PoiseDamage = 9.f; H.BlastRadius = 225.f; }
			if (M.ID == TEXT("Briar.Storm")) { H.Damage = 42.f; H.PoiseDamage = 24.f; }
			if (M.ID == TEXT("Briar.Chain")) { H.Damage = 19.f; H.BlastRadius = 160.f; }
		}
	}
	return true;
}

static bool Build()
{
	auto* Party = Load<UGhostPartyProfile>(TEXT("/Game/Combat/Data/DA_Party"));
	if (!Party || !Party->Mage || !Party->MageLoadout) return false;
	const FString Path(TEXT("/Game/Combat/Data/DA_BriarMoveSet"));
	const bool bCreate = !FPackageName::DoesPackageExist(Path);
	auto* Set = bCreate ? DuplicateObject<UGhostMoveSetDataAsset>(Party->Mage.Get(),CreatePackage(*Path),TEXT("DA_BriarMoveSet"))
		: Load<UGhostMoveSetDataAsset>(Path);
	if (!Set) return false;
	if (bCreate)
	{
		Set->SetFlags(RF_Public|RF_Standalone|RF_Transactional);
		if (!Install(*Set)) return false;
	}
	TArray<FText> Errors;
	if (!Set->CheckMoves(Errors) || !Set->bBriar)
	{
		for (const FText& Error : Errors) UE_LOG(LogTemp,Error,TEXT("%s"),*Error.ToString());
		return false;
	}
	if (bCreate && !GhostCombatAssets::Save(Set)) return false;
	if (!Party->MageLoadout->AdditionalMelee.Contains(Set))
	{
		Party->MageLoadout->AdditionalMelee.Add(Set);
		if (!GhostCombatAssets::Save(Party->MageLoadout)) return false;
	}
	for (const auto& Assist : Party->Assists) if (Assist.Set == Set) return true;
	for (const auto& Source : Party->Assists)
	{
		if (Source.Set != Party->Mage) continue;
		auto Row = Source;
		Row.Set = Set;
		for (auto* ID : {&Row.Ground,&Row.Air,&Row.Ranged,&Row.AirRanged})
		{
			*ID = Rename(*ID);
			if (!Set->Find(*ID)) return false;
		}
		Party->Assists.Add(Row);
		return GhostCombatAssets::Save(Party);
	}
	return false;
}
}

static FAutoConsoleCommand GhostBuildBriarCommand(TEXT("Ghost.BuildBriar"),
	TEXT("Seed the Briar ring and register its mage loadout and assist moves."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool bOK = GhostBriarAssets::Build();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildBriar %s"),bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));
