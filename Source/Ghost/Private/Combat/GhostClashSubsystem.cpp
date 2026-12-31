#include "Combat/GhostClashSubsystem.h"
#include "Training/GhostCombatRecorder.h"
#include "Combat/GhostThreat.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Feedback/GhostCombatTime.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace GhostClash
{
	static bool IsMelee(const FGhostHitWindow& Hit)
	{
		return Hit.Shape == EGhostHitShape::Blade || Hit.Shape == EGhostHitShape::Fist || Hit.Shape == EGhostHitShape::OrbitBlade;
	}

	// Swinging hands can extend through the attacker mid-juggle. Anchor the
	// spark to the nearest part of the victim's body at the contact height.
	static FName AirContact(const USkeletalMeshComponent& Mesh, FVector Point, FVector& Bone)
	{
		static const FName Body[] = {TEXT("head"), TEXT("spine_04"), TEXT("spine_02"),
			TEXT("pelvis"), TEXT("thigh_l"), TEXT("thigh_r"), TEXT("calf_l"), TEXT("calf_r")};
		FName Closest;
		double Nearest = UE_DOUBLE_BIG_NUMBER;
		for (FName Joint : Body)
		{
			if (Mesh.GetBoneIndex(Joint) == INDEX_NONE) continue;
			const FVector At = Mesh.GetSocketLocation(Joint);
			const double Error = FVector::DistSquared(At, Point);
			if (Error >= Nearest) continue;
			Nearest = Error;
			Closest = Joint;
			Bone = At;
		}
		return Closest;
	}
}

TStatId UGhostClashSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGhostClashSubsystem, STATGROUP_Tickables);
}

void UGhostClashSubsystem::Sample(UGhostCombatComponent& Attacker, float From)
{
	const int32 Index = Moves.Add({&Attacker, Attacker.Montage.Get(), From});
	Attacker.Trace->Sample(*Attacker.ActiveSet, *Attacker.Active, From, Attacker.Frame, Attacker.Target.Get(),
		[&](const FGhostHitContext& Hit, float Time, FVector Point)
		{
			// A blade has many sample points. Its tip can reach the target before its base.
			for (int32 I = Contacts.Num() - 1; I >= 0 && Contacts[I].Move == Index; --I)
			{
				auto& Previous = Contacts[I];
				if (Previous.Contact.HitIndex != Hit.HitIndex || Previous.Contact.Victim != Hit.Victim) continue;
				if (Time < Previous.Time)
				{
					Previous.Contact = Hit;
					Previous.Time = Time;
					Previous.Point = Point;
				}
				return;
			}
			auto* Victim = Hit.Victim->FindComponentByClass<UGhostCombatComponent>();
			if (!Victim || Hit.Victim->IsA<AGhostCharacter>() == Attacker.Character->IsA<AGhostCharacter>()) return;
			Contacts.Add({Index, Victim, Victim->ResetSerial, Hit, Point, Time});
		});
}

void UGhostClashSubsystem::QueueBlade(UGhostOrbitBladeComponent& Blade, const FGhostHitContext& Hit, uint32 Serial, float Time)
{
	auto* Victim = Hit.Victim->FindComponentByClass<UGhostCombatComponent>();
	if (!Victim) return;
	for (auto& Event : Contacts)
		if (Event.Blade.Get() == &Blade && Event.CastSerial == Serial && Event.Victim.Get() == Victim)
		{
			if (Time < Event.Time) { Event.Time = Time; Event.Contact = Hit; }
			return;
		}
	Contacts.Add({INDEX_NONE,Victim,Victim->ResetSerial,Hit,Hit.ImpactPoint,Time,nullptr,Serial,&Blade});
}

void UGhostClashSubsystem::QueueBolt(AGhostCombatProjectile& Projectile, UGhostCombatComponent& Victim,
	FVector Point, float Time)
{
	FGhostHitContext Hit;
	Hit.Attacker = Projectile.GetOwner();
	Hit.Victim = Victim.Character;
	Hit.HitIndex = Projectile.Window;
	Contacts.Add({INDEX_NONE, &Victim, Victim.ResetSerial, Hit, Point, Time, &Projectile, Projectile.Serial});
}

