#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputCoreTypes.h"
#include "InputTriggers.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"

namespace GhostCombatAssets
{
template<class T>
T* Load(const FString& Path)
{
	return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

template<class T>
T* Create(const FString& Path)
{
	return NewObject<T>(CreatePackage(*Path), *FPackageName::GetLongPackageAssetName(Path), RF_Public | RF_Standalone | RF_Transactional);
}

bool Save(UObject* Asset)
{
	UPackage* Package = Asset->GetOutermost();
	if (!FPackageName::DoesPackageExist(Package->GetName())) FAssetRegistryModule::AssetCreated(Asset);
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, Asset, *File, Args);
}

bool CreateInputs()
{
	const FString Root = TEXT("/Game/Combat/Input/");
	const FString Path = Root + TEXT("IMC_Combat");
	auto* Context = FPackageName::DoesPackageExist(Path) ? Load<UInputMappingContext>(Path) : Create<UInputMappingContext>(Path);
	if (!Context) return false;
	bool bChanged = false;
	// Retire ignition entirely, including old Q, LB and RB variants. Keep unrelated custom bindings.
	if (const auto* Ignite = Context->GetMappings().FindByPredicate([](const FEnhancedActionKeyMapping& Item)
		{ return Item.Action && Item.Action->GetFName() == TEXT("IA_Ignite"); }))
	{
		Context->UnmapAllKeysFromAction(Ignite->Action);
		bChanged = true;
	}
	auto Retire = [&](const TCHAR* Name, FKey Key)
	{
		const auto* Mapping = Context->GetMappings().FindByPredicate([&](const FEnhancedActionKeyMapping& Item)
			{ return Item.Action && Item.Action->GetFName() == Name && Item.Key == Key; });
		if (!Mapping) return;
		Context->UnmapKey(Mapping->Action, Key);
		bChanged = true;
	};
	Retire(TEXT("IA_CycleWeapon"), EKeys::Q);
	Retire(TEXT("IA_CycleWeapon"), EKeys::Gamepad_LeftShoulder);
	Retire(TEXT("IA_TargetNext"), EKeys::MouseScrollUp);
	Retire(TEXT("IA_TargetPrevious"), EKeys::MouseScrollDown);
	Retire(TEXT("IA_ResetGym"), EKeys::Gamepad_DPad_Right);
	Retire(TEXT("IA_ToggleEnemy"), EKeys::Gamepad_DPad_Left);
	Retire(TEXT("IA_Dodge"), EKeys::LeftControl);
	Retire(TEXT("IA_Dodge"), EKeys::Gamepad_FaceButton_Right);
	Retire(TEXT("IA_Grapple"), EKeys::Gamepad_LeftThumbstick);
	Retire(TEXT("IA_Execute"), EKeys::Gamepad_LeftTrigger);
	Retire(TEXT("IA_SwitchFighter"), EKeys::Gamepad_RightShoulder);
	// Never leave two combat actions on a remapped button or erase an unrelated custom action.
	for (const auto& Binding : Context->GetMappings())
	{
		if (!Binding.Action) continue;
		const FName Name = Binding.Action->GetFName();
		if ((Binding.Key == EKeys::Gamepad_RightShoulder && Name != TEXT("IA_Dodge")) ||
			(Binding.Key == EKeys::Gamepad_FaceButton_Right && Name != TEXT("IA_Grapple")))
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot migrate IMC_Combat: %s is already bound to %s."),
				*Binding.Key.ToString(), *Name.ToString());
			return false;
		}
	}
	// Started dodges immediately. The character needs the real release edge to stop sprinting.
	auto Pressed = [](const TObjectPtr<UInputTrigger>& Trigger)
	{
		return Trigger && Trigger->IsA<UInputTriggerPressed>();
	};
	auto Map = [&](const TCHAR* Name, FKey Key, FKey Pad)
	{
		const FString ID = Root + Name;
		const bool bExists = FPackageName::DoesPackageExist(ID);
		auto* Action = bExists ? Load<UInputAction>(ID) : Create<UInputAction>(ID);
		if (!Action) return false;
		const bool bDodge = Action->GetFName() == TEXT("IA_Dodge");
		const bool bTriggerRemoved = bDodge && Action->Triggers.RemoveAll(Pressed) > 0;
		if ((!bExists || bTriggerRemoved) && !Save(Action)) return false;
		for (FKey Binding : {Key, Pad})
		{
			const int32 Index = Context->GetMappings().IndexOfByPredicate([&](const FEnhancedActionKeyMapping& Mapping)
				{ return Mapping.Action == Action && Mapping.Key == Binding; });
			if (Index != INDEX_NONE)
			{
				if (bDodge && Context->GetMapping(Index).Triggers.RemoveAll(Pressed)) bChanged = true;
				continue;
			}
			Context->MapKey(Action, Binding);
			bChanged = true;
		}
		return true;
	};
	return Map(TEXT("IA_Light"), EKeys::LeftMouseButton, EKeys::Gamepad_FaceButton_Left)
		&& Map(TEXT("IA_Heavy"), EKeys::RightMouseButton, EKeys::Gamepad_FaceButton_Top)
		&& Map(TEXT("IA_Dodge"), EKeys::LeftShift, EKeys::Gamepad_RightShoulder)
		&& Map(TEXT("IA_ToggleEnemy"), EKeys::T, EKeys::Gamepad_Special_Left)
		&& Map(TEXT("IA_ResetGym"), EKeys::R, EKeys::Gamepad_Special_Right)
		&& Map(TEXT("IA_Execute"), EKeys::C, EKeys::Gamepad_DPad_Down)
		&& Map(TEXT("IA_SwitchFighter"), EKeys::E, EKeys::Gamepad_DPad_Up)
		&& Map(TEXT("IA_CycleWeapon"), EKeys::Gamepad_DPad_Right, EKeys::Gamepad_DPad_Right)
		&& Map(TEXT("IA_PreviousWeapon"), EKeys::Gamepad_DPad_Left, EKeys::Gamepad_DPad_Left)
		&& Map(TEXT("IA_Guard"), EKeys::RightShift, EKeys::Gamepad_LeftShoulder)
		&& Map(TEXT("IA_Launch"), EKeys::LeftControl, EKeys::Gamepad_LeftTrigger)
		&& Map(TEXT("IA_Grapple"), EKeys::V, EKeys::Gamepad_FaceButton_Right)
		&& Map(TEXT("IA_Grapple"), EKeys::ThumbMouseButton2, EKeys::Gamepad_FaceButton_Right)
		&& Map(TEXT("IA_Shoot"), EKeys::F, EKeys::Gamepad_RightTrigger)
		&& Map(TEXT("IA_Shoot"), EKeys::ThumbMouseButton, EKeys::Gamepad_RightTrigger)
		&& Map(TEXT("IA_WheelUp"), EKeys::MouseScrollUp, EKeys::MouseScrollUp)
		&& Map(TEXT("IA_WheelDown"), EKeys::MouseScrollDown, EKeys::MouseScrollDown)
		&& Map(TEXT("IA_Lock"), EKeys::MiddleMouseButton, EKeys::Gamepad_RightThumbstick)
		&& (!bChanged || Save(Context));
}

