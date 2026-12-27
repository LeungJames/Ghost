#include "GhostSkillBuilder.h"
#include "Combat/GhostPartyProfile.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/Data/GhostBladeTrajectoryProfile.h"
#include "Curves/CurveFloat.h"
#include "Engine/StaticMesh.h"

bool BuildGhostMoonArt();
bool BuildGhostOrbitMoves(UGhostMoveSetDataAsset& Set);

namespace GhostOrbitAssets
{
	using namespace GhostSkillAssets;
	static UCurveFloat* Timing(const FString& Name, float Mid)
	{
		const FString Path = TEXT("/Game/Combat/Moon/")+Name;
		if (FPackageName::DoesPackageExist(Path)) return Load<UCurveFloat>(Path);
		auto* Curve = NewObject<UCurveFloat>(CreatePackage(*Path), *Name, RF_Public|RF_Standalone|RF_Transactional);
		Curve->FloatCurve.AddKey(0.f,0.f);
		Curve->FloatCurve.AddKey(.5f,Mid);
		Curve->FloatCurve.AddKey(1.f,1.f);
		return GhostCombatAssets::Save(Curve) ? Curve : nullptr;
	}

	static UGhostBladeTrajectoryProfile* Profile()
	{
		const FString Path = TEXT("/Game/Combat/Moon/DA_MoonPaths");
		if (FPackageName::DoesPackageExist(Path)) return Load<UGhostBladeTrajectoryProfile>(Path);
		auto* P = NewObject<UGhostBladeTrajectoryProfile>(CreatePackage(*Path),TEXT("DA_MoonPaths"),RF_Public|RF_Standalone|RF_Transactional);
		P->Mesh = Load<UStaticMesh>(TEXT("/Game/Combat/Moon/SM_Moonblade"));
		P->Outbound = Timing(TEXT("C_MoonOut"),.59f);
		P->Inbound = Timing(TEXT("C_MoonIn"),.45f);
		return P->Mesh && P->Outbound && P->Inbound && GhostCombatAssets::Save(P) ? P : nullptr;
	}
}

bool BuildGhostOrbitBlades()
{
	if (!BuildGhostMoonArt()) return false;
	auto* Profile = GhostOrbitAssets::Profile();
	if (!Profile || !Profile->Mesh || !Profile->Inbound || !Profile->Outbound) return false;

	using namespace GhostSkillAssets;
	const FString Path = TEXT("/Game/Combat/Data/DA_OrbitMoveSet");
	auto* Set = FPackageName::DoesPackageExist(Path) ? Load<UGhostMoveSetDataAsset>(Path)
		: NewObject<UGhostMoveSetDataAsset>(CreatePackage(*Path),TEXT("DA_OrbitMoveSet"),RF_Public|RF_Standalone|RF_Transactional);
	if (!Set) return false;
	const bool bBind = !Set->OrbitProfile;
	if (bBind) Set->OrbitProfile = Profile;
	if (!BuildGhostOrbitMoves(*Set) || (bBind && !GhostCombatAssets::Save(Set))) return false;
	auto* Party = Load<UGhostPartyProfile>(TEXT("/Game/Combat/Data/DA_Party"));
	if (!Party || !Party->Mage) return false;
	const FString LoadoutPath = TEXT("/Game/Combat/Data/DA_MageLoadout");
	const bool bAttach = !Party->MageLoadout;
	if (bAttach)
		Party->MageLoadout = FPackageName::DoesPackageExist(LoadoutPath) ? Load<UGhostLoadoutDataAsset>(LoadoutPath)
			: NewObject<UGhostLoadoutDataAsset>(CreatePackage(*LoadoutPath),TEXT("DA_MageLoadout"),RF_Public|RF_Standalone|RF_Transactional);
	auto* Slots = Party->MageLoadout.Get();
	if (!Slots) return false;
	if (!Slots->AdditionalMelee.Contains(Set))
	{
		Slots->AdditionalMelee.Add(Set);
		if (!GhostCombatAssets::Save(Slots)) return false;
	}
	bool bChanged = bAttach;
	if (!Party->Assists.ContainsByPredicate([Set](const auto& Row){ return Row.Set == Set; }))
	{
		auto& Row = Party->Assists.AddDefaulted_GetRef();
		Row.Set = Set;
		Row.Ground = TEXT("Orbit.Assist");
		Row.Air = TEXT("Orbit.Assist.Air");
		Row.Ranged = TEXT("Orbit.Wave");
		Row.AirRanged = TEXT("Orbit.Wave.Air");
		Row.Approach = 155.f;
		bChanged = true;
	}
	return !bChanged || GhostCombatAssets::Save(Party);
}
