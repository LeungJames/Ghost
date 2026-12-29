#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/Skeleton.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostPolish
{
using FMove = FGhostMoveDefinition;
using FSet = UGhostMoveSetDataAsset;

template<typename T>
static T* Load(const FString& Path)
{
	return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

static FSet* SetFor(const TCHAR* Profile)
{
	return Load<FSet>(FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet"), Profile));
}

static bool Valid(const FSet* Set)
{
	TArray<FText> Errors;
	if (Set && Set->CheckMoves(Errors)) return true;
	for (const FText& Error : Errors) UE_LOG(LogTemp, Error, TEXT("CombatPolish %s"), *Error.ToString());
	return false;
}

// Evaluate raw tracks in mesh space, ignoring the locked root and falling back
// to the reference skeleton for bones omitted by the source importer.
static FTransform Sample(const UAnimSequence& Clip, FName Bone, int32 Frame)
{
	const auto& Ref = Clip.GetSkeleton()->GetReferenceSkeleton();
	const auto* Model = Clip.GetDataModel();
	FTransform Result = FTransform::Identity;
	for (int32 Index = Ref.FindBoneIndex(Bone); Index > 0; Index = Ref.GetParentIndex(Index))
	{
		const FName Name = Ref.GetBoneName(Index);
		Result = Result * (Model->IsValidBoneTrackName(Name)
			? Model->GetBoneTrackTransform(Name, FFrameNumber(Frame)) : Ref.GetRefBonePose()[Index]);
	}
	return Result;
}

// Versioned outputs are immutable. The provenance includes all authored inputs
// and the generated model. An unrelated package or a manually edited take at
// the destination is a conflict, never an invitation to rebuild in place.
struct FInstall
{
	struct FBinding
	{
		FSet* Set;
		TObjectPtr<UAnimSequence>* Slot;
		UAnimSequence* Before;
		UAnimSequence* After;
	};
	TArray<FBinding> Bindings;
	TArray<UAnimSequence*> NewClips;

	bool Bind(FSet* Set, TObjectPtr<UAnimSequence>& Slot, UAnimSequence* Next, const TCHAR* Label)
	{
		if (!Next || !Next->GetSkeleton() || Set->GetOutermost()->IsDirty()) return false;
		if (Slot.Get() != Next)
		{
			UE_LOG(LogTemp, Display, TEXT("PolishBind %s %s %s -> %s"), *Set->GetName(), Label, *GetPathNameSafe(Slot.Get()), *Next->GetPathName());
			Bindings.Add({Set, &Slot, Slot.Get(), Next});
		}
		return true;
	}

	UAnimSequence* Derive(UAnimSequence* Source, const TCHAR* Name, const UAnimSequence* Donor,
		TFunctionRef<bool(UAnimSequence&)> Apply)
	{
		if (!Source || !Source->GetDataModel() || !Source->GetSkeleton() || Source->GetAdditiveAnimType() != AAT_None ||
			Source->bEnableRootMotion || Source->GetOutermost()->IsDirty() ||
			(Donor && (!Donor->GetDataModel() || Donor->GetSkeleton() != Source->GetSkeleton() || Donor->GetOutermost()->IsDirty()))) return nullptr;

		const FString Path = FString(TEXT("/Game/Combat/Animations/Polish/")) + Name;
		auto Identity = [](const UAnimSequence* Clip)
		{
			return Clip->GetPathName() + TEXT("|") + Clip->GetDataModel()->GenerateGuid().ToString();
		};
		FString Recipe = Identity(Source);
		if (Donor) Recipe += TEXT("|") + Identity(Donor);
		const TCHAR* Tag = TEXT("GhostPolishInputs");
		const TCHAR* Stamp = TEXT("GhostPolishOutput");
		const bool bExists = FPackageName::DoesPackageExist(Path);
		if (bExists)
		{
			auto* Saved = Load<UAnimSequence>(Path);
			if (!Saved || !Saved->GetDataModel() || Saved->GetOutermost()->IsDirty()) return nullptr;
			auto& Metadata = Saved->GetOutermost()->GetMetaData();
			if (Metadata.GetValue(Saved, Tag) != Recipe || Metadata.GetValue(Saved, Stamp) != Identity(Saved) ||
				Saved->GetSkeleton() != Source->GetSkeleton() || !Saved->bForceRootLock || Saved->bEnableRootMotion ||
				Saved->GetSamplingFrameRate() != Source->GetSamplingFrameRate() || Saved->GetAdditiveAnimType() != AAT_None)
			{
				UE_LOG(LogTemp, Error, TEXT("CombatPolish refusing to overwrite changed input or output %s"), *Path);
				return nullptr;
			}
			return Saved;
		}
		if (FindPackage(nullptr, *Path)) return nullptr;
		auto* Copy = DuplicateObject<UAnimSequence>(Source, CreatePackage(*Path), Name);
		if (!Copy || !Copy->GetDataModel() || Copy->GetDataModel() == Source->GetDataModel()) return nullptr;
		Copy->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		Copy->bEnableRootMotion = false;
		Copy->bForceRootLock = true;
		if (!Source->bForceRootLock) Copy->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
		if (!Apply(*Copy) || Copy->GetDataModel()->GetNumberOfKeys() != Source->GetDataModel()->GetNumberOfKeys()) return nullptr;
		Copy->PostEditChange();
		auto& Metadata = Copy->GetOutermost()->GetMetaData();
		Metadata.SetValue(Copy, Tag, *Recipe);
		Metadata.SetValue(Copy, Stamp, *Identity(Copy));
		NewClips.Add(Copy);
		return Copy;
	}

	bool Commit()
	{
		TArray<FSet*> Changed;
		for (const auto& Binding : Bindings)
		{
			Changed.AddUnique(Binding.Set);
			*Binding.Slot = Binding.After;
		}
		bool bSuccess = true;
		for (const auto* Set : Changed) bSuccess &= Valid(Set);
		// A failed preflight leaves every authored package and binding intact.
		for (const auto& Binding : Bindings) *Binding.Slot = Binding.Before;
		if (!bSuccess) return false;
		for (auto* Clip : NewClips)
			if (!GhostCombatAssets::Save(Clip)) return false;
		for (auto* Set : Changed)
		{
			for (const auto& Binding : Bindings)
				if (Binding.Set == Set) *Binding.Slot = Binding.After;
			if (!GhostCombatAssets::Save(Set))
			{
				for (const auto& Binding : Bindings)
					if (Binding.Set == Set) *Binding.Slot = Binding.Before;
				return false;
			}
		}
		UE_LOG(LogTemp, Display, TEXT("CombatPolish saved clips=%d sets=%d bindings=%d"), NewClips.Num(), Changed.Num(), Bindings.Num());
		return true;
	}
};

enum class EPass { Katana, Punch, Kick, Volley, Axe };
struct FRecipe
{
	EPass Pass;
	const TCHAR* Set;
	const TCHAR* ID;
	const TCHAR* Source;
	const TCHAR* Output;
	const TCHAR* Partner;
	int32 FPS, First, Last, HitFrom, HitTo;
};

static constexpr FRecipe Recipes[] = {
	{EPass::Katana, TEXT("Katana"), TEXT("Katana.AirSwap"), TEXT("AS_Combo_Attack_Air_01_Seq_Locked"), TEXT("AS_KatanaAirSwap_01"), nullptr, 60,0,23,6,14},
	{EPass::Punch, TEXT("Gauntlet"), TEXT("Fist.Air2"), TEXT("Zaxis_Anim_Jump_atk4_Locked"), TEXT("AS_FistAir2_01"), TEXT("Inplace_Jump_atk3_Zaxis_Locked"), 30,9,20,13,17},
	{EPass::Kick, TEXT("Gauntlet"), TEXT("Fist.Air3"), TEXT("AS_Fist_AirKick"), TEXT("AS_FistAir3_01"), TEXT("Zaxis_Anim_Jump_atk4_Locked"), 30,0,13,5,9},
	{EPass::Volley, TEXT("DualGun"), TEXT("Gun.Air.Volley"), TEXT("DualGun/TwoGun_Jump_back_attack_Volley"), TEXT("AS_GunVolley_01"), nullptr, 30,9,24,12,15},
	{EPass::Axe, TEXT("Axe"), TEXT("Axe.Land"), TEXT("Axe/AS_Axe_Combo05_1"), TEXT("AS_AxeOverhead_02"), TEXT("Axe/AS_Axe_Combo01_4"), 60,83,128,86,89}
};

// Blend rotations only, never the length of an arm or leg. A transform from
// the preceding clip supplies the shoulder/hip pose, never its world offset.
static FTransform Key(const FRecipe& R, const IAnimationDataModel& Model, const IAnimationDataModel* Partner,
	FName Bone, int32 I, bool bLeg, bool bArm)
{
	auto At = [&](int32 Frame){ return Model.GetBoneTrackTransform(Bone, FFrameNumber(Frame)); };
	auto T = At(I);
	const bool bHip = Bone == TEXT("pelvis");
	auto Toward = [&](const FTransform& Goal, double Weight)
	{
		T.SetRotation(FQuat::Slerp(T.GetRotation(), Goal.GetRotation(), Weight).GetNormalized());
	};
	auto Height = [&](double Z)
	{
		auto P = T.GetLocation();
		P.Z = Z;
		T.SetLocation(P);
	};
	switch (R.Pass)
	{
	case EPass::Katana:
		// Distribute the two-key draw over the lead. Leave the complete blade
		// sweep and one guard key on each side untouched. Recover toward the
		// existing return at 32, which the short swap never reaches.
		if (I < 5)
		{
			constexpr double Times[] = {0.,.58,1.14,1.72,2.48};
			const int32 A = FMath::FloorToInt(Times[I]);
			T = At(A);
			Toward(At(A+1), Times[I]-A);
			if (bHip) T.SetLocation(FMath::Lerp(T.GetLocation(), At(A+1).GetLocation(), Times[I]-A));
		}
		if (I > 15 && I <= 23)
		{
			const double W = .72 * FMath::SmoothStep(15.,23.,double(I));
			Toward(At(32), W);
			if (bHip) Height(FMath::Lerp(T.GetLocation().Z, At(32).GetLocation().Z, W));
		}
		break;
	case EPass::Punch:
	case EPass::Kick:
		{
			const bool bKick = R.Pass == EPass::Kick;
			const int32 Anchor = bKick ? 17 : 9;
			if (I >= R.First && I < R.HitFrom-1 && Partner->IsValidBoneTrackName(Bone))
			{
				const double Fade = 1. - FMath::SmoothStep(double(R.First), double(R.HitFrom-1), double(I));
				Toward(Partner->GetBoneTrackTransform(Bone,FFrameNumber(Anchor)), Fade * (bKick ? .70 : .58));
			}
			// Keep the returning leg tucked instead of landing in the air.
			if (bKick && bLeg && I > 10 && I <= 13)
				Toward(At(1), .38 * FMath::SmoothStep(10.,13.,double(I)));
			if (!bKick && I > 18 && I <= 20)
			{
				if (bHip) Height(FMath::Lerp(T.GetLocation().Z, At(9).GetLocation().Z, .58));
				if (bLeg) Toward(At(15), .35 * FMath::SmoothStep(18.,20.,double(I)));
			}
		}
		break;
	case EPass::Volley:
		// The grounded retreat and the four-round burst keep the old tracks.
		// Stabilise the wrist after the second recoil and lift toward the
		// neighbouring airborne stance. Neither muzzle changes on 11..16.
		if (bHip && (I == 9 || I == 10)) Height(T.GetLocation().Z + (I == 9 ? 12. : 5.));
		if (I > 16 && I <= 24)
		{
			const double W = FMath::SmoothStep(16.,23.,double(I));
			if (bArm) Toward(At(12), .72 * W);
			if (bHip) Height(T.GetLocation().Z + 19. * W);
		}
		break;
	case EPass::Axe:
		// The preview is already carrying the axe at shoulder height. Sampling
		// the original 68 would drop the wrists by over a metre before lifting.
		// Retime BOTH arms together and retain the original cut from key 76.
		if (I >= 68 && I < 76)
		{
			const double U = (I-68.)/8.;
			const double Frame = 73.4 + U * (1.8 + .8 * U);
			const int32 A = FMath::FloorToInt(Frame);
			T = At(A);
			Toward(At(A+1), Frame-A);
			if (bHip) T.SetLocation(FMath::Lerp(T.GetLocation(), At(A+1).GetLocation(), Frame-A));
			if (bLeg && Partner->IsValidBoneTrackName(Bone))
			{
				// The preview and the heavy raise face different directions at the
				// hips. Carry the tucked thigh in mesh space, relative to the new
				// pelvis. Knees and ankles keep their local flexion.
				auto Goal = Partner->GetBoneTrackTransform(Bone,FFrameNumber(33));
				if (Bone == TEXT("thigh_l") || Bone == TEXT("thigh_r"))
				{
					const FName Hip(TEXT("pelvis"));
					const auto Before = Partner->GetBoneTrackTransform(Hip,FFrameNumber(33));
					const auto Parent = FQuat::Slerp(Model.GetBoneTrackTransform(Hip,FFrameNumber(A)).GetRotation(),
						Model.GetBoneTrackTransform(Hip,FFrameNumber(A+1)).GetRotation(), Frame-A);
					Goal.SetRotation((Parent.Inverse()*Before.GetRotation()*Goal.GetRotation()).GetNormalized());
				}
				Toward(Goal, .85 * (1.-FMath::SmoothStep(0.,1.,U)));
			}
		}
		// Remove the second baked hop. Hip compression accelerates through the
		// last three keys and arrives at the unmodified planted impact pose.
		if (bHip && I >= 83 && I < 86)
		{
			const double U = (I-82.)/4.;
			Height(FMath::Lerp(At(82).GetLocation().Z, At(86).GetLocation().Z, U*(.38+.62*U)));
		}
		break;
	}
	return T;
}

static bool Shape(const FRecipe& R, UAnimSequence& Copy, const UAnimSequence& Source, const UAnimSequence* Donor)
{
	const auto* Model = Source.GetDataModel();
	const auto* Partner = Donor ? Donor->GetDataModel() : nullptr;
	if (Model->GetNumberOfKeys() <= R.Last || (R.Pass == EPass::Katana && Model->GetNumberOfKeys() <= 32) ||
		(Partner && Partner->GetNumberOfKeys() <= (R.Pass == EPass::Axe ? 33 : R.Pass == EPass::Kick ? 17 : 9))) return false;
	auto& Controller = Copy.GetController();
	Controller.OpenBracket(FText::FromString(TEXT("Shape the combat handoff")), false);
	bool bOK = true;
	const FName Legs[] = {TEXT("thigh_l"),TEXT("thigh_r"),TEXT("calf_l"),TEXT("calf_r"),TEXT("foot_l"),TEXT("foot_r")};
	const FName Arms[] = {TEXT("clavicle_l"),TEXT("clavicle_r"),TEXT("upperarm_l"),TEXT("upperarm_r"),
		TEXT("lowerarm_l"),TEXT("lowerarm_r"),TEXT("hand_l"),TEXT("hand_r")};
	TArray<FName> Bones = {TEXT("pelvis"),TEXT("spine_01"),TEXT("spine_02"),TEXT("spine_03"),TEXT("spine_04"),TEXT("spine_05"),
		TEXT("neck_01"),TEXT("neck_02"),TEXT("head")};
	Bones.Append(Legs,UE_ARRAY_COUNT(Legs));
	Bones.Append(Arms,UE_ARRAY_COUNT(Arms));
	for (const FName Bone : Bones)
	{
		if (!Model->IsValidBoneTrackName(Bone))
		{
			UE_LOG(LogTemp, Error, TEXT("CombatPolish missing %s in %s"), *Bone.ToString(), R.Source);
			bOK = false;
			break;
		}
		const bool bLeg = MakeArrayView(Legs).Contains(Bone), bArm = MakeArrayView(Arms).Contains(Bone);
		if (R.Pass == EPass::Volley && !bArm && Bone != TEXT("pelvis")) continue;
		TArray<FVector3f> P, S;
		TArray<FQuat4f> Q;
		for (int32 I=0; I<Model->GetNumberOfKeys(); ++I)
		{
			const auto T = Key(R, *Model, Partner, Bone, I, bLeg, bArm);
			if (T.ContainsNaN() || !T.GetRotation().IsNormalized()) { bOK = false; break; }
			P.Add(FVector3f(T.GetLocation()));
			Q.Add(FQuat4f(T.GetRotation()));
			S.Add(FVector3f(T.GetScale3D()));
		}
		if (!bOK || !Controller.SetBoneTrackKeys(Bone,P,Q,S,false)) { bOK = false; break; }
	}
	Controller.CloseBracket(false);
	return bOK;
}

static bool CheckContacts(const FSet& Set, const FMove& M, const UAnimSequence& Source, const UAnimSequence& Edited)
{
	double MaxError = 0., MaxDegrees = 0.;
	for (const auto& Hit : M.Hits)
		for (int32 I=Hit.Start; I<=Hit.End+1; ++I)
		{
			if (I >= Source.GetNumberOfSampledKeys() || I >= Edited.GetNumberOfSampledKeys()) return false;
			const auto A = Sample(Source, Hit.Bone, I);
			const auto B = Sample(Edited, Hit.Bone, I);
			const FVector Point = Hit.Shape == EGhostHitShape::Blade ? Set.Grip.TransformPosition(Set.BladeTip) : Hit.OriginOffset;
			MaxError = FMath::Max(MaxError,FVector::Dist(A.TransformPosition(Point),B.TransformPosition(Point)));
			MaxDegrees = FMath::Max(MaxDegrees,FMath::RadiansToDegrees(A.GetRotation().AngularDistance(B.GetRotation())));
		}
	UE_LOG(LogTemp, Display, TEXT("PolishContact %s errorCm=%.5f angle=%.5f"), *M.ID.ToString(), MaxError, MaxDegrees);
	return MaxError <= .025 && MaxDegrees <= .1;
}

static bool Install(FInstall& Plan, const FRecipe& R)
{
	auto* Set = SetFor(R.Set);
	const FString Folder(TEXT("/Game/Combat/Animations/"));
	auto* Source = Load<UAnimSequence>(Folder + R.Source);
	auto* Donor = R.Partner ? Load<UAnimSequence>(Folder + R.Partner) : nullptr;
	if (!Valid(Set) || !Source || !Source->bForceRootLock || (R.Partner && !Donor) ||
		Source->GetSamplingFrameRate() != FFrameRate(R.FPS,1)) return false;
	auto* M = Set->Moves.FindByPredicate([&](const FMove& Item){ return Item.ID == R.ID; });
	if (!M || M->Warp.bEnabled || M->StartFrame != R.First || M->EndFrame != R.Last ||
		M->Hits.IsEmpty() || M->Hits[0].Start != R.HitFrom || M->Hits.Last().End != R.HitTo) return false;
	auto* Copy = Plan.Derive(Source,R.Output,Donor,[&](UAnimSequence& C){ return Shape(R,C,*Source,Donor); });
	if (!Copy || !CheckContacts(*Set,*M,*Source,*Copy)) return false;
	UAnimSequence* Previous = nullptr;
	if (R.Pass == EPass::Axe && M->Animation != Source && M->Animation != Copy &&
		M->Animation->GetOutermost()->GetName() == TEXT("/Game/Combat/Animations/Polish/AS_AxeOverhead_01"))
	{
		// Upgrade only our certified first pass. Never replace an authored
		// montage or a locally edited previous derivative.
		Previous = Plan.Derive(Source,TEXT("AS_AxeOverhead_01"),Donor,[](UAnimSequence&){return false;});
		if (!Previous) return false;
	}
	auto Bind = [&](FMove& Move)
	{
		if (Move.Animation != Source && Move.Animation != Copy && (!Previous || Move.Animation != Previous))
		{
			UE_LOG(LogTemp, Error, TEXT("CombatPolish keeping custom clip %s on %s"), *GetPathNameSafe(Move.Animation.Get()), *Move.ID.ToString());
			return false;
		}
		return Plan.Bind(Set,Move.Animation,Copy,*Move.ID.ToString());
	};
	if (R.Pass == EPass::Axe)
	{
		auto* Dive = Set->Moves.FindByPredicate([](const FMove& Item){ return Item.ID == TEXT("Axe.Dive"); });
		auto* Loop = Set->Moves.FindByPredicate([](const FMove& Item){ return Item.ID == TEXT("Axe.Loop"); });
		if (!Dive || !Loop || Dive->StartFrame != 68 || Dive->EndFrame != 76 || Loop->StartFrame != 76 || Loop->EndFrame != 83 ||
			!Dive->Hits.IsEmpty() || !Loop->Hits.IsEmpty() || !Bind(*Dive) || !Bind(*Loop)) return false;
		double MaxGap = 0., Step = 0.;
		for (int32 I=68; I<=86; ++I)
		{
			const auto Axe = Set->Grip * Sample(*Copy,TEXT("hand_r"),I);
			const auto Palm = Sample(*Copy,TEXT("hand_l"),I).TransformPosition(FVector(6.,-3.,-.7));
			MaxGap = FMath::Max(MaxGap,FVector::VectorPlaneProject(Palm-Axe.GetLocation(),Axe.GetUnitAxis(EAxis::Z)).Size());
			if (I <= 82) continue;
			const double Z = Sample(*Copy,TEXT("pelvis"),I).GetLocation().Z;
			const double Prev = Sample(*Copy,TEXT("pelvis"),I-1).GetLocation().Z;
			if (Z > Prev) return false;
			Step = FMath::Max(Step,Prev-Z);
		}
		auto Gap = [Donor, Copy](FName Bone)
		{
			return FVector::Dist(Sample(*Donor,Bone,33).GetLocation(), Sample(*Copy,Bone,68).GetLocation());
		};
		const double Right = Gap(TEXT("hand_r")), Left = Gap(TEXT("hand_l")), Foot = Gap(TEXT("foot_r"));
		UE_LOG(LogTemp, Display, TEXT("PolishAxe shaftGapCm=%.3f hipStepCm=%.3f raiseGapR=%.3f raiseGapL=%.3f raiseGapFoot=%.3f"),
			MaxGap, Step, Right, Left, Foot);
		if (MaxGap > 1.5 || Step > 23. || Right > 30. || Left > 30. || Foot > 45.) return false;
	}
	return Bind(*M);
}

static bool Responses(FInstall& Plan)
{
	auto* Ground = Load<UAnimSequence>(TEXT("/Game/Characters/Mannequins/Anims/Rifle/HitReact/MM_HitReact_Back_Med_01"));
	auto* Air = Load<UAnimSequence>(TEXT("/Game/Katana/Animations/08_Hit/02_Hit_Air/AS_Hit_Air_B_Seq"));
	auto* Floor = Load<UAnimSequence>(TEXT("/Game/Katana/Animations/08_Hit/05_Hit_Air_Large_To_Floor/AS_Hit_Air_Large_To_Floor_End_Seq"));
	if (!Ground || Ground->GetAdditiveAnimType()!=AAT_LocalSpaceBase || !Ground->IsValidAdditive() || Ground->bEnableRootMotion ||
		Ground->GetSamplingFrameRate()!=FFrameRate(30,1) || !Air || !Floor || Floor->GetAdditiveAnimType()!=AAT_None ||
		Floor->bEnableRootMotion || Floor->GetSamplingFrameRate()!=FFrameRate(60,1) || Floor->GetNumberOfSampledKeys()<12 ||
		Air->GetSamplingFrameRate()!=FFrameRate(60,1) || !Floor->GetDataModel()) return false;
	auto* Back = Plan.Derive(Air, TEXT("AS_EnemyAirBack_01"), nullptr, [](UAnimSequence&){return true;});
	if (!Back) return false;
	for (auto* Clip : {Ground,Air,Floor})
		for (int32 I : {0,3,6,9,12})
			UE_LOG(LogTemp, Display, TEXT("PolishReaction %s key=%d pelvis=%s head=%s"), *Clip->GetName(), I,
				*Sample(*Clip,TEXT("pelvis"),I).GetLocation().ToString(), *Sample(*Clip,TEXT("head"),I).GetLocation().ToString());
	for (const TCHAR* KeyName : {TEXT("UnarmedEnemy"),TEXT("HordeMelee"),TEXT("HordeMage"),TEXT("Rival")})
	{
		auto* Set = SetFor(KeyName);
		if (!Valid(Set)) return false;
		auto& Reactions = Set->Reactions;
		using R = EGhostReactionType;
		for (const auto Type : {R::LightLeft,R::LightRight,R::Medium,R::Air,R::AirLeft,R::AirRight,R::Slam})
		{
			const auto* M = Set->Find(Reactions.Moves.FindRef(Type));
			const bool bAir = Type == R::Air || Type == R::AirLeft || Type == R::AirRight;
			const auto* Alt = bAir ? Back : Ground;
			if (!M || M->Action != EGhostAction::Reaction || !M->Animation || M->Animation->GetSkeleton()!=Floor->GetSkeleton() ||
				Alt->GetSkeleton()!=M->Animation->GetSkeleton() || Alt->GetSamplingFrameRate()!=M->Animation->GetSamplingFrameRate() ||
				Alt->GetAdditiveAnimType()!=M->Animation->GetAdditiveAnimType() || Alt->GetNumberOfSampledKeys()<=M->EndFrame) return false;
		}
		// Preserve custom variants and never rewrite the original reaction map.
		if ((!Reactions.GroundBack && !Plan.Bind(Set,Reactions.GroundBack,Ground,TEXT("GroundBack"))) ||
			(!Reactions.AirBack && !Plan.Bind(Set,Reactions.AirBack,Back,TEXT("AirBack"))) ||
			(!Reactions.SlamLanding && !Plan.Bind(Set,Reactions.SlamLanding,Floor,TEXT("SlamLanding")))) return false;
	}
	return true;
}

static bool Build()
{
	FInstall Plan;
	for (const FRecipe& R : Recipes)
		if (!Install(Plan,R))
		{
			UE_LOG(LogTemp, Error, TEXT("CombatPolish preflight failed for %s"), R.ID);
			return false;
		}
	if (!Responses(Plan))
	{
		UE_LOG(LogTemp, Error, TEXT("CombatPolish reaction preflight failed"));
		return false;
	}
	return Plan.Commit();
}

static FAutoConsoleCommand BuildCommand(TEXT("Ghost.BuildCombatPolish"), TEXT("Create protected combat animation variants and bind only verified move entries"),
	FConsoleCommandDelegate::CreateLambda([] {
		const bool bSuccess = Build();
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildCombatPolish %s"), bSuccess ? TEXT("PASS") : TEXT("FAIL"));
	}));

}
