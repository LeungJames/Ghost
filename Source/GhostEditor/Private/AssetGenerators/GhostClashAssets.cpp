#include "Feedback/GhostClashProfile.h"

#include "Audio.h"
#include "Core/CameraShakeAsset.h"
#include "Factories/SoundFactory.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostClashAssets
{
	constexpr EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
	constexpr int32 Rate = 48000;

	template<class T> static T* Load(const FString& Path)
	{
		return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
	}

	// Independent layers let designers replace one transient without having to remix the others.
	enum class ELayer { Metal, Thump, Ring, Shatter, Catch };

	static float Sample(ELayer Layer, float T, float Low, float High)
	{
		auto Resonance = [](float Age, float Hz, float Decay)
		{
			return FMath::Sin(UE_TWO_PI*Hz*Age) * FMath::Exp(-Decay*Age);
		};
		switch (Layer)
		{
		case ELayer::Metal:
			return .58f * High * FMath::Exp(-96*T)
				+ .28f * Resonance(T,795,29) + .21f * Resonance(T,1804,42)
				+ .15f * Resonance(T,3311,26) + .1f * Resonance(T,5682,74);
		case ELayer::Thump:
		{
			// Integrated phase of a pressure pulse dropping from 211 Hz to 63 Hz.
			const float Cycles = 63*T + (148.f/59.f)*(1.f-FMath::Exp(-59*T));
			return .69f * FMath::Sin(UE_TWO_PI*Cycles) * FMath::Exp(-20*T)
				+ .8f * Low * FMath::Exp(-29*T);
		}
		case ELayer::Ring:
			return (1.f-FMath::Exp(-180*T)) * (.32f * Resonance(T,2391,12)
				+ .22f * Resonance(T,2408,14) + .18f * Resonance(T,3775,16));
		case ELayer::Shatter:
		{
			float Sum = .44f * High * FMath::Exp(-19*T);
			constexpr float Delays[] = {0.f,.022f,.053f,.093f,.149f};
			for (int32 I=0; I<UE_ARRAY_COUNT(Delays); ++I)
			{
				const float Age = T - Delays[I];
				if (Age >= 0.f) Sum += (.55f * High * FMath::Exp(-170*Age)
					+ .28f * Resonance(Age, 1820.f + 886.f*I, 34.f)) / (1.f + .32f*I);
			}
			return Sum;
		}
		case ELayer::Catch:
		{
			const float Rebound = T - .035f;
			const float Snap = (.56f*High + .23f*Low) * FMath::Exp(-160*T) + .32f*Resonance(T,1391,97);
			return Rebound < 0.f ? Snap : Snap + .37f*High * FMath::Exp(-200*Rebound)
				+ .33f*Resonance(Rebound,876,92);
		}
		}
		return 0.f;
	}

	static USoundWave* MakeLayer(const FString& Name, ELayer Layer, float Seconds)
	{
		const FString Path = TEXT("/Game/Combat/Audio/") + Name;
		if (FPackageName::DoesPackageExist(Path)) return Load<USoundWave>(Path);
		FRandomStream Noise(2907 + int32(Layer));
		TArray<int16> Samples;
		Samples.SetNumUninitialized(FMath::RoundToInt(Rate * Seconds));
		float Low = 0.f;
		for (int32 I = 0; I < Samples.Num(); ++I)
		{
			const float T = float(I) / Rate;
			const float White = Noise.FRandRange(-1.f,1.f);
			Low += .17f * (White - Low);
			const float Fade = FMath::SmoothStep(0.f,.0006f,T) * FMath::SmoothStep(0.f,.012f,Seconds-T);
			const float Value = Fade * Sample(Layer, T, Low, White-Low);
			Samples[I] = int16(29400.f * FMath::Clamp(Value,-1.f,1.f));
		}
		TArray<uint8> Wav;
		SerializeWaveFile(Wav, reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num()*sizeof(int16), 1, Rate);
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
			TEXT("GeneratedAudio"), Name + TEXT(".wav")));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
		if (!FFileHelper::SaveArrayToFile(Wav, *File)) return nullptr;
		auto* Factory = NewObject<USoundFactory>();
		Factory->SuppressImportDialogs();
		bool bCanceled = false;
		auto* Wave = Cast<USoundWave>(Factory->ImportObject(USoundWave::StaticClass(), CreatePackage(*Path),
			FName(*Name), Flags, File, nullptr, bCanceled));
		return !bCanceled && Wave && GhostCombatAssets::Save(Wave) ? Wave : nullptr;
	}
}

bool BuildGhostClashFX()
{
	using namespace GhostClashAssets;
	const FString Path = TEXT("/Game/Combat/Data/DA_ClashFeedback");
	const bool bExisting = FPackageName::DoesPackageExist(Path);
	auto* Profile = bExisting ? Load<UGhostClashProfile>(Path)
		: NewObject<UGhostClashProfile>(CreatePackage(*Path), TEXT("DA_ClashFeedback"), Flags);
	if (!Profile) return false;
	// Only repair missing references on subsequent runs. Keep all tuned values and custom assets.
	if (Profile->Ink && Profile->Glow && Profile->Shake && Profile->Metal && Profile->Thump &&
		Profile->Ring && Profile->Shatter && Profile->GunCatch) return true;
	if (!Profile->Ink) Profile->Ink = Load<UMaterialInterface>(TEXT("/Game/Combat/FX/Materials/M_KatanaSlash"));
	if (!Profile->Glow) Profile->Glow = Load<UMaterialInterface>(TEXT("/Game/Combat/FX/Materials/M_ImpactGlow"));
	if (!Profile->Shake) Profile->Shake = Load<UCameraShakeAsset>(TEXT("/Game/Combat/Camera/CS_GhostImpact"));
	if (!Profile->Metal) Profile->Metal = MakeLayer(TEXT("S_ClashMetal"), ELayer::Metal, .21f);
	if (!Profile->Thump) Profile->Thump = MakeLayer(TEXT("S_ClashThump"), ELayer::Thump, .26f);
	if (!Profile->Ring) Profile->Ring = MakeLayer(TEXT("S_ClashRing"), ELayer::Ring, .43f);
	if (!Profile->Shatter) Profile->Shatter = MakeLayer(TEXT("S_ClashShatter"), ELayer::Shatter, .34f);
	if (!Profile->GunCatch) Profile->GunCatch = MakeLayer(TEXT("S_GunCatch"), ELayer::Catch, .10f);
	return Profile->Ink && Profile->Glow && Profile->Shake && Profile->Metal && Profile->Thump
		&& Profile->Ring && Profile->Shatter && Profile->GunCatch && GhostCombatAssets::Save(Profile);
}
