#include "Combat/GhostApproachComponent.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimMontage.h"
#include "Engine/World.h"

static TAutoConsoleVariable<int32> GhostAutoApproach(TEXT("Ghost.Combat.Approach"), 1, TEXT("Enable extended melee pursuit"));

bool UGhostApproachComponent::Enabled()
{
	return GhostAutoApproach.GetValueOnGameThread()!=0;
}

bool UGhostApproachComponent::SafeStep(ACharacter& Pawn, FVector Delta, bool bCheckGround)
{
	if (bCheckGround)
	{
		const float Floor = Pawn.GetSimpleCollisionHalfHeight();
		const FVector Start = Pawn.GetActorLocation();
		const int32 Samples = FMath::Max(1,FMath::CeilToInt(Delta.Size2D()/32.));
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostStepFloor),false,&Pawn);
		for (int32 I=1; I<=Samples; ++I)
		{
			FHitResult Ground;
			const FVector At = Start + Delta * (double(I)/Samples);
			if (!Pawn.GetWorld()->LineTraceSingleByChannel(Ground, At, At-FVector::UpVector*(Floor+36.f),
				ECC_Visibility,Query) || !Pawn.GetCharacterMovement()->IsWalkable(Ground)) return false;
		}
	}
	FHitResult Hit;
	Pawn.AddActorWorldOffset(Delta,true,&Hit);
	return !Hit.bBlockingHit;
}

float UGhostApproachComponent::RushPulse() const
{
	if (!Running()) return 0.f;
	const float T = Elapsed / Seconds;
	return Intensity * FMath::SmoothStep(0.f,.28f,T) * (1.f-FMath::SmoothStep(.52f,.96f,T));
}

FVector UGhostApproachComponent::RushFocus() const
{
	const FVector Start = GetOwner()->GetActorLocation();
	return (Focus.IsValid() ? FMath::Lerp(Start,Focus->GetActorLocation(),.58) : Start) + FVector::UpVector*34.f;
}

