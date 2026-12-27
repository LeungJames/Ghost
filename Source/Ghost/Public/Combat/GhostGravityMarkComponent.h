#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostGravityMarkComponent.generated.h"

class UGhostCombatComponent;
struct FGhostHitContext;
struct FGhostHitWindow;

/** A consumable gravity mark belongs to one caster and one encounter. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostGravityMarkComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostGravityMarkComponent();
	void Mark(UGhostCombatComponent& Source);
	bool MarkedBy(const UGhostCombatComponent& Source) const;
	void Clear();
	static bool Burst(UGhostCombatComponent& Source, const FGhostHitContext& Contact, const FGhostHitWindow& Cut);
protected:
	virtual void BeginPlay() override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	void DrawMark();
	void HideMark();
	UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> Glow;
	UPROPERTY(Transient) TObjectPtr<class UProceduralMeshComponent> Glyph;
	TWeakObjectPtr<UGhostCombatComponent> Caster;
	uint32 SourceReset = 0;
	double Expires = 0.;
	FVector Pull = FVector::ZeroVector;
};
