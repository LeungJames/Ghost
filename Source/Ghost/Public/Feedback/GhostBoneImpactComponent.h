#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostBoneImpactComponent.generated.h"

struct FGhostHitContext;
struct FGhostBoneImpactSettings;
struct FGhostResolvedHit;
struct FGhostGuardPose;
class UAnimSequence;
class USkeletalMeshComponent;

/** A value-only snapshot passed to parallel pose evaluation. */
struct FGhostBonePose
{
	FName Region;
	FName Joints[3];
	FVector Weights = FVector::ZeroVector;
	FVector Axis = FVector::RightVector;
	float Degrees = 0;
	FVector LeanAxis = FVector::RightVector;
	float LeanDegrees = 0;
};

UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostBoneImpactComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	void PlayImpact(const FGhostHitContext& Contact, const FGhostBoneImpactSettings& Settings,
		bool bRecoil, const FGhostResolvedHit* Resolved = nullptr);
	void ResetImpact();
	void LandSlam(UAnimSequence* Clip, float StunLeft);
	static FTransform UnshakenHand(const USkeletalMeshComponent* Mesh, FName Bone = TEXT("hand_r"));

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	friend struct FGhostBoneAnimProxy;
	friend class UGhostGrappleComponent;
	TWeakObjectPtr<class UGhostGrappleComponent> Grip;
	friend class FGhostPolishGymFixture;
	bool Sample(FGhostBonePose& Pose);
	bool SampleLanding(FGhostGuardPose& Out);
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> Landing;
	double LandedAt = 0.;
	float LoadTime = 0.f;
	void LogSample(float AppliedDegrees) const;
	UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Mesh;
	FGhostBonePose Pulse;
	FName MoveID;
	FName HitBone;
	double Started = 0;
	float Duration = 0;
	float Rebound = 0;
};
