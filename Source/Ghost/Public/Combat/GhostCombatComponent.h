#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostCounterShiftSettings.h"
#include "GhostCombatComponent.generated.h"

class ACharacter;
class UGhostCommandInputComponent;
class UGhostEquipmentComponent;
class UGhostHitDetectionComponent;
class UGhostHealthComponent;
class UAnimMontage;
class UCharacterMovementComponent;
class UGhostWeaponFXComponent;
class UGhostWarpComponent;
class UGhostBoneImpactComponent;
struct FGhostResolvedHit;
enum class EGhostMeleeOutcome : uint8 { None, Hit, Block, Parry, Miss };
DECLARE_MULTICAST_DELEGATE_OneParam(FGhostResolvedHitEvent, const FGhostResolvedHit&);
DECLARE_MULTICAST_DELEGATE_TwoParams(FGhostGunFiredEvent, FName, bool);
DECLARE_MULTICAST_DELEGATE_OneParam(FGhostNativeContactEvent, const FGhostHitContext&);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FGhostContactEvent, const FGhostHitContext&, Contact);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FGhostMoveEvent, FName, ID);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FGhostPerfectDodgeEvent);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FGhostImpactEvent, AActor*, Other, float, Damage);

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostCombatComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostCombatComponent();
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category=Combat) TObjectPtr<UGhostMoveSetDataAsset> MoveSet;
	UPROPERTY(BlueprintAssignable) FGhostMoveEvent OnMoveStarted;
	UPROPERTY(BlueprintAssignable) FGhostMoveEvent OnMoveEnded;
	/** Fired once per successful dodge even if several attacks would connect. */
	UPROPERTY(BlueprintAssignable) FGhostPerfectDodgeEvent OnPerfectDodge;
	UPROPERTY(BlueprintAssignable) FGhostPerfectDodgeEvent OnPauseWindow;
	UPROPERTY(BlueprintAssignable) FGhostPerfectDodgeEvent OnCombatReset;
	/** Broadcast on the defending player's component. Contact.Attacker is the incoming enemy. */
	UPROPERTY(BlueprintAssignable) FGhostContactEvent OnPerfectClash;
	UPROPERTY(BlueprintAssignable) FGhostImpactEvent OnHit;
	UPROPERTY(BlueprintAssignable) FGhostImpactEvent OnReceivedHit;
	UPROPERTY(BlueprintAssignable) FGhostContactEvent OnContact;
	FGhostNativeContactEvent OnNativeContact;
	FGhostResolvedHitEvent OnResolvedHit;
	FGhostGunFiredEvent OnGunFired;

	UFUNCTION(BlueprintCallable) void SubmitCommand(EGhostCommand Command);
	/** Release only the tail of a grounded dodge, after travel and invulnerability. */
	bool TrySprintFromDodge();
	bool IsGroundDodging() const { return Active && Active->Action == EGhostAction::Dodge && !Active->bAir; }
	// Enhanced Input calls several Started delegates in one pass. Resolve
	// attack edges after the wheel regardless of their binding order.
	void QueuePlayerAttack(EGhostCommand Command);
	void FlushPlayerAttack();
	/** Held defense. The press opens the parry edge, the release ends the stance. */
	UFUNCTION(BlueprintCallable) void SubmitGuard();
	UFUNCTION(BlueprintCallable) void ReleaseGuard();
	UFUNCTION(BlueprintPure) bool IsGuardHeld() const { return bGuardDown; }
	void RecordDirection(FVector2D Axis);
	void ResetDirection();
	UFUNCTION(BlueprintCallable) void ReleaseHeavy();
	UFUNCTION(BlueprintCallable) void ReleaseShoot();
	UFUNCTION(BlueprintCallable) void CycleWeapon(int32 Direction = 1);
	/** Scenario setup only. Cycling a player's wheel always requests an attack. */
	void SelectWeaponSilently(int32 Direction = 1);
	void ReleaseLaunch();
	UGhostMoveSetDataAsset* SelectedSet() const;
	UGhostMoveSetDataAsset* CurrentSet() const { return ActiveSet ? ActiveSet.Get() : SelectedSet(); }
	UFUNCTION(BlueprintCallable) bool TryStartMove(FName ID);
	UFUNCTION(BlueprintCallable) void InterruptMove();
	UFUNCTION(BlueprintCallable) bool ReceiveHit(AActor* Attacker, const FGhostHitWindow& Hit);
	UFUNCTION(BlueprintCallable) void ResetCombat();
	UFUNCTION(BlueprintPure) bool IsBusy() const;
	UFUNCTION(BlueprintPure) bool IsPerfectDodging() const { return bPerfectDodge; }
	/** Inputs may be buffered during clash hit-stop. Only unfrozen time consumes the opening. */
	UFUNCTION(BlueprintPure) bool CanCounter() const { return CounterRemaining > 0.f && !IsStunned(); }
	UFUNCTION(BlueprintPure) bool CounterFromLeft() const { return bCounterLeft; }
	UFUNCTION(BlueprintPure) bool IsCounterShifting() const { return Shift.StartTime >= 0.; }
	float CounterShiftAlpha() const;
	FVector CounterShiftStart() const { return Shift.Path.Start; }
	FVector CounterShiftEnd() const { return Shift.Path.End; }
	const FGhostShiftPath& CounterShiftPath() const { return Shift.Path; }
	ACharacter* CounterShiftTarget() const;
	bool IsRedCounterShift() const { return Shift.bRed; }
	void ClearCounter();
	void GrantBreakLink(ACharacter* Broken);
	void SetMeleePoiseEnabled(bool bEnabled);
	bool UsesMeleePoise() const { return MeleePoise && Poise == MeleePoise; }
	bool IsMeleeBroken() const;
	bool IsDefenseBroken() const;
	void PlayDeflection(UAnimSequence* Clip, float StartSeconds, float StunSeconds, FVector Away, float Distance, float TravelSeconds);
	float EnemyPoiseRatio() const;
	float PressureLeft() const;
	bool HasAttackArmor() const;
	bool ResistsControl() const;
	EGhostMeleeOutcome LastMeleeOutcome() const { return MeleeOutcome; }
	bool IsChasingMiss() const { return ChaseElapsed >= 0.f; }
	// Switching drills retires follow-ups without removing armor or active frames.
	void RetireFollowUps();
	bool CanFollowUp() const { return !bRetireLinks; }
	UFUNCTION(BlueprintPure) bool IsStunned() const;
	UFUNCTION(BlueprintPure) bool IsFrozen() const { return FreezeRemaining > 0; }
	bool InAirDescent() const;
	bool IsReleasingAirStrike() const { return AirReleaseElapsed >= 0.f; }
	UFUNCTION(BlueprintPure) FName CurrentMove() const { return Active ? Active->ID : NAME_None; }
	float GetFrame() const { return Frame; }
	FString DebugString() const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	friend class UGhostClashSubsystem;
	friend class UGhostCombatTime;
	friend class UGhostGuardComponent;
	friend class UGhostCombatRecorder;
	friend class FGhostComboRouteFixture;
	friend class FGhostSwapShotFixture;
	friend class UGhostLabPanel;
	uint64 SampleTick = 0;
	float SampleStart = 0.f;
	friend class UGhostApproachComponent;
	friend class UGhostGrappleComponent;
	friend class UGhostBladeHeatComponent;
	UPROPERTY(Transient) TObjectPtr<class UGhostBladeHeatComponent> BladeHeat;
	UPROPERTY(Transient) TObjectPtr<class UGhostGrappleComponent> Chain;
	UPROPERTY(Transient) TObjectPtr<class UGhostApproachComponent> Approach;
	friend class UGhostPartyComponent;
	friend class UGhostOrbitBladeComponent;
	friend class UGhostGravityMarkComponent;
	friend class UGhostBriarComponent;
	friend class UGhostExecutionComponent;
	friend class AGhostCombatProjectile;
	friend struct FGhostThreat;
	float GravityImmuneUntil = 0.f;
	TSet<int32> CastWindows;
	TWeakObjectPtr<class AGhostCombatProjectile> Telegraph;
	UPROPERTY(Transient) TObjectPtr<ACharacter> Character;
	UPROPERTY(Transient) TObjectPtr<UGhostEquipmentComponent> Equipment;
	UPROPERTY(Transient) TObjectPtr<UGhostCommandInputComponent> CommandInput;
	UPROPERTY(Transient) TObjectPtr<class UGhostTargetingComponent> Targeting;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> ActiveSet;
	UPROPERTY(Transient) TObjectPtr<UCharacterMovementComponent> Movement;
	UPROPERTY(Transient) TObjectPtr<UGhostHitDetectionComponent> Trace;
	UPROPERTY(Transient) TObjectPtr<UGhostHealthComponent> Health;
	UPROPERTY(Transient) TObjectPtr<class UGhostPoiseComponent> Poise;
	UPROPERTY(Transient) TObjectPtr<class UGhostPoiseComponent> MeleePoise;
	UPROPERTY(Transient) TObjectPtr<class UGhostSparringComponent> Sparring;
	EGhostMeleeOutcome MeleeOutcome = EGhostMeleeOutcome::None;
	bool bMeleeSwing = false;
	bool bRivalSwing = false;
	bool bRetireLinks = false;
	bool bLatePursuit = false;
	uint8 PursuitCutsLeft = 0;
	FName PursuitCut;
	float ChaseElapsed = -1.f;
	float ChaseTravel = 0.f;
	bool BeginMissChase();
	void AdvanceMissChase(float Delta);
	float PunchRecoilLeft = 0.f;
	void DeflectPunch(FVector Away);
	bool TickDeflectedPunch(float Delta);
	bool bTookOpeningHit = false;
	bool bShortReaction = false;
	bool bFastPunchReaction = false;
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> Montage;
	UPROPERTY(Transient) TObjectPtr<UAnimMontage> Brace;
	UPROPERTY(Transient) TObjectPtr<UGhostWeaponFXComponent> FX;
	UPROPERTY(Transient) TObjectPtr<UGhostWarpComponent> Warp;
	UPROPERTY(Transient) TObjectPtr<UGhostBoneImpactComponent> BoneImpact;

	// Isolate the playing move from live edits/reallocations in the MoveSet.
	UPROPERTY(Transient) FGhostMoveDefinition Playing;
	const FGhostMoveDefinition* Active = nullptr;
	TWeakObjectPtr<ACharacter> Target;
	struct FBufferedCommand
	{
		EGhostCommand Input = EGhostCommand::None;
		float Remaining = 0;
		uint32 Press = 0;
		FVector Direction = FVector::ZeroVector;
		EGhostTechnique Technique = EGhostTechnique::Normal;
		bool bAutomatic = false;
		bool bOnLanding = false;
		FVector PressLocation = FVector::ZeroVector;
		bool bBreakLink = false;
		// A manual gun tap records the selected melee grip, never the temporary
		// gun model. An equal-priority edge can replace it on a real swap only.
		FName GuardExit = NAME_None;
		TWeakObjectPtr<UGhostMoveSetDataAsset> ShotGrip = nullptr;
		struct FSwapPress
		{
			EGhostCommand Input = EGhostCommand::None;
			uint32 Press = 0;
			FVector Direction = FVector::ZeroVector;
		};
		FSwapPress OnSwap{};
		int32 Order() const;
	};
	FBufferedCommand Pending;
	bool CanReplaceShot(const UGhostMoveSetDataAsset& Set, EGhostCommand Button, bool bAir) const;
	bool bCollectingAttack = false;
	// A grip selection is separate from the one buffered button following it.
	// An uncommitted windup has no hit windows, attack serial or air cost.
	struct FWeaponChange
	{
		TWeakObjectPtr<UGhostMoveSetDataAsset> From;
		TWeakObjectPtr<UAnimMontage> Preview;
		float Age = 0.f;
		bool bAir = false;
		bool bRaisingAxe = false;
		float BeforeRaiseGravity = 0.f;
		double BeforeRaiseSpeed = 0.;
		bool Requested() const { return From.IsValid(); }
	};
	FWeaponChange Change;
	FName SwapRoute;
	bool bSwapStrike = false;
	bool bCarriedBreak = false;
	void CancelWeaponChange();
	bool AdvanceWeaponChange();
	FName ResolveSwapRoute(const UGhostMoveSetDataAsset& Set, bool bAir) const;
	void AddSwapBranches(const UGhostMoveSetDataAsset& Set);
	// Retain an ordinal, never an executable request, across rest and dodge.
	uint8 ResumeLight = 0;
	double ResumeUntil = 0.;
	bool ShouldReserveLandingLight(const UGhostMoveSetDataAsset& Set) const;
	TWeakObjectPtr<ACharacter> BreakLinkTarget;
	uint32 BreakLinkAttack = 0;
	uint32 BreakLinkReset = 0;
	bool CanBreakLink() const;
	void ClearBreakLink();
	uint32 HeavyPress = 0, MovePress = 0, LaunchPress = 0;
	bool bLaunchDown = false, bStandaloneLaunch = false;
	bool bHeavyDown = false, bConfirmed = false, bChase = false;
	bool bGuardDown = false;
	// A suspended stance remembers the held button, never its spent parry.
	bool CanRaiseAt(float AtFrame, bool bFresh) const;
	bool TryRaiseGuard(float AtFrame);
	void LeaveStanceForAction();
	void RememberGuardLink(float AtFrame);
	FName GuardBranch(EGhostCommand Button, EGhostTechnique Technique) const;
	struct FGuardLink
	{
		TWeakObjectPtr<UGhostMoveSetDataAsset> Set;
		FName Move;
		double Start = 0.;
		float Frame = 0.f;
		bool bHit = false;
	};
	FGuardLink GuardLink;
	bool bAirDodged = false, bWasAir = false, bDrawn = false;
	bool bPerfectDodge = false;
	bool bOrbitDiveTarget = false;
	bool bCounterLeft = false, bCounterDive = false;
	float CounterRemaining = 0.f;
	TWeakObjectPtr<ACharacter> CounterTarget;
	uint32 CounterReset = 0;
	// Only the transfer owns concealment. CounterTarget outlives it for the follow-up.
	struct FCounterShift
	{
		double StartTime = -1.;
		FGhostShiftPath Path{};
		TWeakObjectPtr<UAnimMontage> Pose;
		TWeakObjectPtr<UGhostMoveSetDataAsset> PendingGrip;
		uint8 PreviousMeshTick = 0;
		bool bVisual = false;
		bool bRed = false, bHidden = false, bArrived = false;
	};
	FCounterShift Shift;
	bool bShiftOpening = false;
	bool BeginCounterShift(UGhostCombatComponent& Enemy, bool bRed, FVector Contact = FVector::ZeroVector);
	void PrepareShiftPose();
	void ReleaseShiftPose();
	void AdvanceCounterShift();
	void CancelCounterShift();
	ACharacter* ShiftOpeningTarget() const;
	// A physical button edge lives independently of queued combo commands.
	double GuardPressedAt = -1.;
	uint64 GuardInputFrame = MAX_uint64;
	static constexpr double GuardBufferSeconds = .20;
	bool CanInstantGuard(float ContactTime, double Facing) const;
	void DefeatThreat();
	uint32 ResetSerial = 0;
	uint32 AttackSerial = 0;
	TSet<int32> PresentedWindows;
	int32 LastWindow = INDEX_NONE;
	float LastPush = 0.f;
	bool ResolveDamage(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact, bool bDetached = false);
	// These are supported swings per flight, not a cap on attacks.
	static constexpr int32 MaxHoverStrikes = 3;
	int32 AirHits = 0;
	int32 AirVolleys = 0;
	TWeakObjectPtr<UGhostCombatComponent> AirPartner;
	float AirReleaseElapsed = -1.f;
	TWeakObjectPtr<ACharacter> LandingTarget;
	uint64 LandingFrame = MAX_uint64;
	bool CanLandLight() const;
	bool ConsumeLandingLight();
	void StartAirStrike(ACharacter* Previous);
	void PairAirTarget(UGhostCombatComponent& Other);
	// A completed chase can leave a short free-flight gap before an axe drop.
	// This is a contact record only, never a request to suspend the victim.
	TWeakObjectPtr<UGhostCombatComponent> ChasedVictim;
	uint32 ChasedReset = 0;
	// Only an actual launch opens a second takeoff. The contact outlives
	// the attack's recovery and grip selection, but never another action.
	struct FDelayedRise
	{
		TWeakObjectPtr<UGhostCombatComponent> Victim;
		TWeakObjectPtr<UGhostMoveSetDataAsset> GripFrom;
		uint32 VictimReset = 0;
		double OpenedAt = -1.;
		double PressedAt = -1.;
	};
	FDelayedRise DelayedRise;
	float RiseCorrectionLeft = 0.f;
	void OfferDelayedRise(UGhostCombatComponent& Victim);
	bool CanDelayRise() const;
	bool BufferDelayedRise();
	void AdvanceRise(float Delta);
	void AlignDelayedRise(float Delta);
	// A light axe slam splits its budget across blade contact and touchdown.
	TWeakObjectPtr<ACharacter> AxeCutTarget;
	void PrepareAxeSlam();
	void StartAxeSlam(bool bCarry);
	void ApplyAxeImpact(UGhostCombatComponent& Victim, FGhostHitWindow& Damage);
	float ReboundGroundTime = -1.f;
	void TickRebound(float Delta);
	bool TryRebound(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact);
	void DropAxeTarget(UGhostCombatComponent& Victim);
	void AdvanceAirRelease(float Delta);
	void EndAirMotion();
	bool bShootDown = false;
	float Frame = 0, StunRemaining = 0, FreezeRemaining = 0, HangRemaining = 0;
	float NormalGravity = 1;
	UPROPERTY(Transient) TObjectPtr<UCurveFloat> SlideEase;
	float PushedDistance = 0.f;
	bool bPursuing = false;
	uint16 MotionID = 0;
	uint64 FreezeStarted = 0;
	double FrozenUntil = 0.;
	FVector AttackDirection = FVector::ZeroVector;
	bool bMovementWasEnabled = true, bWasPaused = false;

	void FinishMove(bool bChain, bool bReleaseAir = false);
	bool EvadeIncomingAttacks(const FGhostPerfectDodgeSettings& Settings, UGhostCombatComponent*& RedSource);
	void SetDrawn(bool bDraw);
	void SetHang(float Duration, float Speed = 0);
	void BeginDive(float Speed, bool bCarryTarget);
	void Freeze(float Duration);
	void Thaw();
	void Dash(FVector Direction, float Distance, float Duration, UCurveFloat* Curve);
	void SelectTarget(bool bRanged);
	void QueueCommand(EGhostCommand Command, bool bAutomatic);
	void TraceInput(const TCHAR* Event, EGhostCommand Input, bool bAuto = false, FName Next = NAME_None) const;
	bool Consume(float From);
	bool StartMove(UGhostMoveSetDataAsset* Set, FName ID, bool bCounter = false, bool bLinkedInput = false,
		ACharacter* ForcedTarget = nullptr, bool bSwapEntry = false, UAnimSequence* ReactionClip = nullptr,
		float ReactionStart = 0.f, float ReactionDuration = 0.f);
	void BeginStep(const FGhostMoveDefinition& Move);
	void StopStep();
	float BeginRecoil(FVector Away, float Distance, float Seconds);
	void ResolveReaction(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact, FName Previous);
	void SlideOnGround(FVector Away, const FGhostReactionSettings& Slide);
	void PreparePursuit(ACharacter* Previous, float Pushed);
	void UpdatePursuit();
	bool ApplyHit(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, uint32 CastSerial = 0, bool bFirst = true, bool bSecondary = false, float Fraction = 1.f, struct FGhostGuardResult* GuardResult = nullptr);
	bool ApplyPoise(const FGhostHitWindow& Hit, ACharacter* Source = nullptr, FVector Away = FVector::ZeroVector);
	void PerfectClash(UGhostCombatComponent& Enemy, const FGhostHitContext& Contact, FVector Point);
	void TickMove(float Delta);
	void FinishMoveTick(float From);
};
