#include "Characters/GhostRivalCharacter.h"

#include "AI/GhostRivalProfile.h"
#include "Animation/GhostAnimInstance.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostThreat.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostRivalVisualComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Training/GhostQuickTraining.h"

AGhostRivalCharacter::AGhostRivalCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	Guard = CreateDefaultSubobject<UGhostGuardComponent>(TEXT("Guard"));
	Visual = CreateDefaultSubobject<UGhostRivalVisualComponent>(TEXT("RivalVisual"));
	GetCapsuleComponent()->InitCapsuleSize(36.75f,94.5f);
	GetMesh()->SetRelativeScale3D(FVector(1.05));
	GetMesh()->SetRelativeLocation(FVector(0,0,-94.5));
	GetCharacterMovement()->MaxWalkSpeed = 395.f;
	GetCharacterMovement()->RotationRate = FRotator(0,450,0);
	Health->MaxHealth = 1200.f;
	ChaseStopDistance = 112.f;
	WindupTurnRate = 160.f;
}

void AGhostRivalCharacter::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (!Combat->MoveSet)
		Combat->MoveSet = LoadObject<UGhostRivalProfile>(nullptr,TEXT("/Game/Combat/Data/DA_RivalMoveSet.DA_RivalMoveSet"));
}

void AGhostRivalCharacter::BeginPlay()
{
	Super::BeginPlay();
	Brain.Reset();
	GetCharacterMovement()->bOrientRotationToMovement = false;
	if (auto* Anim = GetMesh()->GetAnimInstance()) Anim->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
	Guard->OnBlocked.AddUObject(this,&AGhostRivalCharacter::OnBlock);
	Combat->OnMoveStarted.AddUniqueDynamic(this,&AGhostRivalCharacter::BeginAction);
	Combat->OnResolvedHit.AddUObject(this,&AGhostRivalCharacter::OnHitResolved);
}

bool AGhostRivalCharacter::IsDrawing() const
{
	return Visual && Visual->IsDrawing();
}

bool AGhostRivalCharacter::IsSecondPhase() const
{
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->IsRival() && S->Stage != EGhostStage::Auto)
		return S->Stage == EGhostStage::Second;
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	return Profile && Health->Health <= Health->MaxHealth*Profile->PhaseThreshold;
}

FName AGhostRivalCharacter::SelectAttack(const APawn& Target, bool bPursuing) const
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	if (!Profile || IsDrawing() || Guard->IsBroken() || IsPassive() || Combat->IsBusy() ||
		!GetCharacterMovement()->IsMovingOnGround()) return NAME_None;
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->IsRival())
	{
		if (S->Behavior == EGhostBehavior::Defense || S->Behavior == EGhostBehavior::Dummy) return NAME_None;
		if (S->Behavior == EGhostBehavior::Fixed)
		{
			const auto* Choice = Profile->Choice(S->FixedMove());
			const float Gap = GetHorizontalDistanceTo(&Target);
			return Choice && (!Choice->bLate || IsSecondPhase()) && Gap >= Choice->NearRange && Gap <= Choice->FarRange
				? Brain.Variant(*Profile,*Choice,IsSecondPhase(),GetWorld()->GetTimeSeconds(),S) : NAME_None;
		}
	}
	return Brain.Choose(*this,*Profile,Target,GetWorld()->GetTimeSeconds());
}

void AGhostRivalCharacter::AttackStarted(FName MoveID)
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	const auto* Choice = Profile ? Profile->Choice(MoveID) : nullptr;
	Recovery = Choice ? Choice->Recovery : .5f;
	if (!IsPassive()) Brain.Commit(*this,MoveID,GetWorld()->GetTimeSeconds());
	// Each cast owns its own short aiming interval, including the first.
	if (Choice && (Choice->Sequence == EGhostRivalSequence::Barrage || Choice->Sequence == EGhostRivalSequence::Hybrid))
		WindupTurnRate = 0.f;
}

