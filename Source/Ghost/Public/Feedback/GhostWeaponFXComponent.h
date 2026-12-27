#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "GhostWeaponFXComponent.generated.h"

class UProceduralMeshComponent;
class UPoseableMeshComponent;
class UGhostCombatComponent;
class ACharacter;
struct FGhostPerfectDodgeSettings;

/** Samples the attacker's evaluated pose and keeps short world-space effects alive through hit stop. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostWeaponFXComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostWeaponFXComponent();
	void Start(const FGhostMoveDefinition& Move, float Travel, const FGhostPerfectDodgeSettings* Perfect = nullptr);
	void Sample(const FGhostMoveDefinition& Move, float From, float To, bool Drawn);
	void EndSwing();
	void ResetPerfectDodge();
	void Reset();
	void Impact(const FGhostHitContext& Context, const UGhostImpactProfile* Profile);
	void Draw(bool bDraw);
	void AirChanged(bool bAir);
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	UPROPERTY(Transient) TObjectPtr<ACharacter> OwnerCharacter;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Overlay;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> OldOverlay;
	UPROPERTY(Transient) TArray<TObjectPtr<UPoseableMeshComponent>> Poses;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> PoseMaterials;
	struct FEdge { FVector Base, Tip; float Age; };
	struct FContact
	{
		FVector Origin, Direction;
		FLinearColor Color;
		float Size, Ring, Age;
		bool Ground;
	};
	TArray<FEdge> Trail;
	TArray<FContact> Contacts;
	UPROPERTY(Transient) FGhostSwingFX Swing;
	TArray<TWeakObjectPtr<class UNiagaraComponent>> Systems;
	FVector ArcOrigin, Forward, Side;
	float ArcAge = -1.f, FlashLeft = 0.f, FlashDuration = 0.f;
	// Keep the longer perfect-dodge pose separate so later attacks can reuse all three swing poses.
	static constexpr int32 MaxSwingEchoes = 3;
	static constexpr int32 PerfectEchoSlot = MaxSwingEchoes;
	float EchoAges[MaxSwingEchoes] = {}, EchoCooldown = 0.f;
	double PerfectEchoAt = 0.;
	float PerfectEchoLifetime = 0.f;
	int32 EchoCount = 0;
	bool bSwingSound = false, bEcho = false, bHasGeometry = false, bArcSpawned = false;
	void Play(USoundBase* Sound, float Volume = 1.f, float Pitch = 1.f);
	bool CapturePose(int32 Slot, const FLinearColor& Tint);
	void SpawnEcho();
	void UpdatePerfectEcho();
	void DrawSurface();
	void RestoreOverlay();
};
