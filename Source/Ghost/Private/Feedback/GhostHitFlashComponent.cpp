#include "Feedback/GhostHitFlashComponent.h"

#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "Materials/MaterialInstanceDynamic.h"

UGhostHitFlashComponent::UGhostHitFlashComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostHitFlashComponent::BeginPlay()
{
	Super::BeginPlay();
	if (auto* Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>())
		Combat->OnCombatReset.AddUniqueDynamic(this,&UGhostHitFlashComponent::Restore);
}

void UGhostHitFlashComponent::Flash(const FGhostResolvedHit& Hit, const UGhostImpactProfile& Profile, UMaterialInterface* Silhouette)
{
	auto* Fighter = Cast<ACharacter>(GetOwner());
	auto* Material = Profile.FlashMaterial ? Profile.FlashMaterial.Get() : Silhouette;
	if (!Fighter || !Material || Profile.FlashSeconds <= 0.f || Fighter->GetNetMode() == NM_DedicatedServer) return;
	if (Base != Material)
	{
		Restore();
		Base = Material;
		Overlay = UMaterialInstanceDynamic::Create(Base,this);
	}
	if (!Overlay) return;
	const auto& Cue = Hit.Cue;
	Duration = Cue.FlashSeconds;
	if (Duration <= 0.f) return;
	const bool bSmall = Cue.bRapid || Cue.Weapon == EGhostWeaponFeel::Gun;
	Peak = Profile.FlashOpacity * (bSmall ? .16f : Hit.bArmored ? .40f : Cue.bHeavy ? .73f : .46f);
	if (!GhostFeedback::ScreenFX()) Peak *= .58f;
	Tint = Hit.bBrokePoise ? FLinearColor(1,.53f,.065f) : Cue.Tint;
	Started = GetWorld()->GetAudioTimeSeconds();
	Paint(0.f);
	auto Cover = [this](UMeshComponent* Mesh)
	{
		if (!Mesh || Mesh->GetOverlayMaterial() == Overlay) return;
		Saved.Add(Mesh,Mesh->GetOverlayMaterial());
		Mesh->SetOverlayMaterial(Overlay);
	};
	Cover(Fighter->GetMesh());
	if (Fighter->FindComponentByClass<UGhostPoiseComponent>())
	{
		TInlineComponentArray<UStaticMeshComponent*> Parts(Fighter);
		for (auto* Part : Parts)
		{
			const FName Bone = Part->GetAttachSocketName();
			if (Bone == TEXT("head") || Bone == TEXT("clavicle_l") || Bone == TEXT("clavicle_r")) Cover(Part);
		}
	}
	SetComponentTickEnabled(true);
}

void UGhostHitFlashComponent::Paint(float Age)
{
	const float T = Age / Duration;
	const float Amount = FMath::SmoothStep(.06f,.6f,T);
	Overlay->SetVectorParameterValue(TEXT("Tint"), FLinearColor::White*(1.f-Amount) + Tint*Amount);
	Overlay->SetScalarParameterValue(TEXT("Opacity"), Peak*(1.f-FMath::SmoothStep(.04f,1.f,T)));
}

void UGhostHitFlashComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	const float Age = float(GetWorld()->GetAudioTimeSeconds()-Started);
	if (Age >= Duration) Restore();
	else Paint(Age);
}

void UGhostHitFlashComponent::Restore()
{
	for (auto& Pair : Saved)
		if (IsValid(Pair.Key) && Pair.Key->GetOverlayMaterial() == Overlay) Pair.Key->SetOverlayMaterial(Pair.Value);
	Saved.Reset();
	SetComponentTickEnabled(false);
}

void UGhostHitFlashComponent::EndPlay(EEndPlayReason::Type Reason)
{
	Restore();
	Super::EndPlay(Reason);
}