void AGhostRivalCharacter::BeginAction(FName Move)
{
	LastOffset = 0.;
	SideAxis = GetActorRightVector();
	Riposte = NAME_None;
	bPursueHit = false;
	LastMotionFrame = 0.f;
	Step = {};
	Reply = Ending = NAME_None;
	EscapeTravel = FVector::ZeroVector;
	if (Move == TEXT("Rival.Eclipse"))
	{
		const auto* S = GhostQuick::Active(GetWorld());
		const auto Mode = S && S->Behavior == EGhostBehavior::Fixed ? S->Finale : EGhostFinale::Random;
		const bool bBlue = Mode == EGhostFinale::Random ? FMath::RandBool() : Mode == EGhostFinale::Blue;
		Ending = bBlue ? TEXT("Rival.EclipseBlue") : TEXT("Rival.EclipseRed");
	}
	else if (Move == TEXT("Rival.Tempest")) Ending = TEXT("Rival.TempestRush");
	else if (Move == TEXT("Rival.EscapeBack") || Move == TEXT("Rival.EscapeLeft") || Move == TEXT("Rival.EscapeRight"))
		PrepareEscape(Move);
	else if (const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get()))
	{
		if (const auto* Branch = Profile->Finisher(Move)) Ending = Branch->Next(Move);
	}
}

void AGhostRivalCharacter::OnHitResolved(const FGhostResolvedHit& Hit)
{
	// A wave from a previous cast may connect while Chase is in flight.
	// Only its own blade contact can confirm the follow-up.
	if (Hit.Contact.Attacker.Get() == this && Hit.Contact.MoveID == TEXT("Rival.Chase") &&
		Hit.Contact.MoveID == Combat->CurrentMove() && !Hit.bRanged && !Hit.bKilled)
		bPursueHit = true;
	Brain.RegisterHit(*this,Hit,GetWorld()->GetTimeSeconds());
}

FName AGhostRivalCharacter::PendingFinisher() const
{
	return Combat->CanFollowUp() && !Combat->CurrentMove().IsNone() ? Ending : NAME_None;
}

void AGhostRivalCharacter::OnBlock(bool bLeft)
{
	if (const auto* S = GhostQuick::Active(GetWorld()); S && S->Behavior != EGhostBehavior::Duel) return;
	if (IsPassive() || Combat->CurrentMove() != TEXT("Rival.Guard")) return;
	// Absorb sustained pressure. Each successive contact defers the answer.
	Riposte = bLeft ? TEXT("Rival.ReturnL") : TEXT("Rival.ReturnR");
	RiposteFrame = FMath::Min(78.f,Combat->GetFrame()+17.f);
}

bool AGhostRivalCharacter::Deflected(FName MoveID, int32 Window, ACharacter& Defender)
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	const auto* Move = Profile ? Profile->Find(MoveID) : nullptr;
	if (!Move || !Move->Hits.IsValidIndex(Window) || Combat->CurrentMove() != MoveID ||
		Health->IsDead() || Guard->IsBroken() || UGhostExecutionComponent::Occupied(this)) return false;

	const FGhostDeflection* Reaction = Profile->Deflections.Find(MoveID);
	if (!Reaction || (Reaction->bFinalOnly && Window != Move->Hits.Num()-1))
		Reaction = &Profile->DefaultDeflection;
	const bool bBlue = Move->Hits[Window].Threat == EGhostThreatType::Blue;
	const FVector Away = (GetActorLocation()-Defender.GetActorLocation()).GetSafeNormal2D(
		UE_SMALL_NUMBER, -GetActorForwardVector());

	// An intercepted chase or riposte cannot carry its next cut into the opening.
	Riposte = NAME_None;
	bPursueHit = false;
	Brain.RegisterDeflection(*this,GetWorld()->GetTimeSeconds());
	if (Guard->Strain(Reaction->PostureCost, Away)) return true;
	Combat->PlayDeflection(Reaction->Clip.Get(), Reaction->StartSeconds, Reaction->StunSeconds,
		Away, Reaction->Distance, Reaction->TravelSeconds);
	if (bBlue) Guard->Expose(Reaction->StunSeconds);
	else Guard->OpenLaunchWindow();
	return false;
}

