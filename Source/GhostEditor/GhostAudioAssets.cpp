#include "AssetRegistry/AssetRegistryModule.h"
#include "Factories/SoundFactory.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace GhostAudioAssets
{
bool Generate()
{
	const TCHAR* const SoundIDs[] = {
		TEXT("Draw"), TEXT("Sheathe"), TEXT("SwingLight"), TEXT("SwingHeavy"),
		TEXT("HitLight"), TEXT("HitHeavy"), TEXT("Launch"), TEXT("Rise"),
		TEXT("Dive"), TEXT("Slam"), TEXT("Dodge"), TEXT("Jump"),
		TEXT("Land"), TEXT("Punch"), TEXT("PunchHit")
	};
	for (const TCHAR* ID : SoundIDs)
	{
		const FString Name = FString(TEXT("S_")) + ID;
		const FString Path = TEXT("/Game/Combat/Audio/") + Name;
		if (FPackageName::DoesPackageExist(Path))
		{
			if (!LoadObject<USoundWave>(nullptr, *(Path + TEXT(".") + Name))) return false;
			continue;
		}

		const FString Source = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectDir(), TEXT("Tools/Audio/Waves"), Name + TEXT(".wav")));
		UPackage* Package = CreatePackage(*Path);
		USoundFactory* Factory = NewObject<USoundFactory>();
		Factory->SuppressImportDialogs();
		bool bCanceled = false;
		USoundWave* Wave = Cast<USoundWave>(Factory->ImportObject(USoundWave::StaticClass(),
			Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional, Source, nullptr, bCanceled));
		if (!Wave || bCanceled)
		{
			UE_LOG(LogTemp, Error, TEXT("Failed to import combat sound %s"), *Source);
			return false;
		}
		FAssetRegistryModule::AssetCreated(Wave);
		Package->MarkPackageDirty();
		const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		if (!UPackage::SavePackage(Package, Wave, *File, Args)) return false;
	}
	return true;
}
}
