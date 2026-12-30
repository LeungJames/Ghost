#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Characters/GhostRivalCharacter.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Engine/World.h"
#include "GameFramework/GameplayCameraRigComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Feedback/GhostClashFeedbackComponent.h"
#include "Feedback/GhostCombatTime.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Ghost/Ghost.h"
#include "Characters/GhostCharacter.h"
#include "GhostCombatCameraModifier.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostPerfectDodgeCameraModifier.h"
#include "Combat/Data/GhostPerfectDodgeSettings.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "TimerManager.h"

UGhostCombatFeedbackComponent::UGhostCombatFeedbackComponent()
{
	FollowRig = TSoftObjectPtr<UCameraRigAsset>(FSoftObjectPath(TEXT("/Game/Combat/Camera/CR_GhostFollow.CR_GhostFollow")));
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UGhostCombatFeedbackComponent::BeginPlay()
{
	Super::BeginPlay();
	if (AGhostCharacter* Character = Cast<AGhostCharacter>(GetOwner()))
	{
		if (GetNetMode() != NM_DedicatedServer) DodgeEcho.Prepare(*Character);
		if (auto* Combat = Character->FindComponentByClass<UGhostCombatComponent>())
			Combat->OnPerfectDodge.AddUniqueDynamic(this,&UGhostCombatFeedbackComponent::ConfirmDodge);
		Character->ReceiveControllerChangedDelegate.AddDynamic(this, &UGhostCombatFeedbackComponent::OnControllerChanged);
		OnControllerChanged(Character, nullptr, Character->GetController());
	}
}

void UGhostCombatFeedbackComponent::OnControllerChanged(APawn* Pawn, AController* OldController, AController* NewController)
{
	ReleaseCamera();
	if (auto* FX = Pawn->FindComponentByClass<UGhostWeaponFXComponent>()) FX->ResetPerfectDodge();
	APlayerController* Player = Cast<APlayerController>(NewController);
	AGhostCharacter* Character = Cast<AGhostCharacter>(Pawn);
	if (!Character || !Player || !Player->IsLocalPlayerController())
	{
		return;
	}

	// Final-view composition also works on the spring arm fallback.
	if (auto* Manager = Player->PlayerCameraManager.Get())
	{
		Presentation = Cast<UGhostCombatCameraModifier>(Manager->AddNewCameraModifier(UGhostCombatCameraModifier::StaticClass()));
		if (Presentation) Presentation->Attach(*Character);
	}
	if (!bUseGameplayCamera) return;

	if (ContactShakes.IsEmpty())
	{
		for (const TCHAR* Tier : {TEXT("Light"), TEXT("Heavy"), TEXT("Break"), TEXT("Execution")})
		{
			const FString Path = FString::Printf(TEXT("/Game/Combat/Camera/CS_Ghost%s.CS_Ghost%s"), Tier, Tier);
			ContactShakes.Add(LoadObject<UCameraShakeAsset>(nullptr, *Path));
		}
	}

	UCameraRigAsset* BaseRig = FollowRig.LoadSynchronous();
	if (!BaseRig || !BaseRig->RootNode)
	{
		UE_LOG(LogGhost, Warning, TEXT("No valid combat camera rig. Keeping FollowCamera."));
		return;
	}

	Camera = NewObject<UGameplayCameraRigComponent>(Character, NAME_None, RF_Transient);
	Camera->SetAutoActivate(false);
	Camera->bRunStandaloneCameraSystem = true;
	Camera->bSetControlRotationWhenViewTarget = false;
	Camera->CameraRigReference.SetCameraRig(BaseRig);
	Camera->SetupAttachment(Character->GetCameraBoom(), USpringArmComponent::SocketName);
	Camera->RegisterComponent();
	Camera->AddTickPrerequisiteComponent(Character->GetCameraBoom());
	Camera->ActivateCameraForPlayerController(Player, false);

	// The plugin creates its output camera lazily on its first tick. Switch only once it is ready.
	AddTickPrerequisiteComponent(Camera);
	bWaitingForRig = true;
	SetComponentTickEnabled(true);
}

void UGhostCombatFeedbackComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (EvadedAt >= 0.)
	{
		const float Age = float(GetWorld()->GetAudioTimeSeconds()-EvadedAt);
		if (Age < .8f && Age >= 0.f) DodgeEcho.Sample(*CastChecked<AGhostCharacter>(GetOwner()),Age/.8f);
		else
		{
			DodgeEcho.Clear();
			EvadedAt = -1.;
		}
	}
	SetComponentTickEnabled(EvadedAt >= 0.);
	if (!bWaitingForRig) return;
	bWaitingForRig = false;
	if (IsValid(Camera) && Camera->HasCameraSystem() && Camera->GetOutputCameraComponent())
	{
		CastChecked<AGhostCharacter>(GetOwner())->GetFollowCamera()->Deactivate();
	}
	else
	{
		UE_LOG(LogGhost, Warning, TEXT("Gameplay Cameras could not start. Keeping FollowCamera."));
		ReleaseRig();
	}
}

