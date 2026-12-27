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
	FName ProposedAttack(const AGhostHordeFighter& Fighter, const APawn& Player) const;
	void Commit(AGhostHordeFighter& Fighter, FName Move);
	static bool Telegraph(const AGhostEnemyCharacter& Fighter, float& Progress);
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	struct FSlot
	{
		TWeakObjectPtr<AGhostHordeFighter> Actor;
		FVector Goal = FVector::ZeroVector;
		FName Committed;
		double Ready = 0., AssignedUntil = 0.;
		float Angle = 0.f;
		int32 Turns = 0;
		int32 VisibleTicks = 0;
		bool bHasTurn = false;
	};
	TArray<FSlot> Slots;
	/** Predicted impact times survive the casting animation while bolts are flying. */
	TArray<double> Arrivals;
	/** End of all committed danger, including trailing melee frames and delayed bolts. */
	double LastDangerEnd = -1.;
	double SpecialReadyAt = 0., QuietUntil = 0.;
	bool bPreferCaster = false;
	bool bSuspended = false;
	void Assign(bool bRanged, const APawn& Player, double Now);
	void Position(const APawn& Player, double Now);
	static double Arrival(const FGhostMoveDefinition& Move, const FGhostHitWindow& Hit, double Distance);
};
