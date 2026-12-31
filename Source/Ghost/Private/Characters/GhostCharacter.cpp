// Copyright Epic Games, Inc. All Rights Reserved.

#include "Characters/GhostCharacter.h"
#include "Training/GhostTrainingComponent.h"
#include "Training/GhostLabPanel.h"
#include "Combat/GhostExecutionComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "UObject/ConstructorHelpers.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/Controller.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "EnhancedInputSubsystems.h"
#include "InputActionValue.h"
#include "Ghost/Ghost.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Animation/GhostGuardReactionComponent.h"
#include "Combat/GhostBladeHeatComponent.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostCommandInputComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Combat/GhostBriarComponent.h"
#include "Feedback/GhostBriarFXComponent.h"
#include "Feedback/GhostMoonFXComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostClashFeedbackComponent.h"
#include "Combat/GhostWarpComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "Feedback/GhostHitFlashComponent.h"
#include "Training/GhostGymGameMode.h"
#include "Training/GhostEncoreComponent.h"
#include "Training/GhostCombatRecorder.h"
#include "InputMappingContext.h"
#include "InputAction.h"

AGhostCharacter::AGhostCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	Targeting = CreateDefaultSubobject<UGhostTargetingComponent>(TEXT("Targeting"));
	CreateDefaultSubobject<UGhostLabPanel>(TEXT("LabPanel"));
	CreateDefaultSubobject<UGhostTrainingComponent>(TEXT("Training"));
	CreateDefaultSubobject<UGhostCombatRecorder>(TEXT("PracticeRecorder"));
	CreateDefaultSubobject<UGhostEncoreComponent>(TEXT("Encore"));
	CreateDefaultSubobject<UGhostBladeHeatComponent>(TEXT("BladeHeat"));
	CreateDefaultSubobject<UGhostGrappleComponent>(TEXT("Grapple"));
	CreateDefaultSubobject<UGhostApproachComponent>(TEXT("Approach"));
	CreateDefaultSubobject<UGhostCommandInputComponent>(TEXT("CommandInput"));
	CreateDefaultSubobject<UGhostMoonFXComponent>(TEXT("MoonFX"));
	CreateDefaultSubobject<UGhostOrbitBladeComponent>(TEXT("OrbitBlades"));
	CreateDefaultSubobject<UGhostBriarComponent>(TEXT("Briar"));
	CreateDefaultSubobject<UGhostBriarFXComponent>(TEXT("BriarFX"));
	CreateDefaultSubobject<UGhostEquipmentComponent>(TEXT("Equipment"));
	Combat = CreateDefaultSubobject<UGhostCombatComponent>(TEXT("Combat"));
	Guard = CreateDefaultSubobject<UGhostGuardComponent>(TEXT("Guard"));
	// The hero holds a stance instead of playing a guard move. A break only staggers.
	CreateDefaultSubobject<UGhostGuardReactionComponent>(TEXT("GuardReaction"));
	Guard->BreakMove = NAME_None;
	Guard->BreakSeconds = 1.f;
	CreateDefaultSubobject<UGhostExecutionComponent>(TEXT("Execution"));
	CreateDefaultSubobject<UGhostPartyComponent>(TEXT("Party"));
	CreateDefaultSubobject<UGhostHealthComponent>(TEXT("Health"));
	CreateDefaultSubobject<UGhostHitDetectionComponent>(TEXT("HitDetection"));
	CreateDefaultSubobject<UGhostBoneImpactComponent>(TEXT("BoneImpact"));
	CreateDefaultSubobject<UGhostCombatFeedbackComponent>(TEXT("ImpactCamera"));
	CreateDefaultSubobject<UGhostClashFeedbackComponent>(TEXT("ClashFeedback"));
	CreateDefaultSubobject<UGhostWarpComponent>(TEXT("CombatWarp"));
	CreateDefaultSubobject<UGhostWeaponFXComponent>(TEXT("WeaponFX"));
	CreateDefaultSubobject<UGhostHitFlashComponent>(TEXT("HitFlash"));
	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);

	// Don't rotate when the controller rotates. Let that just affect the camera.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// Configure character movement
	GetCharacterMovement()->bOrientRotationToMovement = false;
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 720.0f, 0.0f);

	// Note: For faster iteration times these variables, and many more, can be tweaked in the Character Blueprint
	// instead of recompiling to adjust them
	GetCharacterMovement()->JumpZVelocity = 500.f;
	GetCharacterMovement()->AirControl = 0.35f;
	GetCharacterMovement()->MaxWalkSpeed = RunSpeed;
	GetCharacterMovement()->MinAnalogWalkSpeed = 20.f;
	// A quick push-off, with a separate coast for the planting step on release.
	GetCharacterMovement()->MaxAcceleration = 3200.f;
	GetCharacterMovement()->GroundFriction = 5.5f;
	GetCharacterMovement()->bUseSeparateBrakingFriction = true;
	GetCharacterMovement()->BrakingFrictionFactor = 1.f;
	GetCharacterMovement()->BrakingFriction = 3.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2100.f;
	GetCharacterMovement()->BrakingDecelerationFalling = 1500.0f;

	// Create a camera boom (pulls in towards the player if there is a collision)
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 285.f;
	CameraBoom->SocketOffset = FVector(0,32,8);
	CameraBoom->bUsePawnControlRotation = true;

	// Create a follow camera
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
	FollowCamera->bUsePawnControlRotation = false;
	FollowCamera->FieldOfView = 86.f;

	// Locomotion carries the sheathed blade in the left hand. The UE5 skeleton
	// lacks the source weapon bones, so both meshes share the grip's transform.
	Sheath = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("KatanaSheath"));
	Sheath->SetupAttachment(GetMesh(), TEXT("hand_l"));
	Sheath->SetRelativeLocationAndRotation(FVector(8.28, -3.60, 0.33),
		FQuat(0.01999815, -0.00273576, 0.99979627, -0.00005467).GetNormalized());
	Sword = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("KatanaSword"));
	Sword->SetupAttachment(Sheath);
	Sword->SetRelativeLocation(FVector(-0.79005, 0.0, -19.74124));
	for (UStaticMeshComponent* Part : {Sheath.Get(), Sword.Get()})
	{
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SheathMesh(TEXT("/Game/Katana/Weapon/SM_KatanaSheath"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SwordMesh(TEXT("/Game/Katana/Weapon/SM_KatanaSword"));
	Sheath->SetStaticMesh(SheathMesh.Object);
	Sword->SetStaticMesh(SwordMesh.Object);
}

void AGhostCharacter::BeginPlay()
{
	SheathedTransform = Sword->GetRelativeTransform();
	SheathGrip = Sheath->GetRelativeTransform();
	Super::BeginPlay();
	Combat->OnMoveStarted.AddUniqueDynamic(this, &AGhostCharacter::OnMovementAction);
	Combat->OnCombatReset.AddUniqueDynamic(this, &AGhostCharacter::ResetLocomotion);
}

void AGhostCharacter::SetKatanaVisible(bool bVisible)
{
	Sword->SetVisibility(bVisible);
	Sheath->SetVisibility(bVisible);
}

void AGhostCharacter::StowSheath(float Weight)
{
	if (Weight <= 0.f || !Sheath->IsVisible())
	{
		Sheath->SetRelativeTransform(SheathGrip);
		return;
	}

	// Free hand_l for the tether. Follow the waist as the torso pitches into the
	// dive, then blend back to the animated hand for the next draw.
	const FVector Waist = GetMesh()->GetSocketLocation(TEXT("pelvis"));
	const FVector Spine = (GetMesh()->GetSocketLocation(TEXT("spine_03")) - Waist).GetSafeNormal();
	const FVector Side = GetActorRightVector();
	const FVector Forward = Side.Cross(Spine).GetSafeNormal();
	const FVector Mount = Waist - Side*19. + Forward*8. + Spine*3.;
	const FQuat Rotation = FRotationMatrix::MakeFromZX(-Forward - Side*.12 - Spine*.24, Spine).ToQuat();
	const auto Hand = GetMesh()->GetSocketTransform(TEXT("hand_l"));
	const FTransform AtHip(Rotation, Mount, Hand.GetScale3D() * SheathGrip.GetScale3D());
	FTransform Pose;
	Pose.Blend(SheathGrip, AtHip.GetRelativeTransform(Hand), Weight);
	Sheath->SetRelativeTransform(Pose);
}

void AGhostCharacter::SetBladeDrawn(bool bDraw, const FTransform& Grip)
{
	if (bDraw)
		Sword->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, TEXT("hand_r"));
	else
		Sword->AttachToComponent(Sheath, FAttachmentTransformRules::KeepRelativeTransform);
	Sword->SetRelativeTransform(bDraw ? Grip : SheathedTransform);
}

bool AGhostCharacter::IsWalkingSlowly() const
{
	return bAnalogWalk || (Guard && Guard->IsHolding());
}

bool AGhostCharacter::IsSprinting() const
{
	return bSprinting && GetCharacterMovement()->IsMovingOnGround() && !Combat->IsBusy() && !Guard->IsHolding();
}

void AGhostCharacter::ResetLocomotion()
{
	DodgeReleased();
	bFreeFacing = bGuardFacingCamera = false;
	TurnAngle = TurnElapsed = TurnDelay = TurnDuration = 0.f;
}

void AGhostCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!IsPlayerControlled() || !IsLocallyControlled())
	{
		if (DodgePressedAt >= 0.) DodgeReleased();
		return;
	}
	if (const auto* PC = Cast<APlayerController>(GetController()))
	{
		if (PC->WasInputKeyJustPressed(EKeys::F6))
			if (auto* Encore = FindComponentByClass<UGhostEncoreComponent>()) Encore->Toggle();
		const float Axis = PC->GetInputAnalogKeyState(EKeys::Gamepad_RightX);
		if (FMath::Abs(Axis) < .25f) bTargetStickHeld = false;
		if (!bTargetStickHeld && FMath::Abs(Axis) >= .7f)
		{
			bTargetStickHeld = true;
			if (Axis > 0.f) NextTarget();
			else PreviousTarget();
		}
	}
	if (Combat->IsStunned() || Guard->IsHolding() || UGhostExecutionComponent::Occupied(this))
	{
		if (DodgePressedAt >= 0.) DodgeReleased();
	}
	if (Combat->IsCounterShifting())
	{
		// Do not automatically turn back to the camera after crossing the enemy.
		bFreeFacing = true;
		LastTravelView = GetControlRotation().Yaw;
		bGuardFacingCamera = false;
		TurnAngle = TurnDelay = TurnDuration = 0.f;
		return;
	}
	if (Combat->IsBusy() || Targeting->GetLockedTarget())
	{
		bFreeFacing = false;
		bGuardFacingCamera = false;
		TurnAngle = TurnDelay = TurnDuration = 0;
		return;
	}
	UpdateFacing(DeltaSeconds);
}

