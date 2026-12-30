// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Logging/LogMacros.h"
#include "GhostCharacter.generated.h"

class USpringArmComponent;
class UCameraComponent;
class UInputAction;
class UStaticMeshComponent;
struct FInputActionValue;

DECLARE_LOG_CATEGORY_EXTERN(LogTemplateCharacter, Log, All);

/**
 *  A simple player-controllable third person character
 *  Implements a controllable orbiting camera
 */
UCLASS(abstract)
class GHOST_API AGhostCharacter : public ACharacter
{
	GENERATED_BODY()

	/** Camera boom positioning the camera behind the character */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	USpringArmComponent* CameraBoom;

	/** Follow camera */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Components", meta = (AllowPrivateAccess = "true"))
	UCameraComponent* FollowCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Katana", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UStaticMeshComponent> Sheath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Katana", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UStaticMeshComponent> Sword;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat", meta=(AllowPrivateAccess="true"))
	TObjectPtr<class UGhostCombatComponent> Combat;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Combat", meta=(AllowPrivateAccess="true"))
	TObjectPtr<class UGhostGuardComponent> Guard;

	UPROPERTY(Transient)
	TObjectPtr<class UInputMappingContext> CombatInput;

	FTransform SheathedTransform;
	FTransform SheathGrip;
	FVector CombatDirection = FVector::ZeroVector;
	void StopMoveInput();
	void SampleMoveInput();
	void BindCombatInputs(class UEnhancedInputComponent* Input);
	void LightPressed();
	void HeavyPressed();
	void HeavyReleased();
	void DodgePressed();
	UFUNCTION() void DodgeReleased();
	UFUNCTION() void OnMovementAction(FName Move);
	UFUNCTION() void ResetLocomotion();
	void GuardPressed();
	void GuardReleased();
	void WheelUp();
	void WheelDown();
	void PreviousWeapon();
	void CycleWeapon();
	void LaunchPressed();
	void GrapplePressed();
	void LaunchReleased();
	bool bAnalogWalk = true;
	void SwitchFighter();
	void ExecuteTarget();
	void ShootPressed();
	void ShootReleased();
	void ToggleLock();
	void NextTarget();
	void PreviousTarget();
	bool bTargetStickHeld = false;
	UPROPERTY(VisibleAnywhere, Category="Combat") TObjectPtr<class UGhostTargetingComponent> Targeting;
	void ToggleEnemy();
	void ResetGym();

	UPROPERTY(EditDefaultsOnly, Category="Movement", meta=(ClampMin="1"))
	float WalkSpeed = 165.f;

	UPROPERTY(EditDefaultsOnly, Category="Movement", meta=(ClampMin="1"))
	float RunSpeed = 425.f;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Sprint", meta=(ClampMin="1", Units="cm/s"))
	float SprintSpeed = 720.f;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Sprint", meta=(ClampMin="0.05", Units="s"))
	float SprintHoldSeconds = .22f;

	double DodgePressedAt = -1.;
	bool bSprintPrimed = false;
	bool bSprinting = false;
	bool bFreeFacing = false;
	float LastTravelView = 0.f;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Guard", meta=(ClampMin="1"))
	float GuardForwardSpeed = 190.f;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Guard", meta=(ClampMin="1"))
	float GuardSideSpeed = 165.f;

	UPROPERTY(EditDefaultsOnly, Category="Movement|Guard", meta=(ClampMin="1"))
	float GuardBackSpeed = 145.f;

	bool bGuardFacingCamera = false;
	float TurnAngle = 0.f;
	float TurnStartYaw = 0.f;
	float TurnElapsed = 0.f;
	float TurnDuration = 0.f;
	float TurnDelay = 0.f;
	void UpdateFacing(float DeltaSeconds);

protected:

	/** Jump Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* JumpAction;

	/** Move Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MoveAction;

	/** Look Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* LookAction;

	/** Mouse Look Input Action */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MouseLookAction;

public:

	/** Constructor */
	AGhostCharacter();
	virtual void BeginPlay() override;
	virtual void PawnClientRestart() override;
	void SetKatanaVisible(bool bVisible);
	void StowSheath(float Weight);
	void SetBladeDrawn(bool bDraw, const FTransform& Grip);
	UStaticMeshComponent* GetSword() const { return Sword; }
	FVector GetCombatDirection() const { return CombatDirection; }
	float GetRawMoveMagnitude() const;
	virtual void Tick(float DeltaSeconds) override;

	bool IsWalkingSlowly() const;
	UFUNCTION(BlueprintPure, Category="Movement") bool IsSprinting() const;
	float GetTurnAngle() const { return TurnAngle; }
	float GetTurnDuration() const { return TurnDuration; }

protected:

	/** Initialize input action bindings */
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

protected:

	/** Called for movement input */
	void Move(const FInputActionValue& Value);

	/** Called for looking input */
	void Look(const FInputActionValue& Value);

public:

	/** Handles move inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoMove(float Right, float Forward);

	/** Handles look inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoLook(float Yaw, float Pitch);

	/** Handles jump pressed inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoJumpStart();

	/** Handles jump pressed inputs from either controls or UI interfaces */
	UFUNCTION(BlueprintCallable, Category="Input")
	virtual void DoJumpEnd();

public:

	/** Returns CameraBoom subobject **/
	FORCEINLINE class USpringArmComponent* GetCameraBoom() const { return CameraBoom; }

	/** Returns FollowCamera subobject **/
	FORCEINLINE class UCameraComponent* GetFollowCamera() const { return FollowCamera; }
};