UAnimSequence* Locked(const FString& Source)
{
	const FString Name = FPackageName::GetLongPackageAssetName(Source) + TEXT("_Locked");
	const FString Path = TEXT("/Game/Combat/Animations/") + Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UAnimSequence>(Path);
	UAnimSequence* Original = Load<UAnimSequence>(Source);
	if (!Original) return nullptr;
	auto* Copy = DuplicateObject<UAnimSequence>(Original, CreatePackage(*Path), *Name);
	Copy->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	Copy->bEnableRootMotion = false;
	Copy->bForceRootLock = true;
	Copy->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
	Copy->PostEditChange();
	return Save(Copy) ? Copy : nullptr;
}

bool CreateSet(bool bEnemy)
{
	using E = EGhostAction;
	using C = EGhostCommand;
	const FString Package = bEnemy ? TEXT("/Game/Combat/Data/DA_UnarmedEnemyMoveSet") : TEXT("/Game/Combat/Data/DA_KatanaMoveSet");
	if (FPackageName::DoesPackageExist(Package))
	{
		auto* Existing = Load<UGhostMoveSetDataAsset>(Package);
		TArray<FText> Errors;
		return Existing && Existing->CheckMoves(Errors);
	}
	auto* Set = Create<UGhostMoveSetDataAsset>(Package);
	// The standalone melee migration can bootstrap an enemy set before the camera assets exist.
	const FString ShakePath = TEXT("/Game/Combat/Camera/CS_GhostImpact");
	const bool bUseShake = !bEnemy || FPackageName::DoesPackageExist(ShakePath);
	auto* Shake = bUseShake ? Load<UCameraShakeAsset>(ShakePath) : nullptr;
	if (bUseShake && !Shake) return false;
	Set->Moves.Reserve(40);
	auto Move = [&](FName ID, const FString& File, E Action, bool bAir, int32 End, int32 Dodge = -1, float Distance = 0) -> FGhostMoveDefinition&
	{
		auto& M = Set->Moves.AddDefaulted_GetRef();
		M.ID = ID;
		M.Animation = Locked(bEnemy ? File : TEXT("/Game/Katana/Animations/") + File + TEXT("_Seq"));
		M.Action = Action;
		M.bAir = bAir;
		M.EndFrame = End;
		M.DodgeFrom = Dodge;
		M.Distance = Distance;
		M.DrawFrame = bEnemy || Action == E::Dodge || Action == E::Reaction ? -1 : 0;
		return M;
	};
	auto Hit = [&](FGhostMoveDefinition& M, int Start, int End, float Damage, float Stop, float Scale, const TCHAR* Rig = nullptr) -> FGhostHitWindow&
	{
		auto& H = M.Hits.AddDefaulted_GetRef();
		H.Start = Start;
		H.End = End;
		H.Damage = Damage;
		H.HitStop = Stop;
		H.Shake = Shake;
		H.ShakeScale = Scale;
		H.Stun = .52f;
		if (Rig) H.Modifier = Load<UCameraRigAsset>(FString(TEXT("/Game/Combat/Camera/CR_Ghost")) + Rig);
		return H;
	};
	auto Link = [](FGhostMoveDefinition& M, C Input, FName ID, int Start, int End)
	{
		auto& B = M.Branches.AddDefaulted_GetRef();
		B.Command = Input;
		B.Next = ID;
		B.Start = Start;
		B.End = End;
	};

	if (bEnemy)
	{
		Set->GroundLight = TEXT("Enemy.Punch");
		auto& M = Move(Set->GroundLight, TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01"), E::Strike, false, 28, -1, 18);
		auto& H = Hit(M, 11, 17, 10, .05f, .45f);
		H.Shape = EGhostHitShape::Fist;
		H.Radius = 24;
		H.Stun = .32f;
	}
	else
	{
		// Blade +Z follows the pinky-to-index axis in the retargeted Quinn grip.
		Set->Grip = FTransform(FRotationMatrix::MakeFromZ(FVector(-.23,-.18,.96)).ToQuat(), FVector(-9.11,2.04,-.39));
		Set->GroundLight = TEXT("Katana.Ground.Light01");
		Set->GroundHeavy = TEXT("Katana.Ground.Heavy");
		Set->AirLight = TEXT("Katana.Air.Light01");
		Set->AirHeavy = TEXT("Katana.Air.DiveStart");
		Set->GroundHit = TEXT("Katana.Hit");
		Set->AirHit = TEXT("Katana.HitAir");
		const FString Attack = TEXT("02_Attack/");
		const FString Fast = Attack + TEXT("05_Combo_Attack_05/AS_Combo_Attack_05_");
		const FString Air = Attack + TEXT("08_Combo_Attack_Air/AS_Combo_Attack_Air_");
		const FString Dive = Attack + TEXT("10_Attack_Air_to_Floor_02/AS_Attack_Air_to_Floor_02_");
		auto& L1 = Move(Set->GroundLight, Fast + TEXT("01"), E::Strike, false, 43, 16, 57);
		L1.DrawFrame = 6;
		Hit(L1, 9, 15, 15, .04f, .25f);
		Link(L1, C::Light, TEXT("Katana.Ground.Light02"), 22, 38);
		Link(L1, C::Heavy, TEXT("Katana.Ground.Finisher"), 22, 38);

		auto& L2 = Move(TEXT("Katana.Ground.Light02"), Fast + TEXT("02"), E::Strike, false, 44, 16, 50);
		Hit(L2, 5, 12, 15, .04f, .3f);
		Link(L2, C::Light, TEXT("Katana.Ground.Light03"), 23, 38);
		Link(L2, C::Heavy, TEXT("Katana.Ground.Launcher"), 23, 38);

		auto& L3 = Move(TEXT("Katana.Ground.Light03"), Fast + TEXT("03"), E::Strike, false, 47, 21, 45);
		Hit(L3, 6, 19, 20, .045f, .36f);
		Link(L3, C::Light, TEXT("Katana.Ground.Light04"), 29, 42);
		auto& L4 = Move(TEXT("Katana.Ground.Light04"), Fast + TEXT("04"), E::Strike, false, 51, 26, 78);
		Hit(L4, 11, 21, 35, .075f, .74f, TEXT("Finish")).Knockback = 570;

		auto& Heavy = Move(Set->GroundHeavy, Attack + TEXT("17_Power_Attack/AS_Power_Attack"), E::Strike, false, 103, 88, 95);
		Heavy.StartFrame = Heavy.DrawFrame = 46;
		Hit(Heavy, 68, 86, 50, .09f, 1, TEXT("Heavy")).Knockback = 680;
		auto& Finisher = Move(TEXT("Katana.Ground.Finisher"), Attack + TEXT("02_Combo_Attack_02/AS_Combo_Attack_02_02"), E::Strike, false, 45, 23, 65);
		Hit(Finisher, 4, 18, 30, .07f, .72f, TEXT("Finish")).Knockback = 500;
		auto& Launch = Move(TEXT("Katana.Ground.Launcher"), Attack + TEXT("12_Attack_Up/AS_Attack_Up_01"), E::Launcher, false, 45, 20, 62);
		Hit(Launch, 7, 15, 25, .07f, .72f, TEXT("Launch")).LaunchSpeed = 825;
		Launch.FollowUp = TEXT("Katana.Air.Rise");
		auto& Rise = Move(Launch.FollowUp, Attack + TEXT("12_Attack_Up/AS_Attack_Up_Floor_To_Air_02"), E::Rise, true, 51, 25);
		Rise.StartFrame = Rise.DrawFrame = 10;
		Link(Rise, C::Light, Set->AirLight, 25, 48);
		Link(Rise, C::Heavy, Set->AirHeavy, 25, 48);

		auto& A1 = Move(Set->AirLight, Air + TEXT("01"), E::AirStrike, true, 37, 15, 38);
		Hit(A1, 6, 14, 15, .035f, .22f);
		Link(A1, C::Light, TEXT("Katana.Air.Light02"), 20, 34);
		Link(A1, C::Heavy, Set->AirHeavy, 20, 34);
		auto& A2 = Move(TEXT("Katana.Air.Light02"), Air + TEXT("02"), E::AirStrike, true, 37, 12, 38);
		Hit(A2, 3, 10, 15, .035f, .22f);
		Link(A2, C::Light, TEXT("Katana.Air.Light03"), 18, 34);
		Link(A2, C::Heavy, Set->AirHeavy, 18, 34);
		auto& A3 = Move(TEXT("Katana.Air.Light03"), Air + TEXT("03"), E::AirStrike, true, 49, 30, 38);
		Hit(A3, 17, 29, 20, .04f, .3f);
		Link(A3, C::Heavy, Set->AirHeavy, 33, 45);

		auto& Start = Move(Set->AirHeavy, Dive + TEXT("Start"), E::DiveStart, true, 9);
		Start.FollowUp = TEXT("Katana.Air.DiveLoop");
		Start.VerticalSpeed = -1080;
		auto& Loop = Move(Start.FollowUp, Dive + TEXT("Loop"), E::DiveLoop, true, 19);
		Loop.FollowUp = TEXT("Katana.Air.DiveLand");
		auto& Land = Move(Loop.FollowUp, Dive + TEXT("End"), E::DiveLand, false, 38, 20);
		Land.BlendIn = .025f;
		auto& Impact = Hit(Land, 3, 6, 40, .11f, 1.25f, TEXT("Slam"));
		Impact.Shape = EGhostHitShape::Impact;
		Impact.Radius = 165;
		Impact.Knockback = 440;
		Move(Set->GroundHit, TEXT("08_Hit/01_Hit/AS_Hit_F"), E::Reaction, false, 18);
		Move(Set->AirHit, TEXT("08_Hit/02_Hit_Air/AS_Hit_Air_F"), E::Reaction, true, 18);

		for (bool bAir : {false,true})
		{
			for (const TCHAR* Dir : {TEXT("F_0"),TEXT("F_R_45"),TEXT("R_90"),TEXT("B_R_45"),TEXT("B_180"),TEXT("B_L_45"),TEXT("L_90"),TEXT("F_L_45")})
			{
				const FName ID(*FString::Printf(TEXT("Katana.%s.Dodge.%s"), bAir ? TEXT("Air") : TEXT("Ground"), Dir));
				(bAir ? Set->AirDodges : Set->GroundDodges).Add(ID);
				const FString Prefix = bAir ? TEXT("06_Dodge/02_Dodge_Air/AS_Dodge_Air_") : TEXT("06_Dodge/01_Dodge/AS_Dodge_");
				auto& Dodge = Move(ID, Prefix + Dir, E::Dodge, bAir, bAir ? 17 : 19, -1, bAir ? 260 : 310);
				Dodge.TravelSeconds = bAir ? .25f : .28f;
				Dodge.InvulnerableSeconds = .15f;
			}
		}
	}
	TArray<FText> Errors;
	if (!Set->CheckMoves(Errors))
	{
		for (const FText& Error : Errors) UE_LOG(LogTemp, Error, TEXT("%s"), *Error.ToString());
		return false;
	}
	return Save(Set);
}
}

