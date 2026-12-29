#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Engine/StaticMesh.h"
#include "Misc/PackageName.h"
#include "Sound/SoundBase.h"

namespace GhostCombatAssets
{
	bool Save(UObject* Asset);
	bool CreateInputs();
	UAnimSequence* Locked(const FString& Source);
}

namespace GhostGauntletAssets
{
using E = EGhostAction;
using C = EGhostCommand;
using GhostCombatAssets::Locked;
using GhostCombatAssets::Save;

template<class T>
static T* Load(const FString& Path)
{
	return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

template<class T>
static T* Create(const FString& Path)
{
	return NewObject<T>(CreatePackage(*Path), *FPackageName::GetLongPackageAssetName(Path),
		RF_Public | RF_Standalone | RF_Transactional);
}

static bool Validate(UGhostMoveSetDataAsset* Set)
{
	TArray<FText> Errors;
	if (Set && Set->CheckMoves(Errors)) return true;
	for (const FText& Error : Errors) UE_LOG(LogTemp, Error, TEXT("%s"), *Error.ToString());
	return false;
}

static UAnimSequence* Clip(const FString& Name, bool bLock = true)
{
	const FString Pack(TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/"));
	const FString Path = Pack + (Name.StartsWith(TEXT("Volume1_")) ? TEXT("Volume1/") : TEXT("Volume2/")) + Name;
	return bLock ? Locked(Path) : Load<UAnimSequence>(Path);
}

// The flying kick is also used for the dive. Only the juggle copy should
// omit the baked drop into the landing crouch after contact.
static UAnimSequence* AirKick(UAnimSequence* Source)
{
	const FString Path(TEXT("/Game/Combat/Animations/AS_Fist_AirKick"));
	if (FPackageName::DoesPackageExist(Path)) return Load<UAnimSequence>(Path);
	auto* Copy = DuplicateObject<UAnimSequence>(Source, CreatePackage(*Path), TEXT("AS_Fist_AirKick"));
	if (!Copy) return nullptr;
	Copy->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	const auto* Model = Copy->GetDataModel();
	const FName Pelvis(TEXT("pelvis"));
	if (!Model || Model == Source->GetDataModel() || !Model->IsValidBoneTrackName(Pelvis)) return nullptr;
	TArray<FVector3f> Positions, Scales;
	TArray<FQuat4f> Rotations;
	const double Height = Model->GetBoneTrackTransform(Pelvis, FFrameNumber(0)).GetLocation().Z;
	for (int32 I = 0; I < Model->GetNumberOfKeys(); ++I)
	{
		const auto Key = Model->GetBoneTrackTransform(Pelvis, FFrameNumber(I));
		FVector P = Key.GetLocation();
		if (I > 8) P.Z = FMath::Lerp(Height, P.Z, .12);
		Positions.Add(FVector3f(P));
		Rotations.Add(FQuat4f(Key.GetRotation()));
		Scales.Add(FVector3f(Key.GetScale3D()));
	}
	if (!Copy->GetController().SetBoneTrackKeys(Pelvis, Positions, Rotations, Scales, false)) return nullptr;
	Copy->PostEditChange();
	return Save(Copy) ? Copy : nullptr;
}

bool UpgradeAirStrikes(UGhostMoveSetDataAsset& Set, bool& bDirty)
{
	for (auto& Move : Set.Moves)
	{
		if (!Move.Animation || Move.Action != E::AirStrike) continue;
		// Same right punch without the extra 54 cm jump in the pelvis track.
		if (Move.ID == TEXT("Fist.Air2") && Move.Animation->GetFName() == TEXT("Inplace_Jump_atk4_Locked"))
			Move.Animation = Clip(TEXT("Zaxis_Anim_Jump_atk4"));
		else if (Move.ID == TEXT("Fist.Air3") && Move.Animation->GetFName() == TEXT("Inplace_Jump_atk2_Zaxis_Locked"))
			Move.Animation = AirKick(Move.Animation);
		else continue;
		if (!Move.Animation) return false;
		bDirty = true;
	}
	return true;
}

static bool EnableLinks(UGhostMoveSetDataAsset* Katana)
{
	if (!Katana) return false;
	if (!Katana->DisplayName.IsNone()) return true;
	Katana->DisplayName = TEXT("KATANA");
	for (auto& Move : Katana->Moves)
	{
		if (Move.LinkFrom >= 0) continue;
		switch (Move.Action)
		{
		case E::Strike: case E::AirStrike: case E::Launcher: case E::Rise: case E::DiveLand:
			Move.LinkFrom = Move.DodgeFrom;
			break;
		default: break;
		}
	}
	return Validate(Katana) && Save(Katana);
}

static UGhostImpactProfile* FistImpact()
{
	const FString Path(TEXT("/Game/Combat/Data/DA_ImpactGauntlet"));
	if (FPackageName::DoesPackageExist(Path)) return Load<UGhostImpactProfile>(Path);
	auto* Punch = Load<UGhostImpactProfile>(TEXT("/Game/Combat/Data/DA_ImpactPunch"));
	if (!Punch) return nullptr;
	auto* Profile = DuplicateObject<UGhostImpactProfile>(Punch, CreatePackage(*Path), TEXT("DA_ImpactGauntlet"));
	Profile->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	Profile->Color = FLinearColor(.35f,.85f,1.f);
	Profile->BoneImpact.RecoilDegrees = 1.6f;
	Profile->Size = 1.1f;
	Profile->RingRadius = 17.f;
	return Save(Profile) ? Profile : nullptr;
}

static bool Populate(UGhostMoveSetDataAsset* Set, const UGhostMoveSetDataAsset& Katana)
{
	Set->DisplayName = TEXT("GAUNTLETS");
	Set->Style = Katana.Style;
	Set->Style.Draw = Set->Style.Sheathe = nullptr;
	Set->Style.Tint = FLinearColor(.35f,.85f,1.f);
	Set->Idle = Clip(TEXT("Volume1_MT_idle"), false);
	for (const TCHAR* Dir : {TEXT("Front"), TEXT("FrontRight"), TEXT("Right"), TEXT("BackRight"),
		TEXT("Back"), TEXT("BackLeft"), TEXT("Left"), TEXT("FrontLeft")})
	{
		Set->Walk.Add(Clip(FString(TEXT("Strafe_Walk_")) + Dir, false));
		Set->Run.Add(Clip(FString(TEXT("Strafe_Run_")) + Dir, false));
	}
	for (bool bLeft : {true, false})
	{
		auto& Part = Set->Parts.AddDefaulted_GetRef();
		Part.Mesh = Load<UStaticMesh>(bLeft ? TEXT("/Game/Combat/Guards/SM_Gauntlet_L") : TEXT("/Game/Combat/Guards/SM_Gauntlet_R"));
		Part.Bone = bLeft ? TEXT("hand_l") : TEXT("hand_r");
	}
	auto* Punch = FistImpact();
	auto* Slam = Load<UGhostImpactProfile>(TEXT("/Game/Combat/Data/DA_ImpactSlam"));
	auto* Swing = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_Punch"));
	const auto* Light = Katana.Find(Katana.GroundLight);
	const auto* Heavy = Katana.Find(Katana.GroundHeavy);
	if (!Set->Idle || !Punch || !Slam || !Swing || !Light || !Heavy || Light->Hits.IsEmpty() || Heavy->Hits.IsEmpty()) return false;
	Set->GroundLight = TEXT("Fist.JabL");
	Set->GroundHeavy = TEXT("Fist.Charge");
	Set->AirLight = TEXT("Fist.Air1");
	Set->AirHeavy = TEXT("Fist.Dive");
	Set->Moves.Reserve(18);
	auto Move = [&](FName ID, const TCHAR* Sequence, E Action, bool bAir, int32 First, int32 Last,
		int32 Link, float Distance = 0.f, float Rate = 1.f) -> FGhostMoveDefinition&
	{
		auto& M = Set->Moves.AddDefaulted_GetRef();
		M.ID = ID;
		M.Animation = Clip(Sequence);
		M.Action = Action;
		M.bAir = bAir;
		M.StartFrame = First;
		M.EndFrame = Last;
		M.Rate = Rate;
		M.Distance = Distance;
		M.ApproachGap = 12.f;
		M.TravelSeconds = .13f;
		M.DodgeFrom = M.LinkFrom = Link;
		M.BlendIn = .045f;
		return M;
	};
	auto Hit = [&](FGhostMoveDefinition& M, FName Bone, int32 First, int32 Last, float Damage, float Poise) -> FGhostHitWindow&
	{
		M.Effects.Sound = Swing;
		M.Effects.SoundFrame = FMath::Max(M.StartFrame, First - 2);
		M.Effects.Pitch = Damage >= 25.f ? .78f : 1.12f;
		auto& H = M.Hits.AddDefaulted_GetRef();
		H.Start = First;
		H.End = Last;
		H.Bone = Bone;
		H.Shape = EGhostHitShape::Fist;
		H.Radius = 24.f;
		H.Damage = Damage;
		H.PoiseDamage = Poise;
		H.Impact = Punch;
		H.HitStop = Damage >= 25.f ? .07f : .032f;
		H.Shake = Light->Hits[0].Shake;
		H.ShakeScale = Damage >= 25.f ? .7f : .21f;
		H.Reaction.Type = Damage >= 25.f ? EGhostReactionType::Heavy : EGhostReactionType::Medium;
		H.Stun = .48f;
		return H;
	};
	auto Link = [](FGhostMoveDefinition& M, C Input, FName Next)
	{
		auto& B = M.Branches.AddDefaulted_GetRef();
		B.Command = Input;
		B.Next = Next;
		B.Start = M.LinkFrom;
		B.End = M.EndFrame;
	};

	auto& JabL = Move(Set->GroundLight, TEXT("Volume1_jab_L"), E::Strike, false, 3, 22, 13, 83, 1.25f);
	Hit(JabL, TEXT("hand_l"), 8, 12, 10, 7);
	Link(JabL, C::Light, TEXT("Fist.JabR"));
	Link(JabL, C::Heavy, TEXT("Fist.Finish"));
	auto& JabR = Move(TEXT("Fist.JabR"), TEXT("Volume1_jab_R"), E::Strike, false, 1, 19, 10, 40, 1.18f);
	Hit(JabR, TEXT("hand_r"), 5, 9, 11, 8);
	Link(JabR, C::Light, TEXT("Fist.Hook"));
	Link(JabR, C::Heavy, TEXT("Fist.Launcher"));
	auto& Hook = Move(TEXT("Fist.Hook"), TEXT("attacks_punch4"), E::Strike, false, 20, 42, 34, 38, 1.25f);
	Hit(Hook, TEXT("hand_l"), 28, 33, 16, 11);
	Link(Hook, C::Light, TEXT("Fist.Spin"));
	auto& Kick = Move(TEXT("Fist.Spin"), TEXT("attacks_kick5"), E::Strike, false, 0, 19, 15, 42);
	Hit(Kick, TEXT("foot_r"), 8, 14, 27, 17).Knockback = 430;
	auto& Finish = Move(TEXT("Fist.Finish"), TEXT("attacks_punch2"), E::Strike, false, 4, 25, 17, 52, 1.2f);
	Hit(Finish, TEXT("hand_r"), 9, 15, 24, 15).Knockback = 320;

	auto& Wind = Move(Set->GroundHeavy, TEXT("attacks_punch_chargestyle"), E::Charge, false, 8, 28, -1, 0, 20.f / (30.f * .65f));
	Wind.TapMove = TEXT("Fist.Heavy");
	Wind.FollowUp = TEXT("Fist.Breaker");
	Wind.DodgeFrom = 8;
	auto& Step = Move(Wind.TapMove, TEXT("attacks_punch2"), E::Strike, false, 1, 27, 18, 106, 1.18f);
	Hit(Step, TEXT("hand_r"), 9, 16, 30, 22).Knockback = 370;
	auto& Breaker = Move(Wind.FollowUp, TEXT("attacks_punch_chargestyle"), E::Strike, false, 34, 66, 52, 132, 1.18f);
	auto& Smash = Hit(Breaker, TEXT("hand_l"), 43, 51, 68, 54);
	Smash.Radius = 32.f;
	Smash.Knockback = 680;
	Smash.HitStop = .105f;
	Smash.Modifier = Heavy->Hits[0].Modifier;
	Smash.ShakeScale = 1.1f;
	Breaker.Effects.bEcho = true;
	auto& Upper = Move(TEXT("Fist.Launcher"), TEXT("Volume1_cross_uppercut"), E::Launcher, false, 5, 31, 21, 61, 1.26f);
	auto& Launch = Hit(Upper, TEXT("hand_l"), 16, 20, 24, 15);
	Launch.Radius = 32;
	Launch.LaunchSpeed = 825;
	Launch.Reaction.Type = EGhostReactionType::Launch;
	Upper.FollowUp = TEXT("Fist.Rise");
	auto& Rise = Move(Upper.FollowUp, TEXT("Inplace_Jump_atk3_Zaxis"), E::Rise, true, 1, 12, 5, 0, .68f);
	Link(Rise, C::Light, Set->AirLight);
	Link(Rise, C::Heavy, Set->AirHeavy);

	auto& Air1 = Move(Set->AirLight, TEXT("Inplace_Jump_atk3_Zaxis"), E::AirStrike, true, 1, 12, 8, 44);
	Hit(Air1, TEXT("hand_l"), 5, 8, 14, 9);
	Link(Air1, C::Light, TEXT("Fist.Air2"));
	Link(Air1, C::Heavy, Set->AirHeavy);
	auto& Air2 = Move(TEXT("Fist.Air2"), TEXT("Zaxis_Anim_Jump_atk4"), E::AirStrike, true, 9, 20, 17, 42);
	Hit(Air2, TEXT("hand_r"), 13, 17, 15, 10);
	Link(Air2, C::Light, TEXT("Fist.Air3"));
	Link(Air2, C::Heavy, Set->AirHeavy);
	auto& Air3 = Move(TEXT("Fist.Air3"), TEXT("Inplace_Jump_atk2_Zaxis"), E::AirStrike, true, 0, 13, 10, 42);
	Hit(Air3, TEXT("foot_r"), 5, 9, 20, 12);
	Link(Air3, C::Heavy, Set->AirHeavy);

	auto& Dive = Move(Set->AirHeavy, TEXT("Inplace_Jump_atk2_Zaxis"), E::DiveStart, true, 0, 6, -1);
	Dive.FollowUp = TEXT("Fist.Loop");
	Dive.VerticalSpeed = -1150;
	auto& Loop = Move(Dive.FollowUp, TEXT("Inplace_Jump_atk2_Zaxis"), E::DiveLoop, true, 6, 12, -1, 0, .25f);
	Loop.FollowUp = TEXT("Fist.Land");
	auto& Land = Move(Loop.FollowUp, TEXT("Volume1_Downkick_L"), E::DiveLand, false, 10, 29, 23);
	auto& Shock = Hit(Land, TEXT("foot_l"), 11, 14, 43, 27);
	Shock.Shape = EGhostHitShape::Impact;
	Shock.Radius = 155;
	Shock.Impact = Slam;
	Shock.Knockback = 400;
	Shock.Reaction.Type = EGhostReactionType::Slam;
	Land.Effects.Sound = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_Slam"));
	bool bDirty = false;
	return UpgradeAirStrikes(*Set, bDirty) && Validate(Set) && Save(Set);
}
}

bool BuildGhostArsenal()
{
	using namespace GhostGauntletAssets;
	const FString FistPath(TEXT("/Game/Combat/Data/DA_GauntletMoveSet"));
	const FString Path(TEXT("/Game/Combat/Data/DA_PlayerLoadout"));
	auto* Katana = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
	if (!GhostCombatAssets::CreateInputs() || !EnableLinks(Katana)) return false;
	const bool bExists = FPackageName::DoesPackageExist(FistPath);
	auto* Fist = bExists ? Load<UGhostMoveSetDataAsset>(FistPath) : Create<UGhostMoveSetDataAsset>(FistPath);
	if (!Fist || !(bExists ? Validate(Fist) : Populate(Fist, *Katana))) return false;
	const bool bExisting = FPackageName::DoesPackageExist(Path);
	auto* Loadout = bExisting ? Load<UGhostLoadoutDataAsset>(Path) : Create<UGhostLoadoutDataAsset>(Path);
	if (!Loadout) return false;
	if (!bExisting) Loadout->AdditionalMelee.Add(Fist);
	if (Loadout->Ranged) return true;
	Loadout->Ranged = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_DualGunMoveSet"));
	if (!Loadout->Ranged) return false;
	return GhostCombatAssets::Save(Loadout);
}
