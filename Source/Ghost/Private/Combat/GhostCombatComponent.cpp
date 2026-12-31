#include "Combat/GhostCombatComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Training/GhostQuickTraining.h"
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
#include "Characters/GhostHordeFighter.h"
#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostRivalCharacter.h"
#include "Feedback/GhostRivalVisualComponent.h"
#include "AI/GhostHordeDirector.h"
#include "Training/GhostGymGameMode.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostWoundComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Combat/GhostSparringComponent.h"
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
	// Install only on ordinary melee actors. Bosses already own a distinct default subobject.
	if (!Poise && Character->IsA<AGhostEnemyCharacter>() && !Character->IsA<AGhostBossCharacter>() &&
		!Character->IsA<AGhostRivalCharacter>() && !Character->IsA<AGhostRangedEnemyCharacter>())
	{
		MeleePoise = NewObject<UGhostPoiseComponent>(Character);
		MeleePoise->ConfigureMelee();
		MeleePoise->RegisterComponent();
		SetMeleePoiseEnabled(true);
		if (!Character->IsA<AGhostHordeFighter>())
		{
			Sparring = NewObject<UGhostSparringComponent>(Character);
			Sparring->RegisterComponent();
		}
	}
}

void UGhostCombatComponent::SetMeleePoiseEnabled(bool bEnabled)
{
	if (!MeleePoise || bEnabled == UsesMeleePoise()) return;
	if (Sparring) Sparring->Reset();
	MeleePoise->ResetPoise();
	Poise = bEnabled ? MeleePoise.Get() : nullptr;
	bTookOpeningHit = bMeleeSwing = bShortReaction = false;
	MeleeOutcome = EGhostMeleeOutcome::None;
}

float UGhostCombatComponent::EnemyPoiseRatio() const { return Poise ? Poise->GetRatio() : 1.f; }
bool UGhostCombatComponent::IsMeleeBroken() const { return UsesMeleePoise() && Poise->IsBroken(); }
bool UGhostCombatComponent::IsDefenseBroken() const
{
	if (UsesMeleePoise()) return IsMeleeBroken();
	const auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>();
	return Guard && Guard->IsBroken();
}

float UGhostCombatComponent::PressureLeft() const { return IsMeleeBroken() ? Poise->TimeLeft() : 0.f; }

bool UGhostCombatComponent::HasAttackArmor() const
{
	return Poise && !Poise->IsBroken() && (!UsesMeleePoise() || bMeleeSwing);
}

bool UGhostCombatComponent::ResistsControl() const
{
	return Poise && (!UsesMeleePoise() || bMeleeSwing || Poise->IsRecovering());
}

void UGhostCombatComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	CancelCounterShift();
	if (AirReleaseElapsed >= 0.f || AirPartner.IsValid()) EndAirMotion();
	if (Movement && Character && Character->GetMesh()) Thaw();
	Super::EndPlay(Reason);
}

bool UGhostCombatComponent::IsStunned() const
{
	return StunRemaining > 0 || (Poise && Poise->IsBroken()) || (Health && Health->IsDead());
}

bool UGhostCombatComponent::IsBusy() const
{
	return Active || IsCounterShifting() || Change.Requested() || (Chain && Chain->Pulling()) ||
		(Approach && Approach->Running()) || IsStunned() || IsFrozen() || UGhostExecutionComponent::Occupied(GetOwner());
}

UGhostMoveSetDataAsset* UGhostCombatComponent::SelectedSet() const
{
	return Equipment ? Equipment->Selected() : MoveSet.Get();
}

