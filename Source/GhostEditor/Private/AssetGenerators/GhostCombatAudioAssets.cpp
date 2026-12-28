#include "Feedback/GhostCombatAudioProfile.h"
#include "Factories/SoundFactory.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundSubmix.h"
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

static USoundWave* Import(const FString& Name, bool bImpact = false)
{
	const FString Path = TEXT("/Game/Combat/Audio/") + Name;
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<USoundWave>(nullptr,*(Path+TEXT(".")+Name));
	const FString File = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectSavedDir(), bImpact ? TEXT("GeneratedAudio") : TEXT("V6/Audio/Waves"), Name+TEXT(".wav")));
	if (!FPaths::FileExists(File)) return nullptr;
	auto* Factory = NewObject<USoundFactory>();
	Factory->SuppressImportDialogs();
	bool bCancelled = false;
	auto* Wave = Cast<USoundWave>(Factory->ImportObject(USoundWave::StaticClass(), CreatePackage(*Path),
		FName(*Name), RF_Public|RF_Standalone|RF_Transactional, File, nullptr, bCancelled));
	if (!Wave || bCancelled || Wave->NumChannels!=1 || Wave->Duration<=0.f) return nullptr;
	if (bImpact) return Wave; // Set routing before the first save.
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

namespace GhostCombatBus
{
const FString Root(TEXT("/Game/Combat/Audio/"));

template<class T>
static T* Ensure(const FString& Path)
{
	const FString Name = FPackageName::GetLongPackageAssetName(Path);
	if (FPackageName::DoesPackageExist(Path))
		return LoadObject<T>(nullptr,*(Path+TEXT(".")+Name));
	return NewObject<T>(CreatePackage(*Path),*Name,RF_Public|RF_Standalone|RF_Transactional);
}

static USoundClass* MakeClass(const FString& Path, USoundClass* Parent)
{
	auto* Result = Ensure<USoundClass>(Path);
	if (!Result) return nullptr;
	if (Parent && Result->ParentClass != Parent)
	{
		if (Result->ParentClass) Result->ParentClass->ChildClasses.Remove(Result);
		Result->ParentClass = Parent;
		Parent->ChildClasses.AddUnique(Result);
	}
	return GhostCombatAssets::Save(Result) ? Result : nullptr;
}

static USoundSubmix* MakeBus(const FString& Path, USoundSubmix* Parent)
{
	auto* Result = Ensure<USoundSubmix>(Path);
	if (!Result) return nullptr;
	if (Parent && Result->ParentSubmix.Get() != Parent) Result->SetParentSubmix(Parent,false);
	return GhostCombatAssets::Save(Result) ? Result : nullptr;
}

static FSoundClassAdjuster Duck(USoundClass* Target, float Volume, float LowPass = 20000.f)
{
	FSoundClassAdjuster Adjuster;
	Adjuster.SoundClassObject = Target;
	Adjuster.VolumeAdjuster = Volume;
	Adjuster.LowPassFilterFrequency = LowPass;
	Adjuster.bApplyToChildren = true;
	return Adjuster;
}

static USoundMix* MakeMix(const FString& Path, const TArray<FSoundClassAdjuster>& Effects,
	float FadeIn, float Duration, float FadeOut)
{
	auto* Result = Ensure<USoundMix>(Path);
	if (!Result) return nullptr;
	Result->SoundClassEffects = Effects;
	Result->FadeInTime = FadeIn;
	Result->Duration = Duration;
	Result->FadeOutTime = FadeOut;
	return GhostCombatAssets::Save(Result) ? Result : nullptr;
}

static bool IsFoley(const FString& Name)
{
	if (Name.StartsWith(TEXT("S_Impact"))) return true;
	static const TCHAR* Prefixes[] = {
		TEXT("S_Body"),TEXT("S_Trauma"),TEXT("S_Bone"),TEXT("S_Cut"),TEXT("S_Tear"),TEXT("S_Burst"),
		TEXT("S_Tissue"),TEXT("S_Fall"),TEXT("S_Edge"),TEXT("S_AxeWind"),TEXT("S_Chop"),TEXT("S_Pull"),
		TEXT("S_Plate"),TEXT("S_Parry"),TEXT("S_Exhale"),TEXT("S_Hurt"),TEXT("S_Beast") };
	for (const TCHAR* Prefix : Prefixes)
		if (Name.StartsWith(Prefix)) return true;
	return false;
}

// Leave pressure on the combat master. Pitching it down with the dry sound
// would move the body below the audible range of most speakers.
static bool IsPressure(const FString& Name)
{
	return Name == TEXT("S_ImpactBody") || Name == TEXT("S_ImpactSub") ||
		Name == TEXT("S_ImpactDive") || Name == TEXT("S_ImpactRupture");
}

static bool IsAmbience(const FString& Name)
{
	return Name.StartsWith(TEXT("S_FX_Wind")) || Name.StartsWith(TEXT("S_FX_Storm")) ||
		Name.StartsWith(TEXT("S_FX_Tornado"));
}

bool Build()
{
	auto* Master = MakeClass(Root+TEXT("Classes/SC_Master"),nullptr);
	auto* Combat = MakeClass(Root+TEXT("Classes/SC_Combat"),Master);
	auto* Foley = MakeClass(Root+TEXT("Classes/SC_Foley"),Master);
	auto* Ambience = MakeClass(Root+TEXT("Classes/SC_Ambience"),Master);
	auto* MasterBus = MakeBus(Root+TEXT("Buses/SM_Master"),nullptr);
	auto* CombatBus = MakeBus(Root+TEXT("Buses/SM_Combat"),MasterBus);
	auto* FoleyBus = MakeBus(Root+TEXT("Buses/SM_Foley"),MasterBus);
	auto* AmbienceBus = MakeBus(Root+TEXT("Buses/SM_Ambience"),MasterBus);
	if (!Master || !Combat || !Foley || !Ambience ||
		!MasterBus || !CombatBus || !FoleyBus || !AmbienceBus) return false;
	Master->Properties.Volume = 1.f;
	Master->Properties.DefaultSubmix = MasterBus;
	Combat->Properties.DefaultSubmix = CombatBus;
	Foley->Properties.DefaultSubmix = FoleyBus;
	Ambience->Properties.DefaultSubmix = AmbienceBus;
	if (!GhostCombatAssets::Save(Master) || !GhostCombatAssets::Save(Combat) ||
		!GhostCombatAssets::Save(Foley) || !GhostCombatAssets::Save(Ambience)) return false;

	// Shared spatial falloff. Every one-shot gets it so an enemy blade fades with distance.
	const FString Spatial(Root+TEXT("ATT_CombatFoley"));
	auto* Attenuation = Ensure<USoundAttenuation>(Spatial);
	if (!Attenuation) return false;
	if (!FPackageName::DoesPackageExist(Spatial))
	{
		Attenuation->Attenuation.bAttenuate = true;
		Attenuation->Attenuation.bSpatialize = true;
		Attenuation->Attenuation.AttenuationShapeExtents = FVector(660,0,0);
		Attenuation->Attenuation.FalloffDistance = 2150.f;
		if (!GhostCombatAssets::Save(Attenuation)) return false;
	}

	// Accent ducks the room under a decisive contact. Slow motion and executions
	// hold their mixes until the runtime bus pops them, so Duration stays negative.
	TArray<FSoundClassAdjuster> AccentEffects;
	AccentEffects.Add(Duck(Combat,.72f));
	AccentEffects.Add(Duck(Foley,.86f));
	AccentEffects.Add(Duck(Ambience,.25f));
	auto* Accent = MakeMix(Root+TEXT("Mixes/SMX_CombatAccent"),AccentEffects,.02f,.26f,.16f);
	TArray<FSoundClassAdjuster> SlowEffects;
	SlowEffects.Add(Duck(Combat,.52f,1800.f));
	SlowEffects.Add(Duck(Foley,.62f,1800.f));
	SlowEffects.Add(Duck(Ambience,.32f,1200.f));
	auto* Slow = MakeMix(Root+TEXT("Mixes/SMX_SlowMotion"),SlowEffects,.08f,-1.f,.22f);
	TArray<FSoundClassAdjuster> ExecutionEffects;
	ExecutionEffects.Add(Duck(Combat,.45f,900.f));
	ExecutionEffects.Add(Duck(Foley,.52f,900.f));
	ExecutionEffects.Add(Duck(Ambience,.22f,700.f));
	auto* Execution = MakeMix(Root+TEXT("Mixes/SMX_Execution"),ExecutionEffects,.04f,-1.f,.3f);
	if (!Accent || !Slow || !Execution) return false;

	const FString Pattern = FPaths::Combine(FPaths::ProjectContentDir(),TEXT("Combat/Audio"),TEXT("*.uasset"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files,*Pattern,true,false);
	int32 Routed = 0;
	for (const FString& File : Files)
	{
		const FString Name = FPaths::GetBaseFilename(File);
		if (!Name.StartsWith(TEXT("S_"))) continue;
		auto* Wave = LoadObject<USoundWave>(nullptr,*(Root+Name+TEXT(".")+Name));
		if (!Wave) continue;
		USoundClass* Target = Combat;
		USoundSubmix* Route = CombatBus;
		if (IsPressure(Name)) { Target = Master; Route = MasterBus; }
		else if (IsAmbience(Name)) { Target = Ambience; Route = AmbienceBus; }
		else if (IsFoley(Name)) { Target = Foley; Route = FoleyBus; }
		bool bChanged = false;
		if (Wave->SoundClassObject.Get() != Target) { Wave->SoundClassObject = Target; bChanged = true; }
		if (Wave->SoundSubmixObject.Get() != Route) { Wave->SoundSubmixObject = Route; bChanged = true; }
		if (Wave->AttenuationSettings.Get() != Attenuation) { Wave->AttenuationSettings = Attenuation; bChanged = true; }
		if (!Wave->bEnableBaseSubmix) { Wave->bEnableBaseSubmix = true; bChanged = true; }
		if (bChanged && !GhostCombatAssets::Save(Wave)) return false;
		++Routed;
	}

	auto* Profile = Ensure<UGhostCombatAudioProfile>(TEXT("/Game/Combat/Data/DA_CombatAudio"));
	if (!Profile) return false;
	Profile->Attenuation = Attenuation;
	Profile->MasterClass = Master;
	Profile->CombatClass = Combat;
	Profile->FoleyClass = Foley;
	Profile->AmbienceClass = Ambience;
	Profile->MasterBus = MasterBus;
	Profile->CombatBus = CombatBus;
	Profile->FoleyBus = FoleyBus;
	Profile->AmbienceBus = AmbienceBus;
	Profile->AccentDuck = Accent;
	Profile->SlowMotionDuck = Slow;
	Profile->ExecutionDuck = Execution;
	if (!GhostCombatAssets::Save(Profile)) return false;
	UE_LOG(LogTemp,Display,TEXT("Combat audio bus: %d one-shots routed to combat, foley and ambience"),Routed);
	return true;
}
}

bool BuildGhostImpactAudio()
{
	using Layer = EGhostFoley;
	auto* Profile = LoadObject<UGhostCombatAudioProfile>(nullptr,TEXT("/Game/Combat/Data/DA_CombatAudio.DA_CombatAudio"));
	if (!Profile || !Profile->MasterClass || !Profile->MasterBus || !Profile->FoleyClass ||
		!Profile->FoleyBus || !Profile->Attenuation) return false;
	bool bChanged = false;
	for (Layer Type : {Layer::ImpactMetal, Layer::ImpactBone, Layer::ImpactFlesh, Layer::ImpactBody,
		Layer::ImpactSub, Layer::ImpactRoom, Layer::ImpactVault, Layer::ImpactDive, Layer::ImpactRupture})
	{
		const bool bTransient = Type==Layer::ImpactMetal || Type==Layer::ImpactBone || Type==Layer::ImpactFlesh;
		const FString Stem = TEXT("S_")+StaticEnum<Layer>()->GetNameStringByValue(int64(Type));
		auto& Family = Profile->Layers.FindOrAdd(Type);
		if (Family.Variations.IsEmpty()) Family.PitchSpread = bTransient ? .061f : .013f;
		for (int I=1; I<=(bTransient ? 2 : 1); ++I)
		{
			const FString Name = bTransient ? FString::Printf(TEXT("%s%02d"),*Stem,I) : Stem;
			auto* Wave = GhostFoleyAssets::Import(Name,true);
			if (!Wave)
			{
				UE_LOG(LogTemp,Error,TEXT("Missing %s. Run python Tools/Audio/impact.py"),*Name);
				return false;
			}
			const bool bPressure = GhostCombatBus::IsPressure(Name);
			auto* Class = bPressure ? Profile->MasterClass.Get() : Profile->FoleyClass.Get();
			auto* Route = bPressure ? Profile->MasterBus.Get() : Profile->FoleyBus.Get();
			if (Wave->SoundClassObject.Get()!=Class || Wave->SoundSubmixObject.Get()!=Route ||
				Wave->AttenuationSettings.Get()!=Profile->Attenuation.Get() || !Wave->bEnableBaseSubmix)
			{
				Wave->SoundClassObject = Class;
				Wave->SoundSubmixObject = Route;
				Wave->AttenuationSettings = Profile->Attenuation;
				Wave->bEnableBaseSubmix = true;
				if (!GhostCombatAssets::Save(Wave)) return false;
			}
			if (!Family.Variations.Contains(Wave))
			{
				Family.Variations.Add(Wave);
				bChanged = true;
			}
		}
	}
	return !bChanged || GhostCombatAssets::Save(Profile);
}

bool BuildGhostCombatAudio()
{
	return GhostFoleyAssets::Generate() && GhostCombatBus::Build() && BuildGhostImpactAudio();
}

static FAutoConsoleCommand GhostBuildImpactAudio(TEXT("Ghost.BuildImpactAudio"),
	TEXT("Import dry material transients, pressure, room tails and execution accents"),
	FConsoleCommandDelegate::CreateLambda([]
	{
		const bool bSuccess = BuildGhostImpactAudio();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildImpactAudio %s"),bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));

static FAutoConsoleCommand GhostBuildCombatAudio(TEXT("Ghost.BuildCombatAudio"),
	TEXT("Import combat material and voice layers and create the shared mix profile"),
	FConsoleCommandDelegate::CreateLambda([]
	{
		const bool bSuccess = BuildGhostCombatAudio();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildCombatAudio %s"),bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));

static FAutoConsoleCommand GhostBuildCombatAudioBus(TEXT("Ghost.BuildCombatAudioBus"),
	TEXT("Create the combat sound classes, master/combat/foley/ambience buses, ducking mixes and one-shot attenuation"),
	FConsoleCommandDelegate::CreateLambda([]
	{
		const bool bSuccess = GhostCombatBus::Build();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildCombatAudioBus %s"),bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));
