#include "Animation/GhostBoneAnimInstance.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Animation/AnimClassInterface.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimNode_LinkedInputPose.h"
#include "GameFramework/Actor.h"

struct FGhostBoneAnimProxy final : FAnimInstanceProxy
{
	explicit FGhostBoneAnimProxy(UAnimInstance* InInstance) : FAnimInstanceProxy(InInstance) {}

	// bPauseAnims suspends animation update. The mesh still evaluates the frozen
	// pose, so acquire the game-thread snapshot here, independently of anim delta.
	virtual void PreEvaluateAnimation(UAnimInstance* InInstance) override
	{
		FAnimInstanceProxy::PreEvaluateAnimation(InInstance);
		auto* Component = CastChecked<UGhostBoneAnimInstance>(InInstance)->Impact.Get();
		bSampled = Component && Component->Sample(Snapshot);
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

	virtual bool Evaluate(FPoseContext& Output) override
	{
		// Preserve the graph's linked input, curves and custom attributes.
		EvaluateAnimationNode(Output);
		if (!bSampled || FMath::IsNearlyZero(Snapshot.Degrees)) return true;
		auto& Pose = Output.Pose;
		const FBoneContainer& Bones = Pose.GetBoneContainer();
		auto Resolve = [&Bones](FName Name)
		{
			return Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bones.GetPoseBoneIndexForBoneName(Name)));
		};
		static const FName Contacts[] = {TEXT("hand_r"), TEXT("hand_l"), TEXT("foot_r"), TEXT("foot_l")};
		for (FName Name : Contacts)
		{
			const auto Joint = Resolve(Name);
			if (Joint.IsValid()) Limbs.Add(Name, ComponentSpace(Pose, Joint));
		}

		// Convert the component-space impulse to each joint's parent space.
		// Traverse from proximal to distal, always starting from the fresh input.
		for (int32 I = 0; I < 3; ++I)
		{
			if (Snapshot.Weights[I] <= 0) continue;
			const auto Joint = Resolve(Snapshot.Joints[I]);
			if (!Joint.IsValid()) continue;
			const auto Parent = Pose.GetParentBoneIndex(Joint);
			if (!Parent.IsValid()) continue;
			const FVector LocalAxis = ComponentSpace(Pose, Parent).GetRotation().UnrotateVector(Snapshot.Axis);
			const float Angle = Snapshot.Degrees * Snapshot.Weights[I];
			auto& Bone = Pose[Joint];
			Bone.SetRotation((FQuat(LocalAxis, FMath::DegreesToRadians(Angle)) * Bone.GetRotation()).GetNormalized());
			Applied += Angle;
		}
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
}

FAnimInstanceProxy* UGhostBoneAnimInstance::CreateAnimInstanceProxy()
{
	return new FGhostBoneAnimProxy(this);
}