void UGhostCombatComponent::SelectWeaponSilently(int32 Direction)
{
	if (!Equipment || IsStunned() || UGhostExecutionComponent::Occupied(Character)) return;
	CancelWeaponChange();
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

bool UGhostCombatComponent::EvadeIncomingAttacks(const FGhostPerfectDodgeSettings& Settings, UGhostCombatComponent*& RedSource)
{
	if (!Character->IsPlayerControlled() || Settings.WindowSeconds <= 0.f) return false;

	// Query live moves only on dodge start. A cancelled montage can never leave a stale threat.
	bool bEvaded = AGhostCombatProjectile::EvadeWaves(*this,Settings.WindowSeconds);
	const auto* Locked = Targeting ? Targeting->GetLockedTarget() : nullptr;
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
	{
		auto* Source = It->Combat.Get();
		if (!Source || !Source->Active || Source->IsChasingMiss() || Source->Active->Hits.IsEmpty() || !Source->Montage ||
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
				// Resolve every overlapping threat but only travel once, preferring the lock.
				if (!RedSource || *It == Locked || (RedSource->Character != Locked &&
					Character->GetSquaredDistanceTo(*It) < Character->GetSquaredDistanceTo(RedSource->Character)))
					RedSource = Source;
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

bool UGhostCombatComponent::StartMove(UGhostMoveSetDataAsset* Set, FName ID, bool bCounter, bool bLinkedInput, ACharacter* ForcedTarget, bool bSwapEntry, UAnimSequence* ReactionClip,
	float ReactionStart, float ReactionDuration)
{
	if (!Set || !Movement || !Health || UGhostExecutionComponent::Occupied(Character)) return false;
	if (Health->IsDead() && Set->Reactions.Moves.FindRef(EGhostReactionType::Death) != ID) return false;
	const FGhostMoveDefinition* Move = Set->Find(ID);
	auto* Anim = Character->GetMesh()->GetAnimInstance();
	if (!Move || !Move->Animation || !Anim || Move->FPS() <= 0 || Move->Rate <= 0) return false;
	const EGhostAction Kind = Move->Action;
	const bool bReaction = Kind == EGhostAction::Reaction;
	const bool bGuardCut = bGuardDown && !Active && bLinkedInput && ID == Set->GroundLight &&
		ID == TEXT("Katana.Ground.Light01");
	const bool bAir = Movement->IsFalling();
	if (!bReaction && (IsCounterShifting() || IsStunned() || IsFrozen() || Move->bAir != bAir)) return false;
	if (Kind == EGhostAction::Dodge && bAir && bAirDodged) return false;
	const bool bCarryTarget = Active && (((Active->Action == EGhostAction::AirStrike || Active->Action == EGhostAction::Shoot) && bConfirmed) ||
		Active->Action == EGhostAction::Rise);
	const bool bOrbitDive = Set->OrbitProfile && Kind == EGhostAction::DiveLoop && Active &&
		Active->Action == EGhostAction::DiveStart;
	const bool bCarryOrbitDive = bOrbitDive && (bConfirmed || bOrbitDiveTarget);
	const bool bContinueDive = Active && bCounterDive && (Kind == EGhostAction::DiveLoop || Kind == EGhostAction::DiveLand);
	if (ActiveSet && ActiveSet != Set) SetDrawn(false);
	const float Pushed = bLinkedInput && bConfirmed ? PushedDistance : 0.f;
	const auto PreviousTarget = Target;
	// A hit on a bystander cannot authorize holding whichever opponent is
	// selected next. Only continue a launch, tether/volley or existing pair.
	const bool bCarryAir = (Active && Active->Action == EGhostAction::Rise) || HangRemaining > 0.f ||
		(AirPartner.IsValid() && AirPartner->Character.Get() == PreviousTarget.Get());
	const bool bAxeStart = Kind == EGhostAction::DiveStart && Move->AxeSlam != EGhostAxeSlam::None;
	const bool bAxePhase = Active && Active->AxeSlam != EGhostAxeSlam::None && Move->AxeSlam == Active->AxeSlam &&
		(Kind == EGhostAction::DiveLoop || Kind == EGhostAction::DiveLand);
	const bool bTransferBreak = bSwapEntry && !bCarriedBreak && CanBreakLink();
	const bool bOpening = bLinkedInput && !bSwapEntry && ForcedTarget && Approach &&
		Approach->OpeningTarget(*this,*Set,ID,ForcedTarget) == ForcedTarget;
	const bool bKeepBreak = bTransferBreak || (bAxePhase && CanBreakLink());
	const FName IncomingRoute = bSwapEntry && !bAxeStart ? ResolveSwapRoute(*Set, bAir) : NAME_None;
	UAnimMontage* Preview = bSwapEntry ? Change.Preview.Get() : nullptr;
	if (bSwapEntry) Change = {};
	const auto* Chased = ChasedVictim.Get();
	const bool bConfirmedChase = Chased && Chased->Character.Get() == PreviousTarget.Get() &&
		Chased->ResetSerial == ChasedReset && Chased->Movement->IsFalling();
	const bool bCarryAxe = bConfirmedChase || (bCarryAir && (!Active || Active->Action != EGhostAction::Rise)) ||
		(!Active && Chain && Chain->IsAnchor(PreviousTarget.Get()));
	const bool bDropTogether = bAxePhase && Kind == EGhostAction::DiveLoop && Move->AxeSlam == EGhostAxeSlam::Heavy &&
		AirPartner.IsValid() && AirPartner->Character.Get() == PreviousTarget.Get();
	if (Character->IsPlayerControlled())
		if (auto* Guard = Character->FindComponentByClass<UGhostGuardComponent>()) Guard->ClearResistance();
	if (bGuardDown)
	{
		if (!bAir && (Kind == EGhostAction::Strike || Kind == EGhostAction::Launcher ||
			Kind == EGhostAction::Shoot || Kind == EGhostAction::Charge)) LeaveStanceForAction();
		else ReleaseGuard();
	}
	GuardLink = {};
	const bool bPursuitLink = IsChasingMiss() && ID == PursuitCut;
	FinishMove(true);
	DelayedRise = {};
	ChasedVictim.Reset();
	ActiveSet = Set;
	if (Equipment)
		Equipment->Present(Kind == EGhostAction::Dodge || bReaction ? SelectedSet() : Set);
	++AttackSerial;
	PresentedWindows.Reset();
	CastWindows.Reset();
	Playing = *Move;
	// A raised blade starts closer to contact. Keep all authored sweep keys,
	// but leave room for the local hit stop between two fast punches.
	if (bGuardCut) Playing.Rate *= 1.35f;
	if (bReaction && ReactionClip)
	{
		Playing.Animation = ReactionClip;
		if (ReactionDuration > 0.f)
		{
			Playing.EndFrame = FMath::Max(1,ReactionClip->GetNumberOfSampledKeys()-1);
			Playing.StartFrame = FMath::Clamp(FMath::RoundToInt(ReactionStart * Playing.FPS()),0,int32(Playing.EndFrame)-1);
			Playing.Rate = (Playing.EndFrame-Playing.StartFrame) / (Playing.FPS()*ReactionDuration);
			Playing.BlendIn = .035f;
			Playing.BlendOut = .075f;
			Playing.FollowUp = NAME_None;
		}
	}
	Move = Active = &Playing;
	bSwapStrike = bSwapEntry && !bAxeStart;
	SwapRoute = IncomingRoute;
	bCarriedBreak = bTransferBreak;
	if (bSwapStrike) AddSwapBranches(*Set);
	if (!bAxePhase) AxeCutTarget.Reset();
	if (bAxeStart) PrepareAxeSlam();
	Frame = float(Move->StartFrame);
	if (BladeHeat && Move->ID == Set->WaveCharge) BladeHeat->BeginCharge();
	bConfirmed = bChase = false;
	Trace->ResetAttack();
	const bool bAim = !bReaction && Character->IsA<AGhostCharacter>() &&
		(!Move->Hits.IsEmpty() || bAxeStart || (Kind == EGhostAction::DiveStart && Move->Distance > 0));
	if (bAim)
	{
		const bool bShot = Kind == EGhostAction::Shoot || (!Move->Hits.IsEmpty() && Move->Hits[0].Shape == EGhostHitShape::Spell);
		if (Move->WaveRange>0.f)
		{
			Target = Targeting ? Targeting->GetLockedTarget() : nullptr;
			AttackDirection = Character->GetControlRotation().Vector().GetSafeNormal2D();
		}
		else if (ID == Set->LandingLight)
		{
			// Never acquire a bystander when the airborne target disappeared.
			Target = ForcedTarget;
			if (!Target.IsValid())
			{
				Playing.Warp.bEnabled = false;
				Playing.Distance = 0.f;
			}
		}
		else if (bAxePhase && PreviousTarget.IsValid()) Target = PreviousTarget;
		else if (IsValid(ForcedTarget)) Target = ForcedTarget;
		else SelectTarget(bShot);
		if (bAxeStart && Target.IsValid() && Playing.Distance > 0.f)
		{
			const float Gap = Character->GetSimpleCollisionRadius() + Target->GetSimpleCollisionRadius() + Move->ApproachGap;
			Playing.Distance = FMath::Clamp(float(Character->GetHorizontalDistanceTo(Target.Get())) - Gap, 0.f, Playing.Distance);
		}
		if (!bOpening && Pushed > 0.f) PreparePursuit(PreviousTarget.Get(), Pushed);
		if (bShot) AttackDirection = Character->GetControlRotation().Vector().GetSafeNormal2D();
		if (Target.IsValid()) AttackDirection = (Target->GetActorLocation() - Character->GetActorLocation()).GetSafeNormal2D();
		if (AttackDirection.IsNearlyZero()) AttackDirection = Character->GetActorForwardVector();
	}
	if (bOpening) Approach->TrackOpening(*this);
	else if (Approach && Approach->Enabled() && Target.IsValid() && Set->ChaseGap > 0 && Move->WaveRange<=0.f && !bReaction && (Pushed <= 0 || bPursuing) &&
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
	const bool bPreview = Preview && Anim->Montage_IsActive(Preview);
	Montage = bPreview ? Preview : nullptr;
	if (!bPreview && bAim && Warp) Montage = Warp->TryPlay(*Move, Target.Get(), AttackDirection);
	const bool bWarped = !bPreview && Montage != nullptr;
	if (!Montage)
		Montage = Anim->PlaySlotAnimationAsDynamicMontage(Move->Animation, TEXT("DefaultSlot"), Move->BlendIn,
			Move->BlendOut, Move->SwingFrame > Move->StartFrame ? Move->WindupRate : Move->Rate, 1, 0.f, Frame / Move->FPS());
	if (!Montage)
	{
		FinishMove(false);
		return false;
	}
	if (bCounter)
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Counter(*this);
	// A failed montage or a cancelled approach must not advance the chain.
	if (!bSwapStrike && (Kind != EGhostAction::Dodge || bAir))
	{
		ResumeLight = 0;
		if (!bAir && Kind == EGhostAction::Strike && Set->LightAt(1))
			for (const auto& Branch : Move->Branches)
				if (Branch.Command == EGhostCommand::Light && Branch.Technique == EGhostTechnique::Normal && !Branch.bRequireHit)
				{
					if (const auto* Next = Set->Find(Branch.Next)) ResumeLight = Next->GroundBeat;
					break;
				}
	}
	if (bKeepBreak) BreakLinkAttack = AttackSerial;
	else ClearBreakLink();
	if (bAxePhase && Kind == EGhostAction::DiveLand && Pending.Input == EGhostCommand::Light &&
		!Pending.bAutomatic && Pending.Remaining >= -UE_SMALL_NUMBER)
	{
		Pending.Remaining = Move->BufferSeconds;
		Pending.bBreakLink = bKeepBreak;
	}
	ClearCounter();
	MeleeOutcome = EGhostMeleeOutcome::None;
	bMeleeSwing = UsesMeleePoise() && !bReaction && !Move->Hits.IsEmpty() &&
		Move->Hits[0].Shape == EGhostHitShape::Fist && !FGhostThreat::IsSpecial(*Move);
	const auto* Rival = Cast<AGhostRivalCharacter>(Character.Get());
	bRetireLinks = false;
	bRivalSwing = Rival && !bReaction && !Move->Hits.IsEmpty() && !FGhostThreat::IsSpecial(*Move);
	if (bRivalSwing && !bPursuitLink)
	{
		// Freeze the phase for this chain. Neither stepping nor crossing half health adds attacks.
		bLatePursuit = Rival->IsSecondPhase();
		PursuitCutsLeft = bLatePursuit ? 2 : 1;
	}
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
	LandingFrame = MAX_uint64;
	LandingTarget.Reset();
	if (Kind == EGhostAction::AirStrike && Character->IsA<AGhostCharacter>())
		StartAirStrike(bCarryAir ? PreviousTarget.Get() : nullptr);
	if (Kind == EGhostAction::Dodge)
	{
		UGhostCombatComponent* RedSource = nullptr;
		bPerfectDodge = EvadeIncomingAttacks(Set->PerfectDodge, RedSource);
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
		if (!IsValid(RedSource) || !BeginCounterShift(*RedSource, true))
			Dash(Dir, Move->Distance, Move->TravelSeconds, Move->StrengthCurve);
	}
	else if (!bReaction)
	{
		Character->ConsumeMovementInputVector();
		if (bAxeStart)
			StartAxeSlam(bCarryAxe && Target == PreviousTarget);
		else if (bAxePhase && Kind == EGhostAction::DiveLoop && Move->AxeSlam != EGhostAxeSlam::Special)
			BeginDive(Move->VerticalSpeed,bDropTogether);
		else if (Kind == EGhostAction::DiveStart)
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

void UGhostCombatComponent::FinishMove(bool bChain, bool bReleaseAir)
{
	ChaseElapsed = -1.f;
	PursuitCut = NAME_None;
	bRivalSwing = false;
	RiseCorrectionLeft = 0.f;
	if (!bChain) CancelWeaponChange();
	// A new action, approach or grapple can take ownership during free fall,
	// when there is no longer an active montage to finish.
	if (AirReleaseElapsed >= 0.f) EndAirMotion();
	if (!bChain) ClearBreakLink();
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
	if (!bChain) GuardPressedAt = -1.;
	if (!Active)
	{
		// A player's broken stance can own root motion without a combat montage.
		StopStep();
		return;
	}
	if (Telegraph.IsValid()) Telegraph->Destroy();
	Telegraph.Reset();
	const FName ID = Active->ID;
	if (ResumeLight && !bSwapStrike && Active->Action == EGhostAction::Strike)
		ResumeUntil = GetWorld()->GetTimeSeconds() + 2.;
	bSwapStrike = bCarriedBreak = false;
	SwapRoute = NAME_None;
	const float Blend = Active->BlendOut;
	if (bReleaseAir)
	{
		AirReleaseElapsed = 0.f;
		AdvanceAirRelease(0.f);
	}
	else if (Active->Action == EGhostAction::AirStrike ||
		(Active->Action == EGhostAction::DiveStart && Active->AxeSlam != EGhostAxeSlam::None)) EndAirMotion();
	if (!bChain || Active->Action == EGhostAction::DiveLand) AxeCutTarget.Reset();
	const bool bLandingTap = Pending.bOnLanding && Active->bAir && Movement->IsFalling();
	bMeleeSwing = bShortReaction = bFastPunchReaction = false;
	PunchRecoilLeft = 0.f;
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
		if (!bLandingTap) Pending = {};
		bConfirmed = bChase = false;
		SetDrawn(false);
		if (!Movement->IsFalling()) Target.Reset();
		if (Equipment) Equipment->Present(SelectedSet());
	}
	ActiveSet = nullptr;
	Trace->ResetAttack();
	OnMoveEnded.Broadcast(ID);
}

void UGhostCombatComponent::RetireFollowUps()
{
	if (IsChasingMiss()) InterruptMove();
	else if (Active) bRetireLinks = true;
}

void UGhostCombatComponent::InterruptMove()
{
	CancelCounterShift();
	ReleaseGuard();
	if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->ClearResistance();
	GuardLink = {};
	bCollectingAttack = false;
	ChasedVictim.Reset();
	ResumeLight = 0;
	LandingFrame = MAX_uint64;
	LandingTarget.Reset();
	if (AirPartner.IsValid()) EndAirMotion();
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
	if (Sparring) Sparring->Reset();
	++ResetSerial;
	ReboundGroundTime = -1.f;
	if (auto* Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>()) Recorder->ResetInputs();
	GuardInputFrame = MAX_uint64;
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
	bTookOpeningHit = false;
	MeleeOutcome = EGhostMeleeOutcome::None;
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
	if (Duration > 0 && UsesMeleePoise() && ResistsControl()) return;
	HangRemaining = Duration;
	Movement->GravityScale = Duration > 0 ? .12f * NormalGravity : NormalGravity;
	if (Duration > 0) Movement->Velocity.Z = Speed;
}

bool UGhostCombatComponent::InAirDescent() const
{
	return Movement && Movement->IsFalling() && (AirHits > MaxHoverStrikes ||
		(AirHits == MaxHoverStrikes && (!Active || Active->Action != EGhostAction::AirStrike)));
}

void UGhostCombatComponent::StartAirStrike(ACharacter* Previous)
{
	// Count a successfully started action once, including a miss. Neither
	// additional contacts nor a new weapon can buy another suspended swing.
	++AirHits;
	HangRemaining = 0.f;
	const bool bHover = AirHits <= MaxHoverStrikes;
	Movement->GravityScale = bHover ? 0.f : .15f * NormalGravity;
	Movement->Velocity.Z = bHover ? 0. : FMath::Min(-75., Movement->Velocity.Z);
	if (Previous && Target.Get() == Previous)
		if (auto* Partner = Previous->FindComponentByClass<UGhostCombatComponent>()) PairAirTarget(*Partner);
}

void UGhostCombatComponent::PairAirTarget(UGhostCombatComponent& Other)
{
	// Only an airborne, controllable victim follows the player's vertical
	// motion. A grounded grapple anchor never becomes a launched target.
	if (!Other.Movement || !Other.Movement->IsFalling() || !Other.Health || Other.Health->IsDead() ||
		Other.ResistsControl() || UGhostExecutionComponent::Protected(Other.Character)) return;
	if (AirPartner.IsValid() && AirPartner.Get() != &Other) return;
	if (Other.AirPartner.IsValid() && Other.AirPartner.Get() != this) return;
	AirPartner = &Other;
	Other.AirPartner = this;
	Other.HangRemaining = 0.f;
	Other.Movement->GravityScale = AirHits <= MaxHoverStrikes || (Active && Active->AxeSlam != EGhostAxeSlam::None)
		? 0.f : .15f * Other.NormalGravity;
	Other.Movement->Velocity.Z = Movement->Velocity.Z;
}

void UGhostCombatComponent::AdvanceAirRelease(float Delta)
{
	// Only the attacker advances the blend. Both movement components sample
	// the same gravity fraction on their next step and keep their own velocity.
	constexpr float Duration = .14f;
	AirReleaseElapsed += Delta;
	if (AirReleaseElapsed >= Duration || !Movement->IsFalling() || IsStunned() ||
		UGhostExecutionComponent::Occupied(Character))
	{
		EndAirMotion();
		return;
	}
	const float Scale = FMath::Lerp(.15f, 1.f, FMath::SmoothStep(0.f, Duration, AirReleaseElapsed));
	Movement->GravityScale = NormalGravity * Scale;
	if (auto* Other = AirPartner.Get(); Other && Other->AirPartner.Get() == this)
		Other->Movement->GravityScale = Other->NormalGravity * Scale;
}

void UGhostCombatComponent::EndAirMotion()
{
	AirReleaseElapsed = -1.f;
	if (auto* Other = AirPartner.Get(); Other && Other->AirPartner.Get() == this)
	{
		Other->AirPartner.Reset();
		// The player's swing still owns its gravity if the target dies or recovers.
		if (!Other->Character->IsA<AGhostCharacter>()) Other->SetHang(0.f);
	}
	AirPartner.Reset();
	SetHang(0.f);
}

bool UGhostCombatComponent::CanLandLight() const
{
	if (!Character || !Character->IsPlayerControlled() || !Movement || !Movement->IsMovingOnGround() ||
		IsStunned() || UGhostExecutionComponent::Occupied(Character) ||
		(Approach && Approach->Running()) || (Chain && Chain->Pulling())) return false;
	if (!bWasAir) return LandingFrame == GFrameCounter && !Active;
	return AirHits > 0 && (!Active || (Active->Action == EGhostAction::AirStrike && !Active->bUninterruptible));
}

bool UGhostCombatComponent::ConsumeLandingLight()
{
	// Input delegates may run before or after our PostPhysics landing tick.
	// Before it, leave the one pending edge for the ground transition.
	if (!Movement->IsMovingOnGround() || bWasAir) return false;
	auto* Set = SelectedSet();
	const bool bValid = Set && CanLandLight() && Pending.Input == EGhostCommand::Light &&
		!Pending.bAutomatic && !Pending.bBreakLink && Pending.Remaining >= -UE_SMALL_NUMBER;
	const auto Direction = Pending.Direction;
	Pending = {};
	if (!bValid) return false;
	auto* Previous = Targeting ? Targeting->GetLockedTarget() : nullptr;
	if (!Previous) Previous = LandingTarget.Get();
	if (Previous)
	{
		// Apply the ordinary melee range and line-of-sight checks. A different
		// soft target must not silently inherit this landing attack.
		const auto Toward = Previous->GetActorLocation() - Character->GetActorLocation();
		if (!Targeting || UGhostExecutionComponent::Protected(Previous) ||
			Targeting->SelectTarget(Toward, false, Previous) != Previous) Previous = nullptr;
	}
	AttackDirection = Direction.GetSafeNormal2D();
	const FName ID = Set->Find(Set->LandingLight) ? Set->LandingLight : Set->GroundLight;
	return StartMove(Set, ID, false, true, Previous);
}

void UGhostCombatComponent::BeginDive(float Speed, bool bCarryTarget)
{
	SetHang(0);
	Movement->Velocity = FVector(0,0,Speed);
	// Only carry a confirmed juggle into the slam. Damage is dealt once, on landing.
	if (!bCarryTarget || !Target.IsValid() || Character->GetDistanceTo(Target.Get()) > 190.f) return;
	auto* Victim = Target->FindComponentByClass<UGhostCombatComponent>();
	if (!Victim || !Victim->Movement->IsFalling() || Victim->Health->IsDead() || Victim->ResistsControl() ||
		UGhostExecutionComponent::Protected(Target.Get())) return;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostDive), false, Character);
	Params.AddIgnoredActor(Target.Get());
	if (GetWorld()->LineTraceTestByChannel(Character->GetActorLocation(), Target->GetActorLocation(), ECC_Visibility, Params)) return;
	Victim->SetHang(0);
	Victim->Movement->Velocity = FVector(0,0,Speed);
	if (!Victim->UsesMeleePoise() || Victim->IsMeleeBroken())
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
		auto* Guard = Character->FindComponentByClass<UGhostGuardComponent>();
		if (!Guard || !Guard->RetainBladeForRecovery()) SetDrawn(false);
		if (Equipment) Equipment->Present(SelectedSet());
	}
	FreezeRemaining = 0;
	Character->GetMesh()->bPauseAnims = bWasPaused;
	Movement->SetComponentTickEnabled(bMovementWasEnabled);
}

bool UGhostCombatComponent::ApplyPoise(const FGhostHitWindow& Hit, ACharacter* Source, FVector Away)
{
	if (!Poise || !Poise->Apply(Hit)) return false;
	InterruptMove();
	Movement->StopMovementImmediately();
	// A breaking smash owns the reaction. Keep the poise reward and skip the grounded recoil.
	const bool bBounce = UsesMeleePoise() && Hit.Rebound.Height > 0.f;
	if (!bBounce && !TryStartMove(Poise->BreakMove) && UsesMeleePoise()) TryStartMove(MoveSet->GroundHit);
	if (UsesMeleePoise())
	{
		bTookOpeningHit = true;
		if (Source) Away = Character->GetActorLocation() - Source->GetActorLocation();
		if (!bBounce) BeginRecoil(Away, 80.f, .23f);
		if (Source && Source->IsPlayerControlled())
			if (auto* Hero = Source->FindComponentByClass<UGhostCombatComponent>()) Hero->GrantBreakLink(Character);
		if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>(); Gym && Gym->Director)
			Gym->Director->NotifyMeleeBreak(*CastChecked<AGhostEnemyCharacter>(Character));
	}
	UGhostCombatTime::Broken(*this);
	return true;
}

bool UGhostCombatComponent::ReceiveHit(AActor* Attacker, const FGhostHitWindow& Hit)
{
	return ResolveDamage(Attacker, Hit, nullptr);
}

bool UGhostCombatComponent::ResolveDamage(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact, bool bDetached)
{
	if (IsCounterShifting() || UGhostExecutionComponent::Protected(Character)) return false;
	if (!Health || Health->IsDead() || (Hit.Threat == EGhostThreatType::Normal && Active &&
		(Frame - Active->StartFrame) < Active->InvulnerableSeconds * Active->FPS() * Active->Rate))
		return false;
	ResetDirection();
	ClearCounter();
	LastPush = 0.f;
	if (Hit.bMeleeImpact || Hit.Rebound.Height > 0.f)
		if (auto* Fighter = Cast<AGhostHordeFighter>(Character)) Fighter->ReserveSlamImpact();
	float DamageTaken = Hit.Damage;
	if (const auto* Lab = GhostPractice::Active(GetWorld()); (Lab && Lab->Health != 0) || GhostQuick::Unlimited(GetWorld()))
		DamageTaken = FMath::Min(DamageTaken,FMath::Max(0.f,Health->Health-1.f));
	Health->TakeHit(DamageTaken, Contact);
	if (Health->IsDead() && BladeHeat) BladeHeat->Reset();
	if (auto* Orbit = GetOwner()->FindComponentByClass<UGhostOrbitBladeComponent>()) Orbit->ResetBlades();
	if (Health->IsDead())
	{
		if (UsesMeleePoise()) Poise->ResetPoise();
		InterruptMove();
		Movement->StopMovementImmediately();
		if (MoveSet)
			if (const FName* Death = MoveSet->Reactions.Moves.Find(EGhostReactionType::Death)) TryStartMove(*Death);
		OnReceivedHit.Broadcast(Attacker, DamageTaken);
		Freeze(Hit.HitStop);
		return true;
	}
	const FName Previous = CurrentMove();
	if (UsesMeleePoise() && !FGhostThreat::IsSpecialAttack(Character))
	{
		const bool bMelee = Hit.bMeleeImpact || Hit.Shape == EGhostHitShape::Blade || Hit.Shape == EGhostHitShape::Fist ||
			Hit.Shape == EGhostHitShape::OrbitBlade;
		const bool bOpening = !bMeleeSwing && !bTookOpeningHit && bMelee && !Hit.bLowStagger;
		const bool bRecovery = bOpening && Active && !Active->Hits.IsEmpty();
		FGhostHitWindow Cost = Hit;
		if (bRecovery)
			Cost.PoiseDamage = (Hit.PoiseDamage < 0 ? Hit.Damage * Poise->StandardDamageScale : Hit.PoiseDamage)
				+ Poise->RecoveryBonus;
		const bool bWasBroken = Poise->IsBroken();
		if (bWasBroken && bMelee && !bDetached) Poise->RefreshPressure();
		const bool bNewBreak = !bWasBroken && !Poise->IsRecovering() &&
			ApplyPoise(Cost, bMelee && !bDetached ? Cast<ACharacter>(Attacker) : nullptr,
				Attacker ? Character->GetActorLocation()-Attacker->GetActorLocation() : FVector::ZeroVector);
		// Only an authored rebound can replace the first break's grounded reaction.
		if (bOpening && !bWasBroken && !bNewBreak && !Poise->IsRecovering())
		{
			bTookOpeningHit = true;
			InterruptMove();
			StunRemaining = FMath::Clamp(Hit.Stun,.08f,.16f);
			FGhostHitWindow Tap = Hit;
			Tap.LaunchSpeed = Tap.Knockback = 0.f;
			Tap.Reaction.Type = EGhostReactionType::Default;
			if (!Hit.bMeleeImpact) Tap.Reaction.PushDistance = FMath::Min(12.f, Tap.Reaction.PushDistance);
			ResolveReaction(Attacker,Tap,Contact,Previous);
			bShortReaction = true;
			Freeze(Hit.HitStop);
		}
		else if ((bWasBroken || (bNewBreak && Hit.Rebound.Height > 0.f)) &&
			!Hit.bLowStagger && Hit.Shape != EGhostHitShape::Shot)
		{
			InterruptMove();
			StunRemaining = FMath::Min(Hit.Stun,Poise->TimeLeft());
			FGhostHitWindow Follow = Hit;
			if (Hit.Presentation && Hit.Presentation->Cue.bCounter)
			{
				Follow.Knockback = 0.f;
				Follow.Reaction.PushDistance = FMath::Min(24.f,Follow.Reaction.PushDistance);
			}
			ResolveReaction(Attacker,Follow,Contact,Previous);
			Freeze(Hit.HitStop);
		}
		// A spent opening or the initial poise break can skip ResolveReaction.
		// Displace a secondary directly, without adding another stagger or hit.
		if (!bNewBreak && Hit.bMeleeImpact && Hit.Reaction.PushDistance > 0.f && LastPush <= 0.f && Attacker && !ResistsControl())
			SlideOnGround((Character->GetActorLocation()-Attacker->GetActorLocation()).GetSafeNormal2D(), Hit.Reaction);
		if (Sparring) Sparring->TookHit(Hit,Attacker);
		OnReceivedHit.Broadcast(Attacker,DamageTaken);
		return true;
	}
	// Only the moving edge and the interval inside a pair resist light hits.
	// A new group has its own exposed wind-up, even on the nine-cut sequence.
	const auto Cue = Hit.Presentation ? Hit.Presentation->Cue : FGhostPresentationCue();
	const bool bLight = !Cue.bHeavy && !Cue.bCharged && !Cue.bSlam && !Cue.bCounter &&
		Hit.LaunchSpeed <= 0.f && Hit.Reaction.Type != EGhostReactionType::Heavy && Hit.Damage < 28.f;
	const bool bInBurst = Active && bLight && Active->Hits.ContainsByPredicate([this](const FGhostHitWindow& Cut)
	{
		return Cut.IsFlurryCut() && Frame >= Cut.Start-2 && Frame < Cut.End+1+(Cut.Cut == EGhostCutRole::Rapid ? 7 : 0);
	});
	if (bInBurst || (Poise && !UsesMeleePoise()) || Hit.Shape == EGhostHitShape::Shot || Hit.bLowStagger ||
		(Active && FGhostThreat::IsSpecialAttack(Character)))
	{
		if (!UsesMeleePoise()) ApplyPoise(Hit);
		OnReceivedHit.Broadcast(Attacker, DamageTaken);
		return true;
	}
	auto* Guard = Hit.LaunchSpeed > 0.f && !bDetached ? GetOwner()->FindComponentByClass<UGhostGuardComponent>() : nullptr;
	if (!Guard || !Guard->ResistLauncher(Attacker, Hit, Contact))
	{
		InterruptMove();
		StunRemaining = FMath::Max(StunRemaining, Hit.Stun);
		ResolveReaction(Attacker, Hit, Contact, Previous);
		bFastPunchReaction = Hit.IsFlurryCut() || Hit.IsSwordWave() ||
			(Hit.Cut == EGhostCutRole::Normal && Hit.GuardCostOverride >= 0.f && !Hit.bMeleeFinisher);
	}
	OnReceivedHit.Broadcast(Attacker, DamageTaken);
	Freeze(Hit.HitStop);
	return true;
}

bool UGhostCombatComponent::ApplyHit(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, uint32 CastSerial, bool bFirst, bool bSecondary, float Fraction, FGhostGuardResult* GuardResult)
{
	AActor* Other = Contact.Victim;
	auto* Victim = Other->FindComponentByClass<UGhostCombatComponent>();
	if (!Victim || Victim == this || Victim->IsCounterShifting() ||
		Other->IsA<AGhostCharacter>() == Character->IsA<AGhostCharacter>()) return false;
	const bool bAxeCut = !CastSerial && !bSecondary && Active && Active->AxeSlam == EGhostAxeSlam::Light &&
		Active->Action == EGhostAction::DiveStart;
	if (bAxeCut && (AxeCutTarget.IsValid() || !Victim->Movement->IsFalling() ||
		(Target.IsValid() && Target.Get() != Other))) return false;
	if (!CastSerial && !bSecondary && Victim->Sparring && Victim->Sparring->CanCatch(*Character,Hit))
	{
		// Consume this sweep before feedback. No health damage, hit confirm,
		// airborne pairing, marks or additional damage on subsequent samples.
		Trace->MarkResolved(Contact.HitIndex,Other);
		const auto Cue = Hit.Presentation ? Hit.Presentation->Cue : FGhostPresentationCue();
		const bool bHeavy = Cue.bHeavy || Cue.bCharged || Cue.bCounter || Cue.bLaunch || Cue.bSlam || Hit.LaunchSpeed > 0.f;
		FGhostHitWindow Pressure = Hit;
		const float Base = Hit.PoiseDamage < 0.f ? Hit.Damage * Victim->Poise->StandardDamageScale : Hit.PoiseDamage;
		Pressure.PoiseDamage = FMath::Max(bHeavy ? 12.f : 5.f, Base);
		Pressure.Rebound.Height = 0.f;
		const FVector Away = (Other->GetActorLocation()-Character->GetActorLocation()).GetSafeNormal2D();
		const bool bBroke = Victim->ApplyPoise(Pressure, Character, Away);
		if (!bBroke)
		{
			Victim->Sparring->CatchBlow(*Character, bHeavy);
			Victim->BeginRecoil(Away, bHeavy ? 23.f : 10.f, .14f);
		}
		const float Stop = bHeavy ? .072f : .046f;
		Freeze(Stop);
		Victim->Freeze(Stop);
		if (auto* Camera = Character->FindComponentByClass<UGhostCombatFeedbackComponent>())
		{
			Camera->StrikeBlocked(Contact, Hit, bHeavy);
			if (bBroke) Camera->BreakContact(Contact.ImpactPoint, Other);
		}
		return false;
	}
	if (auto* Guard = Other->FindComponentByClass<UGhostGuardComponent>(); Guard && Guard->Block(Contact,Hit,Fraction,GuardResult))
	{
		if (auto* Rival = Cast<AGhostRivalCharacter>(Other); Rival && !Guard->IsBroken() && !Victim->Health->IsDead())
		{
			const bool bDirect = !CastSerial && !bSecondary &&
				(Hit.Shape == EGhostHitShape::Fist || Hit.Shape == EGhostHitShape::Blade);
			const auto Cue = Hit.Presentation ? Hit.Presentation->Cue : FGhostPresentationCue();
			const bool bHeavy = Cue.bHeavy || Cue.bCharged || Cue.bCounter || Cue.bSlam || Cue.bLaunch || Hit.LaunchSpeed > 0.f;
			Rival->Visual->Blocked(Contact.ImpactPoint,bHeavy,bDirect);
			if (bDirect)
			{
				Victim->BeginRecoil(Other->GetActorLocation()-Character->GetActorLocation(),bHeavy ? 20.f : 10.f,.14f);
				const float Stop = bHeavy ? .08f : .05f;
				Freeze(Stop);
				Victim->Freeze(Stop);
				if (auto* Feedback = Character->FindComponentByClass<UGhostCombatFeedbackComponent>())
					Feedback->StrikeBlocked(Contact,Hit,bHeavy);
			}
		}
		// A stance can break without taking damage. The defender already gets
		// OnGuardImpact, while the attacker's view needs the distinct break cue.
		if (Guard->IsBroken())
		{
			const bool bAttackingPlayer = Character->IsPlayerControlled();
			if (bAttackingPlayer && !CastSerial && !bSecondary) GrantBreakLink(Victim->Character);
			if (!bAttackingPlayer && !CastSerial) Freeze(.11f);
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
	const bool bArmored = Victim->HasAttackArmor();
	FGhostResolvedHit Resolved;
	Resolved.Contact = Contact;
	Resolved.bRanged = Hit.Shape == EGhostHitShape::Shot || Hit.Shape == EGhostHitShape::Wave ||
		(Hit.Shape == EGhostHitShape::Spell && Hit.Spell == EGhostSpell::Bolt);
	Resolved.Profile = Hit.Presentation;
	Resolved.AttackSerial = CastSerial ? CastSerial : AttackSerial;
	const bool bDetached = bSecondary || (CastSerial && (!Active || CastSerial != AttackSerial));
	Resolved.bAirStrike = !bDetached && Active && Active->Action == EGhostAction::AirStrike &&
		Character->IsA<AGhostCharacter>() && Movement->IsFalling() && Victim->Movement->IsFalling() &&
		(Hit.Shape == EGhostHitShape::Blade || Hit.Shape == EGhostHitShape::Fist);
	auto& Cue = Resolved.Cue;
	if (Hit.Presentation) Cue = Hit.Presentation->Cue;
	else Cue.Stop = Hit.HitStop;
	if (Hit.Cut != EGhostCutRole::Normal)
	{
		Cue.Stop = Hit.HitStop;
		Cue.bRapid = Hit.IsFlurryCut();
	}
	if (Hit.SwingSide != 0.f) Cue.Side = Hit.SwingSide;
	Cue.Strength *= Hit.PresentationScale;
	if (bCounterDive && !bDetached)
	{
		Cue.bCounter = true;
		Cue.Strength *= 1.25f;
	}
	FGhostHitWindow Damage = Hit;
	if (!bDetached && Active && (Hit.bMeleeImpact || Hit.Rebound.Height > 0.f || Hit.Wound == EGhostWoundAction::Detonate))
		ApplyAxeImpact(*Victim, Damage);
	Damage.HitStop = Cue.Stop;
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
	if (!Victim->ResolveDamage(Character, Damage, &Contact, bDetached)) return false;
	if (bAxeCut && Active && Montage.Get() == SourceMontage) DropAxeTarget(*Victim);
	if (Wounds)
	{
		if (Hit.Wound == EGhostWoundAction::Apply && !Victim->Health->IsDead())
			Wounds->Mark(Character,Resolved.AttackSerial,ActiveSet);
		else Wounds->Clear();
	}
	Resolved.bKilled = Victim->Health->IsDead();
	Resolved.bBrokePoise = !Resolved.bKilled && bProtected && Victim->Poise->IsBroken();
	Resolved.bArmored = !Resolved.bKilled && bArmored && !Resolved.bBrokePoise;
	// Keep V2's short attacker-only stop against live super armor. The opponent can still finish its strike.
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
	// Armor and the first poise break can suppress the launch reaction.
	// An already airborne bystander is not proof of a new launch.
	if (Active->Action == EGhostAction::Launcher && Damage.LaunchSpeed > 0.f &&
		FMath::IsNearlyEqual(float(Victim->Movement->Velocity.Z), Damage.LaunchSpeed))
		OfferDelayedRise(*Victim);
	// A reaction interrupts the victim's motion on every contact, including
	// the second hit of a multi-hit swing. Restore the pair, not the budget.
	if (Active->Action == EGhostAction::AirStrike && Character->IsA<AGhostCharacter>() &&
		Movement->IsFalling() && (!bConfirmed || Target.Get() == Other))
	{
		PairAirTarget(*Victim);
		if (AirPartner.Get() == Victim) Target = Victim->Character;
	}
	if (!bConfirmed)
	{
		if (Active->Action == EGhostAction::Launcher &&
			(bStandaloneLaunch ? bLaunchDown && MovePress == LaunchPress : bHeavyDown && MovePress == HeavyPress) && Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			bChase = true;
			Target = Victim->Character;
		}
		else if (Active->Action == EGhostAction::Shoot && Active->bAir && Active->VerticalSpeed >= 0.f && AirVolleys < 2 && !InAirDescent() &&
			Victim->Movement->IsFalling() && !Victim->Health->IsDead())
		{
			++AirVolleys;
			SetHang(.38f, 15.f);
			Victim->SetHang(.38f, 15.f);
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
	if (M.SwingFrame > M.StartFrame && From < M.SwingFrame && Frame >= M.SwingFrame)
		Anim->Montage_SetPlayRate(Montage, M.Rate);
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
		if (Hit.IsSwordWave())
		{
			CastWindows.Add(I);
			AGhostCombatProjectile::Release(*this,I);
			if (!Active || IsFrozen()) return;
			continue;
		}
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
	if (PunchRecoilLeft > 0.f) return;
	if (bGuardDown && (TryRaiseGuard(Frame) || !Active)) return;
	const auto& M = *Active;
	if (IsFrozen() || (Change.Requested() && AdvanceWeaponChange()) || Consume(From)) return;
	if ((bMeleeSwing || bRivalSwing) && Frame >= M.Hits.Last().End + 1.f)
	{
		const bool bPunch = bMeleeSwing;
		bMeleeSwing = bRivalSwing = false;
		if (MeleeOutcome == EGhostMeleeOutcome::None)
		{
			MeleeOutcome = EGhostMeleeOutcome::Miss;
			UGhostCombatRecorder::EndAttack(*this);
			if (CanFollowUp() && BeginMissChase()) return;
		}
		if (bPunch && CanFollowUp())
		{
			if (CastChecked<AGhostEnemyCharacter>(Character)->ContinueMeleeCombo() || !Active) return;
			if (Sparring && M.Hits.Last().bMeleeFinisher) Sparring->AfterVolley();
			bTookOpeningHit = false;
		}
	}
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
		const bool bReleaseAir = M.Action == EGhostAction::AirStrike && Character->IsA<AGhostCharacter>() && Movement->IsFalling();
		FinishMove(false, bReleaseAir);
	}
}

void UGhostCombatComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	// The poise deadline runs on world time, even during local hit stop.
	if (!Character->IsA<AGhostCharacter>() && (AirPartner.IsStale() ||
		(AirPartner.IsValid() && (!Movement->IsFalling() || Health->IsDead() || ResistsControl() ||
			UGhostExecutionComponent::Occupied(Character))))) EndAirMotion();
	if (AirReleaseElapsed >= 0.f) AdvanceAirRelease(Delta);
	// Progress even during the local parry freeze, before normal input dispatch.
	const bool bInTransit = IsCounterShifting();
	if (bInTransit) AdvanceCounterShift();
	if (UGhostExecutionComponent::Occupied(Character))
	{
		DelayedRise = {};
		RiseCorrectionLeft = 0.f;
		return;
	}
	// Also support pawns driven by a controller without our input hook.
	if (bCollectingAttack) FlushPlayerAttack();
	if (Active && Active->Action == EGhostAction::AirStrike && Health->IsDead()) InterruptMove();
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
		if (auto* Guard = GetOwner()->FindComponentByClass<UGhostGuardComponent>()) Guard->ResumeAfterParry();
		Delta = 0.f;
	}
	if (IsCounterShifting()) return;
	if (ReboundGroundTime >= 0.f) TickRebound(Delta);
	if (bGuardDown && !Active && !(Approach && Approach->Running())) TryRaiseGuard(Frame);
	if (Chain) Chain->Advance(*this,Delta);
	if (Change.Preview.IsValid()) Change.Age += Delta;
	if (Approach && Approach->Running()) Approach->Advance(*this,Delta);
	if (auto* Chased = ChasedVictim.Get(); Chased && !Chased->Movement->IsFalling()) ChasedVictim.Reset();
	if (!bInTransit && CounterRemaining > 0.f && Delta > 0.f &&
		(CounterRemaining -= GetWorld()->GetTime().GetDeltaRealTimeSeconds()) <= UE_KINDA_SMALL_NUMBER) ClearCounter();
	AdvanceRise(Delta);
	const bool bAir = Movement->IsFalling();
	if (FX && bWasAir != bAir && !Active && !IsStunned()) FX->AirChanged(bAir);
	if (bWasAir && Movement->IsMovingOnGround())
	{
		ChasedVictim.Reset();
		const bool bNatural = CanLandLight();
		const auto Previous = Target;
		const uint32 Before = ResetSerial;
		const auto Buffered = Pending;
		if (Chain) Chain->Land();
		bAirDodged = false;
		AirHits = AirVolleys = 0;
		if (!Active || (!Active->bUninterruptible && Active->AxeSlam == EGhostAxeSlam::None)) Target.Reset();
		SetHang(0);
		if (Active && (Active->Action == EGhostAction::DiveStart || Active->Action == EGhostAction::DiveLoop))
		{
			const auto* Loop = Active->Action == EGhostAction::DiveStart ? ActiveSet->Find(Active->FollowUp) : Active;
			if (!Loop || !StartMove(ActiveSet, Loop->FollowUp)) InterruptMove();
		}
		else if (Active && Active->bAir && !Active->bUninterruptible)
		{
			const bool bContinueFire = bShootDown;
			const auto PendingGrip = Change.From;
			// Only a live airborne slam can leave the brief cosmetic floor load.
			// Knockdowns, their follow-ups and death keep their own clocks.
			auto* Floor = Active->Action == EGhostAction::Reaction && Active->FollowUp.IsNone() && ActiveSet &&
				Active->ID == ActiveSet->Reactions.Moves.FindRef(EGhostReactionType::Slam)
				? ActiveSet->Reactions.SlamLanding.Get() : nullptr;
			InterruptMove();
			if (Floor && BoneImpact && Before == ResetSerial && !Active && !Health->IsDead())
				BoneImpact->LandSlam(Floor, StunRemaining);
			bShootDown = bContinueFire;
			// A natural landing ends the airborne action, not the player's
			// still-uncommitted grip choice. Re-evaluate it against ground data.
			if (PendingGrip.IsValid() && Before == ResetSerial && !IsStunned())
			{
				Change.From = PendingGrip;
				Pending = Buffered;
				Pending.bBreakLink = Pending.bOnLanding = false;
			}
		}
		if (bNatural && !Active && !Change.Requested() && !IsStunned() && ResetSerial == Before)
		{
			LandingFrame = GFrameCounter;
			LandingTarget = Previous;
			if (Buffered.Input == EGhostCommand::Light && Buffered.Technique == EGhostTechnique::Normal &&
				!Buffered.bBreakLink && !Buffered.bAutomatic)
			{
				Pending = Buffered;
				Pending.bOnLanding = true;
			}
		}
	}
	bWasAir = bAir;
	StunRemaining = FMath::Max(0.f, StunRemaining - Delta);
	if ((bFastPunchReaction || bShortReaction) && StunRemaining <= 0.f)
	{
		if (Active && Active->Action == EGhostAction::Reaction) FinishMove(false);
		bFastPunchReaction = bShortReaction = false;
	}
	if (HangRemaining > 0)
	{
		HangRemaining -= Delta;
		if (HangRemaining <= 0 || (Character->IsPlayerControlled() && !Target.IsValid())) SetHang(0);
	}
	if (Change.Requested() && (!Active || Change.Preview.IsValid()) && AdvanceWeaponChange()) return;
	if (Pending.Input != EGhostCommand::None && !Change.Requested())
	{
		if (RiseCorrectionLeft <= 0.f) Pending.Remaining -= Delta;
		if (Pending.Remaining < -UE_SMALL_NUMBER)
		{
			TraceInput(TEXT("expire"),Pending.Input,Pending.bAutomatic);
			Pending = {};
		}
		else if (!Active) Consume(Frame);
	}
	// A held trigger outlives the short tap buffer, including when pressed during a melee windup.
	if (bShootDown && !IsStunned() && Pending.Input == EGhostCommand::None &&
		(!Active || (Active->Action != EGhostAction::Shoot && Active->LinkFrom >= 0 && Frame >= Active->LinkFrom)))
		QueueCommand(EGhostCommand::Shoot, true);
	if (PunchRecoilLeft > 0.f && TickDeflectedPunch(Delta)) return;
	if (IsChasingMiss())
	{
		AdvanceMissChase(Delta);
		return;
	}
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
	if (bWasAir) Windows += FString::Printf(TEXT(" air %d %s + %d/2"), AirHits,
		InAirDescent() ? TEXT("descending") : TEXT("hover"), AirVolleys);
	const auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>();
	Windows += FString::Printf(TEXT(" window %d slide %.0fcm time %.2fx"), LastWindow, LastPush, Time ? Time->Rate() : 1.f);
	return FString::Printf(TEXT("%s f%.1f | %s %.0fms | %s%s%s | stun %.2f stop %.2f"),
		*CurrentMove().ToString(), Frame, *UEnum::GetValueAsString(Pending.Input), Pending.Remaining*1000,
		*Windows, bConfirmed ? TEXT(" HIT") : TEXT(""), bAirDodged ? TEXT(" air dodge used") : TEXT(""),
		StunRemaining, FreezeRemaining);
}