UGhostCombatComponent* UGhostClashSubsystem::LiveMove(int32 Index) const
{
	const FMove& Move = Moves[Index];
	auto* Source = Move.Source.Get();
	// Every start creates a new dynamic montage, including a restart of the same ID.
	return Source && Source->Active && Move.Montage.IsValid() && Source->Montage.Get() == Move.Montage.Get()
		? Source : nullptr;
}

bool UGhostClashSubsystem::CanParry(const FCandidate& Event) const
{
	auto* Hero = Event.Victim.Get();
	auto* Enemy = LiveMove(Event.Move);
	if (!Hero || !Enemy || !Hero->Character->IsPlayerControlled() ||
		Hero->IsStunned() || Enemy->IsStunned() || Enemy->IsFrozen()) return false;
	const auto& Incoming = Enemy->Active->Hits[Event.Contact.HitIndex];
	if (!FGhostThreat::CanClash(Incoming)) return false;
	const FVector Toward = (Enemy->Character->GetActorLocation() - Hero->Character->GetActorLocation()).GetSafeNormal2D();
	return Hero->CanInstantGuard(Event.Time, Hero->Character->GetActorForwardVector().Dot(Toward));
}

void UGhostClashSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (Moves.IsEmpty() && Contacts.IsEmpty()) return;
	// Keep each original sweep time. A strike can only interrupt a later contact
	// if it actually landed and invalidated the attacker's live montage.
	Contacts.Sort([](const FCandidate& A, const FCandidate& B)
	{
		if (A.Time != B.Time) return A.Time < B.Time;
		if (A.Contact.Attacker != B.Contact.Attacker)
			return A.Contact.Attacker->GetFName().LexicalLess(B.Contact.Attacker->GetFName());
		if (A.CastSerial != B.CastSerial) return A.CastSerial < B.CastSerial;
		return A.Contact.HitIndex < B.Contact.HitIndex;
	});
	for (auto& Event : Contacts)
	{
		auto* Victim = Event.Victim.Get();
		if (Event.Move == INDEX_NONE)
		{
			if (auto* Blade = Event.Blade.Get())
			{
				if (Victim && Victim->ResetSerial == Event.ResetSerial && !UGhostExecutionComponent::Protected(Victim->Character))
					Blade->ResolveDetached(Event.Contact,Event.CastSerial);
				continue;
			}
			auto* Bolt = Event.Bolt.Get();
			if (!Bolt || !Bolt->bImpactPending || Bolt->Serial != Event.CastSerial) continue;
			if (!Victim || Victim->ResetSerial != Event.ResetSerial || !IsValid(Victim->Character) ||
				!Bolt->Caster.IsValid() || !IsValid(Bolt->GetOwner()) || UGhostExecutionComponent::Protected(Victim->Character))
				Bolt->Destroy();
			else
				Bolt->ResolveImpact(Victim->Character, Event.Point, Event.Time);
			continue;
		}
		auto* Source = LiveMove(Event.Move);
		const int32 HitIndex = Event.Contact.HitIndex;
		if (!Source || !Victim || UGhostExecutionComponent::Protected(Victim->Character) || Victim->ResetSerial != Event.ResetSerial ||
			Source->Trace->HasResolved(HitIndex, Victim->Character)) continue;
		const FGhostHitWindow Hit = Source->Active->Hits[HitIndex];
		// Project the first confirmed capsule contact once, not every blade sample.
		if (GhostClash::IsMelee(Hit))
		{
			FVector Bone;
			auto* Mesh = Victim->Character->GetMesh();
			const bool bJuggle = Source->Active->Action == EGhostAction::AirStrike && Source->Character->IsA<AGhostCharacter>() &&
				Victim->Movement->IsFalling() && !Victim->ResistsControl();
			Event.Contact.HitBone = bJuggle ? GhostClash::AirContact(*Mesh, Event.Point, Bone) : NAME_None;
			if (Event.Contact.HitBone.IsNone())
				Event.Contact.HitBone = Mesh->FindClosestBone(Event.Point, &Bone);
			if (!Event.Contact.HitBone.IsNone())
				Event.Contact.ImpactPoint = Bone + (Event.Point - Bone).GetClampedToMaxSize(9.);
		}
		if (auto* Party = Victim->Character->FindComponentByClass<UGhostPartyComponent>();
			Party && Party->TryAssist(*Source, Event.Contact, false, Event.Time)) continue;
		// A recovery boundary can fall between two sweeps on a long frame.
		if (Victim->bGuardDown && Victim->Active && Victim->SampleTick == GFrameCounter)
			Victim->TryRaiseGuard(FMath::Lerp(Victim->SampleStart, Victim->Frame, Event.Time));
		if (CanParry(Event))
		{
			UGhostCombatRecorder::Resolve(*Source,Source->AttackSerial,HitIndex,Event.Time,EGhostRead::Meet);
			Victim->PerfectClash(*Source, Event.Contact, Event.Point);
			continue;
		}
		const uint32 Attack = Source->AttackSerial;
		FGhostGuardResult Guard;
		const bool bApplied = Source->ApplyHit(Event.Contact, Hit, 0, true, false, Event.Time, &Guard);
		if ((Source->bMeleeSwing || Source->bRivalSwing) && Source->AttackSerial == Attack)
		{
			if (Guard.Outcome != EGhostGuardOutcome::None) Source->MeleeOutcome = EGhostMeleeOutcome::Block;
			else if (bApplied) Source->MeleeOutcome = EGhostMeleeOutcome::Hit;
		}
		if (Victim->ResetSerial == Event.ResetSerial)
			UGhostCombatRecorder::Contact(*Source,Attack,HitIndex,Event.Time,bApplied,Guard);
		if (bApplied && LiveMove(Event.Move))
		{
			Source->Trace->MarkResolved(HitIndex, Victim->Character);
			if (Hit.Shape == EGhostHitShape::OrbitBlade)
				if (auto* Blades = Source->Character->FindComponentByClass<UGhostOrbitBladeComponent>())
					Blades->Confirm(Event.Contact, Hit);
		}
	}
	for (int32 Index = 0; Index < Moves.Num(); ++Index)
		if (auto* Source = LiveMove(Index)) Source->FinishMoveTick(Moves[Index].From);
	Contacts.Reset();
	Moves.Reset();
}

