#include "Combat/GhostCombatComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Ghost/Ghost.h"
#include "Characters/GhostCharacter.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "Combat/GhostWarpComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Engine/OverlapResult.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/RootMotionSource.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "DrawDebugHelpers.h"

UGhostCombatComponent::UGhostCombatComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	// Wait for movement and bone refresh before sweeping the weapon.
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UGhostCombatComponent::BeginPlay()
{
	Super::BeginPlay();
	Character = CastChecked<ACharacter>(GetOwner());
	Movement = Character->GetCharacterMovement();
	NormalGravity = Movement->GravityScale;
	Trace = Character->FindComponentByClass<UGhostHitDetectionComponent>();
	Warp = Character->FindComponentByClass<UGhostWarpComponent>();
	FX = Character->FindComponentByClass<UGhostWeaponFXComponent>();
	BoneImpact = Character->FindComponentByClass<UGhostBoneImpactComponent>();
	Health = Character->FindComponentByClass<UGhostHealthComponent>();
	Poise = Character->FindComponentByClass<UGhostPoiseComponent>();
	Character->GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	AddTickPrerequisiteComponent(Character->GetMesh());
	if (!MoveSet)
	{
		const TCHAR* Asset = Character->IsA<AGhostCharacter>()
			? TEXT("/Game/Combat/Data/DA_KatanaMoveSet.DA_KatanaMoveSet")
			: TEXT("/Game/Combat/Data/DA_UnarmedEnemyMoveSet.DA_UnarmedEnemyMoveSet");
		MoveSet = LoadObject<UGhostMoveSetDataAsset>(nullptr, Asset);
	}
	if (!ensure(MoveSet && Health && Trace))
	{
		SetComponentTickEnabled(false);
		return;
	}
	Targeting = Character->FindComponentByClass<UGhostTargetingComponent>();
	Equipment = Character->FindComponentByClass<UGhostEquipmentComponent>();
	if (Equipment) Equipment->Initialize(MoveSet);
}

void UGhostCombatComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Movement && Character && Character->GetMesh()) Thaw();
	Super::EndPlay(Reason);
}

bool UGhostCombatComponent::IsStunned() const
{
	return StunRemaining > 0 || (Poise && Poise->IsBroken()) || (Health && Health->IsDead());
}

bool UGhostCombatComponent::IsBusy() const
{
	return Active || IsStunned() || IsFrozen();
}

UGhostMoveSetDataAsset* UGhostCombatComponent::SelectedSet() const
{
	return Equipment ? Equipment->Selected() : MoveSet.Get();
}

void UGhostCombatComponent::CycleWeapon()
{
	if (!Equipment || IsStunned()) return;
	Equipment->Cycle();
	if (!Active) Equipment->Present(SelectedSet());
}

void UGhostCombatComponent::SubmitCommand(EGhostCommand Command)
{
	if (IsStunned() || !MoveSet || !Movement || Command == EGhostCommand::None) return;
	const bool bShoot = Command == EGhostCommand::Shoot;
	if (bShoot && (!Equipment || !Equipment->Ranged())) return;
	if (bShoot) bShootDown = true;
	if (Command == EGhostCommand::Heavy)
	{
		bHeavyDown = true;
		++HeavyPress;
	}
	if (Pending.Input != EGhostCommand::None && Command != EGhostCommand::Dodge) return;
	const bool bAir = Movement->IsFalling();
	if (Command == EGhostCommand::Dodge)
	{
		if ((bAir && bAirDodged) || (Active && Active->DodgeFrom < 0)) return;
	}
	else if (Active)
	{
		const auto* Destination = bShoot ? Equipment->Ranged() : SelectedSet();
		if (Destination != ActiveSet)
		{
			if (Active->LinkFrom < 0) return;
		}
		else if (!Active->Branches.ContainsByPredicate([&](const FGhostBranch& B)
			{ return B.Command == Command && Frame <= B.End; })) return;
	}

	const FVector Direction = Character->IsA<AGhostCharacter>()
		? CastChecked<AGhostCharacter>(Character)->GetCombatDirection() : Character->GetLastMovementInputVector();
	Pending = {Command, Active ? Active->BufferSeconds : .2f, HeavyPress, Direction};
	if (!IsFrozen()) Consume(Frame);
}

