#include "Combat/GhostExecutionComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostCombatTime.h"
#include "Feedback/GhostCombatAudioBus.h"
#include "Feedback/GhostHitFlashComponent.h"
#include "Feedback/GhostRivalVisualComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Misc/PackageName.h"
#include "UObject/ConstructorHelpers.h"

namespace GhostExecutions
{
static const FName Claimed(TEXT("Ghost.Execution.Participant"));
static const TCHAR* ProfilePath = TEXT("/Game/Combat/Data/DA_Executions");
}

UGhostExecutionComponent::UGhostExecutionComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Parry(TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_Hit_Seq"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Return(TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_End_Seq"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Kneel(TEXT("/Game/AnimationPacks/Witch_Animation_Set/Animations/knockdown_knee_start"));
	DuelParry = Parry.Object;
	DuelReturn = Return.Object;
	DuelKneel = Kneel.Object;
}

void UGhostExecutionComponent::BeginPlay()
{
	Super::BeginPlay();
	Hero = CastChecked<ACharacter>(GetOwner());
	Combat = Hero->FindComponentByClass<UGhostCombatComponent>();
	if (!Profile && FPackageName::DoesPackageExist(GhostExecutions::ProfilePath))
		Profile = LoadObject<UGhostExecutionProfile>(nullptr, TEXT("/Game/Combat/Data/DA_Executions.DA_Executions"));
	if (Combat) Combat->OnCombatReset.AddUniqueDynamic(this,&UGhostExecutionComponent::ResetExecution);
}

void UGhostExecutionComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	ResetExecution();
	if (IsValid(Combat)) Combat->OnCombatReset.RemoveDynamic(this,&UGhostExecutionComponent::ResetExecution);
	Super::EndPlay(Reason);
}

bool UGhostExecutionComponent::Occupied(const AActor* Actor)
{
	return IsValid(Actor) && Actor->ActorHasTag(GhostExecutions::Claimed);
}

bool UGhostExecutionComponent::Protected(const AActor* Actor)
{
	if (Occupied(Actor)) return true;
	const auto* Execution = IsValid(Actor) ? Actor->FindComponentByClass<UGhostExecutionComponent>() : nullptr;
	return Execution && Actor->GetWorld() && Actor->GetWorld()->GetAudioTimeSeconds() < Execution->ProtectedUntil;
}

bool UGhostExecutionComponent::IsVictim(const AActor* Actor) const
{
	return bExecuting && Actor && Other.Body.Get() == Actor;
}

void UGhostExecutionComponent::TakeControl(FParticipant& Fighter, ACharacter& Body, ACharacter& Partner)
{
	auto* C = Body.FindComponentByClass<UGhostCombatComponent>();
	C->StopStep();
	C->bLaunchDown = C->bHeavyDown = false;
	Body.StopJumping();
	Body.ConsumeMovementInputVector();
	if (auto* Controller = Body.GetController()) Controller->StopMovement();
	auto* Move = Body.GetCharacterMovement();
	Move->ClearAccumulatedForces();
	Move->StopMovementImmediately();
	Fighter.Body = &Body;
	Fighter.Anim = Body.GetMesh()->GetAnimInstance();
	Fighter.ResetSerial = C->ResetSerial;
	Fighter.bMovementTick = Move->IsComponentTickEnabled();
	Move->SetComponentTickEnabled(false);
	auto* Capsule = Body.GetCapsuleComponent();
	Fighter.bIgnored = Capsule->GetMoveIgnoreActors().Contains(&Partner);
	Capsule->IgnoreActorWhenMoving(&Partner,true);
	Body.GetMesh()->AddTickPrerequisiteComponent(this);
}

