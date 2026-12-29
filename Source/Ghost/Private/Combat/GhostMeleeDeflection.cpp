#include "Combat/GhostCombatComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "GameFramework/Character.h"

namespace GhostPunch
{
	constexpr float RecoilSeconds = .22f;
}

void UGhostCombatComponent::DeflectPunch(FVector Away)
{
	if (!bMeleeSwing || !Active || !Montage || PunchRecoilLeft > 0.f) return;
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Anim || !Anim->Montage_IsActive(Montage)) return;

	// Keep armor and the already consumed contact on this exact swing. Pausing
	// only the montage leaves the arm's post-process free to move after hit stop.
	Anim->Montage_Pause(Montage);
	PunchRecoilLeft = GhostPunch::RecoilSeconds;
	BeginRecoil(Away, 25.f, .15f);
}

bool UGhostCombatComponent::TickDeflectedPunch(float Delta)
{
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Anim || !Montage || !Anim->Montage_IsActive(Montage))
	{
		PunchRecoilLeft = 0.f;
		return false;
	}

	if (bMeleeSwing && Active)
	{
		if (Delta <= 0.f) return true;
		if (PunchRecoilLeft == GhostPunch::RecoilSeconds && BoneImpact)
		{
			// Lift the striking arm away from the guard, then let the shoulder
			// settle before the next windup. This is a pose impulse only.
			FGhostHitContext Arm;
			Arm.MoveID = Active->ID;
			Arm.HitBone = Active->Hits[0].Bone;
			Arm.AttackDirection = -Character->GetActorForwardVector();
			const double Side = Arm.HitBone == TEXT("hand_l") ? -1. : 1.;
			Arm.SlashDirection = FVector::UpVector * .8 + Character->GetActorRightVector() * (.6 * Side);
			FGhostBoneImpactSettings Pulse;
			Pulse.VictimDegrees = 19.f;
			Pulse.Duration = GhostPunch::RecoilSeconds;
			Pulse.ReboundRatio = .18f;
			BoneImpact->PlayImpact(Arm, Pulse, false);
		}
		PunchRecoilLeft -= Delta;
		if (PunchRecoilLeft > UE_SMALL_NUMBER) return true;
	}

	// FinishMoveTick will reconsider the link from the actual end of the
	// window, with fresh range, facing, visibility and encounter bookings.
	PunchRecoilLeft = 0.f;
	Anim->Montage_Resume(Montage);
	return false;
}
