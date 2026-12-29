#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Feedback/GhostGuardFeedbackProfile.h"
#include "GhostGuardComponent.generated.h"

class ACharacter;
class UGhostCombatComponent;
class UGhostMoveSetDataAsset;
struct FGhostHitWindow;
struct FGhostHitContext;
struct FGhostGuardPose;
DECLARE_MULTICAST_DELEGATE_OneParam(FGhostGuardImpactEvent, const FGhostGuardResult&);
DECLARE_MULTICAST_DELEGATE_OneParam(FGhostBlockEvent, bool);

/** Directional guard and posture. Only grounded duelists can brace against a launcher. */
UCLASS(ClassGroup=Combat, meta=(BlueprintSpawnableComponent))
class GHOST_API UGhostGuardComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostGuardComponent();
	UPROPERTY(EditDefaultsOnly, Category=Guard) FName GuardMove = TEXT("Rival.Guard");
	UPROPERTY(EditDefaultsOnly, Category=Guard) FName BreakMove = TEXT("Rival.Break");
	UPROPERTY(EditDefaultsOnly, Category=Guard) float Start = .18f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float End = 1.18f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float HalfAngle = 65.f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float BreakSeconds = 1.65f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float RecoveryDelay = 2.5f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) float RecoveryPerSecond = 25.f;
	UPROPERTY(EditDefaultsOnly, Category=Guard) TObjectPtr<UGhostGuardFeedbackProfile> Feedback;
	FGhostGuardImpactEvent OnGuardImpact;
	FGhostBlockEvent OnBlocked;
	FSimpleMulticastDelegate OnBroken;
	bool IsGuarding(float Fraction = 1.f) const;
	bool IsBroken() const { return bBroken; }
	bool IsHolding() const { return bHolding; }
	bool CanExecute() const;
	float GetRatio() const { return Posture * .01f; }
	float GetPosture() const { return Posture; }
	bool Block(const FGhostHitContext& Contact,const FGhostHitWindow& Hit,float Fraction, FGhostGuardResult* Out = nullptr);
	void Parry(const FGhostHitContext& Contact, const FGhostHitWindow& Hit, bool bLeft, bool bShatter);
	uint32 StanceSerial() const { return StanceId; }
	bool IsSliding() const { return !Recoil.IsNearlyZero(); }
	float FootworkScale() const;
	float ResistancePhase() const;
	float ParryTravel() const { return FMath::Min(38.f, ParryDistance); }
	void ClearResistance();
	bool RetainBladeForRecovery();
	bool IsBraced() const { return bBraced; }
	/** Spend posture without authorizing a riposte. Returns true on a new break. */
	bool Strain(float Amount, FVector Away, bool bLaunchOnBreak = false);
	/** A parry can open a juggle without granting a low-health execution. */
	void OpenLaunchWindow() { bLaunchOpening = true; }
	bool ResistLauncher(AActor* Attacker, const FGhostHitWindow& Hit, const FGhostHitContext* Contact);
	bool SampleLiftBrace(FGhostGuardPose& Out) const;
	void Expose(float Seconds);
	void Reset();
	/** Player input: raise the stance. The parry edge itself lives on the combat component. */
	void Press();
	/** Player input: lower the stance and forget the held button. */
	void Release();
	/** Temporarily yield the stance to an attack or hit-stop pose. */
	void Suspend();
	void ResumeAfterParry();
protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick) override;
private:
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(Transient) TObjectPtr<UGhostMoveSetDataAsset> StanceSet;
	float Posture = 100.f;
	double PressuredAt = -10., VulnerableUntil = -1.;
	bool bBroken = false, bHolding = false, bPlayer = false;
	bool bLaunchOpening = false;
	FVector LiftBraceAway = FVector::ZeroVector;
	bool InLaunchWindow() const;
	/** The raise unsheathed the blade, so the matching release owns the sheathe. */
	bool bDrewBlade = false;
	uint32 StanceId = 0;
	bool bBraced = false, bBreakDrawn = false;
	FVector Recoil = FVector::ZeroVector;
	FGhostGuardMotion Motion;
	double LastBlock = -1., ContactTime = -1.;
	float RemainingTravel = 0.f;
	bool bAwaitThaw = false, bParryStep = false;
	float ParryDistance = 0.f;
	float SlideBudget = 0.f;
	void Slide(const FGhostGuardResult& Result);
	void UpdateSlide();
	void EndBreakPose();
	void Present(FGhostGuardResult& Result, const FGhostHitWindow& Hit, FVector Toward);
	bool Faces(FVector Toward) const;
	void Raise();
	void Lower(bool bKeepButton = false);
};