void UGhostExecutionComponent::Release(FParticipant& Fighter, ACharacter* Partner, bool bHoldDeath)
{
	auto* Body = Fighter.Body.Get();
	if (Body)
	{
		if (auto* Mesh = Body->GetMesh()) Mesh->RemoveTickPrerequisiteComponent(this);
		if (auto* Capsule = Body->GetCapsuleComponent(); Capsule && Partner && !Fighter.bIgnored)
			Capsule->IgnoreActorWhenMoving(Partner,false);
		if (auto* Movement = Body->GetCharacterMovement())
		{
			Movement->StopMovementImmediately();
			Movement->SetComponentTickEnabled(Fighter.bMovementTick);
		}
		Body->ConsumeMovementInputVector();
		if (Fighter.Montage.IsValid() && Fighter.Anim.IsValid())
		{
			if (bHoldDeath) DeathPoses.Add({Body,Fighter.Montage});
			else Fighter.Anim->Montage_Stop(.095f,Fighter.Montage.Get());
		}
		Body->Tags.Remove(GhostExecutions::Claimed);
	}
	Fighter = {};
}

bool UGhostExecutionComponent::TryExecute()
{
	FStaging Plan;
	if (bEntering || !Select(Plan) || Occupied(Hero)) return false;
	TGuardValue<bool> Guard(bEntering,true);
	auto* Target = Plan.Target.Get();
	auto* Enemy = Target ? Target->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	if (!Enemy) return false;
	const uint32 PlayerSerial = Combat->ResetSerial, EnemySerial = Enemy->ResetSerial;
	// Finishing a move can synchronously reset the arena. Claim both participants only after callbacks finish.
	Combat->InterruptMove();
	if (!IsValid(Enemy) || !IsValid(Combat) || PlayerSerial != Combat->ResetSerial || EnemySerial != Enemy->ResetSerial) return false;
	Enemy->InterruptMove();
	if (!IsValid(Enemy) || !IsValid(Combat) || PlayerSerial != Combat->ResetSerial || EnemySerial != Enemy->ResetSerial ||
		!Eligible(Target) || Combat->IsStunned() || !Profile || !Profile->Scenes.IsValidIndex(Plan.Index)) return false;
	Stage = Plan;
	Scene = Profile->Scenes[Plan.Index];
	if (Stage.bDuel && !Scene.IsMage()) StageDuel();
	Frame = 0.f;
	bKilled = false;
	bExecuting = true;
	if (auto* Audio = GetWorld()->GetSubsystem<UGhostCombatAudioBus>())
		Audio->DuckExecution(Scene.LastFrame/FMath::Max(1.f,30.f*Scene.PlayRate)+.2f);
	Hero->Tags.AddUnique(GhostExecutions::Claimed);
	Target->Tags.AddUnique(GhostExecutions::Claimed);
	TakeControl(Lead,*Hero,*Target);
	TakeControl(Other,*Target,*Hero);
	if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Cancel(Hero);
	if (Combat->MoveSet)
	{
		// Executions use the fighter's primary weapon without changing the saved slot.
		if (Combat->Equipment) Combat->Equipment->Present(Combat->MoveSet);
		if (auto* Player = Cast<AGhostCharacter>(Hero); Player && !Scene.IsMage()) Player->SetBladeDrawn(true,Combat->MoveSet->Grip);
	}
	if (!Pose(Lead,Scene.Hero,false) || !Pose(Other,Scene.Victim,true))
	{
		Finish(false);
		return false;
	}
	SetComponentTickEnabled(true);
	bAnnounced = true;
	OnExecutionChanged.Broadcast(true,Target);
	if (bExecuting) EffectsAt(-1.f);
	return bExecuting;
}

