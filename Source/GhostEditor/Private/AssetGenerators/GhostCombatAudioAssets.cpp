#include "Feedback/GhostCombatAudioProfile.h"
#include "Factories/SoundFactory.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostFoleyAssets
{
using Layer = EGhostFoley;

template<class T>
static T* FindOrCreate(const FString& Path)
{
	const FString Name = FPackageName::GetLongPackageAssetName(Path);
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<T>(nullptr,*(Path+TEXT(".")+Name));
	return NewObject<T>(CreatePackage(*Path), *Name, RF_Public|RF_Standalone|RF_Transactional);
}

static USoundWave* Import(const FString& Name)
{
	const FString Path = TEXT("/Game/Combat/Audio/") + Name;
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<USoundWave>(nullptr,*(Path+TEXT(".")+Name));
	const FString File = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("V6/Audio/Waves"), Name+TEXT(".wav")));
	if (!FPaths::FileExists(File)) return nullptr;
	auto* Factory = NewObject<USoundFactory>();
	Factory->SuppressImportDialogs();
	bool bCancelled = false;
	auto* Wave = Cast<USoundWave>(Factory->ImportObject(USoundWave::StaticClass(), CreatePackage(*Path),
		FName(*Name), RF_Public|RF_Standalone|RF_Transactional, File, nullptr, bCancelled));
	if (!Wave || bCancelled || Wave->NumChannels!=1 || Wave->Duration<=0.f) return nullptr;
	return GhostCombatAssets::Save(Wave) ? Wave : nullptr;
}

static bool Generate()
{
	const FString Path(TEXT("/Game/Combat/Data/DA_CombatAudio"));
	const FString Spatial(TEXT("/Game/Combat/Audio/ATT_CombatFoley"));
	auto* Profile = FindOrCreate<UGhostCombatAudioProfile>(Path);
	if (!Profile) return false;
	bool bChanged = false;
	if (!Profile->Attenuation)
	{
		auto* Sound = FindOrCreate<USoundAttenuation>(Spatial);
		if (!Sound) return false;
		if (!FPackageName::DoesPackageExist(Spatial))
		{
			Sound->Attenuation.bAttenuate = true;
			Sound->Attenuation.bSpatialize = true;
			Sound->Attenuation.AttenuationShapeExtents = FVector(660,0,0);
			Sound->Attenuation.FalloffDistance = 2150.f;
			if (!GhostCombatAssets::Save(Sound)) return false;
		}
		Profile->Attenuation = Sound;
		bChanged = true;
	}
	struct FEntry { Layer Type; int32 Count; };
	const FEntry Entries[] = {
		{Layer::Body,4}, {Layer::Trauma,4}, {Layer::Bone,3}, {Layer::Cut,3}, {Layer::Tear,3},
		{Layer::Burst,3}, {Layer::Tissue,4}, {Layer::Fall,3}, {Layer::Edge,4}, {Layer::AxeWind,3},
		{Layer::Chop,3}, {Layer::Pull,3}, {Layer::Plate,3}, {Layer::Parry,3}, {Layer::ExhaleM,4},
		{Layer::HurtM,4}, {Layer::ExhaleF,4}, {Layer::HurtF,4}, {Layer::Beast,5},
		{Layer::ThreatBlue,1}, {Layer::ThreatRed,1}
	};
	int32 Count = 0;
	for (const auto& E : Entries)
	{
		const FString Stem = TEXT("S_")+StaticEnum<Layer>()->GetNameStringByValue(int64(E.Type));
		auto& Family = Profile->Layers.FindOrAdd(E.Type);
		if (Family.Variations.IsEmpty())
		{
			for (int32 I=1; I<=E.Count; ++I)
			{
				const FString Name = E.Count==1 ? Stem : FString::Printf(TEXT("%s%02d"),*Stem,I);
				auto* Sound = Import(Name);
				if (!Sound)
				{
					UE_LOG(LogTemp,Error,TEXT("Unable to import combat foley %s"),*Name);
					return false;
				}
				Family.Variations.Add(Sound);
			}
			if (E.Count==1) Family.PitchSpread = 0.f;
			bChanged = true;
		}
		for (auto& Sound : Family.Variations)
			if (!IsValid(Sound.Get())) return false;
		Count += Family.Variations.Num();
	}
	UE_LOG(LogTemp,Display,TEXT("Combat audio: %d families, %d one-shots"),Profile->Layers.Num(),Count);
	return !bChanged || GhostCombatAssets::Save(Profile);
}
}

bool BuildGhostCombatAudio()
{
	return GhostFoleyAssets::Generate();
}

static FAutoConsoleCommand GhostBuildCombatAudio(TEXT("Ghost.BuildCombatAudio"),
	TEXT("Import combat material and voice layers and create the shared mix profile"),
	FConsoleCommandDelegate::CreateLambda([]
	{
		const bool bSuccess = BuildGhostCombatAudio();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildCombatAudio %s"),bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));
