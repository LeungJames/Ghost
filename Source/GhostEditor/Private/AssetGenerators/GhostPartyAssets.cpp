#include "Combat/GhostPartyProfile.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); bool CreateInputs(); }

bool BuildGhostParty()
{
	if (!GhostCombatAssets::CreateInputs()) return false;
	const FString Path(TEXT("/Game/Combat/Data/DA_Party"));
	const bool bNew = !FPackageName::DoesPackageExist(Path);
	auto* Profile = bNew ? NewObject<UGhostPartyProfile>(CreatePackage(*Path), TEXT("DA_Party"), RF_Public | RF_Standalone)
		: LoadObject<UGhostPartyProfile>(nullptr, *(Path + TEXT(".DA_Party")));
	if (!Profile) return false;
	if (bNew)
	{
		Profile->Mage = LoadObject<UGhostMoveSetDataAsset>(nullptr, TEXT("/Game/Combat/Data/DA_MageMoveSet.DA_MageMoveSet"));
		Profile->SwitchFX = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Combat/FX/Niagara/NS_Switch.NS_Switch"));
		Profile->SwitchSound = LoadObject<USoundBase>(nullptr, TEXT("/Game/Combat/Audio/S_Dodge.S_Dodge"));
		Profile->Echo = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Combat/FX/Materials/M_Echo.M_Echo"));
	}
	if (!Profile->Mage || !Profile->SwitchFX || !Profile->SwitchSound || !Profile->Echo ||
		Profile->SwitchCooldown < .45f || Profile->SideDistance < 0.f) return false;
	return !bNew || GhostCombatAssets::Save(Profile);
}