void UGhostExecutionComponent::StageDuel()
{
	// Only edit the private copy. The scene asset and its root curves remain
	// available to ordinary humanoids in the other gyms.
	if (!DuelParry || !DuelReturn || !DuelKneel || Scene.Hero.Segments.Num()!=1 ||
		Scene.Victim.Segments.Num()!=1 || Scene.MatchFrame+8>=Scene.KillFrame) return;
	auto Prefix = [](FGhostExecutionSegment& Track, int32 End)
	{
		const float T = float(End-Track.Begin)/float(Track.End-Track.Begin);
		Track.LastKey = FMath::RoundToInt(FMath::Lerp(float(Track.FirstKey),float(Track.LastKey),T));
		Track.End = End;
	};
	auto Original = Scene.Victim.Segments[0];
	Prefix(Original,Scene.KillFrame);
	const int32 Deflect = Scene.MatchFrame+6;
	Original.FirstKey = FMath::RoundToInt(FMath::Lerp(float(Original.FirstKey),float(Original.LastKey),float(Deflect)/Scene.KillFrame));
	Original.Begin = Deflect;
	Scene.Victim.Segments.Reset();
	auto Insert = [](FGhostExecutionTrack& Track,UAnimSequence* Clip,int32 Start,int32 End,int32 Last)
	{
		auto& S = Track.Segments.AddDefaulted_GetRef();
		S.Begin = Start;
		S.End = End;
		S.Clip = Clip;
		S.LastKey = FMath::Min(Last,Clip->GetNumberOfSampledKeys()-1);
	};
	Insert(Scene.Victim,DuelParry,0,Deflect,18);
	Scene.Victim.Segments.Add(Original);
	Insert(Scene.Victim,DuelKneel,Scene.KillFrame,Scene.LastFrame,MAX_int32);
	const int32 Withdraw = Scene.KillFrame+7;
	if (Scene.LastFrame-Withdraw>6)
	{
		Prefix(Scene.Hero.Segments[0],Withdraw);
		Insert(Scene.Hero,DuelReturn,Withdraw,Scene.LastFrame,MAX_int32);
	}
}

void UGhostExecutionComponent::DuelBeat(float Before)
{
	auto* Target = Other.Body.Get();
	if (!Target) return;
	const bool bMagic = Scene.IsMage();
	const float Cross = bMagic && !Scene.Beats.IsEmpty() ? Scene.Beats[0] : Scene.MatchFrame;
	if (Before<Cross && Frame>=Cross)
	{
		const FVector At = Target->GetMesh()->GetSocketLocation(TEXT("hand_r")) - Stage.Forward*17.;
		if (auto* Visual = Target->FindComponentByClass<UGhostRivalVisualComponent>())
			Visual->ExecutionBeat(false,bMagic,At);
	}
	const float Stow = Scene.LastFrame-5.f;
	if (!bMagic && Before<Stow && Frame>=Stow && Combat->MoveSet)
	{
		if (auto* Player = Cast<AGhostCharacter>(Hero)) Player->SetBladeDrawn(false,Combat->MoveSet->Grip);
		if (auto* FX = Hero->FindComponentByClass<UGhostWeaponFXComponent>()) FX->Draw(false);
	}
}

bool UGhostExecutionComponent::Pose(FParticipant& Fighter, const FGhostExecutionTrack& Track, bool bVictim)
{
	auto* Body = Fighter.Body.Get();
	auto* Anim = Fighter.Anim.Get();
	const auto* S = Track.Segment(Frame);
	if (!Body || !Anim || !Body->GetMesh() || Body->GetMesh()->GetAnimInstance() != Anim || !S || !S->Clip) return false;
	const auto* C = Body->FindComponentByClass<UGhostCombatComponent>();
	if (!C || C->ResetSerial != Fighter.ResetSerial || !C->Health || C->Health->IsDead() != (bVictim && bKilled)) return false;
	if (S->Clip.Get() != Fighter.Clip.Get())
	{
		Fighter.Clip = S->Clip.Get();
		Fighter.Montage = Anim->PlaySlotAnimationAsDynamicMontage(S->Clip,TEXT("DefaultSlot"),.064f,.09f,1.f,1,0.f);
		if (!Fighter.Montage.IsValid()) return false;
		// Pose from one clock, with no autonomous advancement, auto-blend or old notify playback.
		Anim->Montage_SetPlayRate(Fighter.Montage.Get(),0.f);
	}
	auto* Montage = Fighter.Montage.Get();
	if (!Montage || !Anim->Montage_IsActive(Montage)) return false;
	const float Alpha = FMath::Clamp((Frame-S->Begin)/(S->End-S->Begin),0.f,1.f);
	const float Key = FMath::Lerp(float(S->FirstKey),float(S->LastKey),Alpha);
	const float Seconds = Key / float(S->Clip->GetSamplingFrameRate().AsDecimal());
	Anim->Montage_SetPosition(Montage,FMath::Min(Seconds,Montage->GetPlayLength()-.001f));
	const FVector Facing = bVictim && !Scene.bFromBehind ? -Stage.Forward : Stage.Forward;
	Body->SetActorLocationAndRotation(Location(Stage,Scene,Frame,bVictim),Facing.Rotation(),false,nullptr,ETeleportType::TeleportPhysics);
	return true;
}

