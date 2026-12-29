#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostOrbitBladeComponent.generated.h"

class UGhostCombatComponent;
class UStaticMeshComponent;
class UGhostBladeTrajectoryProfile;

/** Two independent, world-space weapon paths. No actor collision on the visible meshes. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostOrbitBladeComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostOrbitBladeComponent();
	void Equip(UGhostBladeTrajectoryProfile* NewProfile);
	void ResetBlades(bool bKeepDebris = false);
	/** An execution owns the two visible meshes, with no collision pass or planted return. */
	void PoseExecution(const FTransform& Left, const FTransform& Right, float Weight, bool bReturn);
	void EndExecutionPose();
	bool IsRecalling() const;
	void LeaveFighter();
	void ResolveDetached(const FGhostHitContext& Contact, uint32 Serial);
	void Confirm(const FGhostHitContext& Contact, const FGhostHitWindow& Cut);
	void LockReturn(FVector Location) { ReturnPoint = Location; }
	bool HasAnchor() const { return Remaining > 0.f; }
	FVector Anchor(int32 Index) const { return Pose[FMath::Clamp(Index, 0, 1)].GetLocation(); }
	float TimeLeft() const { return Remaining; }
	void Sample(const FGhostMoveDefinition& Move, int32 Window, float From, float To, ACharacter* Aim,
		TFunctionRef<void(const FGhostHitContext&, float, FVector)> Collect);

protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	UPROPERTY(Transient) TObjectPtr<UGhostBladeTrajectoryProfile> Profile;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> OwnerCombat;
	UPROPERTY(Transient) TObjectPtr<class UGhostMoonFXComponent> FX;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Meshes;
	struct FPass
	{
		TArray<FTransform> Poses[2];
		uint32 Serial = 0;
		int32 Window = INDEX_NONE;
		float Progress = 0.f;
		bool bRecall = false;
		bool bReturnHome = false;
	};
	FPass Pass;
	uint32 BurstSerial = 0;
	// Only an already active return window can survive the handoff.
	UPROPERTY(Transient) FGhostHitWindow Released;
	FName ReleasedMove;
	float ReleasedRate = 0.f;
	TSet<TWeakObjectPtr<AActor>> Resolved;
	bool bLeaving = false;
	bool bExecutionPose = false;
	FTransform Pose[2];
	float Remaining = 0.f;
	TOptional<FVector> ReturnPoint;
	FTransform Home(int32 Side) const;
	void Plan(const FGhostMoveDefinition& Move, int32 Window, ACharacter* Aim);
	void Advance(float First, float Last, const FGhostHitWindow& Hit, FName ID,
		TFunctionRef<void(const FGhostHitContext&, float, FVector)> Collect);
	void Present();
};