void AGhostCharacter::UpdateFacing(float DeltaSeconds)
{
	const float ViewYaw = GetControlRotation().Yaw;
	const float Yaw = GetActorRotation().Yaw;
	const float Delta = FMath::FindDeltaAngleDegrees(Yaw, ViewYaw);
	const UCharacterMovementComponent* Movement = GetCharacterMovement();
	const FVector Input = Movement->GetCurrentAcceleration();
	const bool bSteering = Input.SizeSquared2D() > 1.f;
	const bool bMoving = GetVelocity().SizeSquared2D() > 25.f || bSteering;
	const bool bGuarding = Guard && Guard->IsHolding();
	// Preserve the guard bearing in the gym's broadside opening until the player
	// actually steers. Never play a sheathed turn while the blade is raised.
	bGuardFacingCamera = bGuarding && (bGuardFacingCamera || bMoving);
	if (Movement->IsFalling() || bMoving || bGuarding)
	{
		TurnAngle = TurnDuration = TurnDelay = 0.f;
		if (bGuarding && !bGuardFacingCamera) return;
		// Keep the camera-relative input basis independent of the character's facing.
		// During braking, finish on the last bearing rather than turning back to camera.
		if (!bGuarding && (Movement->IsMovingOnGround() || Movement->IsFalling()))
		{
			bFreeFacing = true;
			LastTravelView = ViewYaw;
			if (!bSteering) return;
			const float Bearing = Input.Rotation().Yaw;
			const float Gap = FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw, Bearing));
			const float Rate = FMath::Lerp(bSprinting ? 520.f : 680.f, 1040.f, FMath::SmoothStep(55.f, 150.f, Gap));
			SetActorRotation(FRotator(0.f, FMath::FixedTurn(Yaw, Bearing, Rate * DeltaSeconds), 0.f));
			return;
		}
		bFreeFacing = false;
		const float NextYaw = FMath::FixedTurn(Yaw, ViewYaw, Movement->RotationRate.Yaw * DeltaSeconds);
		SetActorRotation(FRotator(0.f, NextYaw, 0.f));
		return;
	}

	if (bFreeFacing)
	{
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(LastTravelView, ViewYaw)) < 35.f) return;
		bFreeFacing = false;
	}
	if (TurnAngle == 0.f)
	{
		// Give a quick mouse sweep time to reach the half-turn sector.
		TurnDelay = FMath::Abs(Delta) >= 70.f ? TurnDelay + DeltaSeconds : 0.f;
		if (TurnDelay < 0.10f)
		{
			return;
		}
		const bool bHalfTurn = FMath::Abs(Delta) >= 140.f;
		TurnAngle = FMath::Sign(Delta) * (bHalfTurn ? 180.f : 90.f);
		TurnDuration = bHalfTurn ? .48f : .32f;
		TurnStartYaw = Yaw;
		TurnElapsed = TurnDelay = 0.f;
	}

	// Reproduce the locked turn clip's root yaw on the capsule.
	TurnElapsed += DeltaSeconds;
	const float Alpha = FMath::SmoothStep(0.f, TurnDuration, TurnElapsed);
	SetActorRotation(FRotator(0.f, TurnStartYaw + Alpha * TurnAngle, 0.f));
	if (TurnElapsed >= TurnDuration)
	{
		TurnAngle = TurnDuration = 0.f;
	}
}

void AGhostCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent)) {

		// Jumping
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Started, this, &AGhostCharacter::DoJumpStart);
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Completed, this, &AGhostCharacter::DoJumpEnd);

		// Moving
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &AGhostCharacter::Move);
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Completed, this, &AGhostCharacter::StopMoveInput);
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Canceled, this, &AGhostCharacter::StopMoveInput);

		BindCombatInputs(EnhancedInputComponent);

		// Looking
		EnhancedInputComponent->BindAction(MouseLookAction, ETriggerEvent::Triggered, this, &AGhostCharacter::Look);
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &AGhostCharacter::Look);
	}
	else
	{
		UE_LOG(LogGhost, Error, TEXT("'%s' Failed to find an Enhanced Input component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."), *GetNameSafe(this));
	}
}

void AGhostCharacter::Move(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D MovementVector = Value.Get<FVector2D>();

	// route the input
	DoMove(MovementVector.X, MovementVector.Y);
}

void AGhostCharacter::Look(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D LookAxisVector = Value.Get<FVector2D>();

	// route the input
	DoLook(bTargetStickHeld && Targeting->GetLockedTarget() ? 0.f : LookAxisVector.X, LookAxisVector.Y);
}

void AGhostCharacter::StopMoveInput()
{
	bSprinting = false;
	if (!Guard->IsHolding()) GetCharacterMovement()->MaxWalkSpeed = RunSpeed;
	bAnalogWalk = true;
	CombatDirection = FVector::ZeroVector;
	Combat->RecordDirection(FVector2D::ZeroVector);
}