FString UGhostCombatFeedbackComponent::PresentationDebug() const
{
	return IsValid(Presentation) ? Presentation->Describe() : TEXT("Camera inactive");
}

bool UGhostCombatFeedbackComponent::ShakeContact(EGhostShakeTier Tier, float Strength)
{
	const int32 Slot = int32(Tier);
	if (!ContactShakes.IsValidIndex(Slot) || !ContactShakes[Slot] || !ContactShakes[Slot]->RootNode ||
		!IsValid(Camera) || !Camera->HasCameraSystem()) return false;
	if (Strength <= 0.f || ShakeStrength <= 0.f || GhostFeedback::ShakeScale() <= 0.f) return true;
	PlayImpact(ContactShakes[Slot], nullptr, Strength);
	return ActiveShake.IsValid();
}

bool UGhostCombatFeedbackComponent::IsShaking() const
{
	return IsValid(Camera) && Camera->HasCameraSystem() && ActiveShake.IsValid() && Camera->IsCameraShakeAssetPlaying(ActiveShake);
}

void UGhostCombatFeedbackComponent::StrikeBlocked(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, bool bHeavy)
{
	const auto* Hero = Cast<AGhostCharacter>(GetOwner());
	if (!Hero || Contact.Attacker.Get() != Hero || !Hero->IsLocallyControlled() || !Hero->IsPlayerControlled()) return;
	const auto Cue = Hit.Presentation ? Hit.Presentation->Cue : FGhostPresentationCue();
	const bool bLeft = Contact.SourceBone == TEXT("hand_l") || Contact.SourceBone == TEXT("foot_l");
	const float Side = Hit.SwingSide != 0.f ? Hit.SwingSide : bLeft ? -1.f : 1.f;
	using S = EGhostGuardStyle;
	const S Style = Hit.Shape == EGhostHitShape::Fist ? S::Fist : Cue.Weapon == EGhostWeaponFeel::Axe ? S::Axe :
		Cue.Weapon == EGhostWeaponFeel::Ember ? S::Ember : S::Katana;

	// This is recoil on the striking limb. No hit confirmation, player block
	// or parry event is produced, even if the boxer also counters this frame.
	if (auto* Bones = Hero->FindComponentByClass<UGhostBoneImpactComponent>())
	{
		FGhostBoneImpactSettings Pulse;
		const bool bSword = Contact.Victim && Contact.Victim->IsA<AGhostRivalCharacter>();
		Pulse.RecoilDegrees = bHeavy ? (bSword ? 8.f : 5.7f) : Cue.bRapid ? 3.f : bSword ? 5.f : 4.4f;
		Pulse.Duration = bHeavy ? .145f : Cue.bRapid ? .075f : .11f;
		Pulse.ReboundRatio = .42f;
		Bones->PlayImpact(Contact, Pulse, true);
	}
	if (auto* Clash = Hero->FindComponentByClass<UGhostClashFeedbackComponent>())
		Clash->Deflect(Contact, Style, bHeavy, Side);
	if (IsValid(Presentation)) Presentation->Deflect(Contact, bHeavy, Side);
}