namespace GhostRivalEscape
{
	static FName Answer(const UGhostRivalProfile& Profile, const FGhostRivalBrain& Brain,
		const FGhostQuickTrainingSettings* Settings, bool bLate, double Now, double Gap, FName Preferred)
	{
		const FName Options[] = {Preferred, TEXT("Rival.Quick"), TEXT("Rival.Guard"),
			TEXT("Rival.Crescent"), TEXT("Rival.Tempest")};
		for (FName ID : Options)
		{
			const auto* Attack = Profile.Choice(ID);
			if (!Attack || (Attack->bLate && !bLate) || Gap < Attack->NearRange ||
				Gap > Attack->FarRange || !Brain.CanAnswer(*Attack,Now)) continue;
			if (Settings && ID == TEXT("Rival.Guard") && Settings->GuardWeight() <= 0.f) continue;
			if (Settings && Settings->Waves == EGhostIntensity::Off &&
				(Attack->Sequence == EGhostRivalSequence::Barrage || Attack->Sequence == EGhostRivalSequence::Hybrid))
				continue;
			return ID;
		}
		return NAME_None;
	}
}

void AGhostRivalCharacter::PrepareEscape(FName Move)
{
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	if (!Profile) return;
	const auto* S = GhostQuick::Active(GetWorld());
	const bool bLate = IsSecondPhase();
	const auto& Motion = bLate ? Profile->SecondEscape : Profile->FirstEscape;
	const double Now = GetWorld()->GetTimeSeconds();
	const FVector Back = -GetActorForwardVector();
	const bool bBack = Move == TEXT("Rival.EscapeBack");
	FVector Direction = bBack ? Back : (Move == TEXT("Rival.EscapeLeft") ? -SideAxis : SideAxis);
	const auto* Tempest = Profile->Choice(TEXT("Rival.Tempest"));
	const bool bHybrid = !bBack && bLate && (!S || S->Waves != EGhostIntensity::Off) &&
		Tempest && Brain.CanAnswer(*Tempest,Now) && FMath::RandBool();
	if (bHybrid) Direction = (Back + Direction).GetSafeNormal2D();
	const FName Preferred = bHybrid ? TEXT("Rival.Tempest") : bBack ? TEXT("Rival.Crescent") : TEXT("Rival.Quick");
	const float LongStep = FMath::Max(Motion.ShortStep,Motion.LongStep);
	const float Distance = FMath::FRandRange(Motion.ShortStep,LongStep);
	EscapeTravel = Direction * Distance;

	// Try a short draw step or a longer wave setup if the chosen stride
	// would land between their ranges. Never shorten the retreat into a shuffle.
	const auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
	if (!Player) return;
	const FVector Offset = Player->GetActorLocation()-GetActorLocation();
	for (float Travel : {Distance,Motion.ShortStep,LongStep})
	{
		const auto Answer = GhostRivalEscape::Answer(*Profile,Brain,S,bLate,Now,(Offset-Direction*Travel).Size2D(),Preferred);
		if (Answer.IsNone()) continue;
		if (!Reply.IsNone() && Answer != Preferred) continue;
		Reply = Answer;
		EscapeTravel = Direction * Travel;
		if (Reply == Preferred) break;
	}
}

