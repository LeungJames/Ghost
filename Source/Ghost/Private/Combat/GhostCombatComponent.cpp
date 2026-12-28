#include "Combat/GhostCombatComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Training/GhostCombatRecorder.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostBladeHeatComponent.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Combat/GhostBriarComponent.h"
#include "Combat/GhostGravityMarkComponent.h"
#include "Combat/GhostClashSubsystem.h"
#include "Combat/GhostThreat.h"
#include "GameTime.h"
#include "Combat/GhostCombatProjectile.h"
#include "Feedback/GhostCombatTime.h"
#include "Feedback/GhostHitFlashComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Ghost/Ghost.h"
#include "Characters/GhostCharacter.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostWoundComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostCommandInputComponent.h"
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
	CommandInput = Character->FindComponentByClass<UGhostCommandInputComponent>();
	BladeHeat = Character->FindComponentByClass<UGhostBladeHeatComponent>();
	Chain = Character->FindComponentByClass<UGhostGrappleComponent>();
	Approach = Character->FindComponentByClass<UGhostApproachComponent>();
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
	return Active || (Chain && Chain->Pulling()) || (Approach && Approach->Running()) || IsStunned() || IsFrozen() || UGhostExecutionComponent::Occupied(GetOwner());
}

UGhostMoveSetDataAsset* UGhostCombatComponent::SelectedSet() const
{
	return Equipment ? Equipment->Selected() : MoveSet.Get();
}

void UGhostCombatComponent::CycleWeapon(int32 Direction)
{
	if (!Equipment || IsStunned() || UGhostExecutionComponent::Occupied(Character)) return;
	// A new grip can never inherit the previous weapon's stance.
	if (bGuardDown) ReleaseGuard();
	Equipment->Cycle(Direction);
	if (!Active && !Brace && !(Approach && Approach->Running())) Equipment->Present(SelectedSet());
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
		auto* Source = It->Combat.Get();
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
			const auto& H = Move.Hits[Index];
			if (!FGhostThreat::CanDodge(H) || !Settings.IsInWindow(H.Start - CurrentFrame, PlaybackFPS)) continue;
			// Test the original capsule before dashing. The red sigil is fixed at cast time.
			if (H.Shape == EGhostHitShape::Spell && H.Threat == EGhostThreatType::Red)
			{
				if (!Source->Telegraph.IsValid() || !Source->Telegraph->WouldBlast(*Character)) continue;
			}
			else if (!Source->Trace->WouldHit(*Source->CurrentSet(), Move, Index, CurrentFrame, *Character)) continue;
			UGhostCombatRecorder::Resolve(*Source,Source->AttackSerial,Index,1.f,EGhostRead::Dodge,
				(H.Start-CurrentFrame)/PlaybackFPS,Settings.WindowSeconds);
			Source->Trace->MarkResolved(Index, Character);
			bEvaded = true;
			if (H.Threat == EGhostThreatType::Red)
			{
				Source->DefeatThreat();
				break; // The enemy is now playing its reaction.
			}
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
	FVector Heading = Character->GetActorForwardVector();
	float Travel = FMath::Abs(Move.Distance);
	if (Character->IsA<AGhostCharacter>())
	{
		Heading = AttackDirection.GetSafeNormal2D(UE_SMALL_NUMBER, Heading);
		if (Move.Distance > 0.f && Target.IsValid())
		{
			// Re-evaluate the available gap after a retreat. Never advance through the opponent.
			const float Gap = Character->GetSimpleCollisionRadius() + Target->GetSimpleCollisionRadius() + Move.ApproachGap;
			Travel = FMath::Clamp(float(Character->GetHorizontalDistanceTo(Target.Get())) - Gap, 0.f, Travel);
		}
	}
	Dash(Heading * FMath::Sign(Move.Distance), Travel, Move.TravelSeconds, Move.StrengthCurve);
}