void UGhostCombatFeedbackComponent::BreakContact(FVector Point, AActor* Target)
{
	if (IsValid(Presentation)) Presentation->BreakContact(Point, Target);
}

void UGhostCombatFeedbackComponent::PlayImpact(UCameraShakeAsset* Shake, UCameraRigAsset* Rig, float Scale)
{
	Scale *= GhostFeedback::ShakeScale();
	if (!IsValid(Camera) || !Camera->HasCameraSystem())
	{
		return;
	}
	if (Shake && Shake->RootNode && Scale > 0.f && ShakeStrength > 0.f)
	{
		if (ActiveShake.IsValid())
		{
			Camera->StopCameraShakeAsset(ActiveShake, true);
		}
		ActiveShake = Camera->StartCameraShakeAsset(Shake, Scale * ShakeStrength);
	}
	if (Rig && Rig->RootNode)
	{
		if (ActiveModifier.IsValid())
		{
			Camera->StopCameraModifierRig(ActiveModifier, true);
		}
		ActiveModifier = Camera->StartVisualCameraModifierRig(Rig);
		GetWorld()->GetTimerManager().SetTimer(ModifierTimer, this, &UGhostCombatFeedbackComponent::BlendOutModifier,
			FMath::Max(ModifierDuration, 0.01f), false);
	}
}

void UGhostCombatFeedbackComponent::BlendOutModifier()
{
	// Keep the handle during the exit blend so an interrupt or repeat can still remove the rig.
	if (IsValid(Camera) && Camera->HasCameraSystem() && ActiveModifier.IsValid())
	{
		Camera->StopCameraModifierRig(ActiveModifier);
	}
}

void UGhostCombatFeedbackComponent::PlayPerfectDodge(const FGhostPerfectDodgeSettings& Settings)
{
	const auto* Pawn = Cast<APawn>(GetOwner());
	auto* Player = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!Player || !Player->IsLocalPlayerController()) return;

	// Capture before the dodge sheaths the blade or starts moving the capsule.
	if (auto* Hero = Cast<AGhostCharacter>(GetOwner())) DodgeEcho.Pose.Capture(*Hero);
	if (auto* Combat = Pawn->FindComponentByClass<UGhostCombatComponent>())
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Dodge(*Combat, Settings);
	PulseFOV(Settings.FOVBoost, Settings.FOVSeconds);
}

void UGhostCombatFeedbackComponent::ConfirmDodge()
{
	auto* Hero = Cast<AGhostCharacter>(GetOwner());
	if (!Hero || !Hero->IsLocallyControlled() || !DodgeEcho.Pose.Body) return;
	if (IsValid(Presentation)) Presentation->Dodge(Hero->GetActorLocation());
	// A red threat has its own silhouette disintegration and travel trail.
	if (const auto* Combat = Hero->FindComponentByClass<UGhostCombatComponent>(); Combat && Combat->IsCounterShifting())
	{
		DodgeEcho.Clear();
		EvadedAt = -1.;
		return;
	}
	const auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
	EvadedAt = GetWorld()->GetAudioTimeSeconds();
	DodgeEcho.Start(*Hero,Party && Party->IsMage(),Hero->GetActorRightVector()-.42*Hero->GetActorForwardVector());
	SetComponentTickEnabled(true);
}