void AGhostRivalCharacter::AdvanceEscape(const ACharacter& Player,float Frame)
{
	const auto* S = GhostQuick::Active(GetWorld());
	if (S && (S->Behavior != EGhostBehavior::Duel || S->Escape == EGhostEscape::Off)) return;
	const float Stride = FMath::SmoothStep(2.f,18.f,Frame) - FMath::SmoothStep(2.f,18.f,LastMotionFrame);
	if (Stride > 0.f && !UGhostApproachComponent::SafeStep(*this,EscapeTravel*Stride,true))
	{
		// No blind counter after backing into a newly occupied lane.
		Reply = NAME_None;
		EscapeTravel = FVector::ZeroVector;
		return;
	}
	const FVector ToPlayer = Player.GetActorLocation()-GetActorLocation();
	const double Turn = 6. * FMath::Max(Frame-LastMotionFrame,0.f);
	const double Yaw = FMath::FixedTurn(GetActorRotation().Yaw,ToPlayer.Rotation().Yaw,Turn);
	SetActorRotation(FRotator(0.,Yaw,0.));
	if (Frame < 20.f || FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw,ToPlayer.Rotation().Yaw)) > 20.)
		return;
	// The player can close in or back off while the step plays. Re-evaluate
	// once at commitment, then let the normal AI resume if no answer fits.
	EscapeTravel = FVector::ZeroVector;
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	if (!Profile) return;
	const double Now = GetWorld()->GetTimeSeconds();
	const FName Answer = GhostRivalEscape::Answer(*Profile,Brain,S,IsSecondPhase(),Now,ToPlayer.Size2D(),Reply);
	Reply = NAME_None;
	const auto* Choice = Profile->Choice(Answer);
	if (!Choice) return;
	const FName Next = Brain.Variant(*Profile,*Choice,IsSecondPhase(),Now);
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostRivalAnswer),false,this);
	Query.AddIgnoredActor(&Player);
	if (!GetWorld()->LineTraceTestByChannel(GetActorLocation(),Player.GetActorLocation(),ECC_Visibility,Query) &&
		Combat->TryStartMove(Next)) AttackStarted(Next);
}

void AGhostRivalCharacter::AdvanceString(const FGhostMoveDefinition& Move,const ACharacter& Player,float Frame)
{
	if (Move.Hits[0].IsSwordWave())
	{
		for (int32 I=0; I<Move.Hits.Num(); ++I)
		{
			const float Start = I ? Move.Hits[I-1].End+1.f : Move.StartFrame;
			const float Lock = Move.Hits[I].Start-6.f;
			if (Frame <= Start || LastMotionFrame >= Lock) continue;
			if (Step.Group != I)
			{
				Step = {};
				Step.Group = I;
			}
			const double Seconds = (FMath::Min(Frame,Lock)-FMath::Max(LastMotionFrame,Start)) / Move.FPS();
			const double Yaw = GetActorRotation().Yaw;
			const double Desired = (Player.GetActorLocation()-GetActorLocation()).Rotation().Yaw;
			const double Limit = FMath::Min(160.*Seconds,55.-Step.Progress);
			const double Turn = FMath::Clamp(FMath::FindDeltaAngleDegrees(Yaw,Desired),-Limit,Limit);
			SetActorRotation(FRotator(0.,Yaw+Turn,0.));
			Step.Progress += FMath::Abs(Turn);
			return;
		}
		return;
	}
	for (int32 I=1; I<Move.Hits.Num(); ++I)
	{
		const auto& Last = Move.Hits[I-1];
		if (Last.Cut != EGhostCutRole::Accent) continue;
		const float Begin = Last.End+1.f;
		const float Lock = FMath::Min(Begin+12.f,Move.Hits[I].Start-12.f);
		if (Lock <= Begin || Frame <= Begin || LastMotionFrame >= Lock) continue;
		if (Step.Group != I)
		{
			Step = {};
			Step.Group = I;
			const FVector Toward = Player.GetActorLocation()-GetActorLocation();
			const FVector Aim = Toward.GetSafeNormal2D();
			if (FMath::Abs(Toward.Z) > 108. || Toward.Size2D() > 360. ||
				Aim.Dot(GetActorForwardVector()) < .42) continue;
			const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
			const auto* Choice = I == 2 && Profile ? Profile->Choice(Move.ID) : nullptr;
			const bool bTide = Choice && Choice->ID == TEXT("Rival.Tide");
			const double Travel = FMath::Clamp(Toward.Size2D()-112.,0.,6.*(Lock-Begin));
			Step.Translation = Aim*Travel;
			if (bTide) Step.Translation += FVector::CrossProduct(FVector::UpVector,Aim)*92.;
			const double Target = (Toward-Step.Translation).Rotation().Yaw;
			Step.Turn = FMath::Clamp(FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw,Target),-46.,46.);
		}
		const double Progress = FMath::SmoothStep(Begin,Lock,Frame);
		const double Delta = Progress-Step.Progress;
		Step.Progress = Progress;
		if (!Step.Translation.IsNearlyZero() && !UGhostApproachComponent::SafeStep(*this,Step.Translation*Delta,true))
		{
			Step.Translation = FVector::ZeroVector;
			Step.Turn = 0.;
		}
		SetActorRotation(FRotator(0.,GetActorRotation().Yaw+Delta*Step.Turn,0.));
		return;
	}
}

