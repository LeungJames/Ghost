#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostHordeDirector.generated.h"

class AGhostHordeFighter;
class AGhostEnemyCharacter;
struct FGhostMoveDefinition;
struct FGhostHitWindow;

/** Team decisions only. StateTree still owns path requests and attack transitions. */
UCLASS()
class GHOST_API UGhostHordeDirector final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostHordeDirector();
	void ResetFormation();
	void Suspend(bool bPause);
	bool Destination(const AGhostEnemyCharacter& Fighter, FVector& Out) const;
	void PathFailed(const AGhostEnemyCharacter& Fighter);
	FName ProposedAttack(const AGhostHordeFighter& Fighter, const APawn& Player) const;
	FName ChooseContinuation(const AGhostHordeFighter& Fighter, const APawn& Player, TConstArrayView<FName> Choices) const;
	void Commit(AGhostHordeFighter& Fighter, FName Move, bool bContinuation = false);
	void FinishAttack(const AGhostHordeFighter& Fighter, FName Move, bool bContinuation = false);
	void NotifyMeleeBreak(AGhostEnemyCharacter& Broken);
	static bool Telegraph(const AGhostEnemyCharacter& Fighter, float& Progress);
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	struct FSlot
	{
		TWeakObjectPtr<AGhostHordeFighter> Actor;
		FVector Goal = FVector::ZeroVector;
		FVector ProgressFrom = FVector::ZeroVector;
		FName Committed;
		double Ready = 0., AssignedUntil = 0.;
		double LastProgress = 0., RerouteUntil = 0., FeintUntil = 0.;
		float Angle = 0.f, FeintAngle = 0.f;
		int32 Side = 1;
		int32 Turns = 0;
		int32 VisibleTicks = 0;
		bool bHasTurn = false, bHasGoal = false;
	};
	TArray<FSlot> Slots;
	/** A volley may be interrupted between shots. Only released windows survive cancellation. */
	struct FArrival
	{
		TWeakObjectPtr<AGhostHordeFighter> Actor;
		// INDEX_NONE has already fired in this combo. MAX_int32 is held
		// provisionally for a finisher and must be replaced on every link.
		int32 ReleaseFrame;
		double At, End;
		bool bSpecial;
	};
	TArray<FArrival> Arrivals;
	double AttacksPausedUntil = 0.;
	double LastBoltAt = -1., SpecialReadyAt = 0.;
	bool bPreferCaster = false;
	bool bSuspended = false;
	void Assign(bool bRanged, const APawn& Player, double Now);
	void Position(const APawn& Player, double Now);
	bool CanReserve(const AGhostHordeFighter& Fighter, const APawn& Player, const FGhostMoveDefinition& Move,
		FArrival* HeldFinish = nullptr) const;
	static double Arrival(const FGhostMoveDefinition& Move, const FGhostHitWindow& Hit, double Distance);
};
