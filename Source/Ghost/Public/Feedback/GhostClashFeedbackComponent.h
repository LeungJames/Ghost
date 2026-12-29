#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostEffects.h"
#include "Feedback/GhostGuardFeedbackProfile.h"
#include "GhostClashFeedbackComponent.generated.h"

class AController;
struct FGhostResolvedHit;
class AGhostCharacter;
class APawn;
class APlayerController;
class UAudioComponent;
class UGhostClashProfile;
class UGhostCombatComponent;
class UGhostGuardComponent;
class UProceduralMeshComponent;
class USoundBase;
namespace GhostSlash { struct FBatch; }

DECLARE_MULTICAST_DELEGATE_ThreeParams(FGhostClashRippleEvent, const FVector&, float, float);

/** A local presentation of resolved clashes and authored combo pauses. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostClashFeedbackComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostClashFeedbackComponent();
	UPROPERTY(EditDefaultsOnly, Category=Feedback) TObjectPtr<UGhostClashProfile> Profile;
	FGhostClashRippleEvent OnRipple;
	double LastParryTime() const { return LastParry; }
	EGhostCutRole LastParryRole() const { return ParryRole; }
	double LastBreakTime() const { return LastBreak; }
	void Assist(const FGhostHitContext& Contact);
	void Deflect(const FGhostHitContext& Contact, EGhostGuardStyle Style, bool bHeavy, float Side);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	/** Snapshot in world space. Neither switching weapons nor the next block moves an old spark. */
	struct FGuardBurst
	{
		double Start;
		FVector Center, Normal, Reflected, Foot, Push, ShatterAt;
		EGhostGuardOutcome Outcome;
		EGhostGuardStyle Style;
		int32 Seed, Sparks;
		float Slide = 0.f;
		bool bHeavy, bGrounded, bShatter, bBraced = false;
		bool bIntermediate = false;
	};
	TArray<FGuardBurst> Bursts;
	TWeakObjectPtr<UGhostGuardComponent> Guard;
	double LastBlockSound = -1., LastParry = -1., LastBreak = -1.;
	double LastDeflect = -1.;
	EGhostCutRole ParryRole{};
	void GuardImpact(const FGhostGuardResult& Result);
	void EmitSparks(const FGhostHitContext& Contact, EGhostGuardStyle Style, bool bHeavy, int32 Count,
		const FGhostGuardResult* Defense = nullptr);
	void DrawGuards(GhostSlash::FBatch& Ink, GhostSlash::FBatch& Light, GhostSlash::FBatch& Prism,
		const FVector& ToView, const FVector& Right, const FVector& Up);
	UFUNCTION() void PauseWindow();
	UFUNCTION() void ResetEffects();
	UFUNCTION() void ControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);
	void Play(USoundBase* Sound, FVector Location, float Gain, float Pitch = 1.f);
	void DrawSurface(float ClashAge, float CueAge);

	UPROPERTY(Transient) TObjectPtr<AGhostCharacter> Hero;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	TArray<TWeakObjectPtr<UAudioComponent>> Sounds;
	TWeakObjectPtr<APlayerController> RumbleOwner;
	uint64 RumbleHandle = 0;
	uint64 LastRoundFrame = MAX_uint64;
	void Rumble(float Gain, float Seconds, bool bBass, float Side);
	void ContactRumble(const FGhostResolvedHit& Hit);
	void FireRumble(FName Bone, bool bVolley);
	double SparksAt = -1., CueAt = -1.;
	FName CueMove;
	FVector Center, Direction, BreakPoint;
	bool bFistClash = false, bFistCue = false, bShatter = false;
};