void UGhostExecutionComponent::Strike()
{
	auto* Target = Other.Body.Get();
	auto* Victim = Target ? Target->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	if (bKilled || !Victim || !Victim->Health || Victim->Health->IsDead()) return;
	bKilled = true;
	const float Damage = Victim->Health->Health;
	KillPoint = Target->GetMesh()->GetSocketLocation(TEXT("spine_04"));
	if (Stage.bDuel)
		if (auto* Visual = Target->FindComponentByClass<UGhostRivalVisualComponent>())
			Visual->ExecutionBeat(true,Scene.IsMage(),KillPoint);
	FGhostResolvedHit Hit;
	Hit.AttackSerial = ++Combat->AttackSerial;
	Hit.bFirstInWindow = Hit.bKilled = true;
	Hit.Contact.Attacker = Hero;
	Hit.Contact.Victim = Target;
	Hit.Contact.ImpactPoint = KillPoint;
	Hit.Contact.AttackDirection = Stage.Forward;
	Hit.Contact.ImpactNormal = -Stage.Forward;
	Hit.Contact.SlashDirection = Scene.IsMage() ? -FVector::UpVector : (Stage.Right - FVector::UpVector*.56).GetSafeNormal();
	Hit.Contact.HitBone = TEXT("spine_04");
	Hit.Contact.MoveID = Scene.ID;
	Hit.Contact.HitIndex = 0;
	Hit.Cue.Weapon = Scene.IsMage() ? EGhostWeaponFeel::Mage : EGhostWeaponFeel::Katana;
	Hit.Cue.Strength = Scene.IsBoss() ? 1.8f : 1.35f;
	Hit.Cue.Tint = Scene.IsMage() ? FLinearColor(.59f,.16f,1) : FLinearColor(1,.66f,.16f);
	Hit.Cue.bHeavy = true;
	Hit.Cue.bSlam = Scene.IsBoss();
	Hit.Cue.SlowRate = .28f;
	Hit.Cue.SlowSeconds = Scene.IsBoss() ? .26f : .17f;
	Hit.Cue.Rumble = .88f;
	Hit.Cue.Shake = .76f;
	Hit.Cue.Stop = 0.f;
	// Normal damage resolution would start a second death montage and interrupt this pair.
	Victim->Health->TakeHit(Damage);
	if (!bExecuting || !Other.Body.IsValid() || !IsValid(Victim)) return;
	if (auto* Flash = Target->FindComponentByClass<UGhostHitFlashComponent>())
		Flash->Flash(Hit);
	Victim->OnReceivedHit.Broadcast(Hero,Damage);
	Combat->OnHit.Broadcast(Target,Damage);
	if (!bExecuting || !Other.Body.IsValid() || !IsValid(Victim)) return;
	Combat->OnResolvedHit.Broadcast(Hit);
	Victim->OnResolvedHit.Broadcast(Hit);
	if (bExecuting)
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Impact(*Combat,Hit);
}

