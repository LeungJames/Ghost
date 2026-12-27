#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraModifier.h"
#include "Combat/Data/GhostEffects.h"
#include "GhostCombatCameraModifier.generated.h"

class AGhostBossCharacter;
class AGhostCharacter;
class UGhostCombatComponent;
class UGhostTargetingComponent;
class UMaterialInstanceDynamic;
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
	FString Describe() const;
	virtual bool ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV) override;

private:
	// Only one contact owns the lens. Recoil and move framing have separate
	// lifetimes, so a confirmed shot does not cancel its own muzzle kick.
	enum class EBeat : uint8 { None, Light, Heavy, Dodge, Clash, Break, Kill };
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
		bool bVertical = false, bRebound = false;
	};

	TWeakObjectPtr<AGhostCharacter> Hero;
	TWeakObjectPtr<UGhostCombatComponent> Combat;
	TWeakObjectPtr<UGhostTargetingComponent> Targeting;
	TWeakObjectPtr<AGhostBossCharacter> Boss;
	TWeakObjectPtr<AActor> Opponent;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Screen;

	FBeat Impact;
	FOffset Framing, Applied;
	FVector Focus = FVector::ZeroVector;
	FLinearColor Accent = FLinearColor::White;
	double LastView = -1., NextBossQuery = 0.;
	double ShotAt = -1., WoundAt = -1., InkAt = -1., BlurAt = -1.;
	uint64 ShotFrame = MAX_uint64, GunHitFrame = MAX_uint64;
	float ShotSide = 0.f, ZoomKick = 0.f, BlurPower = 0.f, Mono = 0.f, Blur = 0.f;

	void Fired(FName Bone, bool bVolley);
	void Resolved(const FGhostResolvedHit& Hit);
	UFUNCTION() void Clashed(const FGhostHitContext& Contact);
	float Age() const;
	bool BeginBeat(EBeat Kind, float Duration, float Crest);
	void UpdateFraming(double Now, float BossVisibility);
	void Composite(double Now, FVector2D Center, float Aspect);
};