void AGhostCharacter::DoMove(float Right, float Forward)
{
	if (UGhostExecutionComponent::Occupied(this)) return;
	Combat->RecordDirection(FVector2D(Right, Forward));
	if (GetController() != nullptr)
	{
		const FRotator YawRotation = Targeting->MovementRotation();
		CombatDirection = YawRotation.RotateVector(FVector(Forward, Right, 0)).GetSafeNormal2D();
		auto* Movement = GetCharacterMovement();
		const float Magnitude = FVector2D(Right, Forward).Size();
		const float Amount = FMath::Min(1.f, Magnitude);
		// Preserve takeoff momentum while held, but never start a sprint in the air.
		const bool bCanRun = Movement->IsMovingOnGround() || (bSprinting && Movement->IsFalling());
		const bool bWantsSprint = bSprintPrimed && Amount >= (bSprinting ? .45f : .55f) &&
			GetWorld()->GetAudioTimeSeconds() - DodgePressedAt >= SprintHoldSeconds &&
			bCanRun && !Guard->IsHolding() && !Combat->IsGuardHeld();
		if (bWantsSprint && !bSprinting && Combat->TrySprintFromDodge())
		{
			// The dodge source clamps its exit speed to zero. Carry only the part
			// aligned with the stick, so a reversal still needs a planting step.
			const FVector Exit = Movement->GetLastUpdateVelocity().GetSafeNormal2D();
			const double Carry = FMath::Max(0., Exit.Dot(CombatDirection));
			Movement->Velocity = CombatDirection * (Carry * RunSpeed * Amount);
		}
		if (Combat->IsBusy())
		{
			if (bSprinting) DodgeReleased();
			// Recover into footwork while the late input window is still open.
			const auto* Set = Combat->CurrentSet();
			const auto* Move = Set && (Set->OrbitProfile || Set->bBriar) ? Set->Find(Combat->CurrentMove()) : nullptr;
			if (!Move || Move->Action != EGhostAction::Strike || Move->bUninterruptible ||
				Move->LinkFrom < 0 || Combat->GetFrame() < Move->LinkFrom || Combat->IsFrozen() || Combat->IsStunned()) return;
			if (Set->bBriar)
			{
				if (Move->Hits.IsEmpty() || Move->Hits[0].Spell != EGhostSpell::Seed ||
					!FindComponentByClass<UGhostBriarComponent>()->Count()) return;
			}
			else
			{
				const auto* Orbit = FindComponentByClass<UGhostOrbitBladeComponent>();
				if (!Orbit || !Orbit->HasAnchor()) return;
			}
		}
		// Select the gait before movement and animation tick on the first input frame.
		else bSprinting = bWantsSprint;
		if (Amount >= .55f) bAnalogWalk = false;
		else if (Amount <= .42f) bAnalogWalk = true;
		const float Footwork = Guard ? Guard->FootworkScale() : 1.f;
		if (Footwork <= 0.f) return;
		if (Guard && Guard->IsHolding())
		{
			const float Weight = FMath::Abs(Forward) / FMath::Max(SMALL_NUMBER, Magnitude);
			const float Speed = FMath::Lerp(GuardSideSpeed, Forward >= 0.f ? GuardForwardSpeed : GuardBackSpeed, Weight);
			// CharacterMovement applies stick magnitude and clamps keyboard diagonals.
			GetCharacterMovement()->MaxWalkSpeed = Speed;
		}
		else
		{
			const float Speed = Amount <= .5f ? WalkSpeed * Amount * 2.f :
				FMath::Lerp(WalkSpeed, bSprinting ? SprintSpeed : RunSpeed, (Amount - .5f) * 2.f);
			GetCharacterMovement()->MaxWalkSpeed = Amount > SMALL_NUMBER ? Speed / Amount : RunSpeed;
		}
		FVector Travel = YawRotation.RotateVector(FVector(Forward, Right, 0));
		// A tangent calculated at the current position drifts out of orbit as
		// CharacterMovement turns the velocity. Lead the turn only on side runs.
		if (const auto* Focus = Targeting->GetLockedTarget(); Focus && !bAnalogWalk &&
			!Combat->IsBusy() && (!Guard || !Guard->IsHolding()) && GetCharacterMovement()->IsMovingOnGround())
		{
			const double SideSpeed = GetVelocity().Dot(YawRotation.RotateVector(FVector::RightVector));
			if (Right * SideSpeed > 0.)
			{
				const double Weight = 1. - FMath::SmoothStep(0.f, .35f, FMath::Abs(Forward) / Magnitude);
				const double Lead = FMath::Clamp(.068 * SideSpeed / FMath::Max(1.f, GetHorizontalDistanceTo(Focus)), -.12, .12);
				Travel = Travel.RotateAngleAxis(-FMath::RadiansToDegrees(Lead) * Weight, FVector::UpVector);
			}
		}
		AddMovementInput(Travel.GetSafeNormal2D(), Magnitude * Footwork);
	}
}

