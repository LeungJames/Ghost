#include "Animation/GhostBoneAnimInstance.h"
#include "Animation/GhostAnimInstance.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNode_LinkedInputPose.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostSparringComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "TwoBoneIK.h"

struct FGhostBoneAnimProxy final : FAnimInstanceProxy
{
	explicit FGhostBoneAnimProxy(UAnimInstance* InInstance) : FAnimInstanceProxy(InInstance) {}

	// Both mage grips reuse planted casting clips. Keep a continuous rhythm
	// through the links, with a separate recoil at each spell's release.
	struct FFlightPose
	{
		float Weight = 0.f;
		float Phase = 0.f;
		float Lead = 0.f;
		float Surge = 0.f;
		float Lift = 0.f;
		float Recoil = 0.f;

		void Sample(ACharacter* Owner, float Delta)
		{
			auto* Movement = Owner ? Owner->GetCharacterMovement() : nullptr;
			auto* Party = Movement && Movement->IsFalling() ? Owner->FindComponentByClass<UGhostPartyComponent>() : nullptr;
			auto* Combat = Party && Party->IsMage() ? Owner->FindComponentByClass<UGhostCombatComponent>() : nullptr;
			if (!Combat || Combat->IsStunned())
			{
				*this = {};
				return;
			}
			if (Combat->IsFrozen()) return;
			const auto* Set = Combat->CurrentSet();
			const auto* Move = Set ? Set->Find(Combat->CurrentMove()) : nullptr;
			const bool bCasting = Move && Move->bAir && (Move->Action == EGhostAction::Rise ||
				Move->Action == EGhostAction::AirStrike || Move->Action == EGhostAction::Shoot);
			Weight = FMath::FInterpConstantTo(Weight, bCasting ? 1.f : 0.f, Delta, 10.f);
			if (Weight <= 0.f) return;
			Phase += Delta * 5.4f;
			const float Side = Set && Set->OrbitProfile ? -1.f : 1.f;
			Lead = FMath::FInterpTo(Lead, Side, Delta, 14.f);
			Surge = FMath::FInterpTo(Surge, FMath::Min(1.f, float(Movement->Velocity.Size2D()) / 1300.f), Delta, 16.f);
			Lift = FMath::FInterpTo(Lift, FMath::Clamp(float(Movement->Velocity.Z) / 550.f, -1.f, 1.f), Delta, 12.f);
			Recoil = 0.f;
			if (bCasting && !Move->Hits.IsEmpty())
			{
				const float Frames = Combat->GetFrame() - Move->Hits[0].Start;
				Recoil = 1.f - FMath::SmoothStep(0.f, .16f * Move->FPS() * Move->Rate, FMath::Abs(Frames));
			}
		}
	} Flight;

	// bPauseAnims suspends animation update. The mesh still evaluates the frozen
	// pose, so acquire the game-thread snapshot here, independently of anim delta.
	virtual void PreEvaluateAnimation(UAnimInstance* InInstance) override
	{
		FAnimInstanceProxy::PreEvaluateAnimation(InInstance);
		auto* Instance = CastChecked<UGhostBoneAnimInstance>(InInstance);
		bSampled = Instance->Impact && Instance->Impact->Sample(Snapshot);
		Grip = {};
		const auto* Hand = Instance->Impact ? Instance->Impact->Grip.Get() : nullptr;
		const auto* Body = Cast<ACharacter>(InInstance->GetOwningActor());
		bGuarded = (Hand && Body && Hand->SamplePose(*Body, Guard, Grip)) ||
			(Instance->GuardReaction && Instance->GuardReaction->Sample(Guard));
		bLanding = !bGuarded && Instance->Impact && Instance->Impact->SampleLanding(Guard);
		const auto* Mesh = InInstance->GetSkelMeshComponent();
		const auto* Locomotion = Mesh ? Cast<UGhostAnimInstance>(Mesh->GetAnimInstance()) : nullptr;
		bCarrying = !bGuarded && !bLanding && Locomotion && Locomotion->SampleRunCarry(Guard);
		Travel = {};
		if (Locomotion && !bGuarded && !bLanding)
		{
			const FTransform& World = Mesh->GetComponentTransform();
			Travel = Locomotion->TravelBalance();
			Travel.Shift = World.InverseTransformVector(Travel.Shift);
			Travel.Lean = World.InverseTransformVectorNoScale(Travel.Lean);
		}
		if (!Locomotion && !bGuarded && !bLanding)
			if (const auto* Enemy = Cast<AGhostEnemyCharacter>(InInstance->GetOwningActor()))
			{
				const auto* Stance = Enemy->FindComponentByClass<UGhostSparringComponent>();
				bGuarded = Stance && Stance->Sample(Guard);
				if (!Stance)
					if (const auto* Defense = Enemy->FindComponentByClass<UGhostGuardComponent>())
						bGuarded = Defense->SampleLiftBrace(Guard);
				if (!bGuarded) bCarrying = Enemy->SampleCombatStance(Guard);
			}
		Flight.Sample(Cast<ACharacter>(InInstance->GetOwningActor()), GetDeltaSeconds());
		Limbs.Reset();
		Applied = 0;
	}

