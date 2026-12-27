#include "Animation/GhostBossAnimInstance.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostBossCharacter.h"
#include "Combat/GhostCombatComponent.h"

void UGhostBossAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const auto* Boss = Cast<AGhostBossCharacter>(TryGetPawnOwner());
	if (!Boss || !Boss->Combat || !Boss->Combat->MoveSet) return;

	const FVector Velocity = Boss->GetVelocity();
	const float Speed = float(Velocity.Size2D());
	if (Boss->Combat->IsBusy() || Speed < 10.f)
	{
		if (Gait && Montage_IsPlaying(Gait)) Montage_Stop(.12f, Gait);
		Gait = nullptr;
		Clip = nullptr;
		return;
	}

	const FVector Local = Boss->GetActorQuat().UnrotateVector(Velocity);
	const int32 Sector = (FMath::RoundToInt(Local.Rotation().Yaw / 45.f) + 8) % 8;
	const bool bRun = Speed > 285.f && (Sector == 0 || Sector == 1 || Sector == 7);
	const auto& Loops = bRun ? Boss->Combat->MoveSet->Run : Boss->Combat->MoveSet->Walk;
	if (!Loops.IsValidIndex(Sector) || !Loops[Sector]) return;
	const float Rate = FMath::Clamp(Speed / (bRun ? 475.f : 185.f), .6f, 1.5f);
	if (Clip == Loops[Sector] && Gait && Montage_IsPlaying(Gait))
	{
		Montage_SetPlayRate(Gait, Rate);
		return;
	}
	Clip = Loops[Sector];
	Gait = PlaySlotAnimationAsDynamicMontage(Clip, TEXT("DefaultSlot"), .15f, .12f, Rate);
	if (Gait)
	{
		const FName Section = Gait->GetSectionName(0);
		Montage_SetNextSection(Section, Section, Gait);
	}
}