void UGhostExecutionComponent::ClearDeathPoses(bool bAll)
{
	DeathPoses.RemoveAll([bAll](const FDeathPose& Held)
	{
		auto* Body = Held.Body.Get();
		if (!Body || !Held.Montage.IsValid()) return true;
		auto* HP = Body->FindComponentByClass<UGhostHealthComponent>();
		if (!bAll && HP && HP->IsDead()) return false;
		auto* Mesh = Body->GetMesh();
		if (auto* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr) Anim->Montage_Stop(0.f,Held.Montage.Get());
		return true;
	});
}

void UGhostExecutionComponent::Finish(bool bCompleted)
{
	if (!bExecuting) return;
	auto* Target = Other.Body.Get();
	// The bus holds its duck until this call. Ending explicitly on both paths keeps
	// the mix from outliving the scene when the estimated duration runs short.
	if (auto* Audio = GetWorld()->GetSubsystem<UGhostCombatAudioBus>()) Audio->EndExecution();
	if (bCompleted)
	{
		LastPlayed = Scene.ID;
		ProtectedUntil = GetWorld()->GetAudioTimeSeconds()+.35;
	}
	else
	{
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Cancel(Hero);
		if (auto* FX = Hero->FindComponentByClass<UGhostWeaponFXComponent>()) FX->ClearElements();
		// No movement component was ticking during a lift. Release interrupted actors at floor height.
		auto Lower = [](const FParticipant& P, const FVector& Start)
		{
			auto* Body = P.Body.Get();
			auto* C = Body ? Body->FindComponentByClass<UGhostCombatComponent>() : nullptr;
			if (!C || C->ResetSerial != P.ResetSerial) return;
			FVector Here = Body->GetActorLocation();
			if (Here.Z <= Start.Z+.01) return;
			Here.Z = Start.Z;
			Body->SetActorLocation(Here,false,nullptr,ETeleportType::TeleportPhysics);
		};
		Lower(Lead,Stage.Origin);
		Lower(Other,Stage.TargetOrigin);
	}
	if (IsValid(Combat) && Combat->MoveSet)
	{
		if (auto* Player = Cast<AGhostCharacter>(Hero); Player && !Scene.IsMage()) Player->SetBladeDrawn(false,Combat->MoveSet->Grip);
		if (Combat->Equipment) Combat->Equipment->Present(Combat->SelectedSet());
	}
	if (Target)
	{
		if (auto* Flash = Target->FindComponentByClass<UGhostHitFlashComponent>()) Flash->ClearExecution();
		if (Stage.bDuel && !bCompleted)
			if (auto* Visual = Target->FindComponentByClass<UGhostRivalVisualComponent>()) Visual->Disarm(false);
	}
	Release(Lead,Target,false);
	Release(Other,Hero,bCompleted && bKilled);
	ClearEffects();
	bExecuting = bKilled = false;
	Scene = {};
	Stage = {};
	Frame = 0.f;
	SetComponentTickEnabled(!DeathPoses.IsEmpty());
	if (bAnnounced)
	{
		bAnnounced = false;
		OnExecutionChanged.Broadcast(false,Target);
	}
}

void UGhostExecutionComponent::ResetExecution()
{
	Finish(false);
	ProtectedUntil = 0.;
	ClearDeathPoses(true);
	SetComponentTickEnabled(false);
}

void UGhostExecutionComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	ClearDeathPoses(false);
	if (!bExecuting)
	{
		SetComponentTickEnabled(!DeathPoses.IsEmpty());
		return;
	}
	const float Before = Frame;
	Frame = FMath::Min(float(Scene.LastFrame),Frame+Delta*30.f*Scene.PlayRate);
	if (!Profile || !Hero || !Hero->IsPlayerControlled() ||
		!Pose(Lead,Scene.Hero,false) || !Pose(Other,Scene.Victim,true))
	{
		Finish(false);
		return;
	}
	if (Stage.bDuel) DuelBeat(Before);
	if (Before < Scene.KillFrame && Frame >= Scene.KillFrame) Strike();
	if (!bExecuting) return;
	EffectsAt(Before);
	if (Frame >= Scene.LastFrame) Finish(bKilled);
}
