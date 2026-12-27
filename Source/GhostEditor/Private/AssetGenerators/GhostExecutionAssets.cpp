#include "Combat/GhostExecutionProfile.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace GhostExecutionAssets
{
using EStyle = EGhostExecutionStyle;
using FSceneData = FGhostExecutionScene;
using FTrack = FGhostExecutionTrack;

template<class T> static T* Load(const FString& Path)
{
	return LoadObject<T>(nullptr,*(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

static bool Save(UObject* Asset, bool bNew)
{
	if (bNew) FAssetRegistryModule::AssetCreated(Asset);
	UPackage* Package = Asset->GetOutermost();
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(),FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package,Asset,*File,Args);
}

static UAnimSequence* Existing(const TCHAR* Name)
{
	return Load<UAnimSequence>(FString(TEXT("/Game/Combat/Animations/"))+Name);
}

static void Add(FTrack& Track, UAnimSequence* Clip, int32 Until, int32 First = 0, int32 Last = -1)
{
	const int32 Start = Track.Segments.IsEmpty() ? 0 : Track.Segments.Last().End;
	auto& Segment = Track.Segments.AddDefaulted_GetRef();
	Segment.Clip = Clip;
	Segment.Begin = Start;
	Segment.End = Until;
	Segment.FirstKey = First;
	Segment.LastKey = Last < 0 && Clip ? Clip->GetNumberOfSampledKeys()-1 : Last;
}

static bool Capture(FTrack& Track, const FString& Name, int32 Frames)
{
	const FString Path = TEXT("/Game/Combat/Animations/Executions/AS_") + Name + TEXT("_Locked");
	UAnimSequence* Clip = nullptr;
	if (FPackageName::DoesPackageExist(Path)) Clip = Load<UAnimSequence>(Path);
	else
	{
		auto* Original = Load<UAnimSequence>(TEXT("/Game/AnimationPacks/Cruel_Sword_Finisher/Animations/")+Name);
		if (!Original) return false;
		Clip = DuplicateObject<UAnimSequence>(Original,CreatePackage(*Path),*FPackageName::GetLongPackageAssetName(Path));
		if (!Clip || Clip->GetDataModel() == Original->GetDataModel()) return false;
		Clip->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		// Retain the imported motion in the data model. Only the capsule consumes that motion at runtime.
		Clip->bEnableRootMotion = false;
		Clip->bForceRootLock = true;
		Clip->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
		Clip->Notifies.Reset();
		Clip->RefreshCacheData();
		Clip->PostEditChange();
		if (!Save(Clip,true)) return false;
	}
	const IAnimationDataModel* Model = Clip ? Clip->GetDataModel() : nullptr;
	const FName Root(TEXT("root"));
	if (!Model || !Clip->bForceRootLock || Clip->bEnableRootMotion || !Clip->Notifies.IsEmpty() ||
		!Model->IsValidBoneTrackName(Root) || Model->GetNumberOfKeys() != Frames+1 ||
		!FMath::IsNearlyEqual(Model->GetFrameRate().AsDecimal(),30.)) return false;
	const FVector First = Model->GetBoneTrackTransform(Root,FFrameNumber(0)).GetLocation();
	for (int32 I = 0; I <= Frames; ++I)
	{
		const FVector D = Model->GetBoneTrackTransform(Root,FFrameNumber(I)).GetLocation()-First;
		// The shared mannequin mesh is attached at yaw -90 degrees.
		Track.Root.Add(FVector(D.Y,-D.X,D.Z));
	}
	Add(Track,Clip,Frames);
	return true;
}

static bool Pair(FSceneData& Shot, const TCHAR* Source, bool bBack, int32 Frames, int32 Kill,
	float Gap, int32 Reach, float Side)
{
	Shot.bFromBehind = bBack;
	Shot.LastFrame = Frames;
	Shot.KillFrame = Kill;
	Shot.StartGap = Gap;
	Shot.MatchFrame = Reach;
	Shot.PlayRate = FMath::Max(1.f,Frames/91.f);
	Shot.PreferredSide = Side;
	Shot.OrbitAngle = bBack ? 54.f : 47.f;
	return Capture(Shot.Hero,FString(Source)+TEXT("_A"),Frames) &&
		Capture(Shot.Victim,FString(Source)+TEXT("_B"),Frames);
}

static bool Configure(FSceneData& Shot, int32 Index)
{
	switch (Index)
	{
	case 0:
		// Right hand crosses the chest at 31, the victim collapses between 66 and 72.
		Shot.Beats = {31};
		Shot.Swings = {FIntPoint(62,73)};
		return Pair(Shot,TEXT("Finisher06_F"),false,87,66,286.f,31,1.f);
	case 1:
		Shot.Beats = {29};
		Shot.Swings = {FIntPoint(58,68)};
		return Pair(Shot,TEXT("Finisher08_F"),false,87,62,222.f,26,-1.f);
	case 2:
		Shot.Beats = {13};
		Shot.Swings = {FIntPoint(41,52)};
		return Pair(Shot,TEXT("Finisher01_B"),true,95,46,309.f,14,-1.f);
	case 3:
		Shot.Beats = {24,49};
		Shot.Swings = {FIntPoint(45,55),FIntPoint(69,80)};
		return Pair(Shot,TEXT("Finisher04_B"),true,115,73,207.f,24,1.f);
	}
	auto* Death = Existing(TEXT("AS_Hit_Large_Death_Seq_Locked"));
	if (Index < 6)
	{
		const bool bRise = Index == 4;
		Shot.Style = bRise ? EStyle::StarCage : EStyle::VoidCollapse;
		Shot.LastFrame = bRise ? 80 : 84;
		Shot.KillFrame = bRise ? 50 : 54;
		// Range preference only. Neither scene warps the caster's position.
		Shot.StartGap = bRise ? 820.f : 460.f;
		Shot.PreferredSide = bRise ? 1.f : -1.f;
		Shot.OrbitAngle = bRise ? 48.f : 55.f;
		Shot.Beats = {16,34};
		Add(Shot.Hero,Existing(bRise ? TEXT("AS_Arcane_skill12") : TEXT("AS_Arcane_skill5")),Shot.LastFrame);
		Add(Shot.Victim,Existing(TEXT("AS_Hit_Air_Large_To_Air_Seq_Locked")),Shot.KillFrame);
		Add(Shot.Victim,Death,Shot.LastFrame);
		for (int32 I = 0; I <= Shot.LastFrame; ++I)
		{
			const float Rise = FMath::SmoothStep(3.f,34.f,float(I));
			const float Drop = 1.f - FMath::SmoothStep(float(Shot.KillFrame),float(Shot.KillFrame+12),float(I));
			Shot.Victim.Root.Add(FVector::UpVector*(Rise*Drop*(bRise ? 115.f : 54.f)));
		}
		return true;
	}

	const bool bLeap = Index == 6;
	Shot.Style = bLeap ? EStyle::GiantBlade : EStyle::ThunderCourt;
	Shot.LastFrame = bLeap ? 103 : 110;
	Shot.KillFrame = bLeap ? 62 : 68;
	Shot.PreferredSide = bLeap ? 1.f : -1.f;
	Shot.OrbitAngle = bLeap ? 54.f : 48.f;
	Add(Shot.Victim,Load<UAnimSequence>(TEXT("/Game/AnimationPacks/BossyEnemy/Animations/InPlace/Boss_Staggered_InP")),Shot.KillFrame,0,59);
	Add(Shot.Victim,Death,Shot.LastFrame);
	if (!bLeap)
	{
		Add(Shot.Hero,Existing(TEXT("AS_Arcane_skill6")),Shot.LastFrame);
		Shot.Beats = {18,34,48,58};
		return true;
	}
	Shot.StartGap = 400;
	Shot.MatchFrame = 62;
	Shot.Beats = {20,48};
	Shot.Swings = {FIntPoint(51,67)};
	Add(Shot.Hero,Existing(TEXT("AS_Run_Attack_01_Seq_Locked")),20,0,20);
	Add(Shot.Hero,Existing(TEXT("AS_Attack_Air_to_Floor_03_Start_Seq_Locked")),37);
	Add(Shot.Hero,Existing(TEXT("AS_Attack_Air_to_Floor_03_Loop_Seq_Locked")),57);
	Add(Shot.Hero,Existing(TEXT("AS_Attack_Air_to_Floor_03_End_Seq_Locked")),Shot.LastFrame,0,69);
	for (int32 I = 0; I <= Shot.LastFrame; ++I)
	{
		const float Advance = FMath::SmoothStep(0.f,62.f,float(I));
		const float Jump = FMath::Clamp((I-18.f)/44.f,0.f,1.f);
		Shot.Hero.Root.Add(FVector(267.f*Advance,0,4.f*Jump*(1.f-Jump)*164.f));
	}
	return true;
}
}

namespace GhostCombatAssets { bool CreateInputs(); }

bool BuildGhostExecutions()
{
	if (!GhostCombatAssets::CreateInputs()) return false;
	using namespace GhostExecutionAssets;
	const FString Path(TEXT("/Game/Combat/Data/DA_Executions"));
	const bool bNew = !FPackageName::DoesPackageExist(Path);
	auto* Profile = bNew ? NewObject<UGhostExecutionProfile>(CreatePackage(*Path),TEXT("DA_Executions"),
		RF_Public | RF_Standalone | RF_Transactional) : Load<UGhostExecutionProfile>(Path);
	if (!Profile) return false;
	bool bDirty = bNew;
	const TCHAR* const IDs[] = {TEXT("Execute.Front06"),TEXT("Execute.Front08"),TEXT("Execute.Back01"),
		TEXT("Execute.Back04"),TEXT("Execute.StarCage"),TEXT("Execute.VoidCollapse"),
		TEXT("Execute.GiantBlade"),TEXT("Execute.ThunderCourt")};
	for (int32 I = 0; I < UE_ARRAY_COUNT(IDs); ++I)
	{
		const FName Name(IDs[I]);
		if (const auto* Known = Profile->Scenes.FindByPredicate([&](const FGhostExecutionScene& S){ return S.ID == Name; }))
		{
			if (!Known->IsComplete()) return false;
			continue;
		}
		FGhostExecutionScene Shot;
		Shot.ID = Name;
		if (!Configure(Shot,I) || !Shot.IsComplete())
		{
			UE_LOG(LogTemp,Error,TEXT("Execution has missing clips or invalid timing: %s"),IDs[I]);
			return false;
		}
		Profile->Scenes.Add(MoveTemp(Shot));
		bDirty = true;
	}
	auto Assign = [&bDirty]<class T>(TObjectPtr<T>& Slot, const TCHAR* Asset)
	{
		if (!Slot)
		{
			Slot = Load<T>(Asset);
			bDirty = true;
		}
		return Slot != nullptr;
	};
	if (!Assign(Profile->Ink,TEXT("/Game/Combat/FX/Materials/M_KatanaSlash")) ||
		!Assign(Profile->Glow,TEXT("/Game/Combat/FX/Materials/M_ImpactGlow")) ||
		!Assign(Profile->Arcane,TEXT("/Game/Combat/FX/Niagara/NS_Arcane")) ||
		!Assign(Profile->Execution,TEXT("/Game/Combat/FX/Niagara/NS_Execution")) ||
		!Assign(Profile->BladeSound,TEXT("/Game/Combat/Audio/S_SwingHeavy")) ||
		!Assign(Profile->ChargeSound,TEXT("/Game/Combat/Audio/S_ClashRing")) ||
		!Assign(Profile->EndSound,TEXT("/Game/Combat/Audio/S_Slam"))) return false;
	return !bDirty || Save(Profile,bNew);
}
