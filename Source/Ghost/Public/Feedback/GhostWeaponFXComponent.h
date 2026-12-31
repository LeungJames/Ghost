#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Feedback/GhostWindEcho.h"
#include "GhostWeaponFXComponent.generated.h"

class UProceduralMeshComponent;
class UPoseableMeshComponent;
class UGhostCombatComponent;
class UGhostCombatAudioProfile;
struct FGhostFoleyMixer;
struct FGhostImpactFX;
class ACharacter;
struct FGhostPerfectDodgeSettings;
struct FGhostResolvedHit;
struct FGhostGuardResult;
namespace GhostWeaponVisuals { struct FState; }

/** Samples the attacker's evaluated pose and keeps short world-space effects alive through hit stop. */
UCLASS(ClassGroup=Combat)
class GHOST_API UGhostWeaponFXComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UGhostWeaponFXComponent();
	void Start(const FGhostMoveDefinition& Move, float Travel, const FGhostPerfectDodgeSettings* Perfect = nullptr, bool bApproach = false);
	void SampleApproach(float Progress, FVector Heading);
	void Sample(const FGhostMoveDefinition& Move, float From, float To, bool Drawn);
	void EndSwing();
	void ResetPerfectDodge();
	void Reset();
	void Impact(const FGhostResolvedHit& Hit, const UGhostImpactProfile* Profile);
	void BloodSpray(const FGhostResolvedHit& Hit, FVector Origin);
	void GuardFoley(const FGhostGuardResult& Result, float Gain);
	// Spatial events shared by combat and the authored execution timeline.
	void IceFan(FVector Origin, FVector Direction, bool bHeavy = true);
	void FractureIceAlong(FVector From, FVector To);
	void Storm(FVector Origin, bool bFull = true);
	void GravityField(FVector Origin, float Radius, bool bAssist = false);
	void ClearElements();
	void Play(USoundBase* Sound, float Volume = 1.f, float Pitch = 1.f, const FVector* At = nullptr);
	UPROPERTY(Transient) TMap<FName, TObjectPtr<USoundBase>> ElementSounds;
	void Gunshot(const FGhostHitWindow& Shot, FVector Start, FVector End, const FHitResult* Scenery, bool bVolley);
	void Draw(bool bDraw);
	void AirChanged(bool bAir);
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
	TSharedPtr<FGhostImpactFX> ImpactFX;
	UPROPERTY(Transient) TObjectPtr<class UNiagaraSystem> ShockFX;
	UPROPERTY(Transient) TObjectPtr<class UNiagaraSystem> RibbonFX;
	UPROPERTY(Transient) TObjectPtr<class UNiagaraSystem> SprayFX;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> PrintMaterial;
	void PrepareImpactFX();
	void ResetImpactFX();
	void UpdateImpactFX();
	void EndRibbon();
	void BladeSample(FVector Base, FVector Tip, uint32 Stroke, FLinearColor Color, float Energy);
	void GroundShock(FVector Center, FVector Direction, float Radius, FLinearColor Color, float Energy);
	UPROPERTY(EditDefaultsOnly, Category=Audio) TObjectPtr<UGhostCombatAudioProfile> AudioProfile;
	TSharedPtr<FGhostFoleyMixer> Foley;
	void PrepareFoley();
	void ResetFoley();
	void UpdateFoley();
	void SwingFoley(const FGhostMoveDefinition& Move);
	void HitFoley(const FGhostResolvedHit& Hit);
	UFUNCTION() void ClashFoley(const FGhostHitContext& Contact);
	float OriginalImpactGain() const;
	UPROPERTY(Transient) TObjectPtr<ACharacter> OwnerCharacter;
	UPROPERTY(Transient) TObjectPtr<UGhostCombatComponent> Combat;
	UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> Surface;
	UPROPERTY(Transient) TObjectPtr<class UPointLightComponent> ElementLight;
	UPROPERTY(Transient) TArray<TObjectPtr<UPoseableMeshComponent>> Poses;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> PoseMaterials;
	TSharedPtr<GhostWeaponVisuals::FState> Visuals;
	UPROPERTY(Transient) FGhostSwingFX Swing;
	TArray<TWeakObjectPtr<class UNiagaraComponent>> Systems;
	UPROPERTY(Transient) FGhostWindEcho ApproachEcho;
	bool bApproachEcho = false;
	FLinearColor EchoTint = FLinearColor::White;
	// Keep the longer perfect-dodge pose separate so later attacks can reuse all three swing poses.
	static constexpr int32 MaxSwingEchoes = 3;
	static constexpr int32 PerfectEchoSlot = MaxSwingEchoes;
	float EchoAges[MaxSwingEchoes] = {}, EchoCooldown = 0.f;
	double PerfectEchoAt = 0.;
	float PerfectEchoLifetime = 0.f;
	int32 EchoCount = 0;
	int32 LastThreatWindow = INDEX_NONE;
	bool bSwingSound = false, bEcho = false, bHasGeometry = false;
	TArray<TWeakObjectPtr<class UAudioComponent>> Voices;
	double LastSound = -1.;
	void PlayImpact(const FGhostResolvedHit& Hit, const UGhostImpactProfile* Profile);
	bool CapturePose(int32 Slot, const FLinearColor& Tint);
	void SpawnEcho();
	void UpdatePerfectEcho();
	void DrawSurface();
	void UpdateElements();
	void Burn(FVector Origin, FVector Direction, bool bTornado);
	void SampleMotion(float Delta);
};