void UGhostCombatComponent::ReleaseHeavy()
{
	bHeavyDown = false;
}

bool UGhostCombatComponent::Consume(float From)
{
	if (Pending.Input == EGhostCommand::None || IsFrozen() || IsStunned()) return false;
	const bool bAir = Movement->IsFalling();
	FName Next;
	const bool bShoot = Pending.Input == EGhostCommand::Shoot;
	auto* Set = bShoot ? Equipment->Ranged() : SelectedSet();
	if (!Set) return false;
	if (Pending.Input == EGhostCommand::Dodge)
	{
		if (Active && (Active->DodgeFrom < 0 || Frame < Active->DodgeFrom)) return false;
		if (bAir && bAirDodged) return false;
		if ((bAir ? Set->AirDodges : Set->GroundDodges).IsEmpty()) Set = MoveSet;
		const auto& Dodges = bAir ? Set->AirDodges : Set->GroundDodges;
		const FVector Dir = Pending.Direction.IsNearlyZero() ? -Character->GetActorForwardVector() : Pending.Direction;
		const float LocalYaw = Character->GetActorQuat().UnrotateVector(Dir).Rotation().Yaw;
		const int32 Sector = (FMath::RoundToInt(LocalYaw / 45.f) + 8) % 8;
		if (Dodges.IsValidIndex(Sector)) Next = Dodges[Sector];
	}
	else if (!Active || Set != ActiveSet)
	{
		if (Active && (Active->LinkFrom < 0 || Frame < Active->LinkFrom)) return false;
		if (bShoot || Pending.Input == EGhostCommand::Light) Next = bAir ? Set->AirLight : Set->GroundLight;
		else Next = bAir ? Set->AirHeavy : Set->GroundHeavy;
	}
	else
	{
		for (const auto& B : Active->Branches)
		{
			if (B.Command == Pending.Input && Frame >= B.Start && From <= B.End && (!B.bRequireHit || bConfirmed))
			{
				Next = B.Next;
				break;
			}
		}
	}
	if (Next.IsNone()) return false;
	if (bShoot && !bAir && Targeting && Pending.Direction.Dot(Targeting->MovementRotation().Vector()) < -.5)
		Next = Set->GroundHeavy;
	MovePress = Pending.Press;
	AttackDirection = Pending.Direction.GetSafeNormal2D();
	Pending = {};
	return StartMove(Set, Next);
}

void UGhostCombatComponent::SelectTarget(bool bRanged)
{
	const FVector Forward = AttackDirection.IsNearlyZero() ? Character->GetActorForwardVector() : AttackDirection;
	Target = Targeting ? Targeting->SelectTarget(Forward, bRanged, Target.Get()) : nullptr;
}

void UGhostCombatComponent::Dash(FVector Direction, float Distance, float Duration, UCurveFloat* Curve)
{
	if (Duration <= 0 || Distance <= 0) return;
	auto Source = MakeShared<FRootMotionSource_ConstantForce>();
	Source->InstanceName = TEXT("GhostStep");
	Source->Priority = 500;
	Source->AccumulateMode = ERootMotionAccumulateMode::Override;
	Source->Settings.SetFlag(ERootMotionSourceSettingsFlags::IgnoreZAccumulate);
	Source->Settings.UnSetFlag(ERootMotionSourceSettingsFlags::DisablePartialEndTick);
	Source->Force = Direction.GetSafeNormal2D() * Distance / Duration;
	Source->Duration = Duration;
	Source->StrengthOverTime = Curve;
	Source->FinishVelocityParams.Mode = ERootMotionFinishVelocityMode::ClampVelocity;
	Source->FinishVelocityParams.ClampVelocity = 0.f;
	MotionID = Movement->ApplyRootMotionSource(Source);
}

