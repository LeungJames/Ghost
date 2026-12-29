#include "Feedback/GhostBoneImpactComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Ghost/Ghost.h"
#include "Animation/GhostBoneAnimInstance.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Animation/AnimSequence.h"
#include "Combat/GhostCombatComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"

namespace GhostBoneImpact
{
static TAutoConsoleVariable<int32> Enabled(TEXT("Ghost.Combat.BoneImpact"), 1,
	TEXT("Local hit response and weapon recoil. 0 = off, 1 = on."));

static const FGhostBonePose& Chain(const USkeletalMeshComponent& Mesh, FName Bone, bool bRecoil)
{
	static const FGhostBonePose Forearm = {
		TEXT("Forearm_R"), {TEXT("lowerarm_r"), TEXT("hand_r")}, {.72, .28, 0}};
	static const FGhostBonePose LeftForearm = {
		TEXT("Forearm_L"), {TEXT("lowerarm_l"), TEXT("hand_l")}, {.72, .28, 0}};
	if (bRecoil && Bone == TEXT("hand_l")) return LeftForearm;
	if (bRecoil && Bone == TEXT("hand_r")) return Forearm;

	static const FGhostBonePose Zones[] = {
		{TEXT("Torso"), {TEXT("spine_02"), TEXT("spine_04"), TEXT("spine_05")}, {.25, .45, .30}},
		{TEXT("Head"),  {TEXT("neck_01"), TEXT("neck_02"), TEXT("head")}, {.40, .25, .35}},
		{TEXT("Arm_L"), {TEXT("clavicle_l"), TEXT("upperarm_l"), TEXT("lowerarm_l")}, {.18, .54, .28}},
		{TEXT("Arm_R"), {TEXT("clavicle_r"), TEXT("upperarm_r"), TEXT("lowerarm_r")}, {.18, .54, .28}},
		{TEXT("Leg_L"), {TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l")}, {.55, .35, .10}},
		{TEXT("Leg_R"), {TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r")}, {.55, .35, .10}}
	};
	// Finger, twist and corrective bones inherit the nearest anatomical chain.
	for (; !Bone.IsNone(); Bone = Mesh.GetParentBone(Bone))
		for (const auto& Zone : Zones)
			for (FName Joint : Zone.Joints)
				if (Bone == Joint) return Zone;
	return Zones[0];
}
}

void UGhostBoneImpactComponent::BeginPlay()
{
	Super::BeginPlay();
	Mesh = CastChecked<ACharacter>(GetOwner())->GetMesh();
	auto* Asset = Mesh ? Mesh->GetSkeletalMeshAsset() : nullptr;
	if (!Asset || Mesh->GetDisablePostProcessBlueprint() || Mesh->GetPostProcessInstance()
		|| Asset->GetPostProcessAnimBlueprint()) return;
	auto* Graph = LoadClass<UGhostBoneAnimInstance>(nullptr,
		TEXT("/Game/Combat/Animation/ABP_GhostBoneImpact.ABP_GhostBoneImpact_C"));
	if (UGhostBoneAnimInstance::CanApply(Graph, Asset->GetSkeleton()))
		Mesh->SetOverridePostProcessAnimBP(Graph);
}

void UGhostBoneImpactComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	ResetImpact();
	Super::EndPlay(Reason);
}

void UGhostBoneImpactComponent::ResetImpact()
{
	Duration = 0;
	Landing = nullptr;
}

void UGhostBoneImpactComponent::LandSlam(UAnimSequence* Clip, float StunLeft)
{
	if (!Clip || !Mesh || !Mesh->GetSkeletalMeshAsset() || StunLeft < .085f || Clip->bEnableRootMotion ||
		Clip->GetAdditiveAnimType() != AAT_None || Clip->GetSkeleton() != Mesh->GetSkeletalMeshAsset()->GetSkeleton() ||
		Clip->GetPlayLength() < .15f || !GhostBoneImpact::Enabled.GetValueOnGameThread()) return;
	Landing = Clip;
	LandedAt = GetWorld()->GetTimeSeconds();
	LoadTime = FMath::Min(.15f,StunLeft);
}

bool UGhostBoneImpactComponent::SampleLanding(FGhostGuardPose& Out)
{
	if (!Landing) return false;
	const auto* Owner = Cast<ACharacter>(GetOwner());
	const auto* Combat = Owner ? Owner->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	const float T = float(GetWorld()->GetTimeSeconds() - LandedAt) / LoadTime;
	if (T >= 1.f || T < 0.f || !Combat || !Combat->IsStunned() || !Combat->CurrentMove().IsNone() ||
		!Owner->GetCharacterMovement()->IsMovingOnGround())
	{
		Landing = nullptr;
		return false;
	}
	// Borrow only the first nine frames of compression. The animation proxy
	// ignores the falling root and solves both feet back to their input pose.
	const float Load = FMath::SmoothStep(0.f,.28f,T) * (1.f - FMath::SmoothStep(.34f,1.f,T));
	Out = {};
	Out.Clip = Landing;
	Out.ClipTime = .15f * T;
	Out.ClipWeight = .3f * Load;
	Out.Drop = 5.5f * Load;
	return true;
}

FTransform UGhostBoneImpactComponent::UnshakenHand(const USkeletalMeshComponent* Mesh, FName Bone)
{
	const auto* Post = Cast<UGhostBoneAnimInstance>(Mesh->GetPostProcessInstance());
	if (Post && !Mesh->GetDisablePostProcessBlueprint())
		if (const auto* Pose = Post->BeforeImpact.Find(Bone)) return *Pose * Mesh->GetComponentTransform();
	return Mesh->GetSocketTransform(Bone);
}

void UGhostBoneImpactComponent::PlayImpact(const FGhostHitContext& Contact,
	const FGhostBoneImpactSettings& Settings, bool bRecoil, const FGhostResolvedHit* Resolved)
{
	ResetImpact();
	if (!GhostBoneImpact::Enabled.GetValueOnGameThread() || !Mesh || Mesh->GetDisablePostProcessBlueprint()
		|| !Cast<UGhostBoneAnimInstance>(Mesh->GetPostProcessInstance())) return;
	Pulse = GhostBoneImpact::Chain(*Mesh, bRecoil ? Contact.SourceBone : Contact.HitBone, bRecoil);
	Pulse.Degrees = bRecoil ? FMath::Clamp(Settings.RecoilDegrees, 0.f, 6.f)
		: FMath::Clamp(Settings.VictimDegrees, 0.f, 20.f);
	if (Pulse.Degrees <= 0 || Settings.Duration <= 0) return;

	MoveID = Contact.MoveID;
	HitBone = bRecoil ? Pulse.Joints[0] : Contact.HitBone;
	// Resolve torque once at contact. A moving target must not redirect a pulse mid-rebound.
	const FVector Lever = Mesh->GetSocketLocation(Pulse.Joints[bRecoil ? 1 : 2])
		- Mesh->GetSocketLocation(Pulse.Joints[0]);
	const FVector Force = Contact.AttackDirection * .6 + Contact.SlashDirection * .85;
	const FVector Torque = FVector::CrossProduct(Lever.GetSafeNormal(), bRecoil ? -Force : Force);
	const FVector Axis = Torque.GetSafeNormal(.001, GetOwner()->GetActorRightVector());
	Pulse.Axis = Mesh->GetComponentQuat().UnrotateVector(Axis);
	Duration = FMath::Min(Settings.Duration, .4f);
	Rebound = FMath::Clamp(Settings.ReboundRatio, 0.f, .6f);
	if (Resolved && !bRecoil && !Resolved->bKilled && Resolved->Cue.Weapon != EGhostWeaponFeel::Gun)
	{
		// A second, broader response stays above the pelvis. Super armor keeps
		// its current montage, weapon sweep, root trajectory and movement state.
		const auto& Cue = Resolved->Cue;
		const bool bHeavy = Cue.bHeavy || Cue.bSlam || Cue.bCharged || Cue.bCounter || Resolved->bBrokePoise;
		const float Weight = FMath::Clamp(Cue.Strength, .5f, 1.4f) * (Cue.bRapid ? .65f : 1.f);
		const float Limit = Resolved->bArmored ? 5.f : 10.f;
		const FVector Away = Contact.AttackDirection.GetSafeNormal2D(UE_SMALL_NUMBER, -GetOwner()->GetActorForwardVector());
		Pulse.LeanAxis = Mesh->GetComponentQuat().UnrotateVector(FVector::CrossProduct(FVector::UpVector, Away));
		Pulse.LeanDegrees = FMath::Min(Limit, (bHeavy ? 7.f : 3.5f) * Weight);
		Pulse.Degrees = FMath::Min(Resolved->bArmored ? 8.f : 20.f, Pulse.Degrees * Weight);
		Duration = FMath::Max(Duration, FMath::Min(.35f, Cue.Stop + (bHeavy ? .125f : .085f)));
	}
	Started = GetWorld()->GetTimeSeconds();
}

bool UGhostBoneImpactComponent::Sample(FGhostBonePose& Pose)
{
	if (Duration <= 0) return false;
	Pose = Pulse;
	const float T = float((GetWorld()->GetTimeSeconds() - Started) / Duration);
	if (!GhostBoneImpact::Enabled.GetValueOnGameThread() || T >= 1.f || T < 0.f)
	{
		ResetImpact();
		Pose.Degrees = Pose.LeanDegrees = 0;
		return true;
	}
	// Full force on contact, one short counter-rotation, then settle exactly at zero.
	Pose.Degrees *= T < .62f ? FMath::Lerp(1.f, -Rebound, FMath::SmoothStep(.08f, .62f, T))
		: FMath::Lerp(-Rebound, 0.f, FMath::SmoothStep(.62f, 1.f, T));
	Pose.LeanDegrees *= 1.f - FMath::SmoothStep(.18f, 1.f, T);
	return true;
}

void UGhostBoneImpactComponent::LogSample(float AppliedDegrees) const
{
#if !UE_BUILD_SHIPPING
	static const bool bLog = FParse::Param(FCommandLine::Get(), TEXT("GhostBoneLog"));
	if (!bLog) return;
	const auto* Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	UE_LOG(LogGhost, Display, TEXT("GhostBone frame=%llu move=%s role=%s region=%s bone=%s angle=%.3f time=%.3f frozen=%d paused=%d"),
		GFrameCounter, *MoveID.ToString(), Pulse.Region == TEXT("Forearm_R") ? TEXT("recoil") : TEXT("victim"),
		*Pulse.Region.ToString(), *HitBone.ToString(), AppliedDegrees, GetWorld()->GetTimeSeconds() - Started,
		Combat && Combat->IsFrozen() ? 1 : 0, Mesh->bPauseAnims ? 1 : 0);
#endif
}
