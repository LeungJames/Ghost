#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Core/CameraRigInstanceID.h"
#include "Core/CameraShakeInstanceID.h"
#include "Engine/TimerHandle.h"
#include "Feedback/GhostWindEcho.h"
#include "GhostCombatFeedbackComponent.generated.h"

class AController;
class APawn;
class UCameraRigAsset;
class UCameraShakeAsset;
class UGameplayCameraRigComponent;
class UGhostCombatCameraModifier;
class UGhostPerfectDodgeCameraModifier;
struct FGhostHitContext;
struct FGhostHitWindow;
struct FGhostPerfectDodgeSettings;
enum class EGhostShakeTier : uint8 { Light, Heavy, Break, Execution };

/** Local visual feedback. The character's spring arm remains responsible for input and collision. */
UCLASS(ClassGroup=Camera, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostCombatFeedbackComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UGhostCombatFeedbackComponent();

	void PlayImpact(UCameraShakeAsset* Shake, UCameraRigAsset* Rig, float Scale);
	bool ShakeContact(EGhostShakeTier Tier, float Strength);
	bool IsShaking() const;
	void StrikeBlocked(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, bool bHeavy);
	void BreakContact(FVector Point, AActor* Target);
	void PulseFOV(float Degrees, float Seconds, float PeakFraction = .5f);
	void PlayPerfectDodge(const FGhostPerfectDodgeSettings& Settings);
	void PerfectContact(FVector Point, float Degrees);
	void Transition(FVector Point, bool bParty);
	void VoidTension(FVector Point, float Strength);
	void VoidBurst(FVector Point);
	void Storm(FVector Point);
	void ResetFeedback();
	FString PresentationDebug() const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	UPROPERTY(EditDefaultsOnly, Category="Combat Camera")
	bool bUseGameplayCamera = true;

	UPROPERTY(EditDefaultsOnly, Category="Combat Camera")
	TSoftObjectPtr<UCameraRigAsset> FollowRig;

	/** Time from impact to the start of the rig's authored exit blend. */
	UPROPERTY(EditDefaultsOnly, Category="Combat Camera", meta=(ClampMin="0.01", Units="s"))
	float ModifierDuration = 0.12f;

	UPROPERTY(EditDefaultsOnly, Category="Combat Camera", meta=(ClampMin="0", ClampMax="2"))
	float ShakeStrength = 1.f;

	UPROPERTY(Transient)
	TObjectPtr<UGameplayCameraRigComponent> Camera;

	UPROPERTY(Transient)
	TObjectPtr<UGhostCombatCameraModifier> Presentation;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UCameraShakeAsset>> ContactShakes;

	FCameraShakeInstanceID ActiveShake;
	FCameraRigInstanceID ActiveModifier;
	FTimerHandle ModifierTimer;

	UPROPERTY(Transient)
	TObjectPtr<UGhostPerfectDodgeCameraModifier> FOVPulse;

	FTimerHandle FOVPulseTimer;
	UPROPERTY(Transient) FGhostWindEcho DodgeEcho;
	double EvadedAt = -1.;
	bool bWaitingForRig = false;
	UFUNCTION() void ConfirmDodge();

	UFUNCTION()
	void OnControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);

	void ReleaseCamera();
	void ReleaseRig();
	void BlendOutModifier();
	void EndSlowMotion();
	void RemoveFOVPulse();
};