void UGhostCombatFeedbackComponent::PulseFOV(float Degrees, float Seconds, float PeakFraction)
{
	RemoveFOVPulse();
	if (IsValid(Presentation))
	{
		Presentation->SpecialPulse(Degrees, Seconds, PeakFraction);
		return;
	}
	Degrees *= GhostFeedback::CameraScale();
	const auto* Pawn = Cast<APawn>(GetOwner());
	const auto* Player = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!Player || !Player->IsLocalPlayerController() || Seconds <= 0.f || Degrees == 0.f) return;
	if (APlayerCameraManager* Manager = Player->PlayerCameraManager; IsValid(Manager))
	{
		FOVPulse = Cast<UGhostPerfectDodgeCameraModifier>(
			Manager->AddNewCameraModifier(UGhostPerfectDodgeCameraModifier::StaticClass()));
		if (FOVPulse)
		{
			FOVPulse->Start(Degrees, Seconds, PeakFraction);
			GetWorld()->GetTimerManager().SetTimer(FOVPulseTimer, this, &UGhostCombatFeedbackComponent::RemoveFOVPulse,
				Seconds, false);
		}
	}
}

void UGhostCombatFeedbackComponent::PerfectContact(FVector Point, float Degrees)
{
	if (IsValid(Presentation)) Presentation->PerfectContact(Point, Degrees);
	else PulseFOV(-Degrees, .2f, .24f);
}

void UGhostCombatFeedbackComponent::Transition(FVector Point, bool bParty)
{
	if (IsValid(Presentation)) Presentation->Transition(Point, bParty);
}

void UGhostCombatFeedbackComponent::VoidTension(FVector Point, float Strength)
{
	if (IsValid(Presentation)) Presentation->VoidTension(Point, Strength);
}

void UGhostCombatFeedbackComponent::VoidBurst(FVector Point)
{
	if (IsValid(Presentation)) Presentation->Release(Point, true);
}

void UGhostCombatFeedbackComponent::Storm(FVector Point)
{
	if (IsValid(Presentation)) Presentation->Release(Point, false);
}

void UGhostCombatFeedbackComponent::EndSlowMotion()
{
	if (auto* World = GetWorld())
		if (auto* Time = World->GetSubsystem<UGhostCombatTime>()) Time->Cancel(GetOwner());
}

void UGhostCombatFeedbackComponent::RemoveFOVPulse()
{
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(FOVPulseTimer);
	if (IsValid(FOVPulse)) FOVPulse->Stop();
	FOVPulse = nullptr;
}

void UGhostCombatFeedbackComponent::ResetFeedback()
{
	DodgeEcho.Clear();
	EvadedAt = -1.;
	if (IsValid(Presentation)) Presentation->ResetPresentation();
	EndSlowMotion();
	RemoveFOVPulse();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ModifierTimer);
	}
	if (IsValid(Camera) && Camera->HasCameraSystem())
	{
		if (ActiveShake.IsValid())
		{
			Camera->StopCameraShakeAsset(ActiveShake, true);
		}
		if (ActiveModifier.IsValid())
		{
			Camera->StopCameraModifierRig(ActiveModifier, true);
		}
	}
	ActiveShake = FCameraShakeInstanceID();
	ActiveModifier = FCameraRigInstanceID();
}

void UGhostCombatFeedbackComponent::ReleaseCamera()
{
	ResetFeedback();
	if (IsValid(Presentation)) Presentation->Detach();
	Presentation = nullptr;
	ReleaseRig();
}

void UGhostCombatFeedbackComponent::ReleaseRig()
{
	bWaitingForRig = false;
	SetComponentTickEnabled(EvadedAt >= 0.);
	if (IsValid(Camera))
	{
		RemoveTickPrerequisiteComponent(Camera);
		Camera->Deactivate();
		Camera->DestroyComponent();
		if (AGhostCharacter* Character = Cast<AGhostCharacter>(GetOwner()))
		{
			Character->GetFollowCamera()->Activate();
		}
	}
	Camera = nullptr;
}

void UGhostCombatFeedbackComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		if (auto* Combat = Pawn->FindComponentByClass<UGhostCombatComponent>())
			Combat->OnPerfectDodge.RemoveDynamic(this,&UGhostCombatFeedbackComponent::ConfirmDodge);
		Pawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UGhostCombatFeedbackComponent::OnControllerChanged);
	}
	ReleaseCamera();
	Super::EndPlay(EndPlayReason);
}
