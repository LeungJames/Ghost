#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostBriarComponent.generated.h"

class UGhostCombatComponent;
class UGhostBriarFXComponent;
class UGhostCombatPresentationProfile;
class AGhostEnemyCharacter;
struct FGhostHitWindow;
struct FGhostHitContext;

/** Two world anchors owned by the caster. A recall detonates the same field as a manual harvest. */
UCLASS()
class GHOST_API UGhostBriarComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostBriarComponent();
	static constexpr float SeedRadius = 125.f;
	static constexpr float LinkHalfWidth = 58.f;
	static constexpr float BindTime = .55f;
	void Equip(bool bActive);
	void Release(UGhostCombatComponent& Combat, int32 Index);
	void Recall(UGhostCombatComponent& Combat, const FGhostHitContext& Contact);
	void Reset();
	int32 Count() const { return Seeds.Num(); }
	float Remaining() const;
	bool Equipped() const { return bEquipped; }
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	UPROPERTY(Transient) TObjectPtr<UGhostBriarFXComponent> FX;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatPresentationProfile> BloomProfile;
	TArray<FVector> Seeds;
	TMap<TWeakObjectPtr<AGhostEnemyCharacter>,double> Immunity;
	TSet<TWeakObjectPtr<AGhostEnemyCharacter>> Bound;
	FVector LastCaster = FVector::ZeroVector;
	double Expires = 0.;
	bool bEquipped = false;
	bool Plant(FVector Center, bool bAppendOnly);
	void ClearField();
	void Harvest(UGhostCombatComponent& Combat, const FGhostHitWindow& Hit, int32 Index, bool bRecall);
	bool Visible(FVector From,FVector To) const;
	bool Covers(FVector Center, float EndRadius, float Width) const;
	bool Strike(UGhostCombatComponent& Combat, AGhostEnemyCharacter& Target, const FGhostHitWindow& Hit,
		int32 Index, bool bFirst, bool bRecall);
};