	static FTransform ComponentSpace(const FCompactPose& Pose, FCompactPoseBoneIndex Index)
	{
		FTransform Result = FTransform::Identity;
		for (; Index.IsValid(); Index = Pose.GetParentBoneIndex(Index))
			Result *= Pose[Index];
		return Result;
	}

	void ApplyBodyPose(FPoseContext& Output) const
	{
		auto& Pose = Output.Pose;
		const auto& Bones = Pose.GetBoneContainer();
		auto Joint = [&Bones](FName Name)
		{
			return Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
		};
		const auto Spine = Joint(TEXT("spine_01"));
		auto Layer = [&](const UAnimSequence* Clip, float Time, float Weight)
		{
			if (!Clip || Weight <= 0.f || !Spine.IsValid()) return;
			// No slot, root motion, notifies or curve writes. Match the authored
			// guard bearing even as the strafe cycle rotates the pelvis underneath.
			FPoseContext Overlay(Output);
			FAnimationPoseData Data(Overlay);
			Clip->GetAnimationPose(Data, FAnimExtractContext(double(Time)));
			const auto Parent = Pose.GetParentBoneIndex(Spine);
			if (Clip == Guard.Stance && Parent.IsValid())
			{
				const FQuat Local = ComponentSpace(Pose, Parent).GetRotation().Inverse() *
					ComponentSpace(Overlay.Pose, Spine).GetRotation();
				Overlay.Pose[Spine].SetRotation(Local.GetNormalized());
			}
			for (const auto Bone : Pose.ForEachBoneIndex())
			{
				if (Bone == Spine || Bones.BoneIsChildOf(Bone, Spine))
					Pose[Bone].SetRotation(FQuat::Slerp(Pose[Bone].GetRotation(),
						Overlay.Pose[Bone].GetRotation(), Weight).GetNormalized());
			}
		};
		if (bGuarded || bLanding || bCarrying)
		{
			Layer(Guard.Stance, Guard.StanceTime, Guard.StanceWeight);
			Layer(Guard.Clip, Guard.ClipTime, Guard.ClipWeight);
		}
		const bool bTransfer = !Travel.Shift.IsNearlyZero(.01);
		const bool bStep = (bLanding || (bGuarded && (Guard.Step > 0.f || Guard.Drop > 0.f))) && Guard.StepPhase < 1.f;
		if (!bTransfer && !bStep) return;

		// Lower the pelvis under load, then solve each foot from its original planted
		// position. The leading foot lifts first, the rear leg catches the slide.
		const auto Pelvis = Joint(TEXT("pelvis"));
		const auto Left = Joint(TEXT("foot_l")), Right = Joint(TEXT("foot_r"));
		if (!Pelvis.IsValid() || !Left.IsValid() || !Right.IsValid()) return;
		const auto Root = Pose.GetParentBoneIndex(Pelvis);
		if (!Root.IsValid()) return;
		const FVector Shift = bTransfer ? Travel.Shift : (Guard.Away * .38f - FVector::UpVector) * Guard.Drop;
		Pose[Pelvis].AddToTranslation(ComponentSpace(Pose, Root).InverseTransformVector(Shift));
		const auto Hips = ComponentSpace(Pose, Pelvis);
		const bool bLeftBack = bStep &&
			(ComponentSpace(Pose, Left).GetLocation() - ComponentSpace(Pose, Right).GetLocation()).Dot(Guard.Away) > 0.;
		auto Step = [&](FCompactPoseBoneIndex Foot, bool bBack)
		{
			const auto Knee = Pose.GetParentBoneIndex(Foot);
			if (!Knee.IsValid()) return;
			const auto Hip = Pose.GetParentBoneIndex(Knee);
			if (!Hip.IsValid() || Pose.GetParentBoneIndex(Hip) != Pelvis) return;
			auto Thigh = Pose[Hip] * Hips;
			auto Calf = Pose[Knee] * Thigh;
			auto Ankle = Pose[Foot] * Calf;
			const FVector Limb = (Ankle.GetLocation() - Thigh.GetLocation()).GetSafeNormal();
			const FVector Bend = FVector::VectorPlaneProject(Calf.GetLocation() - Thigh.GetLocation(), Limb);
			const FVector Pole = Thigh.GetLocation() + Bend.GetSafeNormal(.01, bLanding || bTransfer ? FVector::RightVector : -Guard.Away) * 100.;
			// Changing gait must preserve both authored ankle targets, including the swinging foot.
			FVector Goal = Ankle.GetLocation() - Shift;
			if (bStep)
			{
				const float T = bBack != Guard.bPlantRearFoot ? FMath::SmoothStep(.22f, .97f, Guard.StepPhase)
					: FMath::SmoothStep(0.f, .65f, Guard.StepPhase);
				const float Reach = Guard.bPlantRearFoot ? (bBack ? .62f : -.65f) * FMath::Sin(PI * T)
					: bBack ? -FMath::Sin(2.f * PI * T) : -.48f * FMath::Sin(PI * T);
				const float Lift = (bBack ? .65f : .4f) * FMath::Sin(PI * T);
				Goal += (Guard.Away * Reach + FVector::UpVector * Lift) * Guard.Step;
			}
			AnimationCore::SolveTwoBoneIK(Thigh, Calf, Ankle, Pole, Goal, false, 1., 1.);
			Pose[Hip] = Thigh.GetRelativeTransform(Hips);
			Pose[Knee] = Calf.GetRelativeTransform(Thigh);
			Pose[Foot] = Ankle.GetRelativeTransform(Calf);
		};
		Step(Left, bLeftBack);
		Step(Right, !bLeftBack);
	}

