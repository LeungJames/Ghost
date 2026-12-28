#include "Combat/GhostGuardComponent.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"

UGhostGuardComponent::UGhostGuardComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostGuardComponent::BeginPlay()
{
	Super::BeginPlay();
	Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	// The hero holds the stance with a button. The rival plays an authored guard move instead.
	bPlayer = GetOwner()->IsA<AGhostCharacter>();
}

void UGhostGuardComponent::Reset()
{
	Posture = 100.f;
	bBroken = false;
	PressuredAt = -10.;
	VulnerableUntil = -1.;
	Lower();
}

void UGhostGuardComponent::Expose(float Seconds)
{
	VulnerableUntil = GetWorld()->GetTimeSeconds()+Seconds;
}

bool UGhostGuardComponent::CanExecute() const
{
	// The hero's guard only staggers. Enemy executions never target the player.
	if (bPlayer) return false;
	return Combat && Combat->Health && !Combat->Health->IsDead() &&
		Combat->Health->Health < .15f * Combat->Health->MaxHealth &&
		GetWorld()->GetTimeSeconds() < VulnerableUntil;
}

bool UGhostGuardComponent::IsGuarding(float Fraction) const
{
	if (!Combat || bBroken || Combat->IsStunned() || Combat->Movement->IsFalling() ||
		UGhostExecutionComponent::Protected(GetOwner())) return false;
	if (bPlayer)
		// A held button is the whole stance. Contacts during hit stop are already resolved.
		return bHolding && !Combat->IsFrozen() && !Combat->Active;
	if (Combat->CurrentMove()!=GuardMove) return false;
	const auto& M = *Combat->Active;
	const float Frame = Combat->SampleTick == GFrameCounter ?
		FMath::Lerp(Combat->SampleStart,Combat->Frame,Fraction) : Combat->Frame;
	const float Seconds = (Frame-M.StartFrame)/(M.FPS()*M.Rate);
	return Seconds >= Start && Seconds < End;
}

bool UGhostGuardComponent::Faces(FVector Toward) const
{
	return GetOwner()->GetActorForwardVector().Dot(Toward.GetSafeNormal2D()) >= FMath::Cos(FMath::DegreesToRadians(HalfAngle))-UE_KINDA_SMALL_NUMBER;
}

void UGhostGuardComponent::Raise()
{
	if (bHolding || bBroken || !Combat || !Combat->Movement) return;
	if (Combat->IsStunned() || Combat->IsFrozen() || Combat->Active ||
		Combat->Movement->IsFalling() || UGhostExecutionComponent::Occupied(GetOwner())) return;
	bHolding = true;
	++StanceId;
	StanceSet = Combat->CurrentSet();
	auto* Mesh = GetOwner<ACharacter>() ? GetOwner<ACharacter>()->GetMesh() : nullptr;
	auto* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	if (const auto* Set = StanceSet.Get(); Anim && Set && Set->ParryPose)
	{
		// Hold the authored block frame. The parry window already reuses this pose on a clash.
		const float Time = Set->ParryFrame / Set->ParryPose->GetSamplingFrameRate().AsDecimal();
		Stance = Anim->PlaySlotAnimationAsDynamicMontage(Set->ParryPose,TEXT("DefaultSlot"),.06f,.12f,0.f,1,0.f,Time);
		if (Stance) Anim->Montage_SetPlayRate(Stance,0.f);
	}
	if (Stance)
	{
		// A blade already in hand from a linked combo stays out on release.
		bDrewBlade = !Combat->bDrawn;
		Combat->SetDrawn(true);
	}
}

