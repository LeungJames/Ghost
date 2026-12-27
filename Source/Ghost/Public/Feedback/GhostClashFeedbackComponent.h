#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostEffects.h"
#include "GhostClashFeedbackComponent.generated.h"

class AController;
struct FGhostResolvedHit;
class AGhostCharacter;
class APawn;
class APlayerController;
class UAudioComponent;
class UGhostClashProfile;
class UGhostCombatComponent;
class UProceduralMeshComponent;
class USoundBase;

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
	float LabelOpacity() const;
	void Assist(const FGhostHitContext& Contact);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	UFUNCTION() void PerfectClash(const FGhostHitContext& Contact);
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
	double ClashAt = -1., SparksAt = -1., CueAt = -1.;
	FName CueMove;
	FVector Center, Direction, BreakPoint;
	bool bAssist = false, bFistClash = false, bFistCue = false, bShatter = false;
};