	// Solve from hip to toe in the animated pelvis heading. Rotations preserve
	// limb lengths and leave the spell emitter, upper body and root untouched.
	void FloatLegs(FCompactPose& Pose) const
	{
		const auto& Bones = Pose.GetBoneContainer();
		auto Joint = [&Bones](FName Name)
		{
			return Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
		};
		const auto Left = Joint(TEXT("thigh_l")), Right = Joint(TEXT("thigh_r"));
		if (!Left.IsValid() || !Right.IsValid()) return;
		const FVector Across = (ComponentSpace(Pose, Right).GetLocation() - ComponentSpace(Pose, Left).GetLocation()).GetSafeNormal2D();
		if (Across.IsNearlyZero()) return;
		const bool bLeaping = Grip.LeapPhase > 0.f;
		const FVector Forward = bLeaping ? -Guard.Away : Across.Cross(FVector::UpVector);
		const float Weight = bLeaping ? FMath::SmoothStep(0.f,.34f,Grip.LeapPhase) :
			FMath::SmoothStep(0.f, 1.f, Flight.Weight);
		auto Aim = [&](FCompactPoseBoneIndex Bone, FCompactPoseBoneIndex End, float Angle, float Spread)
		{
			if (!Bone.IsValid() || !End.IsValid() || Pose.GetParentBoneIndex(End) != Bone) return;
			const auto Parent = Pose.GetParentBoneIndex(Bone);
			if (!Parent.IsValid()) return;
			const float Radians = FMath::DegreesToRadians(Angle);
			const FVector Direction = Forward * FMath::Sin(Radians) - FVector::UpVector * FMath::Cos(Radians) + Across * Spread;
			const FVector Local = ComponentSpace(Pose, Parent).GetRotation().UnrotateVector(Direction);
			const FQuat Original = Pose[Bone].GetRotation();
			const FQuat Turn = FQuat::FindBetweenVectors(Original.RotateVector(Pose[End].GetLocation()), Local);
			Pose[Bone].SetRotation(FQuat::Slerp(Original, Turn * Original, Weight).GetNormalized());
		};
		const float Sway = FMath::Sin(Flight.Phase);
		auto Leg = [&](FCompactPoseBoneIndex Hip, FName Calf, FName Foot, FName Ball, float Side)
		{
			const auto Knee = Joint(Calf), Ankle = Joint(Foot);
			if (bLeaping)
			{
				// Drive one knee toward the opponent, then open the shin as
				// the body descends. Keep the push-off foot trailing behind.
				const float Plant = FMath::SmoothStep(.48f,.985f,Grip.LeapPhase);
				const bool bLead = Side > 0.f;
				Aim(Hip,Knee,bLead ? FMath::Lerp(66.f,32.f,Plant) : FMath::Lerp(-29.f,-12.f,Plant),Side*.15f);
				Aim(Knee,Ankle,bLead ? FMath::Lerp(-37.f,5.f,Plant) : FMath::Lerp(-74.f,-33.f,Plant),Side*.08f);
				Aim(Ankle,Joint(Ball),bLead ? FMath::Lerp(27.f,62.f,Plant) : FMath::Lerp(6.f,37.f,Plant),Side*.05f);
				return;
			}
			const float Front = .5f * (1.f - Side * Flight.Lead);
			const float Raise = FMath::Lerp(-11.f, 54.f, Front) + 9.f * Sway + 7.f * Flight.Recoil
				- 23.f * Flight.Surge + 10.f * Flight.Lift;
			const float Trail = FMath::Lerp(-59.f, -32.f, Front) - 6.f * Sway - 13.f * Flight.Surge - 5.f * Flight.Lift;
			Aim(Hip, Knee, Raise, Side * .14f);
			Aim(Knee, Ankle, Trail, Side * .045f);
			Aim(Ankle, Joint(Ball), FMath::Lerp(11.f, 36.f, Front) - 6.f * Sway - 10.f * Flight.Surge, Side * .06f);
		};
		Leg(Left, TEXT("calf_l"), TEXT("foot_l"), TEXT("ball_l"), -1.f);
		Leg(Right, TEXT("calf_r"), TEXT("foot_r"), TEXT("ball_r"), 1.f);
	}

