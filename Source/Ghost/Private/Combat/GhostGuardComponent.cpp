#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostExecutionComponent.h"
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
}

void UGhostGuardComponent::Reset()
{
	Posture = 100.f;
	bBroken = false;
	PressuredAt = -10.;
	VulnerableUntil = -1.;
}

void UGhostGuardComponent::Expose(float Seconds)
{
	VulnerableUntil = GetWorld()->GetTimeSeconds()+Seconds;
}

bool UGhostGuardComponent::CanExecute() const
{
	return Combat && Combat->Health && !Combat->Health->IsDead() &&
		Combat->Health->Health < .15f * Combat->Health->MaxHealth &&
		GetWorld()->GetTimeSeconds() < VulnerableUntil;
}

bool UGhostGuardComponent::IsGuarding(float Fraction) const
{
	if (!Combat || bBroken || Combat->CurrentMove()!=GuardMove || Combat->IsStunned() ||
		Combat->Movement->IsFalling() || UGhostExecutionComponent::Protected(GetOwner())) return false;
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
	Expose(BreakSeconds);
	Combat->InterruptMove();
	Combat->Movement->StopMovementImmediately();
	Combat->StunRemaining = BreakSeconds;
	Combat->TryStartMove(BreakMove);
	OnBroken.Broadcast();
}

bool UGhostGuardComponent::CatchChain(ACharacter& Attacker)
{
	if (!IsGuarding()) return false;
	const FVector To = Attacker.GetActorLocation()-GetOwner()->GetActorLocation();
	if (!Faces(To)) return false;
	Absorb(40.f,To.Dot(GetOwner()->GetActorRightVector())<0.);
	return true;
}

bool UGhostGuardComponent::Block(const FGhostHitContext& Contact,const FGhostHitWindow& Hit,float Fraction)
{
	if (!IsGuarding(Fraction) || !Contact.Attacker) return false;
	using H = EGhostHitShape;
	using W = EGhostWeaponFeel;
	const bool bShot = Hit.Shape == H::Shot;
	const bool bBolt = Hit.Shape == H::Spell && Hit.Spell == EGhostSpell::Bolt;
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
		if (Serial != Combat->ResetSerial || Combat->Health->IsDead()) return true;
	}
	else if (Cue.Weapon == W::Fist) Cost = Cue.bCharged ? 75.f : bHeavy ? 38.f : 12.f;
	else if (Cue.Weapon == W::Axe) Cost = Cue.bCharged ? 100.f : bHeavy ? 48.f : 24.f;
	Absorb(Cost,(Contact.ImpactPoint-GetOwner()->GetActorLocation()).Dot(GetOwner()->GetActorRightVector()) < 0.);
	return true;
}

void UGhostGuardComponent::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (Posture>=100.f || !Combat || Combat->IsStunned() || Combat->IsFrozen() || Combat->Movement->IsFalling() ||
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