void UGhostGuardComponent::Lower()
{
	if (!bHolding) return;
	bHolding = false;
	if (Stance)
	{
		if (auto* Character = GetOwner<ACharacter>(); Character && Character->GetMesh())
			if (auto* Anim = Character->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(.1f,Stance);
		Stance = nullptr;
	}
	StanceSet = nullptr;
	if (Combat)
	{
		if (bPlayer && Combat->IsGuardHeld()) Combat->ReleaseGuard();
		// Mirror the raise: only the stance that unsheathed the blade puts it back.
		if (bDrewBlade) Combat->SetDrawn(false);
		bDrewBlade = false;
	}
}

void UGhostGuardComponent::Press()
{
	Raise();
}

void UGhostGuardComponent::Release()
{
	Lower();
}

void UGhostGuardComponent::Absorb(float Amount,bool bLeft)
{
	PressuredAt = GetWorld()->GetTimeSeconds();
	Posture = FMath::Max(0.f,Posture-Amount);
	if (Posture > 0.f)
	{
		OnBlocked.Broadcast(bLeft);
		return;
	}
	bBroken = true;
	VulnerableUntil = GetWorld()->GetTimeSeconds()+BreakSeconds;
	Lower();
	Combat->InterruptMove();
	Combat->Movement->StopMovementImmediately();
	Combat->StunRemaining = BreakSeconds;
	// A broken guard only staggers the hero. Only enemies enter a break reaction and execution.
	if (!bPlayer && !BreakMove.IsNone()) Combat->TryStartMove(BreakMove);
	OnBroken.Broadcast();
}

void UGhostGuardComponent::Present(FGhostGuardResult& Result, const FGhostHitWindow& Hit, FVector Toward)
{
	Result.PushDirection = -Toward.GetSafeNormal2D();
	const auto* Profile = Feedback ? Feedback.Get() : GetDefault<UGhostGuardFeedbackProfile>();
	Profile->Configure(Result,Hit,Combat->CurrentSet());
	OnGuardImpact.Broadcast(Result);
}

void UGhostGuardComponent::Parry(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, bool bLeft, bool bShatter)
{
	FGhostGuardResult Result;
	Result.Contact = Contact;
	Result.Outcome = EGhostGuardOutcome::Parry;
	Result.bLeft = bLeft;
	Result.bShatter = bShatter;
	Result.PostureBefore = Result.PostureAfter = Posture;
	Present(Result, Hit, Contact.Attacker->GetActorLocation()-GetOwner()->GetActorLocation());
}

bool UGhostGuardComponent::Block(const FGhostHitContext& Contact,const FGhostHitWindow& Hit,float Fraction, FGhostGuardResult* Out)
{
	if (!IsGuarding(Fraction) || !Contact.Attacker) return false;
	using H = EGhostHitShape;
	using W = EGhostWeaponFeel;
	const bool bShot = Hit.Shape == H::Shot;
	const bool bBolt = Hit.Shape == H::Spell && Hit.Spell == EGhostSpell::Bolt;
	// Red attacks must be dodged. Neither stance nor sword may absorb them.
	if (Hit.Threat == EGhostThreatType::Red) return false;
	if (Hit.Shape == H::Impact || (Hit.Shape == H::Spell && !bBolt)) return false;
	// A returning blade approaches from its anchor, not the caster's position.
	const FVector Toward = Hit.Shape == H::OrbitBlade ? -Contact.SlashDirection :
		bBolt || bShot || Hit.Shape == H::Wave ? -Contact.AttackDirection :
		Contact.Attacker->GetActorLocation()-GetOwner()->GetActorLocation();
	if (!Faces(Toward)) return false;
	const auto Cue = Hit.Presentation ? Hit.Presentation->Cue : FGhostPresentationCue();
	const bool bHeavy = Cue.bHeavy || Cue.bLaunch || Cue.bCharged || Cue.bCounter || Hit.Shape == H::Wave;
	float Cost = bHeavy ? (Hit.Ignition ? 37.5f+7.5f*Hit.Ignition : 38.f) : 15.f;
	if (bShot || bBolt)
	{
		Cost = bShot ? 3.f : 5.f;
		// Chip damage may kill, but never confirms the incoming attack or launches the guard.
		FGhostHitWindow Chip = Hit;
		Chip.Damage *= bShot ? .2f : .3f;
		Chip.bLowStagger = true;
		Chip.HitStop = 0.f;
		const uint32 Serial = Combat->ResetSerial;
		Combat->ResolveDamage(Contact.Attacker,Chip,&Contact);
		if (Serial != Combat->ResetSerial || Combat->Health->IsDead())
		{
			if (Out) Out->Outcome = EGhostGuardOutcome::Lethal;
			return true;
		}
	}
	else if (Cue.Weapon == W::Fist) Cost = Cue.bCharged ? 75.f : bHeavy ? 38.f : 12.f;
	else if (Cue.Weapon == W::Axe) Cost = Cue.bCharged ? 100.f : bHeavy ? 48.f : 24.f;
	const bool bLeft = (Contact.ImpactPoint-GetOwner()->GetActorLocation()).Dot(GetOwner()->GetActorRightVector()) < 0.;
	const float Before = Posture;
	Absorb(Cost,bLeft);
	if (bPlayer)
	{
		FGhostGuardResult Result;
		Result.Contact = Contact;
		Result.Outcome = bBroken ? EGhostGuardOutcome::Break : EGhostGuardOutcome::Block;
		Result.bLeft = bLeft;
		Result.PostureBefore = Before;
		Result.PostureAfter = Posture;
		Present(Result,Hit,Toward);
		if (Out) *Out = Result;
	}
	return true;
}

void UGhostGuardComponent::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (!Combat) return;
	// A swap, a stun or an interrupted action cannot keep the raised pose.
	if (bHolding && (Combat->IsStunned() || Combat->IsFrozen() || Combat->Active ||
		Combat->Movement->IsFalling() || StanceSet.Get() != Combat->CurrentSet())) Lower();
	if (Posture>=100.f || Combat->IsStunned() || Combat->IsFrozen() || Combat->Movement->IsFalling() ||
		UGhostExecutionComponent::Occupied(GetOwner())) return;
	if (bBroken)
	{
		if (GetWorld()->GetTimeSeconds() >= VulnerableUntil && !Combat->IsBusy()) Reset();
	}
	else
	{
		const double Time = GetWorld()->GetTimeSeconds()-PressuredAt-RecoveryDelay;
		if (Time>0.) Posture = FMath::Min(100.f,Posture+RecoveryPerSecond*FMath::Min(Delta,float(Time)));
	}
}