	virtual bool Evaluate(FPoseContext& Output) override
	{
		// Preserve the graph's linked input, curves and custom attributes.
		EvaluateAnimationNode(Output);
		const bool bImpulse = bSampled && (!FMath::IsNearlyZero(Snapshot.Degrees) || !FMath::IsNearlyZero(Snapshot.LeanDegrees));
		const bool bTravel = !Travel.Lean.IsNearlyZero(.02) || !Travel.Shift.IsNearlyZero(.01);
		if (!bImpulse && !bGuarded && !bLanding && !bCarrying && !bTravel && Flight.Weight <= 0.f) return true;
		auto& Pose = Output.Pose;
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		auto Resolve = [&Bones](FName Name)
		{
			return Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
		};
		// Gameplay samples original limbs even when cosmetic torque affects the whole upper body.
		static const FName Contacts[] = {TEXT("hand_r"), TEXT("hand_l"), TEXT("foot_r"), TEXT("foot_l"),
			TEXT("calf_l"), TEXT("calf_r"), TEXT("lowerarm_l"), TEXT("lowerarm_r")};
		for (FName Name : Contacts)
		{
			const auto Joint = Resolve(Name);
			if (Joint.IsValid()) Limbs.Add(Name, ComponentSpace(Pose, Joint));
		}
		if (Flight.Weight > 0.f || Grip.LeapPhase > 0.f) FloatLegs(Pose);
		if (bGuarded || bLanding || bCarrying || bTravel) ApplyBodyPose(Output);

		// Convert the component-space impulse to each joint's parent space.
		// Traverse from proximal to distal, always starting from the fresh input.
		auto Rotate = [&](FName JointName, FVector Axis, float Angle)
		{
			if (FMath::IsNearlyZero(Angle)) return;
			const auto Joint = Resolve(JointName);
			if (!Joint.IsValid()) return;
			const auto Parent = Pose.GetParentBoneIndex(Joint);
			if (!Parent.IsValid()) return;
			const FVector LocalAxis = ComponentSpace(Pose, Parent).GetRotation().UnrotateVector(Axis);
			auto& Bone = Pose[Joint];
			Bone.SetRotation((FQuat(LocalAxis, FMath::DegreesToRadians(Angle)) * Bone.GetRotation()).GetNormalized());
			Applied += Angle;
		};
		if (bTravel)
		{
			const FVector Axis = FVector::UpVector.Cross(Travel.Lean).GetSafeNormal();
			const float Lean = Travel.Lean.Size2D();
			Rotate(TEXT("spine_01"), Axis, .45f * Lean);
			Rotate(TEXT("spine_03"), Axis, .55f * Lean);
			Rotate(TEXT("spine_05"), FVector::UpVector, Travel.Twist);
			Rotate(TEXT("neck_01"), Axis, -.48f * Lean);
		}
		if (bGuarded)
		{
			const FVector Axis = FVector::UpVector.Cross(Guard.Away).GetSafeNormal();
			Rotate(TEXT("spine_01"), Axis, .35f * Guard.Lean);
			Rotate(TEXT("spine_03"), Axis, .65f * Guard.Lean);
			Rotate(TEXT("spine_05"), FVector::UpVector, Guard.Twist);
			Rotate(TEXT("neck_01"), Axis, -.4f * Guard.Lean);
			Rotate(TEXT("upperarm_l"), Axis, -.4f * Guard.Arm);
			Rotate(TEXT("upperarm_r"), Axis, -.4f * Guard.Arm);
			Rotate(TEXT("lowerarm_l"), Axis, Guard.Arm);
			Rotate(TEXT("lowerarm_r"), Axis, Guard.Arm);
			Rotate(TEXT("hand_r"), Axis, Guard.Wrist);
			Rotate(TEXT("hand_l"), Axis, Guard.Wrist);
		}
		// Solve after the spine shift. The caster actually reaches and pulls
		// from the shoulder, while the normal hit traces above stay untouched.
		if (Grip.Weight > 0.f)
		{
			const auto Hand = Resolve(TEXT("hand_l"));
			const auto Elbow = Resolve(TEXT("lowerarm_l"));
			const auto Shoulder = Resolve(TEXT("upperarm_l"));
			if (Shoulder.IsValid() && Elbow.IsValid() && Hand.IsValid() &&
				Pose.GetParentBoneIndex(Hand) == Elbow && Pose.GetParentBoneIndex(Elbow) == Shoulder)
			{
				const auto Parent = ComponentSpace(Pose,Pose.GetParentBoneIndex(Shoulder));
				auto Upper = Pose[Shoulder] * Parent;
				auto Lower = Pose[Elbow] * Upper;
				auto Palm = Pose[Hand] * Lower;
				const double Length = Pose[Elbow].GetLocation().Size() + Pose[Hand].GetLocation().Size();
				const FVector Goal = Upper.GetLocation() + Grip.Extension * Length;
				const FVector Pole = Upper.GetLocation() + Grip.Pole * Length;
				AnimationCore::SolveTwoBoneIK(Upper,Lower,Palm,Pole,Goal,false,1.,1.);
				Pose[Shoulder].BlendWith(Upper.GetRelativeTransform(Parent),Grip.Weight);
				Pose[Elbow].BlendWith(Lower.GetRelativeTransform(Upper),Grip.Weight);
			}
		}
		if (!bImpulse) return true;
		Rotate(TEXT("spine_01"), Snapshot.LeanAxis, .25f * Snapshot.LeanDegrees);
		Rotate(TEXT("spine_03"), Snapshot.LeanAxis, .45f * Snapshot.LeanDegrees);
		Rotate(TEXT("spine_05"), Snapshot.LeanAxis, .30f * Snapshot.LeanDegrees);
		for (int32 I = 0; I < 3; ++I)
			Rotate(Snapshot.Joints[I], Snapshot.Axis, Snapshot.Degrees * Snapshot.Weights[I]);
		return true;
	}