void UGhostCombatComponent::SetDrawn(bool bDraw)
{
	if (bDrawn == bDraw) return;
	bDrawn = bDraw;
	if (FX) FX->Draw(bDraw);
	if (auto* Hero = Cast<AGhostCharacter>(Character)) Hero->SetBladeDrawn(bDraw, CurrentSet()->Grip);
	Trace->ResetTrace();
}

bool UGhostCombatComponent::EvadeIncomingAttacks(const FGhostPerfectDodgeSettings& Settings)
{
	if (!Character->IsPlayerControlled() || Settings.WindowSeconds <= 0.f) return false;

	// Query live moves only on dodge start. A cancelled montage can never leave a stale threat.
	bool bEvaded = false;
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
	{
		const auto* Source = It->Combat.Get();
		if (!Source || !Source->Active || Source->Active->Hits.IsEmpty() || !Source->Montage ||
			!Source->CurrentSet() || !Source->Trace || Source->IsStunned() || Source->IsFrozen()) continue;
		const auto* Anim = It->GetMesh()->GetAnimInstance();
		if (!Anim || !Anim->Montage_IsPlaying(Source->Montage)) continue;

		const auto& Move = *Source->Active;
		const float FPS = Move.FPS();
		const float CurrentFrame = Anim->Montage_GetPosition(Source->Montage) * FPS;
		const float PlaybackFPS = FPS * Anim->Montage_GetEffectivePlayRate(Source->Montage);
		for (int32 Index = 0; Index < Move.Hits.Num(); ++Index)
		{
			if (!Settings.IsInWindow(Move.Hits[Index].Start - CurrentFrame, PlaybackFPS)) continue;
			if (!Source->Trace->WouldHit(*Source->CurrentSet(), Move, Index, CurrentFrame, *Character)) continue;
			Source->Trace->MarkEvaded(Index, Character);
			bEvaded = true;
		}
	}
	return bEvaded;
}

bool UGhostCombatComponent::TryStartMove(FName ID)
{
	return StartMove(MoveSet, ID);
}

void UGhostCombatComponent::BeginStep(const FGhostMoveDefinition& Move)
{
	Dash(Character->GetActorForwardVector() * FMath::Sign(Move.Distance),
		FMath::Abs(Move.Distance), Move.TravelSeconds, Move.StrengthCurve);
}