bool UGhostApproachComponent::Begin(UGhostCombatComponent& C, UGhostMoveSetDataAsset& Set, FName Move, ACharacter* Broken)
{
	if (!GhostAutoApproach.GetValueOnGameThread() || !C.Targeting || Set.ChaseGap < 0.f) return false;
	auto* Hero = CastChecked<AGhostCharacter>(C.Character);
	const bool bAir = C.Movement->IsFalling();
	const FVector View = Hero->GetControlRotation().Vector().GetSafeNormal2D();
	const FVector Input = Hero->GetCombatDirection();
	const FVector Aim = (View + Input * .4).GetSafeNormal2D();
	bLocked = C.Targeting->GetLockedTarget() != nullptr;
	auto* Target = C.Targeting->SelectTarget(Aim,false,Broken ? Broken : C.Target.Get(),bLocked ? 1000.f : 800.f);
	if (!Target || (Broken && Target != Broken) || (!Broken && C.Active && C.Target.IsValid() && C.Target.Get()!=Target) ||
		(bAir && !Target->GetCharacterMovement()->IsFalling())) return false;
	const FVector Offset = Target->GetActorLocation() - Hero->GetActorLocation();
	const FVector Dir = Offset.GetSafeNormal2D();
	if ((!bLocked && Dir.Dot(View)<.55) || Input.Dot(Dir)<-.25 || FMath::Abs(Offset.Z)>160.) return false;
	const float Distance = Offset.Size2D();
	const float Gap = Distance - Hero->GetSimpleCollisionRadius() - Target->GetSimpleCollisionRadius() - Set.ChaseGap;
	if (Gap < 125.f || (C.Active && C.bConfirmed && Gap < 300.f)) return false;
	const auto* Def = Set.Find(Move);
	if (!Def || Def->bAir != bAir) return false;
	// The run-in owns this one opener until it starts or is cancelled. The
	// outgoing move no longer has a cancel available during the approach.
	const uint32 ResetAtGrant = C.BreakLinkReset;
	C.FinishMove(false);
	bPursueBreak = Broken != nullptr;
	BreakReset = ResetAtGrant;
	C.bClashed = false;
	C.Equipment->Present(&Set);
	C.Target = Focus = Target;
	C.Movement->Velocity.X = C.Movement->Velocity.Y = 0;
	Hero->ConsumeMovementInputVector();
	Entry = Move;
	Weapon = &Set;
	Elapsed = 0.f;
	MaxTravel = Gap + 70.f;
	Seconds = FMath::Clamp(.036f + Gap*.00045f,.09f,.42f);
	Intensity = FMath::SmoothStep(200.f,560.f,Gap);
	Hero->SetActorRotation(Dir.Rotation());
	// Use only the anticipation of a locked-root action. Combat still owns the
	// entry move, damage windows and movement, including interruption mid-flight.
	if (auto* Anim = Hero->GetMesh()->GetAnimInstance())
	{
		UAnimSequence* Stride = !bAir && !Set.Run.IsEmpty() ? Set.Run[0].Get() : nullptr;
		float Rate = 1.55f, Start = 0.f;
		if (!Stride)
		{
			const auto& Dodges = bAir ? Set.AirDodges : Set.GroundDodges;
			const auto* Pose = bAir ? nullptr : Set.Find(TEXT("Katana.Ground.Rush"));
			if (!Pose && !Dodges.IsEmpty()) Pose = Set.Find(Dodges[0]);
			if (!Pose && C.MoveSet && bAir && !C.MoveSet->AirDodges.IsEmpty())
				Pose = C.MoveSet->Find(C.MoveSet->AirDodges[0]);
			if (Pose && Pose->Animation)
			{
				Stride = Pose->Animation;
				Start = (Pose->StartFrame + 2.f)/Pose->FPS();
				Rate = FMath::Min(2.2f,15.f/(Pose->FPS()*Seconds));
			}
		}
		if (Stride)
			C.Montage = Anim->PlaySlotAnimationAsDynamicMontage(Stride,TEXT("DefaultSlot"),.04f,.06f,Rate,1,-1.f,Start);
	}
	if (C.FX) C.FX->Start(*Def,Gap,nullptr,true);
	return true;
}

