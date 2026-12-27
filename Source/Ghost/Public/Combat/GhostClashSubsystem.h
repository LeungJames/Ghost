#pragma once

#include "CoreMinimal.h"
#include "Combat/Data/GhostEffects.h"
#include "Subsystems/WorldSubsystem.h"
#include "GhostClashSubsystem.generated.h"

class AGhostCombatProjectile;
class UAnimMontage;
class UGhostCombatComponent;

/** PostPhysics gathers contacts. The world resolves them before cameras and PostUpdateWork. */
UCLASS()
class GHOST_API UGhostClashSubsystem final : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	void Sample(UGhostCombatComponent& Attacker, float From);
	void QueueBolt(AGhostCombatProjectile& Projectile, UGhostCombatComponent& Victim, FVector Point, float Time);
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

private:
	struct FMove
	{
		TWeakObjectPtr<UGhostCombatComponent> Source;
		TWeakObjectPtr<UAnimMontage> Montage;
		float From;
	};
	struct FCandidate
	{
		int32 Move;
		TWeakObjectPtr<UGhostCombatComponent> Victim;
		uint32 ResetSerial;
		FGhostHitContext Contact;
		FVector Point;
		float Time;
		int32 Guard = INDEX_NONE;
		// Released projectiles stay live independently of the source montage.
		TWeakObjectPtr<AGhostCombatProjectile> Bolt = nullptr;
		uint32 CastSerial = 0;
	};
	TArray<FMove> Moves;
	TArray<FCandidate> Contacts;

	UGhostCombatComponent* LiveMove(int32 Index) const;
	int32 GuardWindow(const FCandidate& Event) const;
};