bool BuildGhostCombatAssets()
{
	using namespace GhostCombatAssets;
	return CreateInputs() && CreateSet(false) && CreateSet(true);
}

namespace GhostCombatAssets
{
static FAutoConsoleCommand UpgradeCombatInput(TEXT("Ghost.UpgradeCombatInput"),
	TEXT("Migrate the combat input context without rebuilding moves or maps."),
	FConsoleCommandDelegate::CreateLambda([]{
		const bool bSuccess = CreateInputs();
		UE_LOG(LogTemp, Display, TEXT("Ghost.UpgradeCombatInput %s"), bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));

static FAutoConsoleCommand BuildSprintTransition(TEXT("Ghost.BuildSprintTransition"),
	TEXT("Create the in-place dodge-to-sprint clip. CharacterMovement owns the entire translation."),
	FConsoleCommandDelegate::CreateLambda([]{
		const UAnimSequence* Clip = Locked(TEXT("/Game/Katana/Animations/06_Dodge/03_Dodge_to_Run/AS_Dodge_to_Run_Fast_F_0_Seq"));
		const bool bSuccess = Clip && Clip->bForceRootLock && !Clip->bEnableRootMotion;
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildSprintTransition %s"), bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));

static bool UpgradeCommands()
{
	if (!CreateInputs()) return false;
	struct FEntry { const TCHAR* Asset; FName Launcher; };
	const FEntry Entries[] = {
		{TEXT("Katana"), TEXT("Katana.Ground.Launcher")}, {TEXT("Gauntlet"), TEXT("Fist.Launcher")},
		{TEXT("Mage"), TEXT("Mage.Lift")}, {TEXT("Orbit"), TEXT("Orbit.Lift")}
	};
	for (const auto& Entry : Entries)
	{
		auto* Set = Load<UGhostMoveSetDataAsset>(FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet"), Entry.Asset));
		if (!Set) return false;
		const bool bNew = Set->Launcher.IsNone();
		if (bNew) Set->Launcher = Entry.Launcher;
		const auto* Move = Set->Find(Set->Launcher);
		const bool bSword = Entry.Launcher == TEXT("Katana.Ground.Launcher");
		const bool bFist = Entry.Launcher == TEXT("Fist.Launcher");
		const bool bMigrate = Set->ChaseGap < 0.f && (bSword || bFist);
		if (bMigrate)
		{
			Set->ChaseGap = bSword ? 52.f : 11.f;
			if (bFist) Set->PursuitLimit = 130.f;
		}
		if (!Move || Move->Action != EGhostAction::Launcher || ((bNew || bMigrate) && !Save(Set))) return false;
	}
	return true;
}
static FAutoConsoleCommand CommandUpgrade(TEXT("Ghost.BuildCommands"), TEXT("Migrate combat bindings and direct launch entries"),
	FConsoleCommandDelegate::CreateLambda([]{
		const bool bSuccess = UpgradeCommands();
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildCommands %s"), bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));
}
