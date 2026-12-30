#include "Combat/GhostPartyComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Training/GhostCombatRecorder.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"

#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostPartyProfile.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

UGhostPartyComponent::UGhostPartyComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UGhostPartyComponent::BeginPlay()
{
	Super::BeginPlay();
	Hero = CastChecked<AGhostCharacter>(GetOwner());
	Combat = Hero->FindComponentByClass<UGhostCombatComponent>();
	if (!Profile)
		Profile = LoadObject<UGhostPartyProfile>(nullptr, TEXT("/Game/Combat/Data/DA_Party.DA_Party"));
	if (!Combat || !Profile || !Profile->Mage) return;
	if (GetNetMode() != NM_DedicatedServer) Outgoing.Prepare(*Hero);
	Combat->OnCombatReset.AddUniqueDynamic(this, &UGhostPartyComponent::ResetParty);
	Combat->OnReceivedHit.AddUniqueDynamic(this, &UGhostPartyComponent::OnHurt);
	Combat->OnMoveStarted.AddUniqueDynamic(this, &UGhostPartyComponent::OnStarted);
	Hero->ReceiveControllerChangedDelegate.AddUniqueDynamic(this, &UGhostPartyComponent::OnControl);
	AddTickPrerequisiteComponent(Combat);
}

void UGhostPartyComponent::EndPlay(EEndPlayReason::Type Reason)
{
	if (IsValid(Combat))
	{
		Combat->OnCombatReset.RemoveDynamic(this, &UGhostPartyComponent::ResetParty);
		Combat->OnReceivedHit.RemoveDynamic(this, &UGhostPartyComponent::OnHurt);
		Combat->OnMoveStarted.RemoveDynamic(this, &UGhostPartyComponent::OnStarted);
	}
	if (IsValid(Hero)) Hero->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UGhostPartyComponent::OnControl);
	FinishTransition();
	Super::EndPlay(Reason);
}

float UGhostPartyComponent::Cooldown() const
{
	if (const auto* Lab = GhostPractice::Active(GetWorld()); Lab && Lab->bParty) return 0.f;
	return GetWorld() ? FMath::Max(0.f, float(ReadyAt - GetWorld()->GetAudioTimeSeconds())) : 0.f;
}

bool UGhostPartyComponent::IsSwitching() const
{
	return GetWorld() && GetWorld()->GetAudioTimeSeconds() - SwitchedAt < .45;
}

float UGhostPartyComponent::AssistAge() const
{
	return GetWorld() ? float(GetWorld()->GetAudioTimeSeconds() - AssistedAt) : 1000.f;
}

void UGhostPartyComponent::ReleaseMove()
{
	// InterruptMove also thaws the character and releases air hang. A handoff must do neither.
	const FVector Velocity = Combat->Movement->Velocity;
	Combat->FinishMove(false);
	if (Combat->Movement->IsFalling()) Combat->Movement->Velocity = Velocity;
	Combat->ClearCounter();
	Combat->ResetDirection();
	Combat->Pending = {};
	Combat->bShootDown = Combat->bLaunchDown = Combat->bHeavyDown = Combat->bChase = Combat->bCounterDive = false;
	Combat->AttackDirection = FVector::ZeroVector;
}

void UGhostPartyComponent::SetFighter(bool bToMage)
{
	auto* Mesh = Hero->GetMesh();
	if (!Swordsman)
	{
		// Capture the level's armor tint after the game mode has finished styling the pawn.
		Swordsman = Combat->MoveSet;
		for (int32 I = 0; I < Mesh->GetNumMaterials(); ++I)
		{
			auto* Original = Mesh->GetMaterial(I);
			OriginalSkin.Add(Original);
			auto* Dynamic = Cast<UMaterialInstanceDynamic>(Original);
			auto* Base = Dynamic ? Dynamic->Parent.Get() : Original;
			auto* Material = Base ? UMaterialInstanceDynamic::Create(Base, this) : nullptr;
			if (Material)
				Material->SetVectorParameterValue(TEXT("Paint Tint"), Base->GetName().Contains(TEXT("_02")) ?
					Profile->Torso : Profile->Armor);
			MageSkin.Add(Material ? static_cast<UMaterialInterface*>(Material) : Original);
		}
	}
	bMage = bToMage;
	const auto& Skin = bMage ? MageSkin : OriginalSkin;
	for (int32 I = 0; I < Skin.Num(); ++I) Mesh->SetMaterial(I, Skin[I]);
	Combat->MoveSet = bMage ? Profile->Mage : Swordsman;
	Combat->Equipment->SetFighter(bMage ? Profile->Mage.Get() : nullptr, Profile->MageLoadout);
}

