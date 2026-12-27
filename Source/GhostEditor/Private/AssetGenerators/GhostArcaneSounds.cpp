#include "Audio.h"
#include "Factories/SoundFactory.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostArcaneSounds
{
constexpr int32 Rate = 48000;
enum class ESound { Switch, Assist, Cast, Hit, Gravity, Enemy, Finisher };

struct FEffect
{
	const TCHAR* Name;
	ESound Type;
	float Seconds;
	float Peak;
};

// Integrated frequency sweep. Each partial follows a separate, non-periodic transient.
static float Sweep(float T, float From, float To, float Glide)
{
	return FMath::Sin(UE_TWO_PI * (To*T + ((From-To)/Glide) * (1.f-FMath::Exp(-Glide*T))));
}

static float Ring(float T, float Hz, float Decay)
{
	return FMath::Sin(UE_TWO_PI * Hz*T) * FMath::Exp(-Decay*T);
}

static float Sample(ESound Type, float T, float Low, float Mid, float Air)
{
	switch (Type)
	{
	case ESound::Switch:
	{
		// Two opposite air passes, synchronized with arrival and departure of the meshes.
		const float Arrival = FMath::Exp(-410.f*FMath::Square(T-.083f));
		const float Departure = FMath::Exp(-176.f*FMath::Square(T-.204f));
		return Arrival * (.87f*Mid + .18f*Air + .21f*Sweep(T,97,1090,7))
			+ Departure * (1.07f*Low + .31f*Mid + .19f*Sweep(T,1240,81,9))
			+ .21f * Ring(T,1747,23);
	}
	case ESound::Assist:
	{
		const float Flash = (.83f*Air + .48f*Mid) * FMath::Exp(-118*T);
		const float Strike = .78f*Sweep(T,310,64,74) * FMath::Exp(-18*T);
		const float Shimmer = .33f*Ring(T,1435,23) + .18f*Ring(T,2681,15) + .16f*Ring(T,2703,18)
			+ .13f*Ring(T,4532,29);
		const float Rebound = T - .043f;
		const float Echo = Rebound < 0.f ? 0.f : (.51f*Mid + .17f*Air) * FMath::Exp(-62*Rebound);
		return Flash + Strike + Shimmer + Echo;
	}
	case ESound::Cast:
	{
		const float Breath = FMath::Exp(-750.f*FMath::Square(T-.046f));
		return Breath * (.67f*Mid + .23f*Air + .19f*Sweep(T,218,1660,13))
			+ .28f*Ring(T,515,35) + .18f*Ring(T,2092,21) + .11f*Ring(T,3529,18);
	}
	case ESound::Hit:
	{
		// A bright discharge with a short, uneven train of secondary arcs.
		float Sum = (.65f*Mid + .42f*Air + .53f*Sweep(T,732,114,92)) * FMath::Exp(-32*T);
		for (int32 I = 0; I < 4; ++I)
		{
			const float A = T - (.006f + .009f*I + .0049f*I*I);
			if (A >= 0.f) Sum += (.54f*Air*FMath::Exp(-185*A) + .21f*Ring(A,1978+683*I,34)) / (1.f + .35f*I);
		}
		return Sum;
	}
	case ESound::Gravity:
	{
		const float Swirl = .68f + .32f*Sweep(T,2,17,4);
		const float Pull = FMath::SmoothStep(0.f,.09f,T) * (1.f-FMath::SmoothStep(.34f,.61f,T));
		const float A = T - .375f;
		const float Snap = A < 0.f ? 0.f : (.61f*Mid + .48f*Sweep(A,219,51,49)) * FMath::Exp(-16*A);
		return Pull * (.49f*Sweep(T,145,46,7) + Swirl * (1.48f*Low + .44f*Mid + .14f*Sweep(T,111,942,5))) + Snap;
	}
	case ESound::Enemy:
	{
		// A coarse warning below the player's casting effects.
		const float Growl = .65f + .35f*Sweep(T,48,19,9);
		const float Body = FMath::SmoothStep(0.f,.031f,T) * FMath::Exp(-6*T);
		return Body * Growl * (.93f*Mid + .32f*Air + .54f*Sweep(T,802,161,11) + .38f*Sweep(T,379,106,9))
			+ (.64f*Mid + .36f*Air) * FMath::Exp(-62*T);
	}
	case ESound::Finisher:
	{
		const float Edge = (.86f*Air + .65f*Mid) * FMath::Exp(-75*T) + .21f*Ring(T,2130,21);
		const float A = FMath::Max(0.f,T-.012f);
		const float Body = (.92f*Sweep(A,247,48,49) + .37f*Sweep(A,491,104,43)) * FMath::Exp(-10*A);
		float Tail = (1.54f*Low + .4f*Mid) * FMath::Exp(-6*T);
		for (int32 I = 0; I < 7; ++I)
		{
			const float Age = T - (.039f + .019f*I + .0087f*I*I);
			if (Age >= 0.f) Tail += (.56f*Mid + .29f*Air) * FMath::Exp(-77*Age)/(1.f + .36f*I);
		}
		return Edge + Body + Tail;
	}
	}
	return 0.f;
}

static bool Render(const FEffect& Effect, const FString& File)
{
	FRandomStream Random(11117 + 293 * int32(Effect.Type));
	TArray<float> Signal;
	Signal.SetNumUninitialized(FMath::RoundToInt(Effect.Seconds * Rate));
	float Bass = 0.f, Band = 0.f, DC = 0.f, Peak = 0.f;
	for (int32 I = 0; I < Signal.Num(); ++I)
	{
		const float T = float(I) / Rate;
		const float Noise = Random.FRandRange(-1.f,1.f);
		Bass += .036f * (Noise - Bass);
		Band += .28f * (Noise - Band);
		const float Value = Sample(Effect.Type, T, Bass, Band - Bass, Noise - Band);
		DC += .0025f * (Value - DC);
		const float Dry = Value - DC;
		const float Gate = FMath::SmoothStep(0.f,.00055f,T)
			* FMath::SmoothStep(0.f,.017f,float(Signal.Num()-1-I) / Rate);
		Signal[I] = Gate * Dry / FMath::Sqrt(1.f + Dry*Dry);
		Peak = FMath::Max(Peak, FMath::Abs(Signal[I]));
	}
	if (!FMath::IsFinite(Peak) || Peak < .01f) return false;
	TArray<int16> PCM;
	PCM.Reserve(Signal.Num());
	for (const float Value : Signal) PCM.Add(int16(FMath::RoundToInt(Value * (32767.f*Effect.Peak/Peak))));
	TArray<uint8> Bytes;
	SerializeWaveFile(Bytes, reinterpret_cast<const uint8*>(PCM.GetData()), PCM.Num()*sizeof(int16), 1, Rate);
	return FFileHelper::SaveArrayToFile(Bytes, *File);
}

static bool Install(const FEffect& Effect, const FString& Directory)
{
	const FString Name(Effect.Name);
	const FString Path = TEXT("/Game/Combat/Audio/") + Name;
	const FString File = Directory / (Name + TEXT(".wav"));
	const bool bExisting = FPackageName::DoesPackageExist(Path);
	// A clean checkout has the SoundWave assets but no local mixing stems.
	if ((!bExisting || !IFileManager::Get().FileExists(*File)) && !Render(Effect, File)) return false;
	if (bExisting) return LoadObject<USoundWave>(nullptr, *(Path + TEXT(".") + Name)) != nullptr;
	auto* Factory = NewObject<USoundFactory>();
	Factory->SuppressImportDialogs();
	bool bCanceled = false;
	auto* Wave = Cast<USoundWave>(Factory->ImportObject(USoundWave::StaticClass(), CreatePackage(*Path),
		FName(*Name), RF_Public | RF_Standalone | RF_Transactional, File, nullptr, bCanceled));
	return !bCanceled && Wave && GhostCombatAssets::Save(Wave);
}

static bool Build()
{
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("GeneratedAudio"));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FEffect Effects[] = {
		{TEXT("S_Switch"), ESound::Switch, .43f, .74f},
		{TEXT("S_Assist"), ESound::Assist, .46f, .88f},
		{TEXT("S_ArcaneCast"), ESound::Cast, .25f, .70f},
		{TEXT("S_ArcaneHit"), ESound::Hit, .27f, .78f},
		{TEXT("S_Gravity"), ESound::Gravity, .67f, .78f},
		{TEXT("S_EnemyCast"), ESound::Enemy, .43f, .74f},
		{TEXT("S_Finisher"), ESound::Finisher, .82f, .90f}
	};
	for (const auto& Effect : Effects)
		if (!Install(Effect, Directory))
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot create combat sound %s"), Effect.Name);
			return false;
		}
	return true;
}
}

bool BuildGhostArcaneSounds()
{
	return GhostArcaneSounds::Build();
}