bool UGhostCombatComponent::StartMove(UGhostMoveSetDataAsset* Set, FName ID)
{
	if (!Set || !Movement || !Health) return false;
	if (Health->IsDead() && Set->Reactions.Moves.FindRef(EGhostReactionType::Death) != ID) return false;
	const FGhostMoveDefinition* Move = Set->Find(ID);
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Move || !Move->Animation || !Anim || Move->FPS() <= 0 || Move->Rate <= 0) return false;
	const EGhostAction Kind = Move->Action;
	const bool bReaction = Kind == EGhostAction::Reaction;
	const bool bAir = Movement->IsFalling();
	if (!bReaction && (IsStunned() || IsFrozen() || Move->bAir != bAir)) return false;
	if (Kind == EGhostAction::AirStrike && AirHits >= 3) return false;
	if (Kind == EGhostAction::Dodge && bAir && bAirDodged) return false;
	const bool bCarryTarget = Active && (((Active->Action == EGhostAction::AirStrike || Active->Action == EGhostAction::Shoot) && bConfirmed) ||
		Active->Action == EGhostAction::Rise);
	if (ActiveSet && ActiveSet != Set) SetDrawn(false);
	FinishMove(true);
	ActiveSet = Set;
	if (Equipment)
		Equipment->Present(Kind == EGhostAction::Dodge || bReaction ? SelectedSet() : Set);
	Playing = *Move;
	Active = &Playing;
	Frame = float(Move->StartFrame);
	bConfirmed = bChase = false;
	Trace->ResetAttack();
	const bool bAim = !bReaction && !Move->Hits.IsEmpty() && Character->IsA<AGhostCharacter>();
	if (bAim)
	{
		const bool bShot = Kind == EGhostAction::Shoot;
		SelectTarget(bShot);
		if (bShot) AttackDirection = Character->GetControlRotation().Vector().GetSafeNormal2D();
		if (Target.IsValid()) AttackDirection = (Target->GetActorLocation() - Character->GetActorLocation()).GetSafeNormal2D();
		if (AttackDirection.IsNearlyZero()) AttackDirection = Character->GetActorForwardVector();
	}
	Montage = bAim && Warp ? Warp->TryPlay(*Move, Target.Get(), AttackDirection) : nullptr;
	const bool bWarped = Montage != nullptr;
	if (!Montage)
		Montage = Anim->PlaySlotAnimationAsDynamicMontage(Move->Animation, TEXT("DefaultSlot"), Move->BlendIn,
			Move->BlendOut, Move->Rate, 1, 0.f, Frame / Move->FPS());
	if (!Montage)
	{
		FinishMove(false);
		return false;
	}
	if (Kind == EGhostAction::DiveLoop)
	{
		const FName Section = Montage->GetSectionName(0);
		Anim->Montage_SetNextSection(Section, Section, Montage);
	}
	if (Move->DrawFrame >= 0 && Frame >= Move->DrawFrame) SetDrawn(true);
	if (Kind == EGhostAction::AirStrike) ++AirHits;
	if (Kind == EGhostAction::Dodge)
	{
		bPerfectDodge = EvadeIncomingAttacks(Set->PerfectDodge);
		if (bPerfectDodge)
		{
			Playing.InvulnerableSeconds = FMath::Max(Playing.InvulnerableSeconds, Set->PerfectDodge.InvulnerableSeconds);
			if (auto* Feedback = Character->FindComponentByClass<UGhostCombatFeedbackComponent>())
				Feedback->PlayPerfectDodge(Set->PerfectDodge);
		}
		if (bAir) bAirDodged = true;
		SetHang(0);
		SetDrawn(false);
		Target.Reset();
		const FVector Dir = AttackDirection.IsNearlyZero() ? -Character->GetActorForwardVector() : AttackDirection;
		Dash(Dir, Move->Distance, Move->TravelSeconds, Move->StrengthCurve);
	}
	else if (!bReaction)
	{
		Character->ConsumeMovementInputVector();
		if (Kind == EGhostAction::DiveStart)
		{
			BeginDive(Move->VerticalSpeed, bCarryTarget);
		}
		if (bAim && !bWarped && Kind != EGhostAction::Shoot)
		{
			float Travel = Move->Distance;
			if (Target.IsValid())
			{
				const FVector Delta = Target->GetActorLocation() - Character->GetActorLocation();
				AttackDirection = Delta.GetSafeNormal2D();
				Travel = FMath::Min(Travel, FMath::Max(0.f, float(Delta.Size2D()) - (Character->GetSimpleCollisionRadius() + Target->GetSimpleCollisionRadius() + Move->ApproachGap)));
			}
			if (AttackDirection.IsNearlyZero()) AttackDirection = Character->GetActorForwardVector();
			Dash(AttackDirection, Travel, Move->TravelSeconds, Move->StrengthCurve);
		}
		else if (!bWarped && Move->TravelDelay <= 0.f)
			BeginStep(*Move);
	}
	if (FX) FX->Start(*Move, bWarped ? Warp->GetTravelDistance() : Move->Distance,
		bPerfectDodge ? &Set->PerfectDodge : nullptr);
	OnMoveStarted.Broadcast(ID);
	if (bPerfectDodge) OnPerfectDodge.Broadcast();
	return true;
}

void UGhostCombatComponent::FinishMove(bool bChain)
{
	if (!Active) return;
	const FName ID = Active->ID;
	const float Blend = Active->BlendOut;
	Active = nullptr;
	bPerfectDodge = false;
	if (Warp) Warp->Stop();
	if (FX) FX->EndSwing();
	if (MotionID)
	{
		// An interrupted step must not zero the next hit's launch velocity on cleanup.
		if (auto Step = Movement->GetRootMotionSourceByID(MotionID))
			Step->FinishVelocityParams.Mode = ERootMotionFinishVelocityMode::MaintainLastRootMotionVelocity;
		Movement->RemoveRootMotionSourceByID(MotionID);
		MotionID = 0;
		Movement->Velocity.X = Movement->Velocity.Y = 0;
	}
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (Montage && Anim && !bChain) Anim->Montage_Stop(Blend, Montage);
	Montage = nullptr;
	if (!bChain)
	{
		Pending = {};
		bConfirmed = bChase = false;
		SetDrawn(false);
		if (!Movement->IsFalling()) Target.Reset();
		if (Equipment) Equipment->Present(SelectedSet());
	}
	ActiveSet = nullptr;
	Trace->ResetAttack();
	OnMoveEnded.Broadcast(ID);
}

