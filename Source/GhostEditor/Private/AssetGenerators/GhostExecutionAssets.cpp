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
using EWeapon = EGhostExecutionWeapon;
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

static bool Capture(FTrack& Track, const FString& Name, int32 Frames,
	const TCHAR* Folder = TEXT("/Game/AnimationPacks/Cruel_Sword_Finisher/Animations/"),
	const TCHAR* Suffix = TEXT(""))
{
	const FString Path = TEXT("/Game/Combat/Animations/Executions/AS_") + Name + Suffix + TEXT("_Locked");
	UAnimSequence* Clip = nullptr;
	if (FPackageName::DoesPackageExist(Path)) Clip = Load<UAnimSequence>(Path);
	else
	{
		auto* Original = Load<UAnimSequence>(Folder+Name);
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

// Each point is (scene frame at 30 Hz, original key). Keep the initial and final
// samples on both tracks so a splice never adds a frame to one performer's clock.
static void Cut(FTrack& Track, UAnimSequence* Clip, const TArray<FIntPoint>& Keys)
{
	for (int32 I = 1; I < Keys.Num(); ++I)
		Add(Track,Clip,Keys[I].X,Keys[I-1].Y,Keys[I].Y);
}

static void CutRoot(FTrack& Track, const FTrack& Source, const TArray<FIntPoint>& Keys)
{
	Cut(Track,Source.Segments[0].Clip.Get(),Keys);
	for (int32 I = 1; I < Keys.Num(); ++I)
	{
		const FIntPoint A = Keys[I-1], B = Keys[I];
		for (int32 Frame = Track.Root.Num(); Frame <= B.X; ++Frame)
		{
			const float Alpha = float(Frame-A.X)/(B.X-A.X);
			Track.Root.Add(Source.Position(FMath::Lerp(float(A.Y),float(B.Y),Alpha)));
		}
	}
}

static float Ease(int32 Frame, int32 Begin, int32 End)
{
	return FMath::SmoothStep(float(Begin),float(End),float(Frame));
}

static bool Katana(FSceneData& Shot, const UGhostExecutionProfile& Profile)
{
	// Preserve the original, single-segment duel takes. Only the normal
	// executions skip through the hold between the bind and the killing cut.
	const FName Take(Shot.bComplex ? TEXT("Execute.Front08") : TEXT("Execute.Front06"));
	const FSceneData* Pairing = Profile.Scenes.FindByPredicate([Take](const FSceneData& S){ return S.ID == Take; });
	if (!Pairing || Pairing->Hero.Segments.Num() != 1 || Pairing->Victim.Segments.Num() != 1 ||
		Pairing->LastFrame != 87 || !Pairing->IsComplete()) return false;
	Shot.StartGap = Pairing->StartGap;
	Shot.PreferredSide = Pairing->PreferredSide;
	Shot.OrbitAngle = Pairing->OrbitAngle;
	TArray<FIntPoint> Keys;
	if (Shot.bComplex)
	{
		Shot.MatchFrame = 10;
		Shot.Beats = {12};
		Shot.Swings = {{26,33}};
		Shot.KillFrame = 29;
		Keys = {{0,0},{6,17},{10,26},{12,29},{16,34},{21,49},{26,58},{29,62},{33,68},{36,75},{42,87}};
	}
	else
	{
		Shot.MatchFrame = 13;
		Shot.Beats = {13};
		Shot.Swings = {{25,31}};
		Shot.KillFrame = 27;
		Keys = {{0,0},{6,13},{10,25},{13,31},{16,37},{21,54},{25,62},{27,66},{31,72},{39,87}};
	}
	Shot.LastFrame = Keys.Last().X;
	CutRoot(Shot.Hero,Pairing->Hero,Keys);
	CutRoot(Shot.Victim,Pairing->Victim,Keys);
	return true;
}

static bool Takedown(FSceneData& Shot)
{
	// The two originals have different lengths. Use the synchronized tackle
	// and strikes, then end the victim on the mat, before the get-up at key 102.
	const TCHAR* Folder = TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/Volume1/");
	const FString Attacker(TEXT("Volume1_pounding_sucess_attacker"));
	FTrack Lead, Other, Down;
	if (!Capture(Lead,Attacker,120,Folder) ||
		!Capture(Other,TEXT("Volume1_pounding_success_attacked"),145,Folder) ||
		!Capture(Down,Attacker,120,Folder,TEXT("_Down"))) return false;

	Shot.StartGap = 181.f;
	Shot.MatchFrame = 10;
	Shot.PreferredSide = -1.f;
	Shot.OrbitAngle = 55.f;
	Shot.Beats = {10,18,28,37};
	Shot.KillFrame = 45;
	Shot.LastFrame = 62;
	const TArray<FIntPoint> Tackle = {{0,1},{5,7},{10,10},{13,14},{18,22},
		{21,28},{25,38},{28,43},{30,46},{34,52},{37,57},{39,60}};
	CutRoot(Shot.Hero,Lead,Tackle);
	CutRoot(Shot.Victim,Other,Tackle);
	// The right hand bottoms out at 43 and the left at 57. A separate take
	// lets the montage blend the final right downstroke in and out of the pair.
	CutRoot(Shot.Hero,Down,{{39,35},{42,39},{45,43},{47,46}});
	CutRoot(Shot.Hero,Lead,{{47,66},{51,74},{54,84},{59,96},{62,104}});
	CutRoot(Shot.Victim,Other,{{39,60},{44,84},{45,88},{50,91},{62,91}});
	auto& Root = Shot.Hero.Root;
	// Replace the imported backward shuffle with a planted start. The range
	// correction then progresses smoothly even when entering from 3 metres.
	for (int32 I = 0; I < Shot.MatchFrame; ++I)
		Root[I] = Root[Shot.MatchFrame]*Ease(I,0,Shot.MatchFrame);
	for (int32 Seam : {39,47})
		for (int32 I = Seam; I <= Seam+2; ++I)
			Root[I] = FMath::Lerp(Root[Seam-1],Root[Seam+3],Ease(I,Seam-1,Seam+3));
	return true;
}

static void Ready(FSceneData& Shot, int32 Until)
{
	Add(Shot.Victim,Existing(TEXT("MM_Idle_Locked")),Until,0,Until);
}

static void Fall(FSceneData& Shot, int32 First = 0)
{
	// The pelvis is on the ground by key 32. Retain the landing and rebound,
	// leaving out the long static tail of the original death animation.
	Add(Shot.Victim,Existing(TEXT("AS_Hit_Large_Death_Seq_Locked")),Shot.LastFrame,First,First > 20 ? 70 : 48);
}

static void Punches(FSceneData& Shot)
{
	Shot.StartGap = 191.f;
	Shot.MatchFrame = 8;
	Shot.OrbitAngle = 53.f;
	Shot.Beats = {8,15};
	Shot.KillFrame = 26;
	Shot.LastFrame = 39;
	Cut(Shot.Hero,Existing(TEXT("Volume1_jab_cross_Locked")),{{0,1},{5,4},{8,6},{13,11},{15,13},{17,15}});
	// Start on the cross follow-through to avoid another right straight.
	Cut(Shot.Hero,Existing(TEXT("Volume1_cross_uppercut_Locked")),{{17,13},{22,15},{26,19},{29,22},{39,36}});
	Ready(Shot,8);
	Add(Shot.Victim,Existing(TEXT("AS_Hit_R_Seq_Locked")),15,0,18);
	Add(Shot.Victim,Existing(TEXT("AS_Hit_F_Seq_Locked")),26,0,23);
	Fall(Shot);
	for (int32 I = 0; I <= Shot.LastFrame; ++I)
	{
		// The jab reaches ~73 cm from the locked root, the rising fist only
		// ~32. Step inside on the wind-up, then ease out as the victim falls.
		const float Step = 106.f*Ease(I,0,8)+37.f*Ease(I,17,25)-14.f*Ease(I,28,39);
		Shot.Hero.Root.Add(FVector(Step,0,0));
		Shot.Victim.Root.Add(FVector(-4.f*Ease(I,14,17)-46.f*Ease(I,26,37),0,0));
	}
}

static void Axe(FSceneData& Shot)
{
	Shot.StartGap = 236.f;
	Shot.MatchFrame = 12;
	Shot.PreferredSide = -1.f;
	Shot.OrbitAngle = 51.f;
	if (Shot.bComplex)
	{
		Shot.Beats = {12};
		Shot.Swings = {{9,16},{26,34}};
		Shot.KillFrame = 31;
		Shot.LastFrame = 48;
		// With the fitted grip the edge crosses the centreline on key 50.
		// The second clip's first floor contact is key 59, before the hold.
		Cut(Shot.Hero,Existing(TEXT("Axe/AS_Axe_Combo02_1")),{{0,19},{9,43},{12,50},{16,55},{19,60}});
		Cut(Shot.Hero,Existing(TEXT("Axe/AS_Axe_Combo02_2")),{{19,36},{26,54},{28,57},{31,59},{35,76},{48,101}});
		Ready(Shot,12);
		// The launch clip already ends prone. Land on that pose and cut
		// straight into a grounded rebound instead of snapping upright.
		Cut(Shot.Victim,Existing(TEXT("AS_Hit_Air_Large_To_Air_Seq_Locked")),{{12,0},{19,12},{26,19},{31,33}});
		Fall(Shot,32);
	}
	else
	{
		Shot.Swings = {{10,19}};
		Shot.KillFrame = 15;
		Shot.LastFrame = 32;
		Cut(Shot.Hero,Existing(TEXT("Axe/AS_Axe_Combo01_4")),{{0,10},{10,34},{13,37},{15,39},{16,40},{19,56},{23,65},{32,84}});
		Ready(Shot,15);
		Add(Shot.Victim,Existing(TEXT("AS_Knock_Down_Start_Seq_Locked")),32,0,49);
	}
	for (int32 I = 0; I <= Shot.LastFrame; ++I)
	{
		const float Closing = (Shot.bComplex ? 111.f : 88.f)*Ease(I,0,Shot.MatchFrame);
		const float Drop = Shot.bComplex ? 86.f*Ease(I,12,20)*(1.f-Ease(I,26,31)) : 0.f;
		Shot.Hero.Root.Add(FVector(Closing,0,0));
		Shot.Victim.Root.Add(FVector(Shot.bComplex ? -22.f*Ease(I,12,20) : 0.f,0,Drop));
	}
}

static void Guns(FSceneData& Shot)
{
	// Use only the locked firing poses. In particular, do not copy the
	// displacement of the travelling attack05 skill into either actor's root.
	Shot.OrbitAngle = 46.f;
	Shot.PreferredSide = -1.f;
	auto* Left = Existing(TEXT("AS_Hit_L_Seq_Locked"));
	auto* Right = Existing(TEXT("AS_Hit_R_Seq_Locked"));
	if (Shot.bComplex)
	{
		Shot.Beats = {10,16,20,26};
		Shot.KillFrame = 30;
		Shot.LastFrame = 44;
		Cut(Shot.Hero,Existing(TEXT("DualGun/TwoGun_attack05_Locked")),
			{{0,2},{10,13},{16,19},{20,23},{26,29},{30,32},{34,38},{44,58}});
		Ready(Shot,10);
		Add(Shot.Victim,Left,16,0,14);
		Add(Shot.Victim,Right,20,0,11);
		Add(Shot.Victim,Left,26,0,14);
		Add(Shot.Victim,Right,30,0,11);
	}
	else
	{
		Shot.Beats = {8};
		Shot.KillFrame = 20;
		Shot.LastFrame = 35;
		Cut(Shot.Hero,Existing(TEXT("DualGun/TwoGun_attack01_Locked")),{{0,0},{8,8},{12,14}});
		Cut(Shot.Hero,Existing(TEXT("DualGun/TwoGun_attack03_Locked")),{{12,2},{20,11},{24,16},{35,37}});
		Ready(Shot,8);
		Add(Shot.Victim,Left,20,0,28);
	}
	Fall(Shot);
}

static void Staff(FSceneData& Shot)
{
	Ready(Shot,9);
	if (Shot.bComplex)
	{
		Shot.Style = EStyle::StarCage;
		Shot.Beats = {9,18,26};
		Shot.KillFrame = 34;
		Shot.LastFrame = 50;
		Cut(Shot.Hero,Existing(TEXT("AS_Arcane_skill12")),{{0,4},{9,17},{18,29},{26,38},{34,47},{38,55},{50,84}});
		Add(Shot.Victim,Existing(TEXT("AS_Hit_Air_Large_To_Air_Seq_Locked")),18,0,15);
		Add(Shot.Victim,Existing(TEXT("AS_Hit_Air_L_Seq_Locked")),26,0,18);
		Add(Shot.Victim,Existing(TEXT("AS_Hit_Air_R_Seq_Locked")),34,0,18);
		Fall(Shot,9);
		for (int32 I = 0; I <= Shot.LastFrame; ++I)
		{
			const float Sway = 17.f*Ease(I,18,22)-32.f*Ease(I,26,30)+15.f*Ease(I,30,34);
			const float Height = 115.f*Ease(I,9,18)*(1.f-Ease(I,34,44));
			Shot.Victim.Root.Add(FVector(0,Sway,Height));
		}
	}
	else
	{
		Shot.Style = EStyle::VoidCollapse;
		Shot.PreferredSide = -1.f;
		Shot.Beats = {9};
		Shot.KillFrame = 23;
		Shot.LastFrame = 38;
		Cut(Shot.Hero,Existing(TEXT("AS_Arcane_skill5")),{{0,38},{9,50},{18,60},{23,67},{28,77},{38,99}});
		Cut(Shot.Victim,Existing(TEXT("AS_Hit_Air_Large_To_Air_Seq_Locked")),{{9,0},{16,13},{19,18},{23,33}});
		Fall(Shot,32);
		for (int32 I = 0; I <= Shot.LastFrame; ++I)
			Shot.Victim.Root.Add(FVector::UpVector*(54.f*Ease(I,9,16)*(1.f-Ease(I,18,23))));
	}
}

static void Orbit(FSceneData& Shot)
{
	Ready(Shot,10);
	if (Shot.bComplex)
	{
		Shot.Beats = {10,22};
		Shot.KillFrame = 31;
		Shot.LastFrame = 48;
		Cut(Shot.Hero,Existing(TEXT("AS_Arcane_skill8")),{{0,26},{10,39},{15,47}});
		Cut(Shot.Hero,Existing(TEXT("skill19_Locked")),{{15,13},{22,22},{31,31},{36,39},{48,58}});
		Add(Shot.Victim,Existing(TEXT("AS_Hit_Air_Large_To_Air_Seq_Locked")),22,0,18);
		Add(Shot.Victim,Existing(TEXT("AS_Hit_Air_L_Seq_Locked")),31,0,20);
		Fall(Shot,11);
		for (int32 I = 0; I <= Shot.LastFrame; ++I)
		{
			const float Turn = 15.f*Ease(I,22,25)*(1.f-Ease(I,25,31));
			const float Height = 98.f*Ease(I,10,19)*(1.f-Ease(I,31,41));
			Shot.Victim.Root.Add(FVector(0,Turn,Height));
		}
	}
	else
	{
		Shot.PreferredSide = -1.f;
		Shot.Beats = {10};
		Shot.KillFrame = 23;
		Shot.LastFrame = 38;
		Cut(Shot.Hero,Existing(TEXT("skill11_Locked")),{{0,57},{10,70},{15,79}});
		Cut(Shot.Hero,Existing(TEXT("skill10_Locked")),{{15,30},{23,40},{28,47},{38,66}});
		Add(Shot.Victim,Existing(TEXT("AS_Hit_R_Seq_Locked")),23,0,32);
		Fall(Shot);
	}
}

static void Briar(FSceneData& Shot)
{
	Ready(Shot,8);
	if (Shot.bComplex)
	{
		Shot.Beats = {8,14,20,26};
		Shot.KillFrame = 39;
		Shot.LastFrame = 54;
		Cut(Shot.Hero,Existing(TEXT("AS_Arcane_skill9")),{{0,28},{8,39},{14,45},{20,51},{26,57},{29,62}});
		Cut(Shot.Hero,Existing(TEXT("AS_Arcane_skill_casting_fire_end")),{{29,1},{39,14},{43,20},{54,43}});
		// Four increasingly low reactions. Only the last, upward strike
		// lifts the victim; this root carries no gameplay knockback.
		Add(Shot.Victim,Existing(TEXT("AS_Hit_R_Seq_Locked")),14,0,13);
		Add(Shot.Victim,Existing(TEXT("AS_Hit_L_Seq_Locked")),20,0,14);
		Add(Shot.Victim,Existing(TEXT("AS_Hit_F_Seq_Locked")),26,0,17);
		Add(Shot.Victim,Existing(TEXT("AS_Knock_Down_Start_Seq_Locked")),39,5,39);
		Fall(Shot);
		for (int32 I = 0; I <= Shot.LastFrame; ++I)
			Shot.Victim.Root.Add(FVector::UpVector*(63.f*Ease(I,39,44)*(1.f-Ease(I,44,51))));
	}
	else
	{
		Shot.PreferredSide = -1.f;
		Shot.Beats = {8,18};
		Shot.KillFrame = 28;
		Shot.LastFrame = 42;
		Cut(Shot.Hero,Existing(TEXT("AS_Arcane_skill7")),{{0,0},{8,9},{12,15}});
		Cut(Shot.Hero,Existing(TEXT("AS_Arcane_skill15")),{{12,12},{18,20},{28,32},{42,55}});
		Add(Shot.Victim,Existing(TEXT("AS_Hit_F_Seq_Locked")),18,0,20);
		Add(Shot.Victim,Existing(TEXT("AS_Hit_Large_F_Seq_Locked")),28,0,24);
		Fall(Shot);
	}
}

static bool ConfigureNormal(FSceneData& Shot, const UGhostExecutionProfile& Profile)
{
	if (Shot.IsRanged())
	{
		Shot.Style = EStyle::Ranged;
		Shot.StartGap = 500.f;
		Shot.OrbitAngle = 49.f;
	}
	switch (Shot.Weapon)
	{
	case EWeapon::Katana: return Katana(Shot,Profile);
	case EWeapon::Fist:
		if (Shot.bComplex) return Takedown(Shot);
		Punches(Shot);
		break;
	case EWeapon::Axe: Axe(Shot); break;
	case EWeapon::Guns: Guns(Shot); break;
	case EWeapon::Staff: Staff(Shot); break;
	case EWeapon::Orbit: Orbit(Shot); break;
	case EWeapon::Briar: Briar(Shot); break;
	default: return false;
	}
	return true;
}

static bool UpdateNormal(UGhostExecutionProfile& Profile, bool& bDirty)
{
	// These rows are generated. Regenerate by stable ID in place, preserving
	// other rows, object references, and the order in existing profiles.
	for (EWeapon Weapon : {EWeapon::Katana,EWeapon::Fist,EWeapon::Axe,EWeapon::Guns,
		EWeapon::Staff,EWeapon::Orbit,EWeapon::Briar})
	{
		const FString WeaponName = StaticEnum<EWeapon>()->GetNameStringByValue(int64(Weapon));
		for (bool bComplex : {false,true})
		{
			FSceneData Shot;
			Shot.ID = FName(*(TEXT("Execute.") + WeaponName + (bComplex ? TEXT(".B") : TEXT(".A"))));
			Shot.Weapon = Weapon;
			Shot.bComplex = bComplex;
			if (!ConfigureNormal(Shot,Profile) || !Shot.IsComplete())
			{
				UE_LOG(LogTemp,Error,TEXT("Invalid normal execution timing or missing clips: %s"),*Shot.ID.ToString());
				return false;
			}
			if (auto* Previous = Profile.Scenes.FindByPredicate([&](const FSceneData& S){ return Shot.ID == S.ID; }))
			{
				if (FSceneData::StaticStruct()->CompareScriptStruct(Previous,&Shot,0)) continue;
				*Previous = MoveTemp(Shot);
			}
			else Profile.Scenes.Add(MoveTemp(Shot));
			bDirty = true;
		}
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
		if (auto* Known = Profile->Scenes.FindByPredicate([&](const FGhostExecutionScene& S){ return S.ID == Name; }))
		{
			if (!Known->IsComplete()) return false;
			if ((I == 2 || I == 3) && FMath::IsNearlyEqual(Known->PlayRate,Known->LastFrame/91.f))
			{
				Known->PlayRate = 1.65f;
				bDirty = true;
			}
			continue;
		}
		FGhostExecutionScene Shot;
		Shot.ID = Name;
		if (!Configure(Shot,I) || !Shot.IsComplete())
		{
			UE_LOG(LogTemp,Error,TEXT("Execution has missing clips or invalid timing: %s"),IDs[I]);
			return false;
		}
		if (I == 2 || I == 3) Shot.PlayRate = 1.65f;
		Profile->Scenes.Add(MoveTemp(Shot));
		bDirty = true;
	}
	if (!UpdateNormal(*Profile,bDirty)) return false;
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
