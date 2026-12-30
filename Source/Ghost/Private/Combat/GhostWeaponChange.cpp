#include "Combat/GhostCombatComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace GhostWeaponChange
{
	using C = EGhostCommand;
	using E = EGhostAction;
	using T = EGhostTechnique;

	const FGhostMoveDefinition* NextLight(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move)
	{
		for (const auto& B : Move.Branches)
			if (B.Command == C::Light && B.Technique == T::Normal && !B.bRequireHit)
				return Set.Find(B.Next);
		return nullptr;
	}

	bool CanLeave(const FGhostMoveDefinition& Move, float Frame)
	{
		if (Move.Action == E::Charge || Move.Action == E::DiveStart || Move.Action == E::DiveLoop)
			return false;
		if (Move.bUninterruptible || Move.Action == E::Reaction) return Frame >= Move.EndFrame;
		if (Move.Hits.IsEmpty()) return Frame >= (Move.LinkFrom >= 0 ? Move.LinkFrom : Move.EndFrame);
		for (const auto& H : Move.Hits)
			if (Frame < H.End + 1.f) return false;
		return true;
	}
}

void UGhostCombatComponent::CancelWeaponChange()
{
	Pending.OnSwap = {};
	if (Change.bRaisingAxe && Movement && Movement->IsFalling())
	{
		Movement->Velocity.Z = Change.BeforeRaiseSpeed;
		Movement->GravityScale = Change.BeforeRaiseGravity;
	}
	if (auto* Preview = Change.Preview.Get())
		if (auto* Anim = Character->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(.05f, Preview);
	Change = {};
}

void UGhostCombatComponent::CycleWeapon(int32 Direction)
{
	if (!Equipment || !Movement || !Direction || Equipment->SlotCount() < 2 || IsStunned() ||
		UGhostExecutionComponent::Occupied(Character)) return;
	if (bGuardDown && GuardInputFrame == GFrameCounter && !CanCounter()) return;
	if (bGuardDown) LeaveStanceForAction();
	auto* Original = Change.Requested() ? Change.From.Get() : SelectedSet();
	const bool bPreview = Change.Preview.IsValid();
	const float Elapsed = Change.Age;
	const auto Button = Pending.OnSwap;
	CancelWeaponChange();
	if (IsCounterShifting()) ReleaseShiftPose();
	Equipment->Cycle(Direction);
	auto* Set = SelectedSet();
	// While a launched opponent is in reach the wheel alone selects the
	// takeoff pose. Only an explicit follow-up should spend a swap attack.
	if (CanDelayRise() && Pending.Input == EGhostCommand::None && !bShootDown &&
		CastChecked<AGhostCharacter>(Character)->GetRawMoveMagnitude() <= .25f)
	{
		if (!DelayedRise.GripFrom.IsValid()) DelayedRise.GripFrom = Original;
		if (DelayedRise.GripFrom.Get() == Set) DelayedRise.GripFrom.Reset();
		if (!Active && !Brace) Equipment->Present(Set);
		return;
	}
	if (CanCounter() || !Set || Set == Original || (Movement->IsFalling() ? Set->AirSwap : Set->GroundSwap).IsNone())
	{
		if (bPreview && Active) FinishMove(false);
		if (!Active && !Brace) Equipment->Present(Set);
		return;
	}
	Change.From = Original;
	// Rolling past a grip keeps one edge for the final choice. Rolling
	// back to the original grip above discards it and leaves the shot alone.
	Pending.OnSwap = Button;
	Change.Age = Elapsed;
	Change.bAir = Movement->IsFalling();
	TraceInput(TEXT("wheel"),Pending.Input);
	// While rolling, only the wheel and the first poses may change. In particular,
	// don't equip intermediate spell sets or invalidate a planted field.
	if (!Active || bPreview) AdvanceWeaponChange();
}

bool UGhostCombatComponent::CanReplaceShot(const UGhostMoveSetDataAsset& Set, EGhostCommand Button, bool bAir) const
{
	using namespace GhostWeaponChange;
	if (Pending.Input != C::Shoot || Pending.bAutomatic || bShootDown || !Pending.ShotGrip.IsValid() ||
		Pending.ShotGrip.Get() == &Set || (Change.Requested() && Change.From != Pending.ShotGrip)) return false;
	FName ID;
	if (Button == C::Light) ID = bAir ? Set.AirLight : Set.GroundLight;
	else if (Button == C::Heavy) ID = bAir ? Set.AirHeavy : !Set.WaveCharge.IsNone() ? Set.WaveCharge : Set.GroundHeavy;
	else if (!bAir && Button == C::Launch) ID = Set.Launcher;
	else return false;
	const auto* Move = Set.Find(ID);
	return Move && Move->bAir == bAir && Move->Animation && Move->Rate > 0.f && Move->FPS() > 0.f;
}

bool UGhostCombatComponent::AdvanceWeaponChange()
{
	using namespace GhostWeaponChange;
	if (RiseCorrectionLeft > 0.f || IsFrozen() || IsStunned() || (Chain && Chain->Pulling()) || (Approach && Approach->Running())) return false;
	if (Active && !CanLeave(*Active, Frame)) return false;
	auto* Set = SelectedSet();
	const bool bAir = Movement->IsFalling();
	const auto* Entry = Set ? Set->Find(bAir ? Set->AirSwap : Set->GroundSwap) : nullptr;
	if (!Entry || !Entry->Animation || Entry->Hits.IsEmpty())
	{
		CancelWeaponChange();
		if (!Active) Equipment->Present(Set);
		return false;
	}
	const bool bAxe = Entry->AxeSlam == EGhostAxeSlam::Light;
	if (bAxe && !Change.bRaisingAxe)
	{
		Change.bRaisingAxe = true;
		// A low, fast descent could land between the wheel and the heavy
		// button. Reserve only the shared lift; the dive owns the impact.
		Change.BeforeRaiseSpeed = Movement->Velocity.Z;
		Change.BeforeRaiseGravity = Movement->GravityScale;
		Movement->Velocity.Z = 0.;
		Movement->GravityScale = 0.f;
	}
	const bool bReplaceShot = CanReplaceShot(*Set, Pending.OnSwap.Input, bAir);
	const bool bHeavy = bAxe && (bReplaceShot ? Pending.OnSwap.Input : Pending.Input) == C::Heavy && !Pending.bAutomatic;
	// The final wheel tick can replace the windup until its first contact.
	// Never restart the overall timeout: scrolling back and forth in midair
	// must not grant an unlimited extension of the preceding hover.
	if (Change.Age < .16f && Change.bAir == bAir)
	{
		if (auto* Anim = Character->GetMesh()->GetAnimInstance())
		{
			if (!Change.Preview.IsValid())
				Change.Preview = Anim->PlaySlotAnimationAsDynamicMontage(Entry->Animation, TEXT("DefaultSlot"),
					Entry->BlendIn, Entry->BlendOut, Entry->Rate, 1, 0.f, Entry->StartFrame / Entry->FPS());
			if (auto* Preview = Change.Preview.Get(); Preview && Anim->Montage_IsActive(Preview))
			{
				const float Key = Anim->Montage_GetPosition(Preview) * Entry->FPS();
				const float LockAt = bAxe ? FMath::Min(float(Entry->Hits[0].Start),
					Entry->StartFrame + (bHeavy ? .05f : .085f) * Entry->FPS() * Entry->Rate) : float(Entry->Hits[0].Start);
				if (Key < LockAt) return true;
			}
		}
	}

	// Commit just one action. The preview runs on the same montage clock as the
	// hit test, so a single wheel tick doesn't pay an extra input timeout.
	if (bHeavy || Change.bAir != bAir) Change.Preview.Reset();
	const FName ID = bHeavy ? Set->AirHeavy : Entry->ID;
	TraceInput(TEXT("swap-commit"),bReplaceShot ? Pending.OnSwap.Input : Pending.Input,Pending.bAutomatic,ID);
	if (bReplaceShot)
	{
		const auto Button = Pending.OnSwap;
#if !UE_BUILD_SHIPPING
		if (FParse::Param(FCommandLine::Get(), TEXT("GhostInputLog")))
			UE_LOG(LogTemp, Display, TEXT("GHOST_SWAP_SHOT frame=%llu from=%s to=%s button=%s entry=%s"),
				GFrameCounter, *Pending.ShotGrip->GetName(), *Set->GetName(),
				*UEnum::GetValueAsString(Button.Input), *ID.ToString());
#endif
		Pending = {Button.Input, Entry->BufferSeconds, Button.Press, Button.Direction};
	}
	else Pending.OnSwap = {};
	if (bHeavy) Pending = {};
	else if (Pending.Input != C::None)
	{
		Pending.Remaining = FMath::Max(Pending.Remaining, Entry->BufferSeconds);
		Pending.bBreakLink = !Pending.bAutomatic && (Pending.Input == C::Light || Pending.Input == C::Heavy ||
			Pending.Input == C::Launch) && CanBreakLink() && !bCarriedBreak;
	}
	if (const auto* Hero = Cast<AGhostCharacter>(Character))
		AttackDirection = Hero->GetCombatDirection();
	const bool bSampleNow = Change.Preview.IsValid();
	if (StartMove(Set, ID, false, true, nullptr, true))
	{
		if (bSampleNow && Active) TickMove(0.f);
		return true;
	}
	CancelWeaponChange();
	return false;
}

FName UGhostCombatComponent::ResolveSwapRoute(const UGhostMoveSetDataAsset& Set, bool bAir) const
{
	using namespace GhostWeaponChange;
	if (Active && ActiveSet && Active->bAir == bAir)
	{
		const auto* Source = bSwapStrike ? ActiveSet->Find(SwapRoute) : Active;
		if (Source && Source->GroundBeat)
			if (const auto* Other = Set.LightAt(Source->GroundBeat)) return Other->ID;
		// The airborne and caster chains do not have GroundBeat. Walk the
		// matching light links in parallel, including a possible loop to beat one.
		const auto* A = ActiveSet->Find(bAir ? ActiveSet->AirLight : ActiveSet->GroundLight);
		const auto* B = Set.Find(bAir ? Set.AirLight : Set.GroundLight);
		for (int32 N = 0; Source && A && B && N < ActiveSet->Moves.Num(); ++N)
		{
			if (A->ID == Source->ID) return B->ID;
			A = NextLight(*ActiveSet, *A);
			B = NextLight(Set, *B);
		}
	}
	if (!bAir && ResumeLight && (!Active || Active->Action == E::Dodge) && GetWorld()->GetTimeSeconds() <= ResumeUntil)
		if (const auto* Last = Set.LightAt(ResumeLight == 1 ? 6 : ResumeLight - 1)) return Last->ID;
	return NAME_None;
}

void UGhostCombatComponent::AddSwapBranches(const UGhostMoveSetDataAsset& Set)
{
	using namespace GhostWeaponChange;
	// Put the destination's exits on the transient copy only. Never give
	// the extra attack a ground ordinal or borrow a hit-confirmed skill.
	const auto* Route = Set.Find(SwapRoute);
	if (Route)
		for (const auto& B : Route->Branches)
		{
			if (B.bRequireHit || (B.Command != C::Light && B.Command != C::Heavy) ||
				(B.Technique != T::Normal && B.Technique != T::Pause)) continue;
			auto& Exit = Playing.Branches.Add_GetRef(B);
			Exit.Start = Playing.LinkFrom;
			Exit.End = Playing.EndFrame;
			if (B.Technique == T::Pause) Exit.Start += (Exit.End - Exit.Start + 1) / 2;
		}
	auto Fallback = [&](C Button, FName ID)
	{
		if (ID.IsNone() || Playing.Branches.ContainsByPredicate([Button](const FGhostBranch& B)
			{ return B.Command == Button && B.Technique == T::Normal; })) return;
		auto& Exit = Playing.Branches.AddDefaulted_GetRef();
		Exit.Command = Button;
		Exit.Next = ID;
		Exit.Start = Playing.LinkFrom;
		Exit.End = Playing.EndFrame;
	};
	const auto* Resume = !Playing.bAir && ResumeLight && GetWorld()->GetTimeSeconds() <= ResumeUntil ?
		Set.LightAt(ResumeLight) : nullptr;
	Fallback(C::Light, Playing.bAir ? Set.AirLight : Resume ? Resume->ID : Set.GroundLight);
	Fallback(C::Heavy, Playing.bAir ? Set.AirHeavy : !Set.WaveCharge.IsNone() ? Set.WaveCharge : Set.GroundHeavy);
	Fallback(C::Shoot, Playing.bAir ? Set.AirFire : Set.GroundFire);
}
