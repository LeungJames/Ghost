#include "Feedback/GhostCombatFeedbackComponent.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Engine/World.h"
#include "GameFramework/GameplayCameraRigComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Feedback/GhostCombatTime.h"
#include "Combat/GhostCombatComponent.h"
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
	SetComponentTickEnabled(true);
}

void UGhostCombatFeedbackComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	SetComponentTickEnabled(false);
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

	if (auto* Combat = Pawn->FindComponentByClass<UGhostCombatComponent>())
		if (auto* Time = GetWorld()->GetSubsystem<UGhostCombatTime>()) Time->Dodge(*Combat, Settings);
	PulseFOV(Settings.FOVBoost, Settings.FOVSeconds);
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
	SetComponentTickEnabled(false);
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
		Pawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UGhostCombatFeedbackComponent::OnControllerChanged);
	}
	ReleaseCamera();
	Super::EndPlay(EndPlayReason);
}
