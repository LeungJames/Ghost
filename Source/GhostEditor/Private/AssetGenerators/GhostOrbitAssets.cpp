#include "GhostSkillBuilder.h"
#include "Combat/Data/GhostBladeTrajectoryProfile.h"
#include "Curves/CurveFloat.h"
#include "Engine/StaticMesh.h"

bool BuildGhostMoonArt();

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
	return Profile && Profile->Mesh && Profile->Inbound && Profile->Outbound;
}