	virtual void PostEvaluate(UAnimInstance* InInstance) override
	{
		FAnimInstanceProxy::PostEvaluate(InInstance);
		auto* Instance = CastChecked<UGhostBoneAnimInstance>(InInstance);
		Instance->BeforeImpact = Limbs;
		if (bSampled && Instance->Impact) Instance->Impact->LogSample(Applied);
	}

	FGhostBonePose Snapshot;
	FGhostGuardPose Guard;
	FGhostGripPose Grip;
	FGhostTravelBalance Travel;
	bool bLanding = false;
	bool bCarrying = false;
	bool bGuarded = false;
	TMap<FName, FTransform> Limbs;
	float Applied = 0;
	bool bSampled = false;
};

bool UGhostBoneAnimInstance::CanApply(UClass* AnimClass, const USkeleton* Skeleton)
{
	if (!AnimClass || !AnimClass->IsChildOf(StaticClass())) return false;
	const auto* Graph = IAnimClassInterface::GetFromClass(AnimClass);
	if (!Graph || Graph->GetTargetSkeleton() != Skeleton) return false;
	for (const auto& Function : Graph->GetAnimBlueprintFunctions())
	{
		if (Function.Name != TEXT("AnimGraph")) continue;
		const int32 Index = Function.InputPoseNames.IndexOfByKey(FAnimNode_LinkedInputPose::DefaultInputPoseName);
		return Function.InputPoseNodeProperties.IsValidIndex(Index) && Function.InputPoseNodeProperties[Index];
	}
	return false;
}

void UGhostBoneAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	BeforeImpact.Reset();
	auto* Owner = GetOwningActor();
	Impact = Owner ? Owner->FindComponentByClass<UGhostBoneImpactComponent>() : nullptr;
	GuardReaction = Owner ? Owner->FindComponentByClass<UGhostGuardReactionComponent>() : nullptr;
}

FAnimInstanceProxy* UGhostBoneAnimInstance::CreateAnimInstanceProxy()
{
	return new FGhostBoneAnimProxy(this);
}
