#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraModifier.h"
#include "Combat/Data/GhostEffects.h"
#include "GhostCombatCameraModifier.generated.h"

class ACharacter;
class AGhostBossCharacter;
class AGhostCharacter;
class UGhostCombatComponent;
class UGhostGuardComponent;
class UGhostTargetingComponent;
class UMaterialInstanceDynamic;
enum class EGhostShakeTier : uint8;
struct FGhostGuardResult;
struct FGhostResolvedHit;

/** Composes the final local view without changing aim, lock-on or the spring arm. */
UCLASS()
class UGhostCombatCameraModifier final : public UCameraModifier
{
	GENERATED_BODY()

public:
	void Attach(AGhostCharacter& Character);
	void Detach();
	void ResetPresentation();
	void SpecialPulse(float Degrees, float Seconds, float Peak);
	void Deflect(const FGhostHitContext& Contact, bool bHeavy, float Side);
	void PerfectContact(FVector Point, float Degrees);
	void BreakContact(FVector Point, AActor* Target);
	void Dodge(FVector Origin);
	void Transition(FVector Point, bool bParty);
	void VoidTension(FVector Point, float Strength);
	void Release(FVector Point, bool bVoid);
	FString Describe() const;
	virtual bool ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV) override;

private:
	// Only one contact owns the lens. Recoil and move framing have separate
	// lifetimes, so a confirmed shot does not cancel its own muzzle kick.
	enum class EBeat : uint8 { None, Deflect, Light, Heavy, Block, Storm, Dodge, Clash, Void, Parry, GuardBreak, Break, Kill };
	struct FOffset
	{
		FVector Travel = FVector::ZeroVector;
		FRotator Tilt = FRotator::ZeroRotator;
		float Lens = 0.f;
	};
	struct FBeat
	{
		EBeat Kind = EBeat::None;
		FOffset Peak;
		double Start = 0.;
		float Frequency = 78.f;
		float Seconds = .2f, Crest = .2f, Delay = 0.f, Shake = 0.f;
		bool bVertical = false, bRebound = false, bParry = false, bNativeShake = false, bShiftParry = false;
	};
	// A weak push can accompany a contact without replacing its authored beat.
	struct FMidKill
	{
		double Start = -1.;
		uint32 Serial = 0;
		int32 Window = INDEX_NONE;
	};
	struct FShiftPose
	{
		FVector Eye = FVector::ZeroVector;
		FRotator Look = FRotator::ZeroRotator;
		float Lens = 0.f;
	};
	struct FShiftView
	{
		FShiftPose Entry, Previous;
		TWeakObjectPtr<ACharacter> Target;
		double ReleaseAt = -1.;
		float Progress = -1.f;
	};
	static constexpr double FinishTravel = 105.;
	static constexpr float FinishLens = -18.f;
	static constexpr float MidKillSeconds = .30f;
	static constexpr float MidKillStrength = .35f;

	TWeakObjectPtr<AGhostCharacter> Hero;
	TWeakObjectPtr<UGhostCombatComponent> Combat;
	TWeakObjectPtr<UGhostGuardComponent> GuardState;
	TWeakObjectPtr<UGhostTargetingComponent> Targeting;
	TWeakObjectPtr<AGhostBossCharacter> Boss;
	TWeakObjectPtr<AActor> Opponent;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Screen;

	FBeat Impact;
	FMidKill MidKill;
	FShiftView Shift;
	FOffset Framing, Applied, AirLock;
	FVector Focus = FVector::ZeroVector;
	FLinearColor Accent = FLinearColor::White;
	double RevealAt = -1.;
	float RevealYaw = 0.f;
	double LastView = -1., NextBossQuery = 0.;
	double ShotAt = -1., WoundAt = -1., InkAt = -1., BlurAt = -1.;
	double GuardAt = -1., DodgeAt = -1., SwitchedAt = -1., StormAt = -1., BurstAt = -1., TensionAt = -1., VortexAt = -2.;
	FVector GuardPoint = FVector::ZeroVector, DodgePoint = FVector::ZeroVector, SwapPoint = FVector::ZeroVector;
	FVector MagicCenter = FVector::ZeroVector;
	float ShoulderDistance = 285.f, ShoulderFOV = 86.f;
	float Tension = 0.f, Dim = 0.f;
	bool bHandoff = false, bShiftDodge = false;
	uint64 ContactFrame = MAX_uint64;
	uint64 ShotFrame = MAX_uint64, GunHitFrame = MAX_uint64;
	float ShotSide = 0.f, ZoomKick = 0.f, BlurPower = 0.f, Mono = 0.f, Blur = 0.f;

	void Fired(FName Bone, bool bVolley);
	void GuardImpact(const FGhostGuardResult& Result);
	void Resolved(const FGhostResolvedHit& Hit);
	void Shake(EGhostShakeTier Tier, float Strength);
	void CloseImpact(FVector Point, double Side);
	float Age() const;
	bool BeginBeat(EBeat Kind, float Duration, float Crest);
	void UpdateFraming(double Now, float BossVisibility);
	void FrameAirLock(double Now, FMinimalViewInfo& View, float Aspect, const ACharacter* Target);
	float FrameCounterShift(double Now, FMinimalViewInfo& View, float Aspect);
	void ComposeMidKill(double Now);
	void Composite(double Now, const FMinimalViewInfo& View, float Aspect);
};
