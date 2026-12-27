#include "Animation/AnimSequence.h"
#include "Animation/AnimNotifies/AnimNotify_PlayParticleEffect.h"
#include "Animation/AnimNotifies/AnimNotifyState_Trail.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "NiagaraSystem.h"
#include "Particles/ParticleSystem.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }
namespace GhostEffectsAssets { UNiagaraSystem* CreateSparks(const FString&, float, FLinearColor); }

bool BuildGhostArcaneFX()
{
	auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
	for (const TCHAR* Folder : { TEXT("/Game/AnimationPacks/Cruel_Sword_Finisher/Animations"),
		TEXT("/Game/AnimationPacks/Witch_Animation_Set/Animations") })
	{
		Registry.ScanPathsSynchronous({FString(Folder)});
		TArray<FAssetData> Clips;
		Registry.GetAssetsByPath(FName(Folder), Clips);
		if (!Clips.Num()) return false;
		for (const auto& Asset : Clips)
		{
			auto* Clip = Cast<UAnimSequence>(Asset.GetAsset());
			if (!Clip) continue;
			UE_LOG(LogTemp, Display, TEXT("ARCANE_CLIP %s %d"),*Clip->GetName(), Clip->GetNumberOfSampledKeys());
			const int32 Count = Clip->Notifies.RemoveAll([Clip](const FAnimNotifyEvent& Event)
			{
				auto* Particle = Cast<UAnimNotify_PlayParticleEffect>(Event.Notify);
				const auto* Trail = Cast<UAnimNotifyState_Trail>(Event.NotifyStateClass);
				const auto Legacy = [](const UObject* A)
				{
					return !A || A->GetPathName().StartsWith(TEXT("/Game/AnimationPacks/Cruel_Sword_Finisher/FX/"));
				};
				if (!(Particle && Legacy(Particle->PSTemplate)) && !(Trail && Legacy(Trail->PSTemplate))) return false;
				UE_LOG(LogTemp,Display,TEXT("MIGRATE_NOTIFY %s %s %.3f %.3f"),*Clip->GetName(),
					*Event.NotifyName.ToString(), Event.GetTime()*30.f, Event.GetDuration()*30.f);
				return true;
			});
			if (!Count) continue;
			Clip->RefreshCacheData();
			Clip->PostEditChange();
			if (!GhostCombatAssets::Save(Clip)) return false;
		}
	}
	using GhostEffectsAssets::CreateSparks;
	return CreateSparks(TEXT("Arcane"), 1.15f, {.46f,.12f,1.f})
		&& CreateSparks(TEXT("Ember"), 1.35f, {1.f,.14f,.009f})
		&& CreateSparks(TEXT("Switch"), .85f, {.37f,.7f,1.f})
		&& CreateSparks(TEXT("Assist"), 1.85f, {1.f,.76f,.29f})
		&& CreateSparks(TEXT("Execution"), 2.65f, {1.f,.48f,.065f});
}