void AGhostCharacter::DoLook(float Yaw, float Pitch)
{
	if (GetController() != nullptr)
	{
		if (Guard && Guard->IsHolding() && !FMath::IsNearlyZero(Yaw)) bGuardFacingCamera = true;
		// add yaw and pitch input to controller
		AddControllerYawInput(Yaw);
		AddControllerPitchInput(Pitch);
	}
}

void AGhostCharacter::DoJumpStart()
{
	// signal the character to jump
	if (!Combat->IsBusy()) Jump();
}

void AGhostCharacter::DoJumpEnd()
{
	// signal the character to stop jumping
	StopJumping();
}

void AGhostCharacter::PawnClientRestart()
{
	Super::PawnClientRestart();
	const auto* PC = Cast<APlayerController>(GetController());
	if (PC && CombatInput)
		if (auto* System = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
			System->AddMappingContext(CombatInput, 1);
}

void AGhostCharacter::BindCombatInputs(UEnhancedInputComponent* Input)
{
	CombatInput = LoadObject<UInputMappingContext>(nullptr, TEXT("/Game/Combat/Input/IMC_Combat.IMC_Combat"));
	if (!CombatInput) return;
	auto Bind = [&](const TCHAR* Name, void (AGhostCharacter::*Pressed)())
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/Input/%s.%s"), Name, Name);
		const auto* Action = LoadObject<UInputAction>(nullptr, *Path);
		if (Action) Input->BindAction(Action, ETriggerEvent::Started, this, Pressed);
		return Action;
	};
	Bind(TEXT("IA_Light"), &AGhostCharacter::LightPressed);
	if (const UInputAction* Heavy = Bind(TEXT("IA_Heavy"), &AGhostCharacter::HeavyPressed))
	{
		Input->BindAction(Heavy, ETriggerEvent::Completed, this, &AGhostCharacter::HeavyReleased);
		Input->BindAction(Heavy, ETriggerEvent::Canceled, this, &AGhostCharacter::HeavyReleased);
	}
	if (const UInputAction* Shoot = Bind(TEXT("IA_Shoot"), &AGhostCharacter::ShootPressed))
	{
		Input->BindAction(Shoot, ETriggerEvent::Completed, this, &AGhostCharacter::ShootReleased);
		Input->BindAction(Shoot, ETriggerEvent::Canceled, this, &AGhostCharacter::ShootReleased);
	}
	Bind(TEXT("IA_Execute"), &AGhostCharacter::ExecuteTarget);
	Bind(TEXT("IA_SwitchFighter"), &AGhostCharacter::SwitchFighter);
	if (const UInputAction* Guarding = Bind(TEXT("IA_Guard"), &AGhostCharacter::GuardPressed))
	{
		Input->BindAction(Guarding, ETriggerEvent::Completed, this, &AGhostCharacter::GuardReleased);
		Input->BindAction(Guarding, ETriggerEvent::Canceled, this, &AGhostCharacter::GuardReleased);
	}
	Bind(TEXT("IA_Grapple"), &AGhostCharacter::GrapplePressed);
	Bind(TEXT("IA_WheelUp"), &AGhostCharacter::WheelUp);
	Bind(TEXT("IA_WheelDown"), &AGhostCharacter::WheelDown);
	Bind(TEXT("IA_PreviousWeapon"), &AGhostCharacter::PreviousWeapon);
	if (const UInputAction* Launch = Bind(TEXT("IA_Launch"), &AGhostCharacter::LaunchPressed))
	{
		Input->BindAction(Launch, ETriggerEvent::Completed, this, &AGhostCharacter::LaunchReleased);
		Input->BindAction(Launch, ETriggerEvent::Canceled, this, &AGhostCharacter::LaunchReleased);
	}
	Bind(TEXT("IA_Lock"), &AGhostCharacter::ToggleLock);
	Bind(TEXT("IA_CycleWeapon"), &AGhostCharacter::CycleWeapon);
	if (const UInputAction* Dodge = Bind(TEXT("IA_Dodge"), &AGhostCharacter::DodgePressed))
	{
		Input->BindAction(Dodge, ETriggerEvent::Completed, this, &AGhostCharacter::DodgeReleased);
		Input->BindAction(Dodge, ETriggerEvent::Canceled, this, &AGhostCharacter::DodgeReleased);
	}
	Bind(TEXT("IA_ToggleEnemy"), &AGhostCharacter::ToggleEnemy);
	Bind(TEXT("IA_ResetGym"), &AGhostCharacter::ResetGym);
}

