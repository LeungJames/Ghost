#include "Combat/Data/GhostMoveSetDataAsset.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Audio.h"
#include "Engine/StaticMesh.h"
#include "Factories/SoundFactory.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace GhostGunAssets
{
	constexpr EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;

	template<class T> static T* Load(const FString& Path)
	{
		return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
	}

	static bool Save(UObject* Asset)
	{
		if (!Asset) return false;
		FAssetRegistryModule::AssetCreated(Asset);
		UPackage* Package = Asset->GetOutermost();
		Package->MarkPackageDirty();
		const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		return UPackage::SavePackage(Package, Asset, *File, Args);
	}

	static USoundWave* ShotSound()
	{
		const FString Path = TEXT("/Game/Combat/Audio/S_DualGun");
		if (FPackageName::DoesPackageExist(Path)) return Load<USoundWave>(Path);

		// A short, repeatable transient with a descending pressure pulse and a filtered noise tail.
		constexpr int32 Rate = 48000;
		TArray<int16> Samples;
		FRandomStream Noise(1475);
		float Phase = 0.f, Low = 0.f;
		for (int32 I = 0; I < Rate / 3; ++I)
		{
			const float T = float(I) / Rate;
			const float White = Noise.FRandRange(-1.f, 1.f);
			Low += .23f * (White - Low);
			Phase += UE_TWO_PI * (87.f + 230.f * FMath::Exp(-119.f*T)) / Rate;
			const float Body = .56f * FMath::Sin(Phase) * FMath::Exp(-31.f*T);
			const float Crack = .67f * (White - Low) * FMath::Exp(-104.f*T);
			const float Tail = .78f * Low * FMath::Exp(-18.f*T);
			Samples.Add(int16(30700.f * FMath::Clamp(Body + Crack + Tail, -1.f, 1.f)));
		}
		TArray<uint8> Wav;
		SerializeWaveFile(Wav, reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num() * sizeof(int16), 1, Rate);
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GeneratedAudio/S_DualGun.wav")));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
		if (!FFileHelper::SaveArrayToFile(Wav, *File)) return nullptr;
		auto* Factory = NewObject<USoundFactory>();
		Factory->SuppressImportDialogs();
		bool bCanceled = false;
		auto* Wave = Cast<USoundWave>(Factory->ImportObject(USoundWave::StaticClass(), CreatePackage(*Path),
			TEXT("S_DualGun"), Flags, File, nullptr, bCanceled));
		return !bCanceled && Save(Wave) ? Wave : nullptr;
	}

	static UGhostImpactProfile* Impact()
	{
		const FString Path = TEXT("/Game/Combat/Data/DA_ImpactShot");
		if (FPackageName::DoesPackageExist(Path)) return Load<UGhostImpactProfile>(Path);
		auto* Base = Load<UGhostImpactProfile>(TEXT("/Game/Combat/Data/DA_ImpactPunch"));
		if (!Base) return nullptr;
		auto* Result = DuplicateObject<UGhostImpactProfile>(Base, CreatePackage(*Path), TEXT("DA_ImpactShot"));
		if (!Result) return nullptr;
		Result->SetFlags(Flags);
		Result->Size = .52f;
		Result->FlashSeconds = .025f;
		Result->Color = FLinearColor(1.f, .58f, .13f);
		Result->Sound = nullptr;
		Result->BoneImpact.RecoilDegrees = 1.15f;
		Result->BoneImpact.VictimDegrees = 2.75f;
		Result->BoneImpact.Duration = .09f;
		Result->BoneImpactOverrides.Reset();
		return Save(Result) ? Result : nullptr;
	}

	UAnimSequence* Locked(const FString& Clip, bool bAir, float Height = 91.f)
	{
		const FString Name = Clip + (bAir ? TEXT("_Volley") : TEXT("_Locked"));
		const FString Path = TEXT("/Game/Combat/Animations/DualGun/") + Name;
		if (FPackageName::DoesPackageExist(Path)) return Load<UAnimSequence>(Path);
		auto* Source = Load<UAnimSequence>(TEXT("/Game/AnimationPacks/InsaneGunner/Animations/") + Clip);
		if (!Source) return nullptr;
		auto* Copy = DuplicateObject<UAnimSequence>(Source, CreatePackage(*Path), *Name);
		if (!Copy) return nullptr;
		Copy->SetFlags(Flags);
		Copy->bEnableRootMotion = false;
		Copy->bForceRootLock = true;
		Copy->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
		if (bAir)
		{
			// The source jump carries its own elevation on the pelvis. The air volley
			// starts at the apex, where CharacterMovement already supplies that height.
			const auto* Model = Copy->GetDataModel();
			const FName Pelvis(TEXT("pelvis"));
			if (!Model || Model == Source->GetDataModel() || !Model->IsValidBoneTrackName(Pelvis)) return nullptr;
			TArray<FVector3f> Positions, Scales;
			TArray<FQuat4f> Rotations;
			for (int32 I = 0; I < Model->GetNumberOfKeys(); ++I)
			{
				const FTransform Pose = Model->GetBoneTrackTransform(Pelvis, FFrameNumber(I));
				Positions.Add(FVector3f(Pose.GetLocation()) - FVector3f(0,0,Height));
				Rotations.Add(FQuat4f(Pose.GetRotation()));
				Scales.Add(FVector3f(Pose.GetScale3D()));
			}
			if (!Copy->GetController().SetBoneTrackKeys(Pelvis, Positions, Rotations, Scales, false)) return nullptr;
		}
		Copy->PostEditChange();
		return Save(Copy) ? Copy : nullptr;
	}

	static bool Validate(const UGhostMoveSetDataAsset* Set)
	{
		if (!Set) return false;
		TArray<FText> Errors;
		if (Set->CheckMoves(Errors)) return true;
		for (const FText& Error : Errors) UE_LOG(LogTemp, Error, TEXT("%s"), *Error.ToString());
		return false;
	}

	static bool Build()
	{
		const FString Path = TEXT("/Game/Combat/Data/DA_DualGunMoveSet");
		if (FPackageName::DoesPackageExist(Path)) return Validate(Load<UGhostMoveSetDataAsset>(Path));
		auto* Model = Load<UStaticMesh>(TEXT("/Game/AnimationPacks/InsaneGunner/Weapon/SM_Gun"));
		const auto* Hero = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
		USoundWave* Report = ShotSound();
		UGhostImpactProfile* Profile = Impact();
		if (!Model || !Hero || !Hero->Style.Glow || !Report || !Profile) return false;

		auto* Set = NewObject<UGhostMoveSetDataAsset>(CreatePackage(*Path), TEXT("DA_DualGunMoveSet"), Flags);
		Set->DisplayName = TEXT("DUAL GUNS");
		Set->Style = Hero->Style;
		Set->Style.Tint = FLinearColor(1.f, .54f, .09f);
		Set->Style.Draw = Set->Style.Sheathe = nullptr;
		Set->GroundLight = TEXT("Gun.Ground.Right");
		Set->GroundHeavy = TEXT("Gun.Ground.Retreat");
		Set->AirLight = TEXT("Gun.Air.Volley");
		const FName LeftID(TEXT("Gun.Ground.Left"));
		// SM_Gun points along local +Y. Fit the grip between each palm and its
		// middle finger, aligning the barrel with the extended hand on frame 8.
		for (bool bLeft : {false, true})
		{
			auto& Part = Set->Parts.AddDefaulted_GetRef();
			Part.Mesh = Model;
			Part.Bone = bLeft ? TEXT("hand_l") : TEXT("hand_r");
			const FVector Palm = bLeft ? FVector(9.3,-2.1,-.35) : FVector(-8.15,2.1,.35);
			const FVector Aim = bLeft ? FVector(.96,.25,-.13) : FVector(-.96,-.26,.13);
			const FVector Up = bLeft ? FVector(-.16,.11,-.98) : FVector(.18,-.14,.97);
			const FQuat Grip = FRotationMatrix::MakeFromYZ(Aim, Up).ToQuat();
			Part.Offset = FTransform(Grip, Palm - Grip.RotateVector(FVector(0,-4.5,-4)));
		}

		auto Move = [&](FName ID, const TCHAR* Clip, bool bAir, int32 Start, int32 End, float Rate,
			int32 Dodge, int32 Link, FName Next, int32 Branch) -> FGhostMoveDefinition&
		{
			auto& M = Set->Moves.AddDefaulted_GetRef();
			M.ID = ID;
			M.Action = EGhostAction::Shoot;
			M.Animation = Locked(Clip, bAir);
			M.bAir = bAir;
			M.StartFrame = Start;
			M.EndFrame = End;
			M.Rate = Rate;
			M.BlendIn = .064f;
			M.BlendOut = .09f;
			M.DodgeFrom = Dodge;
			M.LinkFrom = Link;
			auto& B = M.Branches.AddDefaulted_GetRef();
			B.Command = EGhostCommand::Shoot;
			B.Next = Next;
			B.Start = Branch;
			B.End = End;
			return M;
		};
		auto Fire = [&](FGhostMoveDefinition& M, int32 Frame, bool bLeft)
		{
			const auto& Gun = Set->Parts[bLeft ? 1 : 0];
			auto& H = M.Hits.AddDefaulted_GetRef();
			H.Shape = EGhostHitShape::Shot;
			H.Bone = Gun.Bone;
			H.OriginOffset = Gun.Offset.TransformPosition(FVector(0,27.14,4.2));
			H.Start = H.End = Frame;
			H.Damage = M.ID == Set->GroundHeavy ? 5.f : 4.f;
			H.PoiseDamage = 1.f;
			H.HitStop = H.Stun = 0.f;
			H.ShotSound = Report;
			H.TracerMaterial = Set->Style.Glow;
			H.Impact = Profile;
		};
		auto& Right = Move(Set->GroundLight, TEXT("TwoGun_attack01"), false, 4, 17, 4.f/3.f, 9, 11, LeftID, 12);
		Fire(Right, 8, false);
		const FName DualID(TEXT("Gun.Ground.Dual"));
		auto& Left = Move(LeftID, TEXT("TwoGun_attack02"), false, 4, 17, 4.f/3.f, 9, 11, DualID, 12);
		Fire(Left, 8, true);
		auto& Dual = Move(DualID, TEXT("TwoGun_attack03"), false, 6, 24, 1.25f, 13, 16, Set->GroundLight, 19);
		Fire(Dual, 11, true);
		Fire(Dual, 11, false);
		auto& Retreat = Move(Set->GroundHeavy, TEXT("TwoGun_Jump_back_attack"), false, 2, 48, 1.65f, 25, 40, Set->GroundLight, 41);
		Retreat.Distance = -280.f;
		Retreat.TravelDelay = .045f;
		Retreat.TravelSeconds = .72f;
		Fire(Retreat, 12, true);
		Fire(Retreat, 15, false);
		Fire(Retreat, 21, true);
		Fire(Retreat, 24, false);
		auto& Air = Move(Set->AirLight, TEXT("TwoGun_Jump_back_attack"), true, 9, 24, 1.15f, 13, 16, Set->AirLight, 21);
		Fire(Air, 12, true);
		Fire(Air, 15, false);
		return Validate(Set) && Save(Set);
	}
}

bool BuildGhostGuns()
{
	return GhostGunAssets::Build();
}