void UGhostCombatComponent::InterruptMove()
{
	Thaw();
	if (FX) FX->ResetPerfectDodge();
	if (BoneImpact) BoneImpact->ResetImpact();
	FinishMove(false);
	Pending = {};
	bShootDown = false;
	SetHang(0);
	Target.Reset();
	if (auto* Feedback = GetOwner()->FindComponentByClass<UGhostCombatFeedbackComponent>()) Feedback->ResetFeedback();
}

void UGhostCombatComponent::ResetCombat()
{
	InterruptMove();
	if (Equipment) Equipment->ResetSelection();
	if (Targeting) Targeting->ResetLock();
	if (Poise) Poise->ResetPoise();
	if (FX) FX->Reset();
	if (Warp) Warp->Stop();
	StunRemaining = Frame = 0;
	bAirDodged = bHeavyDown = bWasAir = bChase = false;
	AirHits = AirVolleys = 0;
	AttackDirection = FVector::ZeroVector;
}

void UGhostCombatComponent::SetHang(float Duration, float Speed)
{
	if (!Movement) return;
	HangRemaining = Duration;
	Movement->GravityScale = Duration > 0 ? .12f * NormalGravity : NormalGravity;
	if (Duration > 0) Movement->Velocity.Z = Speed;
}

void UGhostCombatComponent::BeginDive(float Speed, bool bCarryTarget)
{
	SetHang(0);
	Movement->Velocity = FVector(0,0,Speed);
	// Only carry a confirmed juggle into the slam. Damage is dealt once, on landing.
	if (!bCarryTarget || !Target.IsValid() || Character->GetDistanceTo(Target.Get()) > 190.f) return;
	auto* Victim = Target->FindComponentByClass<UGhostCombatComponent>();
	if (!Victim || !Victim->Movement->IsFalling() || Victim->Health->IsDead()) return;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostDive), false, Character);
	Params.AddIgnoredActor(Target.Get());
	if (GetWorld()->LineTraceTestByChannel(Character->GetActorLocation(), Target->GetActorLocation(), ECC_Visibility, Params)) return;
	Victim->SetHang(0);
	Victim->Movement->Velocity = FVector(0,0,Speed);
	Victim->StunRemaining = FMath::Max(Victim->StunRemaining, .4f);
}

void UGhostCombatComponent::Freeze(float Duration)
{
	if (Duration <= 0) return;
	if (!IsFrozen())
	{
		bMovementWasEnabled = Movement->IsComponentTickEnabled();
		bWasPaused = Character->GetMesh()->bPauseAnims;
		Movement->SetComponentTickEnabled(false);
		// Allow the defender's new reaction to evaluate once. Freezing the
		// already evaluated idle pose would hide the first beat of the hit.
		if (!Active || Active->Action != EGhostAction::Reaction) Character->GetMesh()->bPauseAnims = true;
	}
	FreezeStarted = GFrameCounter;
	FreezeRemaining = FMath::Max(Duration, FreezeRemaining);
}

void UGhostCombatComponent::Thaw()
{
	if (!IsFrozen()) return;
	FreezeRemaining = 0;
	Character->GetMesh()->bPauseAnims = bWasPaused;
	Movement->SetComponentTickEnabled(bMovementWasEnabled);
}