float AGhostCharacter::GetRawMoveMagnitude() const
{
	const auto* PC = Cast<APlayerController>(Controller);
	const auto* Input = PC ? Cast<UEnhancedPlayerInput>(PC->PlayerInput) : nullptr;
	return Input && MoveAction ? Input->GetActionValue(MoveAction).Get<FVector2D>().Size() : 0.f;
}

void AGhostCharacter::SampleMoveInput()
{
	// Started can run before the movement action's Triggered delegate on the same input frame.
	const auto* PC = Cast<APlayerController>(Controller);
	const auto* Input = PC ? Cast<UEnhancedPlayerInput>(PC->PlayerInput) : nullptr;
	if (Input && MoveAction)
	{
		const FVector2D Axis = Input->GetActionValue(MoveAction).Get<FVector2D>();
		Combat->RecordDirection(Axis);
		CombatDirection = Targeting->MovementRotation().RotateVector(FVector(Axis.Y, Axis.X, 0)).GetSafeNormal2D();
	}
}

void AGhostCharacter::ShootPressed() { SampleMoveInput(); Combat->SubmitCommand(EGhostCommand::Shoot); }
void AGhostCharacter::ShootReleased() { Combat->ReleaseShoot(); }
void AGhostCharacter::NextTarget() { if (!UGhostExecutionComponent::Occupied(this) && Targeting->GetLockedTarget()) Targeting->CycleTarget(1); }
void AGhostCharacter::PreviousTarget() { if (!UGhostExecutionComponent::Occupied(this) && Targeting->GetLockedTarget()) Targeting->CycleTarget(-1); }
void AGhostCharacter::ToggleLock() { if (!UGhostExecutionComponent::Occupied(this)) Targeting->ToggleLock(); }
void AGhostCharacter::ExecuteTarget()
{
	if (auto* Execution = FindComponentByClass<UGhostExecutionComponent>()) Execution->TryExecute();
}
void AGhostCharacter::SwitchFighter()
{
	if (auto* Party = FindComponentByClass<UGhostPartyComponent>()) Party->TrySwitch();
}
void AGhostCharacter::WheelUp()
{
	const auto* PC = Cast<APlayerController>(Controller);
	if (PC && (PC->IsInputKeyDown(EKeys::LeftAlt) || PC->IsInputKeyDown(EKeys::RightAlt))) PreviousTarget();
	else PreviousWeapon();
}
void AGhostCharacter::WheelDown()
{
	const auto* PC = Cast<APlayerController>(Controller);
	if (PC && (PC->IsInputKeyDown(EKeys::LeftAlt) || PC->IsInputKeyDown(EKeys::RightAlt))) NextTarget();
	else CycleWeapon();
}
void AGhostCharacter::GrapplePressed()
{
	SampleMoveInput();
	FindComponentByClass<UGhostGrappleComponent>()->TryLaunch(CombatDirection * GetRawMoveMagnitude());
}
void AGhostCharacter::LaunchPressed() { SampleMoveInput(); Combat->QueuePlayerAttack(EGhostCommand::Launch); }
void AGhostCharacter::LaunchReleased() { Combat->ReleaseLaunch(); }
void AGhostCharacter::PreviousWeapon() { SampleMoveInput(); Combat->CycleWeapon(-1); }
void AGhostCharacter::CycleWeapon() { SampleMoveInput(); Combat->CycleWeapon(); }
void AGhostCharacter::LightPressed() { SampleMoveInput(); Combat->QueuePlayerAttack(EGhostCommand::Light); }
void AGhostCharacter::HeavyPressed() { SampleMoveInput(); Combat->QueuePlayerAttack(EGhostCommand::Heavy); }
void AGhostCharacter::HeavyReleased() { Combat->ReleaseHeavy(); }
void AGhostCharacter::DodgePressed()
{
	SampleMoveInput();
	bSprintPrimed = false;
	DodgePressedAt = GetWorld()->GetAudioTimeSeconds();
	Combat->SubmitCommand(EGhostCommand::Dodge);
}