bool UGhostCombatComponent::StartMove(UGhostMoveSetDataAsset* Set, FName ID, bool bCounter, bool bLinkedInput, ACharacter* ForcedTarget)
{
	if (!Set || !Movement || !Health || UGhostExecutionComponent::Occupied(Character)) return false;
	if (Health->IsDead() && Set->Reactions.Moves.FindRef(EGhostReactionType::Death) != ID) return false;
	const FGhostMoveDefinition* Move = Set->Find(ID);
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Move || !Move->Animation || !Anim || Move->FPS() <= 0 || Move->Rate <= 0) return false;
	const EGhostAction Kind = Move->Action;
	const bool bReaction = Kind == EGhostAction::Reaction;
	const bool bAir = Movement->IsFalling();
	if (!bReaction && (IsStunned() || IsFrozen() || Move->bAir != bAir)) return false;
	if (Kind == EGhostAction::AirStrike && !bCounter && !HasAirStrikeRemaining()) return false;
	if (Kind == EGhostAction::Dodge && bAir && bAirDodged) return false;
	const bool bCarryTarget = Active && (((Active->Action == EGhostAction::AirStrike || Active->Action == EGhostAction::Shoot) && bConfirmed) ||
		Active->Action == EGhostAction::Rise);
	const bool bOrbitDive = Set->OrbitProfile && Kind == EGhostAction::DiveLoop && Active &&
		Active->Action == EGhostAction::DiveStart;
	const bool bCarryOrbitDive = bOrbitDive && (bConfirmed || bOrbitDiveTarget);
	const bool bContinueDive = Active && bCounterDive && (Kind == EGhostAction::DiveLoop || Kind == EGhostAction::DiveLand);
	if (ActiveSet && ActiveSet != Set) SetDrawn(false);
	const float Pushed = bLinkedInput && bConfirmed && !bClashed ? PushedDistance : 0.f;
	const auto PreviousTarget = Target;
	const bool bQuickRelease = Active && Active->Action == EGhostAction::Charge && Active->TapMove == ID &&
		GuardAttack == AttackSerial && GuardPressedAt >= 0.;
	FinishMove(true);
	ActiveSet = Set;
	if (Equipment)
		Equipment->Present(Kind == EGhostAction::Dodge || bReaction ? SelectedSet() : Set);
	++AttackSerial;
	if (bQuickRelease) GuardAttack = AttackSerial;
	PresentedWindows.Reset();
	CastWindows.Reset();
	Playing = *Move;
	Move = Active = &Playing;
	bClashed = false;
	Frame = float(Move->StartFrame);
	if (BladeHeat)
	{
		BladeHeat->Open(*Move,Kind == EGhostAction::DiveLoop || Kind == EGhostAction::DiveLand);
		BladeHeat->Advance(*this);
	}
	bConfirmed = bChase = false;
	Trace->ResetAttack();
	const bool bAim = !bReaction && Character->IsA<AGhostCharacter>() &&
		(!Move->Hits.IsEmpty() || (Kind == EGhostAction::DiveStart && Move->Distance > 0));
	if (bAim)
	{
		const bool bShot = Kind == EGhostAction::Shoot || (!Move->Hits.IsEmpty() && Move->Hits[0].Shape == EGhostHitShape::Spell);
		if (Move->WaveRange>0.f)
		{
			Target = Targeting ? Targeting->GetLockedTarget() : nullptr;
			AttackDirection = Character->GetControlRotation().Vector().GetSafeNormal2D();
		}
		else if (IsValid(ForcedTarget)) Target = ForcedTarget;
		else SelectTarget(bShot);
		if (Pushed > 0.f) PreparePursuit(PreviousTarget.Get(), Pushed);
		if (bShot) AttackDirection = Character->GetControlRotation().Vector().GetSafeNormal2D();
		if (Target.IsValid()) AttackDirection = (Target->GetActorLocation() - Character->GetActorLocation()).GetSafeNormal2D();
		if (AttackDirection.IsNearlyZero()) AttackDirection = Character->GetActorForwardVector();
	}
	if (Approach && Approach->Enabled() && Target.IsValid() && Set->ChaseGap > 0 && Move->WaveRange<=0.f && !bReaction && (Pushed <= 0 || bPursuing) &&
		(Kind == EGhostAction::Rise || (bAim && !Move->Hits.IsEmpty() && !Move->Warp.bEnabled &&
		Move->RetreatDistance <= 0 && Move->TravelDelay <= 0 && Move->Distance >= 0 && Move->Distance <= 130 &&
		(Kind == EGhostAction::Strike || Kind == EGhostAction::Launcher || Kind == EGhostAction::AirStrike))))
	{
		const float Limit = FMath::Max(Playing.Distance, FMath::Min(130.f, Set->PursuitLimit));
		Approach->Track(Limit);
		Playing.Distance = 0.f;
	}
	if (Kind == EGhostAction::Dodge && Approach && Approach->Enabled() && SelectedSet() && SelectedSet()->GroundLight == TEXT("Fist.JabL"))
		Playing.Distance = FMath::Clamp(Playing.Distance,180.f,240.f);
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
	if (bCounter)
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Counter(*this);
	ClearCounter();
	bCounterDive = bContinueDive || (bCounter && Kind == EGhostAction::DiveStart);
	if (bCounterDive && Kind == EGhostAction::DiveLand)
	{
		for (auto& Hit : Playing.Hits)
		{
			Hit.ShakeScale *= 1.5f;
			Hit.HitStop += .025f;
		}
	}
	if (Kind == EGhostAction::DiveLoop)
	{
		const FName Section = Montage->GetSectionName(0);
		Anim->Montage_SetNextSection(Section, Section, Montage);
	}
	if (Move->DrawFrame >= 0 && Frame >= Move->DrawFrame) SetDrawn(true);
	bOrbitDiveTarget = Kind == EGhostAction::DiveStart && bCarryTarget;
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
		if (Chain) Chain->Cancel();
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
			// Give the blade pass its own window before starting the downward impulse.
			if (Set->OrbitProfile)
			{
				SetHang(0);
				Movement->Velocity.Z = 0.;
			}
			// A directional plunge can reacquire a different lock after the previous hit.
			else BeginDive(Move->VerticalSpeed, bCarryTarget && Target == PreviousTarget);
		}
		else if (bOrbitDive)
		{
			BeginDive(Move->VerticalSpeed, bCarryOrbitDive);
		}
		else if (Kind == EGhostAction::Shoot && Move->bAir && Move->VerticalSpeed < 0.f)
		{
			SetHang(0.f);
			Movement->Velocity.Z = Move->VerticalSpeed;
		}
		if (!bWarped && Move->RetreatDistance > 0.f)
			Dash(-AttackDirection, Move->RetreatDistance, Move->TravelDelay, nullptr);
		else if (!bWarped && Move->TravelDelay <= 0.f)
			BeginStep(*Move);
	}
	if (FX) FX->Start(*Move, bWarped ? Warp->GetTravelDistance() : Move->Distance,
		bPerfectDodge ? &Set->PerfectDodge : nullptr);
	Telegraph = Set->bBriar ? nullptr : AGhostCombatProjectile::Windup(*this);
	UGhostCombatRecorder::BeginAttack(*this);
	OnMoveStarted.Broadcast(ID);
	if (bPerfectDodge) OnPerfectDodge.Broadcast();
	return true;
}