bool UGhostCombatComponent::ReceiveHit(AActor* Attacker, const FGhostHitWindow& Hit)
{
	if (!Health || Health->IsDead() || (Active && (Frame - Active->StartFrame) < Active->InvulnerableSeconds * Active->FPS() * Active->Rate))
		return false;
	Health->TakeHit(Hit.Damage);
	if (Health->IsDead())
	{
		InterruptMove();
		Movement->StopMovementImmediately();
		if (MoveSet)
			if (const FName* Death = MoveSet->Reactions.Moves.Find(EGhostReactionType::Death)) TryStartMove(*Death);
		OnReceivedHit.Broadcast(Attacker, Hit.Damage);
		Freeze(Hit.HitStop);
		return true;
	}
	if (Poise || Hit.Shape == EGhostHitShape::Shot)
	{
		if (Poise && Poise->Apply(Hit))
		{
			InterruptMove();
			Movement->StopMovementImmediately();
			TryStartMove(Poise->BreakMove);
		}
		OnReceivedHit.Broadcast(Attacker, Hit.Damage);
		return true;
	}
	InterruptMove();
	StunRemaining = FMath::Max(StunRemaining, Hit.Stun);
	const FVector Away = Attacker ? (Character->GetActorLocation() - Attacker->GetActorLocation()).GetSafeNormal2D()
		: -Character->GetActorForwardVector();
	if (Hit.LaunchSpeed > 0)
	{
		Movement->SetMovementMode(MOVE_Falling);
		Movement->Velocity = FVector(0,0,Hit.LaunchSpeed);
	}
	else if (Hit.Knockback > 0)
	{
		Movement->Velocity = Away * Hit.Knockback;
		Movement->Velocity.Z = 160;
		Movement->SetMovementMode(MOVE_Falling);
	}
	else
	{
		Movement->Velocity.X = Movement->Velocity.Y = 0;
	}
	if (MoveSet)
	{
		// Use the defender's own default if the requested variation is unavailable.
		EGhostReactionType Type = Hit.Reaction.Type;
		if (Movement->IsFalling() && Hit.LaunchSpeed <= 0.f && Hit.Knockback <= 0.f)
			Type = EGhostReactionType::Air;
		const FName* Mapped = MoveSet->Reactions.Moves.Find(Type);
		const auto* Move = Mapped ? MoveSet->Find(*Mapped) : nullptr;
		if (!Move || Move->Action != EGhostAction::Reaction)
			Move = MoveSet->Find(Movement->IsFalling() ? MoveSet->AirHit : MoveSet->GroundHit);
		const bool bReacting = Move && Move->Action == EGhostAction::Reaction && TryStartMove(Move->ID);
		if (bReacting && Movement->IsMovingOnGround() && Hit.Reaction.PushDistance > 0.f)
		{
			// Own the step through this reaction so interruption, death and gym reset all remove it.
			Character->ConsumeMovementInputVector();
			Dash(Away, Hit.Reaction.PushDistance, Hit.Reaction.PushSeconds, nullptr);
		}
	}
	OnReceivedHit.Broadcast(Attacker, Hit.Damage);
	Freeze(Hit.HitStop);
	return true;
}

bool UGhostCombatComponent::ApplyHit(const FGhostHitContext& Contact, const FGhostHitWindow& Hit)
{
	AActor* Other = Contact.Victim;
	auto* Victim = Other->FindComponentByClass<UGhostCombatComponent>();
	if (!Victim || Victim == this || Other->IsA<AGhostCharacter>() == Character->IsA<AGhostCharacter>()) return false;
	if (!Victim->ReceiveHit(Character, Hit)) return false;
	if (Hit.Impact)
	{
		const auto* Tuning = Hit.Impact->BoneImpactOverrides.Find(Contact.MoveID);
		const auto& Settings = Tuning ? *Tuning : Hit.Impact->BoneImpact;
		if (Victim->BoneImpact) Victim->BoneImpact->PlayImpact(Contact, Settings, false);
		if (BoneImpact) BoneImpact->PlayImpact(Contact, Settings, true);
	}
	if (FX && Hit.Impact) FX->Impact(Contact, Hit.Impact);
	OnContact.Broadcast(Contact);
	OnNativeContact.Broadcast(Contact);
	if (!bConfirmed)
	{
		if (Active->Action == EGhostAction::Launcher && bHeavyDown && MovePress == HeavyPress && Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			bChase = true;
			Target = Victim->Character;
		}
		else if (Active->Action == EGhostAction::Shoot && Active->bAir && AirVolleys < 2 &&
			Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			++AirVolleys;
			SetHang(.38f, 15.f);
			Victim->SetHang(.38f, 15.f);
			Target = Victim->Character;
		}
		else if (Active->Action == EGhostAction::AirStrike && Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			const float Correction = FMath::Clamp(float(Other->GetActorLocation().Z - Character->GetActorLocation().Z), -40.f, 40.f);
			SetHang(.48f, 25.f + Correction);
			Victim->SetHang(.48f, 25.f - Correction);
			Target = Victim->Character;
		}
		auto* Feedback = Character->FindComponentByClass<UGhostCombatFeedbackComponent>();
		if (!Feedback) Feedback = Other->FindComponentByClass<UGhostCombatFeedbackComponent>();
		if (Feedback) Feedback->PlayImpact(Hit.Shake, Hit.Modifier, Hit.ShakeScale);
	}
	bConfirmed = true;
	Freeze(Hit.HitStop);
	OnHit.Broadcast(Other, Hit.Damage);
	return true;
}

