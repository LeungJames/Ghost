#include "Feedback/GhostCombatFeedbackComponent.h"

#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraShakeAsset.h"
#include "Engine/World.h"
#include "GameFramework/GameplayCameraRigComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/WorldSettings.h"
#include "Ghost/Ghost.h"
#include "Characters/GhostCharacter.h"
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
	if (!bUseGameplayCamera || !Character || !Player || !Player->IsLocalPlayerController())
	{
		return;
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
		ReleaseCamera();
	}
}

void UGhostCombatFeedbackComponent::PlayImpact(UCameraShakeAsset* Shake, UCameraRigAsset* Rig, float Scale)
{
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

	// Both effects use game seconds, including the slow portion of the FOV pulse.
	EndSlowMotion();
	UWorld* World = GetWorld();
	if (Settings.SlowMoSeconds > 0.f && Settings.TimeDilation > 0.f && Settings.TimeDilation < 1.f)
	{
		AWorldSettings* WorldSettings = World->GetWorldSettings();
		SlowWorld = WorldSettings;
		OriginalTimeDilation = WorldSettings->TimeDilation;
		AppliedTimeDilation = WorldSettings->SetTimeDilation(OriginalTimeDilation * Settings.TimeDilation);
		World->GetTimerManager().SetTimer(SlowMotionTimer, this, &UGhostCombatFeedbackComponent::EndSlowMotion,
			Settings.SlowMoSeconds, false);
	}

	PulseFOV(Settings.FOVBoost, Settings.FOVSeconds);
}

void UGhostCombatFeedbackComponent::PulseFOV(float Degrees, float Seconds, float PeakFraction)
{
	RemoveFOVPulse();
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
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(SlowMotionTimer);
	// Another system may have taken control of time dilation since this dodge began.
	if (SlowWorld.IsValid() && SlowWorld->TimeDilation == AppliedTimeDilation)
	{
		SlowWorld->SetTimeDilation(OriginalTimeDilation);
	}
	SlowWorld.Reset();
}

void UGhostCombatFeedbackComponent::RemoveFOVPulse()
{
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(FOVPulseTimer);
	if (IsValid(FOVPulse)) FOVPulse->Stop();
	FOVPulse = nullptr;
}

void UGhostCombatFeedbackComponent::ResetFeedback()
{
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