void AGhostCharacter::OnMovementAction(FName)
{
	// A queued dodge may start later. A rejected or airborne dodge never buys a sprint.
	if (DodgePressedAt < 0.) return;
	if (Combat->IsCounterShifting()) DodgeReleased();
	else if (Combat->IsGroundDodging()) bSprintPrimed = true;
	else if (bSprintPrimed) DodgeReleased();
}

void AGhostCharacter::DodgeReleased()
{
	DodgePressedAt = -1.;
	bSprintPrimed = false;
	if (bSprinting) GetCharacterMovement()->MaxWalkSpeed = RunSpeed;
	bSprinting = false;
}
void AGhostCharacter::GuardPressed() { Combat->SubmitGuard(); }
void AGhostCharacter::GuardReleased() { Combat->ReleaseGuard(); }
void AGhostCharacter::ToggleEnemy()
{
	auto* Lab = FindComponentByClass<UGhostTrainingComponent>();
	if (Lab->IsDrilling()) return;
	if (Lab->SupportsQuick() && !Lab->IsActive()) return Lab->ToggleQuickDummy();
	if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>()) Gym->ToggleEnemy();
}
void AGhostCharacter::ResetGym()
{
	if (auto* Lab = FindComponentByClass<UGhostTrainingComponent>(); Lab && Lab->SupportsQuick() && !Lab->IsActive())
		return Lab->ResetQuick();
	if (auto* Gym = GetWorld()->GetAuthGameMode<AGhostGymGameMode>()) Gym->ResetGym();
}