void UGhostCombatComponent::TickMove(float Delta)
{
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Anim || !Montage || !Anim->Montage_IsActive(Montage))
	{
		InterruptMove();
		return;
	}
	const auto& M = *Active;
	const float From = Frame;
	Frame = Anim->Montage_GetPosition(Montage) * M.FPS();
	const float StepFrame = M.StartFrame + M.TravelDelay * M.FPS() * M.Rate;
	if (M.TravelDelay > 0.f && From < StepFrame && Frame >= StepFrame) BeginStep(M);
	if (M.DrawFrame >= 0 && From < M.DrawFrame && Frame >= M.DrawFrame) SetDrawn(true);
	if (M.SheatheFrame >= 0 && From < M.SheatheFrame && Frame >= M.SheatheFrame) SetDrawn(false);
	if (FX) FX->Sample(M, From, Frame, bDrawn);

	if (!M.Hits.IsEmpty())
	{
		if (Character->IsPlayerControlled() && Frame < M.Hits[0].Start)
		{
			if (Warp && Warp->GetTravelDistance() > 0.f) AttackDirection = Warp->GetAimDirection();
			const float Yaw = FMath::FixedTurn(Character->GetActorRotation().Yaw, AttackDirection.Rotation().Yaw, 960.f*Delta);
			Character->SetActorRotation(FRotator(0,Yaw,0));
		}
		Trace->Sample(*ActiveSet, M, From, Frame, Target.Get(), [this](const FGhostHitContext& Contact, const FGhostHitWindow& Hit)
			{ return ApplyHit(Contact, Hit); });
	}
	if (IsFrozen() || Consume(From)) return;
	// Continuous fire may chain at a real branch, but never reserves the manual input buffer.
	if (bShootDown && M.Action == EGhostAction::Shoot && Pending.Input == EGhostCommand::None &&
		M.Branches.ContainsByPredicate([&](const auto& Branch)
			{ return Branch.Command == EGhostCommand::Shoot && Frame >= Branch.Start && From <= Branch.End; }))
	{
		Pending = { EGhostCommand::Shoot, M.BufferSeconds, HeavyPress, FVector::ZeroVector };
		if (Consume(From)) return;
	}
	if (M.Action == EGhostAction::Charge && (!bHeavyDown || MovePress != HeavyPress || Frame >= M.EndFrame))
	{
		const FName Release = Frame >= M.EndFrame && bHeavyDown && MovePress == HeavyPress ? M.FollowUp : M.TapMove;
		if (!StartMove(ActiveSet, Release)) InterruptMove();
		return;
	}
	if (Frame >= M.EndFrame && M.Action != EGhostAction::DiveLoop)
	{
		if (M.Action == EGhostAction::DiveStart && StartMove(ActiveSet, M.FollowUp)) return;
		FinishMove(false);
	}
}

void UGhostCombatComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (bPerfectDodge && (Health->IsDead() || !Character->IsPlayerControlled())) InterruptMove();
	if (IsFrozen())
	{
		if (FreezeStarted == GFrameCounter) return;
		Character->GetMesh()->bPauseAnims = true;
		if (FreezeRemaining > Delta + UE_SMALL_NUMBER)
		{
			FreezeRemaining -= Delta;
			return;
		}
		Thaw();
		Delta = 0.f;
	}
	if (bChase && Active)
	{
		bChase = false;
		if (Target.IsValid() && Target->GetCharacterMovement()->IsFalling())
		{
			Movement->SetMovementMode(MOVE_Falling);
			Movement->Velocity = FVector(0,0,Target->GetCharacterMovement()->Velocity.Z);
			StartMove(ActiveSet, Active->FollowUp);
		}
	}
	const bool bAir = Movement->IsFalling();
	if (FX && bWasAir != bAir && !Active && !IsStunned()) FX->AirChanged(bAir);
	if (bWasAir && !bAir)
	{
		bAirDodged = false;
		AirHits = AirVolleys = 0;
		Target.Reset();
		SetHang(0);
		if (Active && (Active->Action == EGhostAction::DiveStart || Active->Action == EGhostAction::DiveLoop))
		{
			const auto* Loop = Active->Action == EGhostAction::DiveStart ? ActiveSet->Find(Active->FollowUp) : Active;
			if (!Loop || !StartMove(ActiveSet, Loop->FollowUp)) InterruptMove();
		}
		else if (Active && Active->bAir)
		{
			const bool bContinueFire = bShootDown;
			InterruptMove();
			bShootDown = bContinueFire;
		}
	}
	bWasAir = bAir;
	StunRemaining = FMath::Max(0.f, StunRemaining - Delta);
	if (HangRemaining > 0)
	{
		HangRemaining -= Delta;
		if (HangRemaining <= 0 || (Character->IsPlayerControlled() && !Target.IsValid())) SetHang(0);
	}
	if (Pending.Input != EGhostCommand::None)
	{
		Pending.Remaining -= Delta;
		if (Pending.Remaining < -UE_SMALL_NUMBER) Pending = {};
	}
	// A held trigger outlives the short tap buffer, including when pressed during a melee windup.
	if (bShootDown && !IsStunned() && Pending.Input == EGhostCommand::None &&
		(!Active || (Active->Action != EGhostAction::Shoot && Active->LinkFrom >= 0 && Frame >= Active->LinkFrom)))
		SubmitCommand(EGhostCommand::Shoot);
	if (Active) TickMove(Delta);
	if (Target.IsValid())
	{
		const auto* PC = GetWorld()->GetFirstPlayerController();
		if (PC && PC->GetHUD() && PC->GetHUD()->ShouldDisplayDebug(TEXT("GhostCombat")))
			DrawDebugLine(GetWorld(), Character->GetActorLocation(), Target->GetActorLocation(), FColor::Cyan);
	}
}

FString UGhostCombatComponent::DebugString() const
{
	FString Windows;
	if (Active)
	{
		for (const auto& H : Active->Hits) Windows += FString::Printf(TEXT(" hit %d-%d"), H.Start, H.End);
		if (!Active->Branches.IsEmpty()) Windows += FString::Printf(TEXT(" link %d-%d"), Active->Branches[0].Start, Active->Branches[0].End);
		Windows += FString::Printf(TEXT(" dodge %d"), Active->DodgeFrom);
		if (Active->LinkFrom >= 0) Windows += FString::Printf(TEXT(" swap %d"), Active->LinkFrom);
		if (bPerfectDodge) Windows += TEXT(" PERFECT DODGE");
	}
	return FString::Printf(TEXT("%s f%.1f | %s %.0fms | %s%s%s | stun %.2f stop %.2f"),
		*CurrentMove().ToString(), Frame, *UEnum::GetValueAsString(Pending.Input), Pending.Remaining*1000,
		*Windows, bConfirmed ? TEXT(" HIT") : TEXT(""), bAirDodged ? TEXT(" air dodge used") : TEXT(""),
		StunRemaining, FreezeRemaining);
}