void UGhostCombatComponent::ClearCounter()
{
	bShiftOpening = false;
	CounterRemaining = 0.f;
	CounterTarget.Reset();
	bCounterLeft = false;
}

void UGhostCombatComponent::PerfectClash(UGhostCombatComponent& Enemy, const FGhostHitContext& Contact,
	FVector Point)
{
	ResetDirection();
	const FGhostHitWindow Incoming = Enemy.Active->Hits[Contact.HitIndex];
	const bool bBlue = Incoming.Threat == EGhostThreatType::Blue;
	const auto Settings = CurrentSet()->PerfectClash;
	GuardPressedAt = -1.;
	Enemy.Trace->MarkResolved(Contact.HitIndex, Character);
	bool bGuardBroken = false;
	if (Incoming.IsFlurryCut())
	{
		// Spend this edge, not the held stance. Only a real posture break
		// upgrades an intermediate contact into a full counter opportunity.
		auto* Stance = Enemy.Character->FindComponentByClass<UGhostGuardComponent>();
		const FVector Away = Enemy.Character->GetActorLocation()-Character->GetActorLocation();
		bGuardBroken = Stance && Stance->Strain(Incoming.Cut == EGhostCutRole::Rapid ? 4.f : 7.f,Away.GetSafeNormal2D());
		if (!bGuardBroken)
		{
			Enemy.Freeze(UGhostCombatTime::Parry(*this,Incoming.Cut,false));
			if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>())
				Guard->Parry(Contact,Incoming,(Point-Character->GetActorLocation()).Dot(Character->GetActorRightVector())<0.,false);
			return;
		}
	}
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->Suspend();
	FinishMove(false);
	Pending = {};
	bShootDown = bChase = bHeavyDown = false;
	const FVector Right = Character->GetActorRightVector();
	const double Side = (Point - Character->GetActorLocation()).Dot(Right);
	bCounterLeft = FMath::Abs(Side) > 5. ? Side < 0. : Contact.SlashDirection.Dot(Right) > 0.;
	CounterRemaining = Settings.CounterSeconds;
	CounterTarget = Enemy.Character;
	CounterReset = Enemy.ResetSerial;
	const bool bHadArmor = Enemy.Poise && !Enemy.Poise->IsBroken();
	if (auto* Rival = Cast<AGhostRivalCharacter>(Enemy.Character.Get()))
	{
		if (!bGuardBroken) bGuardBroken = Rival->Deflected(Enemy.Active->ID, Contact.HitIndex, *Character);
		if (bGuardBroken) GrantBreakLink(Rival);
	}
	else if (bBlue) Enemy.DefeatThreat();
	else if (Enemy.UsesMeleePoise())
	{
		Enemy.MeleeOutcome = EGhostMeleeOutcome::Parry;
		FGhostHitWindow Cost;
		Cost.PoiseDamage = Incoming.bMeleeFinisher ? Enemy.Poise->Maximum : Enemy.Poise->ParryCost;
		if (!Enemy.ApplyPoise(Cost, Character) && !Incoming.bMeleeFinisher)
			Enemy.DeflectPunch(Enemy.Character->GetActorLocation()-Character->GetActorLocation());
	}
	else if (Enemy.Poise)
	{
		FGhostHitWindow Cost;
		Cost.PoiseDamage = Settings.PoiseDamage;
		Enemy.ApplyPoise(Cost);
	}
	else
	{
		Enemy.InterruptMove();
		Enemy.Movement->StopMovementImmediately();
		Enemy.StunRemaining = Settings.StunSeconds;
	}
	// InterruptMove thaws the previous action. Freeze only after any stagger transition.
	const bool bShatter = bGuardBroken || (bHadArmor && Enemy.Poise->IsBroken());
	const bool bStrong = bBlue || Incoming.bMeleeFinisher || Contact.MoveID == TEXT("Rival.Rush") ||
		Incoming.Reaction.Type == EGhostReactionType::Heavy || (Enemy.Poise && !Enemy.UsesMeleePoise());
	Enemy.Freeze(UGhostCombatTime::Parry(*this,Incoming.Cut,bStrong,bShatter));
	if (IsFrozen())
	{
		// This is a pose, not a live attack. It cannot generate new contacts, spend
		// energy or advance the animation clock for an input buffered in hit stop.
		const auto* Set = SelectedSet();
		auto* Anim = Character->GetMesh()->GetAnimInstance();
		if (Set && Set->ParryPose && Anim)
		{
			const float Time = Set->ParryFrame / Set->ParryPose->GetSamplingFrameRate().AsDecimal();
			Brace = Anim->PlaySlotAnimationAsDynamicMontage(Set->ParryPose,TEXT("DefaultSlot"),0.f,.07f,1.f,1,0.f,Time);
			if (Brace)
			{
				Anim->Montage_SetPlayRate(Brace,0.f);
				Character->GetMesh()->bPauseAnims = false;
				if (Set == MoveSet) SetDrawn(true);
			}
		}
	}
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>())
		Guard->Parry(Contact,Incoming,bCounterLeft,bShatter);
	if (bBlue) BeginCounterShift(Enemy, false, Point);
	OnPerfectClash.Broadcast(Contact);
}
