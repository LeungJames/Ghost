#include "Combat/GhostExecutionProfile.h"
#include "Combat/GhostPartyProfile.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Sound/SoundBase.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }
bool BuildGhostArcaneSounds();

namespace GhostArcaneMix
{
	template<class T>
	T* Get(const TCHAR* Folder, const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/%s/%s.%s"), Folder, Name, Name);
		return LoadObject<T>(nullptr, *Path);
	}

	// Upgrade stock layers only. Preserve alternate audio and pitch edits.
	static bool Route(UObject* Owner, TObjectPtr<USoundBase>& Slot, FName Previous, const TCHAR* Next)
	{
		if (Slot && Slot->GetFName() != Previous) return true;
		Slot = Get<USoundBase>(TEXT("Audio"), Next);
		return Slot && GhostCombatAssets::Save(Owner);
	}

	static bool Spells(bool bEnemy)
	{
		auto* Table = Get<UGhostMoveSetDataAsset>(TEXT("Data"), bEnemy ? TEXT("DA_HordeMageMoveSet") : TEXT("DA_MageMoveSet"));
		if (!Table) return false;
		bool bDirty = false;
		for (auto& Move : Table->Moves)
		{
			if (Move.Hits.IsEmpty() || Move.Hits[0].Shape != EGhostHitShape::Spell) continue;
			auto& FX = Move.Effects;
			if (FX.Sound && (bEnemy || FX.Sound->GetFName() != TEXT("S_Crystal"))) continue;
			const bool bGravity = Move.Hits[0].Spell == EGhostSpell::Gravity;
			FX.Sound = Get<USoundBase>(TEXT("Audio"), bEnemy ? TEXT("S_EnemyCast") :
				bGravity ? TEXT("S_Gravity") : TEXT("S_ArcaneCast"));
			if (!FX.Sound) return false;
			if (bEnemy) FX.SoundFrame = FMath::Max(Move.StartFrame, Move.Hits[0].Start - 10);
			bDirty = true;
		}
		return !bDirty || GhostCombatAssets::Save(Table);
	}
}

bool BuildGhostArcaneMix()
{
	using namespace GhostArcaneMix;
	if (!BuildGhostArcaneSounds()) return false;
	auto* Party = Get<UGhostPartyProfile>(TEXT("Data"),TEXT("DA_Party"));
	auto* Execution = Get<UGhostExecutionProfile>(TEXT("Data"),TEXT("DA_Executions"));
	if (!Party || !Execution) return false;
	for (const TCHAR* ID : {TEXT("DA_ArcaneBolt"), TEXT("DA_ArcaneShock"), TEXT("DA_ArcaneSlam"), TEXT("DA_ArcaneStorm")})
	{
		auto* Profile = Get<UGhostCombatPresentationProfile>(TEXT("Feedback"),ID);
		if (!Profile || !Route(Profile, Profile->TransientLayer, TEXT("S_Crystal"), TEXT("S_ArcaneHit"))) return false;
	}
	return Spells(false) && Spells(true) &&
		Route(Party, Party->SwitchSound, TEXT("S_Dodge"), TEXT("S_Switch")) &&
		Route(Party, Party->AssistSound, TEXT("S_ClashMetal"), TEXT("S_Assist")) &&
		Route(Execution, Execution->EndSound, TEXT("S_Slam"), TEXT("S_Finisher"));
}