void UGhostApproachComponent::Cancel(bool bRestoreGrip)
{
	if (!Running()) return;
	if (auto* Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>())
	{
		if (Combat->FX) Combat->FX->EndSwing();
		if (Combat->Montage)
		{
			if (auto* Anim = Combat->Character->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(.065f,Combat->Montage);
			Combat->Montage = nullptr;
		}
		if (bRestoreGrip && Combat->Equipment)
			Combat->Equipment->Present(Combat->SelectedSet());
	}
	Entry = NAME_None;
	bPursueBreak = false;
	Weapon.Reset();
	Focus.Reset();
}

void UGhostApproachComponent::Advance(UGhostCombatComponent& C,float Delta)
{
	auto* Hero = CastChecked<AGhostCharacter>(C.Character);
	auto* Enemy = Focus.Get();
	auto* HP = Enemy ? Enemy->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	auto* Lock = C.Targeting->GetLockedTarget();
	const auto* Move = Weapon.IsValid() ? Weapon->Find(Entry) : nullptr;
	if (bPursueBreak)
	{
		const auto* Victim = Enemy ? Enemy->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		if (!Victim || Victim->ResetSerial != BreakReset || !Victim->IsMeleeBroken())
		{
			Cancel();
			return;
		}
	}
	if (!Move || !HP || HP->IsDead() || C.IsStunned() || UGhostExecutionComponent::Protected(Enemy) ||
		Lock != (bLocked ? Enemy : nullptr) || Move->bAir != C.Movement->IsFalling())
	{
		Cancel();
		return;
	}
	const FVector Offset = Enemy->GetActorLocation()-Hero->GetActorLocation();
	const FVector Heading = Offset.GetSafeNormal2D();
	const float Gap = Offset.Size2D()-Hero->GetSimpleCollisionRadius()-Enemy->GetSimpleCollisionRadius()-Weapon->ChaseGap;
	// The final simulation step can be longer than the remaining approach.
	const float Alpha = FMath::Clamp(Delta/FMath::Max(.001f,Seconds-Elapsed),0.f,1.f);
	const float Step = FMath::Clamp(Gap*Alpha,0.f,MaxTravel);
	Hero->SetActorRotation(Heading.Rotation());
	if (Hero->GetCombatDirection().Dot(Heading)<-.25 ||
		(!SafeStep(*Hero, Heading*Step, !Move->bAir) &&
			Hero->GetHorizontalDistanceTo(Enemy)>Hero->GetSimpleCollisionRadius()+Enemy->GetSimpleCollisionRadius()+Weapon->ChaseGap+18.f))
	{
		Cancel();
		return;
	}
	MaxTravel -= Step;
	Elapsed += Delta;
	if (Elapsed+.0001f<Seconds && Gap>Step+1.f && MaxTravel>1.f)
	{
		if (C.FX && Intensity > .25f) C.FX->SampleApproach(Elapsed/Seconds, Heading);
		return;
	}
	auto* Set = Weapon.Get();
	const FName Next = Entry;
	// The committed swing still owns this grip. A wheel change stays queued.
	Cancel(false);
	C.AttackDirection = Heading;
	// Carry the original edge across a short approach without extending its deadline.
	const uint32 Before = C.AttackSerial;
	if (!C.StartMove(Set,Next,false,true,Enemy))
	{
		if (C.Equipment) C.Equipment->Present(C.SelectedSet());
	}
	else if (C.AttackSerial==Before+1 && C.GuardPressedAt>=0. && C.GuardAttack==Before)
		C.GuardAttack = C.AttackSerial;
}

void UGhostApproachComponent::Align(UGhostCombatComponent& C,float Delta)
{
	if (Correction <= 0.f || !C.Active || !C.Target.IsValid() || !GhostAutoApproach.GetValueOnGameThread()) return;
	const auto& M = *C.Active;
	const bool bRising = M.Action == EGhostAction::Rise;
	const float Time = bRising ? .14f-(C.Frame-M.StartFrame)/(M.FPS()*M.Rate) :
		M.Hits.IsEmpty() ? 0.f : M.SecondsTo(M.Hits[0].Start) - M.SecondsTo(C.Frame);
	auto* Hero = CastChecked<AGhostCharacter>(C.Character);
	auto* Enemy = C.Target.Get();
	auto* HP = Enemy->FindComponentByClass<UGhostHealthComponent>();
	const FVector Offset = Enemy->GetActorLocation() - Hero->GetActorLocation();
	const FVector Dir = Offset.GetSafeNormal2D();
	auto* Lock = C.Targeting->GetLockedTarget();
	if (Time<-.001f || !HP || HP->IsDead() || (Lock && Lock!=Enemy) ||
		Hero->GetCombatDirection().Dot(Dir)<-.25 || Dir.Dot(Hero->GetActorForwardVector())<.15)
	{
		Correction = 0;
		return;
	}
	const float Gap = Offset.Size2D()-Hero->GetSimpleCollisionRadius()-Enemy->GetSimpleCollisionRadius()-C.ActiveSet->ChaseGap;
	const float Alpha = FMath::Clamp(Delta/FMath::Max(.001f,Time),0.f,1.f);
	const float Advance = FMath::Clamp(Gap*Alpha,0.f,Correction);
	C.AttackDirection = Dir;
	const float Shoulder = M.ID == TEXT("Fist.JabL") ? -1.f : M.ID == TEXT("Fist.Hook") ? 1.f : .0f;
	const FVector Step = (Dir + FVector::CrossProduct(FVector::UpVector,Dir)*Shoulder*.085)*Advance;
	if (Advance > .01f && !SafeStep(*Hero,Step,!M.bAir)) Correction = 0;
	else Correction -= Advance;
}
