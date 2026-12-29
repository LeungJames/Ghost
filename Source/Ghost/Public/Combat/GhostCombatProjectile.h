#pragma once

#include "CoreMinimal.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GameFramework/Actor.h"
#include "GhostCombatProjectile.generated.h"

class UGhostCombatComponent;
class UProceduralMeshComponent;
class ACharacter;

/** A cast owns its hit data even when its montage has ended or another fighter has taken over. */
UCLASS(NotBlueprintable, Transient)
class GHOST_API AGhostCombatProjectile final : public AActor
{
	GENERATED_BODY()
public:
	AGhostCombatProjectile();
	static AGhostCombatProjectile* Windup(UGhostCombatComponent& Owner);
	static void Release(UGhostCombatComponent& Owner, int32 Index);
	static void Clear(UWorld& World, AActor* Owner = nullptr);
	virtual void Tick(float Delta) override;
	float TimeToContact(const ACharacter& Hero) const;
	float TimeUntilPassed(const ACharacter& Hero) const;
	static bool EvadeWaves(UGhostCombatComponent& Hero, float Seconds);
	bool IsSwordWave() const { return Hit.Shape == EGhostHitShape::Wave; }
	int32 HitIndex() const { return Window; }
	uint32 CastId() const { return Serial; }
	FVector Incoming() const { return Velocity.GetSafeNormal(); }
	bool WouldBlast(const ACharacter& Defender) const;
	bool IsEnemyBoltInFlight() const { return !bPlayer && State == EState::Flying && !bEvaded; }
	FVector WarningCenter() const { return Center; }

private:
	friend class UGhostClashSubsystem;
	enum class EState : uint8 { Charging, Flying, Field, Flash };
	EState State = EState::Charging;
	UPROPERTY(Transient) FGhostHitWindow Hit;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<class UNiagaraSystem> Sparks;
	TWeakObjectPtr<UGhostCombatComponent> Caster;
	TWeakObjectPtr<ACharacter> Target;
	FVector Center, Velocity, Origin, Last;
	FVector SigilCenter = FVector::ZeroVector;
	FVector SigilNormal = FVector::ZeroVector;
	bool IsStormAssist() const { return ID == TEXT("Mage.Assist.Storm") || ID == TEXT("Mage.Assist.Storm.Air"); }
	TSet<TWeakObjectPtr<ACharacter>> Contacts;
	// The collision set also contains failed strikes. Only these ordered hits can conduct a chain.
	TArray<TWeakObjectPtr<ACharacter>, TInlineAllocator<3>> ChainHits;
	struct FPull { TWeakObjectPtr<ACharacter> Actor; float Remaining; };
	TArray<FPull> Pulls;
	uint32 Serial = 0;
	FName ID;
	int32 Window = 0;
	bool bPlayer = false, bFirst = true, bReflected = false, bImpactPending = false;
	bool bEvaded = false;
	float ReturnStrain = 0.f;
	FLinearColor ReturnTint = FLinearColor::White;
	float Age = 0.f, Duration = 0.f, Radius = 0.f;
	static AGhostCombatProjectile* Create(UGhostCombatComponent& Owner, int32 Index);
	bool LineClear(FVector A, FVector B, const AActor* Ignore) const;
	bool InArea(const ACharacter& Other) const;
	bool Strike(ACharacter* Other, FVector Point, float Fraction);
	void ResolveImpact(ACharacter* Other, FVector Point, float Fraction);
	void Area();
	void Fly(float Delta);
	bool SweepFlight(FVector End, FHitResult& First) const;
	void LaunchWave();
	void FinishWave(ACharacter* Other, FVector Point, float Fraction);
	void ReflectWave(UGhostCombatComponent& Hero, FVector Point, bool bAssist);
	void DrawWave() const;
	void Draw() const;
	void Burst() const;
};