void UGhostCombatComponent::FinishMove(bool bChain)
{
	if (Chain && Chain->Pulling())
	{
		Chain->Cancel();
		SetHang(0);
	}
	if (Approach)
	{
		Approach->Cancel();
		Approach->Track(0.f);
	}
	if (!bChain && BladeHeat) BladeHeat->Close();
	if (!bChain) GuardPressedAt = -1.;
	if (!Active) return;
	if (Telegraph.IsValid()) Telegraph->Destroy();
	Telegraph.Reset();
	const FName ID = Active->ID;
	const float Blend = Active->BlendOut;
	Active = nullptr;
	bPerfectDodge = false;
	if (Warp) Warp->Stop();
	if (FX) FX->EndSwing();
	StopStep();
	PushedDistance = 0.f;
	bPursuing = false;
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
	if (Chain) Chain->Cancel();
	ResetDirection();
	ClearCounter();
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
	++ResetSerial;
	if (auto* Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>()) Recorder->ResetInputs();
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->Reset();
	if (auto* Briar = GetOwner()->FindComponentByClass<UGhostBriarComponent>()) Briar->Reset();
	if (Chain) Chain->Reset();
	if (BladeHeat) BladeHeat->Reset();
	if (auto* Orbit = GetOwner()->FindComponentByClass<UGhostOrbitBladeComponent>()) Orbit->ResetBlades();
	LastWindow = INDEX_NONE;
	LastPush = 0.f;
	InterruptMove();
	if (Equipment) Equipment->ResetSelection();
	if (auto* Mark = Character->FindComponentByClass<UGhostGravityMarkComponent>()) Mark->Clear();
	GravityImmuneUntil = 0;
	if (auto* Wounds = Character->FindComponentByClass<UGhostWoundComponent>()) Wounds->Clear();
	AGhostCombatProjectile::Clear(*GetWorld(), Character);
	if (Targeting) Targeting->ResetLock();
	if (Poise) Poise->ResetPoise();
	if (FX) FX->Reset();
	if (Warp) Warp->Stop();
	StunRemaining = Frame = 0;
	bAirDodged = bLaunchDown = bHeavyDown = bWasAir = bChase = false;
	AirHits = AirVolleys = 0;
	AttackDirection = FVector::ZeroVector;
	OnCombatReset.Broadcast();
}