void AGhostRivalCharacter::AdvanceFinisher(const FGhostMoveDefinition& Move,const ACharacter& Player,float Frame)
{
	if (Move.Hits.IsEmpty()) return;
	const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get());
	const bool bRush = Move.Hits.Last().IsSwordWave();
	const bool bCloseTail = !bRush && Profile && Profile->Finisher(Move.ID);
	const float Release = Move.Hits.Last().End+1.f;
	// Keep the last accent's contact and recovery outside threat protection.
	if (Frame < Release + (bRush ? 8.f : bCloseTail ? 6.f : 3.f)) return;
	const FVector Toward = Player.GetActorLocation()-GetActorLocation();
	const FVector Aim = Toward.GetSafeNormal2D();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostRivalEnding),false,this);
	Query.AddIgnoredActor(&Player);
	if ((bCloseTail && Toward.Size2D() > 235.) || FMath::Abs(Toward.Z)>145. ||
		Aim.Dot(GetActorForwardVector()) < .18 ||
		GetWorld()->LineTraceTestByChannel(GetActorLocation(),Player.GetActorLocation(),ECC_Visibility,Query))
	{
		Ending = NAME_None;
		return;
	}
	if (bRush)
	{
		// Close only during the visible run, before committing the dash.
		const double Travel = FMath::Clamp(Toward.Size2D()-428.,0.,14.*FMath::Max(0.f,Frame-LastMotionFrame));
		if (Travel > 0.)
		{
			if (!UGhostApproachComponent::SafeStep(*this,Aim*Travel,true)) Ending = NAME_None;
			return;
		}
		// The rush takes another 32 frames to reach its first contact. Wait
		// for every outbound wave to pass before starting those frames.
		for (TActorIterator<AGhostCombatProjectile> It(GetWorld()); It; ++It)
			if (It->GetOwner()==this && It->IsSwordWave() && It->IsEnemyBoltInFlight() &&
				It->TimeUntilPassed(Player)>0.f) return;
	}
	const FName Next = Ending;
	Ending = NAME_None;
	const double Turn = FMath::FindDeltaAngleDegrees(GetActorRotation().Yaw,Aim.Rotation().Yaw);
	SetActorRotation(FRotator(0.,GetActorRotation().Yaw+FMath::Clamp(Turn,-30.,30.),0.));
	if (!Combat->TryStartMove(Next)) return;
	WindupTurnRate = 0.f;
	// Authored continuations bypass AttackStarted. Spend the shared cooldown
	// only once the warning itself starts, never on an interrupted prefix.
	const auto* Tail = Profile ? Profile->Find(Next) : nullptr;
	if (!IsPassive() && Tail && FGhostThreat::IsSpecial(*Tail))
		Brain.SpecialStarted(*Profile,IsSecondPhase(),GetWorld()->GetTimeSeconds());
}

