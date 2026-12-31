#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/GhostExecutionProfile.h"
#include "GhostExecutionComponent.generated.h"

class ACharacter;
class UGhostCombatComponent;
class UProceduralMeshComponent;
class UNiagaraComponent;
class UAnimMontage;
class UAnimInstance;
struct FMinimalViewInfo;

DECLARE_MULTICAST_DELEGATE_TwoParams(FGhostExecutionEvent, bool, ACharacter*);

/** One player owns staging, poses, the camera, and the single lethal event. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostExecutionComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostExecutionComponent();
	UPROPERTY(EditDefaultsOnly, Category=Execution) TObjectPtr<UGhostExecutionProfile> Profile;
	FGhostExecutionEvent OnExecutionChanged;

	UFUNCTION(BlueprintCallable) bool TryExecute();
#if WITH_EDITOR
	/** Showcase and automation can request a take, still subject to all eligibility and clearance checks. */
	bool TryExecuteTake(FName SceneID) { return StartExecution(SceneID); }
#endif
	UFUNCTION(BlueprintPure) bool IsExecuting() const { return bExecuting; }
	UFUNCTION(BlueprintPure) ACharacter* Candidate() const;
	UFUNCTION(BlueprintPure) FName CurrentScene() const { return bExecuting ? Scene.ID : NAME_None; }
	float GetFrame() const { return Frame; }
	static bool Eligible(ACharacter* Target);
	static bool Protected(const AActor* Actor);
	static bool Occupied(const AActor* Actor);
	bool IsVictim(const AActor* Actor) const;
	bool ModifyCamera(FMinimalViewInfo& View) const;
	UFUNCTION(BlueprintCallable) void ResetExecution();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	friend class FGhostExecutionGymTestCase;
	struct FChoice
	{
		int32 Index;
		float Settle;
	};
	struct FStaging
	{
		TWeakObjectPtr<ACharacter> Target;
		int32 Index = INDEX_NONE;
		FVector Origin, Forward, Right, TargetOrigin;
		float Distance = 0.f;
		float Side = 1.f;
		float Settle = 0.f;
		float InitialYaw = 0.f;
		TArray<FChoice,TInlineAllocator<2>> Choices;
		bool bDuel = false;
	};
	struct FParticipant
	{
		TWeakObjectPtr<ACharacter> Body;
		TWeakObjectPtr<UAnimInstance> Anim;
		TWeakObjectPtr<UAnimMontage> Montage;
		TWeakObjectPtr<UAnimSequence> Clip;
		uint32 ResetSerial = 0;
		bool bMovementTick = true;
		bool bIgnored = false;
	};
	struct FDeathPose
	{
		TWeakObjectPtr<ACharacter> Body;
		TWeakObjectPtr<UAnimMontage> Montage;
	};
	UPROPERTY(Transient) TObjectPtr<ACharacter> Hero;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(Transient) FGhostExecutionScene Scene;
	UPROPERTY() TObjectPtr<UAnimSequence> DuelParry;
	UPROPERTY() TObjectPtr<UAnimSequence> DuelKneel;
	UPROPERTY() TObjectPtr<UAnimSequence> DuelReturn;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	TArray<TWeakObjectPtr<UNiagaraComponent>> Effects;
	TArray<TWeakObjectPtr<class UAudioComponent>> Voices;
	TArray<FDeathPose> DeathPoses;
	FStaging Stage;
	FParticipant Lead, Other;
	FName LastPlayed;
	FRandomStream Variants;
	bool bEntering = false, bExecuting = false, bKilled = false, bAnnounced = false;
	float Frame = 0.f;
	double ProtectedUntil = 0.;
	FVector KillPoint = FVector::ZeroVector;

	bool StartExecution(FName Requested);
	bool Select(FStaging& Result, FName Requested = NAME_None, bool bPreview = true) const;
	bool Place(ACharacter& Target, bool bMagic, FStaging& Result, FName Requested, bool bPreview) const;
	void ChooseShot(FStaging& Plan);
	bool ClearStage(const FStaging& Proposed, const FGhostExecutionScene& Shot) const;
	static FVector Location(const FStaging& Plan, const FGhostExecutionScene& Shot, float Time, bool bVictim);
	void TakeControl(FParticipant& Fighter, ACharacter& Body, ACharacter& Partner);
	void Release(FParticipant& Fighter, ACharacter* Partner, bool bHoldDeath);
	bool Pose(FParticipant& Fighter, const FGhostExecutionTrack& Track, bool bVictim);
	void Strike();
	void StageDuel();
	void DuelBeat(float Before);
	void Finish(bool bCompleted);
	void ClearDeathPoses(bool bAll);
	void EffectsAt(float Before);
	void DrawEffects();
	void ClearEffects();
};