void UGhostCombatComponent::SetHang(float Duration, float Speed)
{
	if (!Movement) return;
	HangRemaining = Duration;
	Movement->GravityScale = Duration > 0 ? .12f * NormalGravity : NormalGravity;
	if (Duration > 0) Movement->Velocity.Z = Speed;
}

void UGhostCombatComponent::ReleaseJuggle()
{
	SetHang(0.f);
	// Keep any existing descent, but discard the upward nudge from the last juggle.
	Movement->Velocity.Z = FMath::Min(0., Movement->Velocity.Z);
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
	Duration *= GhostFeedback::HitStopScale();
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
	FrozenUntil = GetWorld()->GetAudioTimeSeconds() + FreezeRemaining;
}

void UGhostCombatComponent::Thaw()
{
	if (!IsFrozen()) return;
	if (Brace)
	{
		if (auto* Anim = Character->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(.08f,Brace);
		Brace = nullptr;
		SetDrawn(false);
		if (Equipment) Equipment->Present(SelectedSet());
	}
	FreezeRemaining = 0;
	Character->GetMesh()->bPauseAnims = bWasPaused;
	Movement->SetComponentTickEnabled(bMovementWasEnabled);
}

void UGhostCombatComponent::ApplyPoise(const FGhostHitWindow& Hit)
{
	if (!Poise || !Poise->Apply(Hit)) return;
	InterruptMove();
	Movement->StopMovementImmediately();
	TryStartMove(Poise->BreakMove);
}

bool UGhostCombatComponent::ReceiveHit(AActor* Attacker, const FGhostHitWindow& Hit)
{
	return ResolveDamage(Attacker, Hit, nullptr);
}

bool UGhostCombatComponent::ResolveDamage(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact)
{
	if (UGhostExecutionComponent::Protected(Character)) return false;
	if (!Health || Health->IsDead() || (Hit.Threat == EGhostThreatType::Normal && Active &&
		(Frame - Active->StartFrame) < Active->InvulnerableSeconds * Active->FPS() * Active->Rate))
		return false;
	ResetDirection();
	ClearCounter();
	LastPush = 0.f;
	float DamageTaken = Hit.Damage;
	if (const auto* Lab = GhostPractice::Active(GetWorld()); Lab && Lab->Health!=0)
		DamageTaken = FMath::Min(DamageTaken,FMath::Max(0.f,Health->Health-1.f));
	Health->TakeHit(DamageTaken);
	if (Health->IsDead() && BladeHeat) BladeHeat->Reset();
	if (auto* Orbit = GetOwner()->FindComponentByClass<UGhostOrbitBladeComponent>()) Orbit->ResetBlades();
	if (Health->IsDead())
	{
		InterruptMove();
		Movement->StopMovementImmediately();
		if (MoveSet)
			if (const FName* Death = MoveSet->Reactions.Moves.Find(EGhostReactionType::Death)) TryStartMove(*Death);
		OnReceivedHit.Broadcast(Attacker, DamageTaken);
		Freeze(Hit.HitStop);
		return true;
	}
	if (Poise || Hit.Shape == EGhostHitShape::Shot || Hit.bLowStagger ||
		(Active && FGhostThreat::IsSpecialAttack(Character)))
	{
		ApplyPoise(Hit);
		OnReceivedHit.Broadcast(Attacker, DamageTaken);
		return true;
	}
	InterruptMove();
	StunRemaining = FMath::Max(StunRemaining, Hit.Stun);
	ResolveReaction(Attacker, Hit, Contact);
	OnReceivedHit.Broadcast(Attacker, DamageTaken);
	Freeze(Hit.HitStop);
	return true;
}

bool UGhostCombatComponent::ApplyHit(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, uint32 CastSerial, bool bFirst, bool bSecondary, float Fraction, FGhostGuardResult* GuardResult)
{
	AActor* Other = Contact.Victim;
	auto* Victim = Other->FindComponentByClass<UGhostCombatComponent>();
	if (!Victim || Victim == this || Other->IsA<AGhostCharacter>() == Character->IsA<AGhostCharacter>()) return false;
	if (auto* Guard = Other->FindComponentByClass<UGhostGuardComponent>(); Guard && Guard->Block(Contact,Hit,Fraction,GuardResult))
	{
		// A stance can break without taking damage. The defender already gets
		// OnGuardImpact, while the attacker's view needs the distinct break cue.
		if (Guard->IsBroken())
		{
			const bool bAttackingPlayer = Character->IsPlayerControlled();
			if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>())
				Time->Shatter(bAttackingPlayer ? *this : *Victim);
			if (bAttackingPlayer)
				if (auto* Camera = Character->FindComponentByClass<UGhostCombatFeedbackComponent>())
					Camera->BreakContact(Contact.ImpactPoint, Other);
		}
		// The contact is spent without awarding a hit. Detached attacks track victims separately.
		if (!CastSerial && Trace) Trace->MarkResolved(Contact.HitIndex,Other);
		return false;
	}
	const auto* SourceMontage = Montage.Get();
	const bool bProtected = Victim->Poise && !Victim->Poise->IsBroken();
	FGhostResolvedHit Resolved;
	Resolved.Contact = Contact;
	Resolved.Profile = Hit.Presentation;
	Resolved.Ignition = Hit.Ignition;
	Resolved.AttackSerial = CastSerial ? CastSerial : AttackSerial;
	const bool bDetached = bSecondary || (CastSerial && (!Active || CastSerial != AttackSerial));
	auto& Cue = Resolved.Cue;
	if (Hit.Presentation) Cue = Hit.Presentation->Cue;
	else Cue.Stop = Hit.HitStop;
	if (Hit.Ignition>0)
	{
		Cue.Weapon = EGhostWeaponFeel::Ember;
		Cue.Tint = FLinearColor(1.f,.115f,.005f);
	}
	if (Hit.SwingSide != 0.f) Cue.Side = Hit.SwingSide;
	Cue.Strength *= Hit.PresentationScale;
	if (bCounterDive && !bDetached)
	{
		Cue.bCounter = true;
		Cue.Strength *= 1.25f;
	}
	FGhostHitWindow Damage = Hit;
	Damage.HitStop = Cue.Stop;
	if (Hit.Ignition && Damage.PoiseDamage<0.f && Victim->Poise)
	{
		const float Base = Damage.Damage/(1.f+.15f*Hit.Ignition);
		Damage.PoiseDamage = Base*Victim->Poise->StandardDamageScale*(Playing.bSpendAll ? 1.f+.1f*Hit.Ignition : 1.f);
	}
	auto* Wounds = Hit.Wound == EGhostWoundAction::None ? nullptr : Other->FindComponentByClass<UGhostWoundComponent>();
	if (Wounds && Hit.Wound == EGhostWoundAction::Detonate)
	{
		constexpr float Bonus[] = {0,10,24,45};
		constexpr float Break[] = {0,4,9,16};
		Resolved.WoundStacks = Wounds->Stacks();
		Damage.Damage += Bonus[Resolved.WoundStacks];
		Damage.PoiseDamage += Break[Resolved.WoundStacks];
		if (Resolved.WoundStacks == 3)
		{
			Cue.Strength *= 1.22f;
			Cue.SlowSeconds = FMath::Max(.15f,Cue.SlowSeconds);
		}
	}
	if (!Victim->ResolveDamage(Character, Damage, &Contact)) return false;
	if (Wounds)
	{
		if (Hit.Wound == EGhostWoundAction::Apply && !Victim->Health->IsDead())
			Wounds->Mark(Character,Resolved.AttackSerial,ActiveSet);
		else Wounds->Clear();
	}
	Resolved.bKilled = Victim->Health->IsDead();
	Resolved.bBrokePoise = !Resolved.bKilled && bProtected && Victim->Poise->IsBroken();
	Resolved.bArmored = !Resolved.bKilled && bProtected && !Resolved.bBrokePoise;
	// Keep V2's short attacker-only stop against live super armor. A longer
	// stop here would also extend the player's held clash pose.
	if (bSecondary) Cue.Stop = 0.f;
	if (Resolved.bArmored) Cue.Stop = FMath::Min(Cue.Stop, Hit.HitStop);
	if (!bDetached && (!Active || Montage.Get() != SourceMontage)) return true;
	Resolved.bFirstInWindow = bDetached ? bFirst : !PresentedWindows.Contains(Contact.HitIndex);
	if (!bDetached) PresentedWindows.Add(Contact.HitIndex);
	LastWindow = Victim->LastWindow = Contact.HitIndex;
	LastPush = Victim->LastPush;
	if (!bDetached && Active->Action == EGhostAction::Strike && !Active->bAir && Target.Get() == Other)
		PushedDistance += LastPush;
	if (Hit.Impact)
	{
		const auto* Tuning = Hit.Impact->BoneImpactOverrides.Find(Contact.MoveID);
		const auto& Settings = Tuning ? *Tuning : Hit.Impact->BoneImpact;
		if (Victim->BoneImpact) Victim->BoneImpact->PlayImpact(Contact, Settings, false, &Resolved);
		if (BoneImpact) BoneImpact->PlayImpact(Contact, Settings, true, &Resolved);
	}
	if (auto* Flash = Other->FindComponentByClass<UGhostHitFlashComponent>())
		Flash->Flash(Resolved,Hit.Impact ? Hit.Impact->FlashOpacity : 1.f);
	if (FX) FX->Impact(Resolved, Hit.Impact);
	OnContact.Broadcast(Contact);
	OnNativeContact.Broadcast(Contact);
	if (bDetached)
	{
		// A projectile cannot confirm or freeze an unrelated action after a swap.
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Impact(*this, Resolved);
		OnResolvedHit.Broadcast(Resolved);
		Victim->OnResolvedHit.Broadcast(Resolved);
		OnHit.Broadcast(Other, Damage.Damage);
		return true;
	}
	if (!Active || Montage.Get() != SourceMontage) return true;
	if (!bConfirmed)
	{
		if (Active->Action == EGhostAction::Launcher &&
			(bStandaloneLaunch ? bLaunchDown && MovePress == LaunchPress : bHeavyDown && MovePress == HeavyPress) && Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			bChase = true;
			Target = Victim->Character;
		}
		else if (Active->Action == EGhostAction::Shoot && Active->bAir && Active->VerticalSpeed >= 0.f && AirVolleys < 2 &&
			Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			++AirVolleys;
			SetHang(.38f, 15.f);
			Victim->SetHang(.38f, 15.f);
			Target = Victim->Character;
		}
		else if (Active->Action == EGhostAction::AirStrike && Chain && Chain->IsAnchor(Victim->Character.Get()) &&
			Movement->IsFalling() && Target.Get() == Other)
		{
			// A grounded boss supports only the attacker's juggle. Never lift or stall the boss.
			if (HasAirStrikeRemaining() && !Victim->Health->IsDead()) SetHang(.48f, 25.f);
			else ReleaseJuggle();
		}
		else if (Active->Action == EGhostAction::AirStrike && Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			// A late tap or weapon swap can spend the last strike on a chain opener.
			if (HasAirStrikeRemaining())
			{
				const float Correction = FMath::Clamp(float(Other->GetActorLocation().Z - Character->GetActorLocation().Z), -40.f, 40.f);
				SetHang(.48f, 25.f + Correction);
				Victim->SetHang(.48f, 25.f - Correction);
			}
			else
			{
				ReleaseJuggle();
				Victim->ReleaseJuggle();
			}
			Target = Victim->Character;
		}
	}
	bConfirmed = true;
	if (Resolved.bFirstInWindow) Freeze(Cue.Stop);
	if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Impact(*this, Resolved);
	OnResolvedHit.Broadcast(Resolved);
	Victim->OnResolvedHit.Broadcast(Resolved);
	OnHit.Broadcast(Other, Damage.Damage);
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
	SampleTick = GFrameCounter;
	SampleStart = From;
	Frame = Anim->Montage_GetPosition(Montage) * M.FPS();
	if (BladeHeat) BladeHeat->Advance(*this);
	UpdatePursuit();
	if (Approach) Approach->Align(*this, Delta);
	const float StepFrame = M.StartFrame + M.TravelDelay * M.FPS() * M.Rate;
	if (M.TravelDelay > 0.f && From < StepFrame && Frame >= StepFrame) BeginStep(M);
	if (M.DrawFrame >= 0 && From < M.DrawFrame && Frame >= M.DrawFrame) SetDrawn(true);
	if (M.SheatheFrame >= 0 && From < M.SheatheFrame && Frame >= M.SheatheFrame) SetDrawn(false);
	if (FX) FX->Sample(M, From, Frame, bDrawn);
	for (int32 I = 0; I < M.Hits.Num(); ++I)
	{
		const auto& Hit = M.Hits[I];
		if (Frame < Hit.Start || CastWindows.Contains(I)) continue;
		if (Hit.Shape == EGhostHitShape::Wave && BladeHeat)
		{
			CastWindows.Add(I);
			BladeHeat->Fire(*this,Hit);
			continue;
		}
		if (Hit.Shape != EGhostHitShape::Spell) continue;
		CastWindows.Add(I);
		if (ActiveSet->bBriar)
		{
			if (auto* Briar = GetOwner()->FindComponentByClass<UGhostBriarComponent>()) Briar->Release(*this,I);
		}
		else AGhostCombatProjectile::Release(*this, I);
		if (!Active || IsFrozen()) return;
	}
	if (Pending.Input == EGhostCommand::None && !bShootDown && M.Branches.ContainsByPredicate([&](const auto& Branch)
		{ return Branch.Technique == EGhostTechnique::Pause && From < Branch.Start && Frame >= Branch.Start; }))
		OnPauseWindow.Broadcast();

	if (!M.Hits.IsEmpty())
	{
		if (Character->IsPlayerControlled() && Frame < M.Hits[0].Start)
		{
			if (Warp && Warp->GetTravelDistance() > 0.f) AttackDirection = Warp->GetAimDirection();
			const float Yaw = FMath::FixedTurn(Character->GetActorRotation().Yaw, AttackDirection.Rotation().Yaw, 960.f*Delta);
			Character->SetActorRotation(FRotator(0,Yaw,0));
		}
		if (auto* Resolver = GetWorld()->GetSubsystem<UGhostClashSubsystem>())
		{
			Resolver->Sample(*this, From);
			return;
		}
	}
	FinishMoveTick(From);
}