void AGhostRivalCharacter::Footwork()
{
	if (Combat->IsChasingMiss()) return;
	const FName Move = Combat->CurrentMove();
	const float Frame = Combat->GetFrame();
	const auto* Settings = GhostQuick::Active(GetWorld());
	if (!Combat->CanFollowUp() || (Settings && Settings->Behavior == EGhostBehavior::Defense))
		Riposte = NAME_None;
	if (Move == TEXT("Rival.Guard") && !IsPassive() && Combat->CanFollowUp() && !Riposte.IsNone() && Frame >= RiposteFrame)
	{
		const FName Next = Riposte;
		if (Combat->TryStartMove(Next)) AttackStarted(Next);
		return;
	}
	if (Move == TEXT("Rival.Chase") && !IsPassive() && Combat->CanFollowUp() && bPursueHit && Frame >= 26.f)
	{
		// The follow-up is a new attack and travels on the already committed line.
		const FName Next(TEXT("Rival.Follow"));
		if (Combat->TryStartMove(Next)) AttackStarted(Next);
		return;
	}
	const auto* Current = Combat->CurrentSet() ? Combat->CurrentSet()->Find(Move) : nullptr;
	if (Current && (!EscapeTravel.IsNearlyZero() || !Ending.IsNone() ||
		(!Current->Hits.IsEmpty() && (Current->Hits[0].IsFlurryCut() || Current->Hits[0].IsSwordWave()))))
	{
		// These are authored parts of the move, including a manually started
		// string on a passive practice target. Only an escape is discretionary.
		if (!Combat->CanFollowUp() || (IsPassive() && !EscapeTravel.IsNearlyZero())) return;
		const auto* Hero = UGameplayStatics::GetPlayerCharacter(this,0);
		const auto* HP = Hero ? Hero->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		if (!HP || HP->IsDead() || UGhostExecutionComponent::Protected(Hero))
		{
			Reply = Ending = NAME_None;
			return;
		}
		if (!EscapeTravel.IsNearlyZero()) AdvanceEscape(*Hero, Frame);
		else
		{
			AdvanceString(*Current,*Hero,Frame);
			if (!Ending.IsNone()) AdvanceFinisher(*Current,*Hero,Frame);
		}
		if (Combat->CurrentMove() == Move) LastMotionFrame = Frame;
		return;
	}
	const bool bFeint = Move == TEXT("Rival.Feint");
	if (!bFeint && Move != TEXT("Rival.StepL") && Move != TEXT("Rival.StepR")) return;
	// End lateral motion before the dodge prediction interval opens.
	const double Offset = bFeint ? 61.*FMath::SmoothStep(14.,32.,double(Frame))
		: (Move == TEXT("Rival.StepL") ? -153. : 153.)*FMath::SmoothStep(2.,17.,double(Frame));
	if (Offset != LastOffset)
	{
		UGhostApproachComponent::SafeStep(*this,SideAxis*(Offset-LastOffset),true);
		LastOffset = Offset;
	}
}

void AGhostRivalCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (const auto* Profile = Cast<UGhostRivalProfile>(Combat->MoveSet.Get()))
		Brain.Observe(*this,*Profile,GetWorld()->GetTimeSeconds());
	if (IsDrawing() || Health->IsDead() || Combat->IsFrozen() || Combat->IsStunned() ||
		Guard->IsBroken() || UGhostExecutionComponent::Occupied(this) || !GetCharacterMovement()->IsMovingOnGround()) return;
	if (Combat->IsBusy())
	{
		Footwork();
		return;
	}
	// A high-frequency practice guard can start as soon as the previous
	// block ends. Don't blend a single frame of idle into the same slot.
	const auto* S = GhostQuick::Active(GetWorld());
	if (S && S->Behavior == EGhostBehavior::Defense && !IsPassive() && S->GuardWeight() > 0.f)
	{
		const double Now = GetWorld()->GetTimeSeconds();
		const auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
		// Reacquire between guards. Without this turn a boxer circling behind
		// a continuously guarding rival would leave him facing away forever.
		if (Now >= PracticeGuardReady && Player && !UGhostExecutionComponent::Protected(Player)
			&& GetActorForwardVector().Dot((Player->GetActorLocation()-GetActorLocation()).GetSafeNormal2D()) > .94
			&& Combat->TryStartMove(TEXT("Rival.Guard")))
		{
			PracticeGuardReady = Now + 2. / S->GuardWeight();
			return;
		}
	}
	UpdateGait();
}

