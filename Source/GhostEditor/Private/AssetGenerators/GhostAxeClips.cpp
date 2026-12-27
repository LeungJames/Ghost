#include "GhostSkillBuilder.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"

namespace GhostAxe
{
using namespace GhostSkillAssets;

FTransform Grip()
{
	// Fit the shaft to the finger centres and the edge to the measured cut directions.
	const FVector Along(-.453,-.036,.891);
	const FVector Edge(-.891,0.,-.453);
	return FTransform(FRotationMatrix::MakeFromZX(Along,Edge).ToQuat(),FVector(-5.5,3.1,.7));
}

using FPose = TMap<FName,FTransform>;

// Adjust the support arm on the derived clips. The wrist orientation and both bone
// lengths stay unchanged. Only the right hand carries the weapon on the shoulder.
static void FitGrip(FPose& P, float Brace, const FTransform& GripOffset)
{
	auto Bone = [&P](const TCHAR* Name) -> FTransform& { return P.FindChecked(FName(Name)); };
	FTransform Chest = Bone(TEXT("pelvis"));
	for (const TCHAR* Key : {TEXT("spine_01"),TEXT("spine_02"),TEXT("spine_03"),TEXT("spine_04"),TEXT("spine_05")})
		Chest = Bone(Key)*Chest;
	FTransform RightParent = Bone(TEXT("clavicle_r"))*Chest;
	RightParent = Bone(TEXT("upperarm_r"))*RightParent;
	RightParent = Bone(TEXT("lowerarm_r"))*RightParent;
	FTransform Right = Bone(TEXT("hand_r"))*RightParent;
	auto Axe = GripOffset*Right;
	const auto Clavicle = Bone(TEXT("clavicle_l"))*Chest;
	auto Upper = Bone(TEXT("upperarm_l"))*Clavicle;
	auto Lower = Bone(TEXT("lowerarm_l"))*Upper;
	const auto Wrist = Bone(TEXT("hand_l"))*Lower;
	const FVector Palm = Wrist.TransformPosition(FMath::Lerp(FVector(6.,-3.,-.7),FVector(7.9,-1.9,-.5),double(Brace)));
	const FVector Offset = Palm-Axe.GetLocation();
	const FVector Shaft = Axe.GetUnitAxis(EAxis::Z);
	const double Span = Offset.Size();
	const double Carry = FMath::SmoothStep(75.,95.,Span) * FMath::SmoothStep(100.,130.,Axe.GetLocation().Z)
		* FMath::SmoothStep(.56,.9,Shaft.X) * (1.-FMath::SmoothStep(-12.,8.,Axe.GetLocation().Y));
	if (Carry > 0.)
	{
		// Leave room for the back of Quinn's head as the long hooked blade passes the shoulder.
		const FVector Back = FVector(Shaft.X,-.13,Shaft.Z+.025).GetSafeNormal();
		const auto Turn = FQuat::Slerp(FQuat::Identity,FQuat::FindBetweenNormals(Shaft,Back),Carry);
		Right.SetRotation((Turn*Right.GetRotation()).GetNormalized());
		Bone(TEXT("hand_r")) = Right.GetRelativeTransform(RightParent);
	}

	const double Weight = FMath::Max(1.-FMath::SmoothStep(32.,41.,Span),double(Brace));
	if (Weight <= 0.) return;
	// Block and Guard brace the axe near its head. During cuts the left palm slides
	// behind the dominant hand. Fade out through the actual release and catch.
	const double GripPoint = FMath::Clamp(Offset.Dot(Shaft),-26.,-.1);
	const double Slide = FMath::Lerp(FMath::Min(GripPoint,-11.),70.,double(Brace));
	const FVector Shift = (Shaft*Slide-Offset).GetClampedToMaxSize(12.)*Weight;
	const FVector Shoulder = Upper.GetLocation(), Elbow = Lower.GetLocation(), Hand = Wrist.GetLocation();
	const double A = FVector::Dist(Shoulder,Elbow), B = FVector::Dist(Elbow,Hand);
	const FVector Ray = Hand+Shift-Shoulder;
	const FVector Axis = Ray.GetSafeNormal();
	const double Reach = FMath::Clamp(Ray.Size(),FMath::Abs(A-B)+.1,A+B-.012);
	const FVector Bend = (Elbow-Shoulder-Axis*(Elbow-Shoulder).Dot(Axis)).GetSafeNormal();
	if (Bend.IsNearlyZero() || Axis.IsNearlyZero() || A < 1. || B < 1.) return;
	const double Along = (A*A-B*B+Reach*Reach)/(2.*Reach);
	const FVector Joint = Shoulder+Axis*Along+Bend*FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
	const FVector Goal = Shoulder+Axis*Reach;
	Upper.SetRotation((FQuat::FindBetweenVectors(Elbow-Shoulder,Joint-Shoulder)*Upper.GetRotation()).GetNormalized());
	Lower.SetRotation((FQuat::FindBetweenVectors(Hand-Elbow,Goal-Joint)*Lower.GetRotation()).GetNormalized());
	Lower.SetLocation(Joint);
	Bone(TEXT("upperarm_l")).SetRotation(Upper.GetRelativeTransform(Clavicle).GetRotation());
	Bone(TEXT("lowerarm_l")).SetRotation(Lower.GetRelativeTransform(Upper).GetRotation());
	Bone(TEXT("hand_l")).SetRotation(Wrist.GetRelativeTransform(Lower).GetRotation());
}

static UAnimSequence* Source(const FString& Key)
{
	const FString Prefix(TEXT("/Game/AnimationPacks/Frank_RPG_2Handed/Animations/Frank_RPG_2Hand_"));
	return Load<UAnimSequence>(Prefix+Key);
}

// The runtime uses dynamic montages. Keep the Frank frame numbers, blending the
// defensive opening into each counter on the same 60 Hz sequence clock.
UAnimSequence* Clip(const TCHAR* Key)
{
	const FString Label(Key);
	const FString Name = TEXT("AS_Axe_")+Label;
	const FString Path = TEXT("/Game/Combat/Animations/Axe/")+Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UAnimSequence>(Path);
	const bool bCounter = Label == TEXT("Counter");
	const bool bAssist = Label == TEXT("Assist");
	const bool bRoll = Label == TEXT("Roll");
	const FString Take = bCounter ? TEXT("Combo02_2") : bAssist ? TEXT("Skill01_WhirlWind") :
		bRoll ? TEXT("Skill02_Rolling") : Label;
	const FString Suffix = Take.StartsWith(TEXT("Evade_")) ? TEXT("") :
		Take == TEXT("Jump") ? TEXT("_In_Place") : TEXT("_in_Place");
	auto* Anim = Source(Take+Suffix);
	auto* Guard = bCounter ? Source(TEXT("Block_in_Place")) : bAssist ? Source(TEXT("Guard_in_Place")) : nullptr;
	if (!Anim || !Anim->GetDataModel() || Anim->GetSamplingFrameRate() != FFrameRate(60,1) ||
		((bCounter || bAssist) && (!Guard || !Guard->GetDataModel()))) return nullptr;

	auto* Copy = DuplicateObject<UAnimSequence>(Anim,CreatePackage(*Path),*Name);
	if (!Copy || !Copy->GetDataModel() || Copy->GetDataModel() == Anim->GetDataModel()) return nullptr;
	Copy->SetFlags(RF_Public|RF_Standalone|RF_Transactional);
	Copy->bEnableRootMotion = false;
	Copy->bForceRootLock = true;
	Copy->RootMotionRootLock = ERootMotionRootLock::RefPose;
	const auto* Model = Anim->GetDataModel();
	const int32 Count = Model->GetNumberOfKeys();
	TArray<FName> Names;
	Model->GetBoneTrackNames(Names);
	for (const TCHAR* Bone : {TEXT("root"),TEXT("pelvis"),TEXT("spine_01"),TEXT("spine_02"),TEXT("spine_03"),
		TEXT("spine_04"),TEXT("spine_05"),TEXT("clavicle_l"),TEXT("upperarm_l"),TEXT("lowerarm_l"),TEXT("hand_l"),
		TEXT("clavicle_r"),TEXT("upperarm_r"),TEXT("lowerarm_r"),TEXT("hand_r")})
		if (!Names.Contains(FName(Bone))) return nullptr;
	TArray<FName> Edit{TEXT("root"),TEXT("pelvis"),TEXT("upperarm_l"),TEXT("lowerarm_l"),TEXT("hand_l"),TEXT("hand_r")};
	if (Guard) Edit = Names;
	TArray<FPose> Poses;
	Poses.SetNum(Count);
	const auto Offset = Grip();
	for (int32 I=0; I<Count; ++I)
	{
		auto& Pose = Poses[I];
		const float Brace = Guard ? 1.f-FMath::SmoothStep(bCounter ? 36.f : 37.f,bCounter ? 49.f : 48.f,float(I)) : 0.f;
		for (FName Bone : Names)
		{
			auto T = Model->GetBoneTrackTransform(Bone,FFrameNumber(I));
			if (Bone == TEXT("root"))
			{
				// Several in-place clips still contain up to two metres of vertical translation.
				T = FTransform::Identity;
			}
			else if (Bone == TEXT("pelvis"))
			{
				FVector P = T.GetLocation();
				// Combo02_2 stores the leap on the pelvis. Keep a modest lift on its
				// grounded variants, in sync with the grounded collision capsule.
				if (Take == TEXT("Combo02_2") && P.Z > 100.) P.Z = 100.+(P.Z-100.)*.09;
				if (bRoll)
					P.Z += 46.*FMath::SmoothStep(58.,67.,double(I))*(1.-FMath::SmoothStep(85.,92.,double(I)));
				T.SetLocation(P);
			}
			if (Brace > 0.f && Bone != TEXT("root") && Guard->GetDataModel()->IsValidBoneTrackName(Bone))
			{
				const int32 Sample = FMath::Clamp(I-(bCounter ? 26 : 31),0,Guard->GetNumberOfSampledKeys()-1);
				const auto From = Guard->GetDataModel()->GetBoneTrackTransform(Bone,FFrameNumber(Sample));
				T.BlendWith(From,Brace);
			}
			Pose.Add(Bone,T);
		}
		FitGrip(Pose,Brace,Offset);
	}

	IAnimationDataController& Controller = Copy->GetController();
	Controller.OpenBracket(FText::FromString(TEXT("Align the axe grips and root")),false);
	bool bValid = true;
	for (FName Bone : Edit)
	{
		TArray<FVector3f> Location, Scale;
		TArray<FQuat4f> Rotation;
		Location.Reserve(Count);
		Scale.Reserve(Count);
		Rotation.Reserve(Count);
		for (const FPose& Pose : Poses)
		{
			const auto& T = Pose.FindChecked(Bone);
			if (T.ContainsNaN()) { bValid = false; break; }
			Location.Add(FVector3f(T.GetLocation()));
			Rotation.Add(FQuat4f(T.GetRotation().GetNormalized()));
			Scale.Add(FVector3f(T.GetScale3D()));
		}
		if (!bValid || !Controller.SetBoneTrackKeys(Bone,Location,Rotation,Scale,false)) { bValid = false; break; }
	}
	Controller.CloseBracket(false);
	if (!bValid || Copy->GetDataModel()->GetNumberOfKeys()!=Count) return nullptr;
	Copy->PostEditChange();
	return GhostCombatAssets::Save(Copy) ? Copy : nullptr;
}
}
