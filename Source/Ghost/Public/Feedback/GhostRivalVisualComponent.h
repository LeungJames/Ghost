#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GhostRivalVisualComponent.generated.h"

class AGhostEnemyCharacter;
class UAnimMontage;
class UAnimSequence;
class UGhostGuardComponent;
class UGhostWeaponFXComponent;
class UMaterialInterface;
class UProceduralMeshComponent;
class USoundBase;
class UStaticMesh;
class UStaticMeshComponent;
struct FGhostResolvedHit;

/** Cosmetic equipment, the opening salute and a short, world-space history of the cutting edge. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostRivalVisualComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostRivalVisualComponent();
	bool IsDrawing() const { return Opening < 1.8f; }
	void ExecutionBeat(bool bFinal, bool bMagic, FVector At);
	void Disarm(bool bHidden);
	void Blocked(FVector At, bool bHeavy, bool bDirect);

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;

private:
	UPROPERTY(Transient) TObjectPtr<AGhostEnemyCharacter> Rival;
	UPROPERTY(Transient) TObjectPtr<UGhostGuardComponent> Guard;
	UPROPERTY(Transient) TObjectPtr<UGhostWeaponFXComponent> FX;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Sword;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Sheath;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY() TObjectPtr<UStaticMesh> SwordModel;
	UPROPERTY() TObjectPtr<UStaticMesh> Scabbard;
	UPROPERTY() TObjectPtr<UAnimSequence> Salute;
	UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> Finishes;
	UPROPERTY() TArray<TObjectPtr<USoundBase>> Cues;
	UPROPERTY() TObjectPtr<UMaterialInterface> Ink;
	UPROPERTY() TObjectPtr<UMaterialInterface> Glow;
	TWeakObjectPtr<UAnimMontage> SaluteTrack;
	float Opening = 0.f;
	bool bDrawn = false;
	bool bHidden = false;
	struct FEdge
	{
		FVector Root, Tip;
		float Age;
		uint32 Stroke;
	};
	struct FBurst
	{
		FVector Center, Direction;
		float Age, Scale;
		int32 Seed;
		bool bMagic;
	};
	TArray<FEdge> Trail;
	TArray<FBurst> Sparks;
	uint32 StrokeID = 0;
	int32 LastWindow = INDEX_NONE;
	bool bChimed = false;
	int32 AnnouncedCut = INDEX_NONE;
	void Grip(bool bDraw);
	void EndOpening();
	void Accent(int32 Index, FVector At, float Level, float Pitch);
	void Broken();
	void Resolved(const FGhostResolvedHit& Hit);
	void Scatter(FVector At, FVector Direction, float Size, bool bMagic = false);
	void SampleBlade(float Delta);
	void DrawArc();
	UFUNCTION() void Reset();
	UFUNCTION() void StartMove(FName ID);
};