bool AGhostRivalCharacter::SampleCombatStance(FGhostGuardPose& Out) const
{
	if (!bCloseStep || Combat->IsBusy() || IsDrawing() || !GetCharacterMovement()->IsMovingOnGround()) return false;
	Out = {};
	// Hold a lower line while circling. The high cross-body block is reserved for Rival.Guard.
	const bool bStill = GetVelocity().SizeSquared2D() < 225.;
	Out.Stance = bStill ? UGhostAnimInstance::GuardWalk(0) : Combat->MoveSet->Idle.Get();
	Out.StanceWeight = bStill ? .46f : .54f;
	Out.StanceTime = .14f;
	return Out.Stance != nullptr;
}

void AGhostRivalCharacter::UpdateGait()
{
	const auto* Profile = Combat->MoveSet.Get();
	auto* Anim = GetMesh()->GetAnimInstance();
	if (!Profile || !Anim) return;
	const auto* Hero = UGameplayStatics::GetPlayerPawn(this,0);
	const float Speed = GetVelocity().Size2D();
	const float Gap = Hero ? GetHorizontalDistanceTo(Hero) : BIG_NUMBER;
	bCloseStep = Gap < (bCloseStep ? 325.f : 275.f) && Speed < 248.f;
	GetCharacterMovement()->MaxWalkSpeed = Gap < 285.f ? 182.f : 395.f;
	if (Hero && !IsPassive())
	{
		const double Aim = (Hero->GetActorLocation()-GetActorLocation()).Rotation().Yaw;
		const double Yaw = FMath::FixedTurn(GetActorRotation().Yaw,Aim,420.*GetWorld()->GetDeltaSeconds());
		SetActorRotation(FRotator(0.,Yaw,0.));
	}
	const double Angle = FRotator::ClampAxis(GetVelocity().Rotation().Yaw - GetActorRotation().Yaw);
	if (Speed > 15.f && FMath::Abs(FMath::FindDeltaAngleDegrees(WalkSector*45.,Angle)) > 28.)
		WalkSector = FMath::RoundToInt(Angle/45.)%8;
	const bool bWalk = bCloseStep || (Speed > 15.f && WalkSector != 0);
	UAnimSequence* Clip = bWalk ? UGhostAnimInstance::GuardWalk(Speed > 15.f ? WalkSector : 0) : nullptr;
	if (Speed <= 15.f) Clip = Profile->Idle;
	if (!Clip && !Profile->Run.IsEmpty()) Clip = Profile->Run[0];
	if (!Clip) return;
	const float Rate = Clip == Profile->Idle ? 1.f : FMath::Clamp(Speed/(bWalk ? 155.f : 360.f),.55f,1.65f);
	if (Gait && GaitClip == Clip && Anim->Montage_IsPlaying(Gait))
	{
		Anim->Montage_SetPlayRate(Gait,Rate);
		return;
	}
	GaitClip = Clip;
	Gait = Anim->PlaySlotAnimationAsDynamicMontage(Clip,TEXT("DefaultSlot"),.16f,.12f,Rate);
	if (Gait)
	{
		const FName Section = Gait->GetSectionName(0);
		Anim->Montage_SetNextSection(Section,Section,Gait);
	}
}

void AGhostRivalCharacter::ResetAI()
{
	Brain.Reset();
	Step = {};
	Reply = Ending = NAME_None;
	EscapeTravel = FVector::ZeroVector;
	LastMotionFrame = 0.f;
	PracticeGuardReady = 0.;
	bCloseStep = false;
	WalkSector = 0;
	GetCharacterMovement()->MaxWalkSpeed = 395.f;
	WindupTurnRate = 160.f;
	Riposte = NAME_None;
	bPursueHit = false;
	Recovery = 0.f;
	Super::ResetAI();
}