bool UGhostPartyComponent::TrySwitch()
{
	if (auto* Recorder = GetOwner()->FindComponentByClass<UGhostCombatRecorder>())
		Recorder->Edge(TEXT("E"),!IsSwitching() && Combat && !Combat->IsStunned(),false,Cooldown());
	if (bChanging || UGhostExecutionComponent::Occupied(Hero) || !Profile || !Profile->Mage || !Combat || !Combat->MoveSet || !Combat->Equipment ||
		!Hero->IsPlayerControlled() || Combat->IsCounterShifting() || Combat->IsStunned() || IsSwitching() || Cooldown() > 0.f) return false;
	auto* Orbit = Hero->FindComponentByClass<UGhostOrbitBladeComponent>();
	if (const auto* M = Combat->Active)
	{
		using E = EGhostAction;
		// The airborne recall precedes the plunge. Only the live pass can be handed off.
		if (M->Action == E::DiveStart && (Combat->bCounterDive || !Orbit || !Orbit->IsRecalling())) return false;
		if (M->bUninterruptible || M->Action == E::Reaction || M->Action == E::Dodge ||
			M->Action == E::DiveLoop || M->Action == E::Rise) return false;
	}
	TGuardValue<bool> Guard(bChanging, true);
	const uint32 Serial = Combat->ResetSerial;
	FinishTransition();
	SwitchedAt = GetWorld()->GetAudioTimeSeconds();
	ReadyAt = SwitchedAt + Profile->SwitchCooldown;
	ChooseSide();
	if (GetNetMode() != NM_DedicatedServer) Outgoing.Pose.Capture(*Hero);
	if (Orbit) Orbit->LeaveFighter();
	// The incoming fighter never inherits the outgoing stance.
	Combat->ReleaseGuard();
	if (auto* Stance = Hero->FindComponentByClass<UGhostGuardComponent>()) Stance->ClearResistance();
	ReleaseMove();
	if (Combat->ResetSerial != Serial || Combat->IsStunned())
	{
		FinishTransition();
		return false;
	}
	SetFighter(!bMage);
	if (GetNetMode() != NM_DedicatedServer) BeginTransition();
	return true;
}

void UGhostPartyComponent::ResetParty()
{
	FinishTransition();
	SwitchedAt = AssistedAt = -1000.;
	ReadyAt = 0.;
	if (bMage && Combat && Combat->Equipment)
	{
		SetFighter(false);
		Combat->Equipment->ResetSelection();
	}
}

void UGhostPartyComponent::OnControl(APawn*, AController* Old, AController* Next)
{
	if (Old && Old != Next)
	{
		FinishTransition();
		SwitchedAt = AssistedAt = -1000.;
	}
}

void UGhostPartyComponent::OnStarted(FName)
{
	StopRetreat();
	// Never leave an attacking hand or staff visually offset from the true origin.
	EndArrival();
}

void UGhostPartyComponent::OnHurt(AActor*, float)
{
	FinishTransition();
	SwitchedAt = AssistedAt = -1000.;
}

void UGhostPartyComponent::Burst(UNiagaraSystem* FX, USoundBase* Sound, FVector Point)
{
	if (GetNetMode() == NM_DedicatedServer) return;
	if (FX)
		if (auto* Effect = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, FX, Point))
			Bursts.Add(Effect);
	if (!Sound) return;
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogTemp, Display, TEXT("GHOST_SFX frame=%llu id=%s volume=.64 pitch=1.0"), GFrameCounter, *Sound->GetName());
#endif
	if (auto* Audio = UGameplayStatics::SpawnSoundAtLocation(this, Sound, Point, FRotator::ZeroRotator, .64f))
		Sounds.Add(Audio);
}

void UGhostPartyComponent::FinishTransition()
{
	StopRetreat();
	EndArrival();
	Outgoing.Clear();
	for (auto& Effect : Bursts) if (Effect.IsValid()) Effect->DeactivateImmediate();
	for (auto& Audio : Sounds) if (Audio.IsValid()) Audio->Stop();
	Bursts.Reset();
	Sounds.Reset();
	SetComponentTickEnabled(false);
}