void UGhostCombatComponent::FinishMoveTick(float From)
{
	const auto& M = *Active;
	if (IsFrozen() || Consume(From)) return;
	// Continuous fire may chain at a real branch, but never reserves the manual input buffer.
	if (bShootDown && M.Action == EGhostAction::Shoot && Pending.Input == EGhostCommand::None &&
		M.Branches.ContainsByPredicate([&](const auto& Branch)
			{ return Branch.Technique == EGhostTechnique::Normal && Branch.Command == EGhostCommand::Shoot && Frame >= Branch.Start && From <= Branch.End; }))
	{
		Pending = { EGhostCommand::Shoot, M.BufferSeconds, HeavyPress, FVector::ZeroVector, EGhostTechnique::Normal, true };
		if (Consume(From)) return;
	}
	if (M.Action == EGhostAction::Charge && !M.PartialRelease.IsNone())
	{
		if (!bHeavyDown || MovePress != HeavyPress)
		{
			const float Elapsed = (Frame-M.StartFrame)/(M.FPS()*M.Rate);
			const FName Next = Elapsed+.0001f >= .85f ? M.FollowUp : Elapsed+.0001f >= .35f ? M.PartialRelease : M.TapMove;
			if (!StartMove(ActiveSet,Next)) InterruptMove();
		}
		else if (Frame>=M.EndFrame)
		{
			if (auto* Anim = Character->GetMesh()->GetAnimInstance()) Anim->Montage_Pause(Montage);
		}
		return;
	}
	if (M.Action == EGhostAction::Charge && (!bHeavyDown || MovePress != HeavyPress || Frame >= M.EndFrame))
	{
		const FName Release = Frame >= M.EndFrame && bHeavyDown && MovePress == HeavyPress ? M.FollowUp : M.TapMove;
		if (!StartMove(ActiveSet, Release)) InterruptMove();
		return;
	}
	if (Frame >= M.EndFrame && M.Action != EGhostAction::DiveLoop)
	{
		UGhostCombatRecorder::EndAttack(*this);
		if (M.Action == EGhostAction::Reaction && !M.FollowUp.IsNone() && StartMove(ActiveSet,M.FollowUp)) return;
		if (M.Action == EGhostAction::DiveStart && StartMove(ActiveSet, M.FollowUp)) return;
		FinishMove(false);
	}
}

void UGhostCombatComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (UGhostExecutionComponent::Occupied(Character)) return;
	if (bPerfectDodge && (Health->IsDead() || !Character->IsPlayerControlled())) InterruptMove();
	if (IsFrozen())
	{
		if (FreezeStarted == GFrameCounter) return;
		Character->GetMesh()->bPauseAnims = true;
		const double Left = FrozenUntil - GetWorld()->GetAudioTimeSeconds();
		if (Left > 1.e-6)
		{
			FreezeRemaining = float(Left);
			return;
		}
		Thaw();
		Delta = 0.f;
	}
	if (Chain) Chain->Advance(*this,Delta);
	if (Approach && Approach->Running()) Approach->Advance(*this,Delta);
	if (CounterRemaining > 0.f && Delta > 0.f &&
		(CounterRemaining -= GetWorld()->GetTime().GetDeltaRealTimeSeconds()) <= 0.f) ClearCounter();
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
	if (bWasAir && Movement->IsMovingOnGround())
	{
		if (Chain) Chain->Land();
		bAirDodged = false;
		AirHits = AirVolleys = 0;
		if (!Active || !Active->bUninterruptible) Target.Reset();
		SetHang(0);
		if (Active && (Active->Action == EGhostAction::DiveStart || Active->Action == EGhostAction::DiveLoop))
		{
			const auto* Loop = Active->Action == EGhostAction::DiveStart ? ActiveSet->Find(Active->FollowUp) : Active;
			if (!Loop || !StartMove(ActiveSet, Loop->FollowUp)) InterruptMove();
		}
		else if (Active && Active->bAir && !Active->bUninterruptible)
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
		else if (!Active) Consume(Frame);
	}
	// A held trigger outlives the short tap buffer, including when pressed during a melee windup.
	if (bShootDown && !IsStunned() && Pending.Input == EGhostCommand::None &&
		(!Active || (Active->Action != EGhostAction::Shoot && Active->LinkFrom >= 0 && Frame >= Active->LinkFrom)))
		QueueCommand(EGhostCommand::Shoot, true);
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
		for (const auto& Branch : Active->Branches)
			if (Branch.Technique == EGhostTechnique::Pause)
				Windows += FString::Printf(TEXT(" pause %d-%d"), Branch.Start, Branch.End);
		if (bPerfectDodge) Windows += TEXT(" PERFECT DODGE");
	}
	if (Pending.Technique != EGhostTechnique::Normal)
		Windows += TEXT(" ") + UEnum::GetValueAsString(Pending.Technique);
	if (CanCounter()) Windows += FString::Printf(TEXT(" COUNTER %.2f"), CounterRemaining);
	if (bWasAir) Windows += FString::Printf(TEXT(" air %d/%d + %d/2"), AirHits, MaxAirHits, AirVolleys);
	const auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>();
	Windows += FString::Printf(TEXT(" window %d slide %.0fcm time %.2fx"), LastWindow, LastPush, Time ? Time->Rate() : 1.f);
	return FString::Printf(TEXT("%s f%.1f | %s %.0fms | %s%s%s | stun %.2f stop %.2f"),
		*CurrentMove().ToString(), Frame, *UEnum::GetValueAsString(Pending.Input), Pending.Remaining*1000,
		*Windows, bConfirmed ? TEXT(" HIT") : TEXT(""), bAirDodged ? TEXT(" air dodge used") : TEXT(""),
		StunRemaining, FreezeRemaining);
}
