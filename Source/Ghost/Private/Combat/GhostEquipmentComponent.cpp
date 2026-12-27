#include "Combat/GhostEquipmentComponent.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Combat/GhostBriarComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/PackageName.h"
#include "Engine/World.h"

UGhostEquipmentComponent::UGhostEquipmentComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostEquipmentComponent::Initialize(UGhostMoveSetDataAsset* InPrimary)
{
	static const FString DefaultPath(TEXT("/Game/Combat/Data/DA_PlayerLoadout"));
	if (!Loadout && FPackageName::DoesPackageExist(DefaultPath))
		Loadout = LoadObject<UGhostLoadoutDataAsset>(nullptr, *(DefaultPath + TEXT(".DA_PlayerLoadout")));
	Primary = InPrimary;
	Slots.Reset();
	Standby = nullptr;
	Choices.Reset();
	SetFighter(nullptr, nullptr);
}

UGhostMoveSetDataAsset* UGhostEquipmentComponent::Selected() const
{
	return Slots.IsValidIndex(SelectedIndex) ? Slots[SelectedIndex].Get() : nullptr;
}

UGhostMoveSetDataAsset* UGhostEquipmentComponent::Ranged() const
{
	// A caster can fire directly from either grip without presenting another weapon.
	auto* Set = Selected();
	if (Set && !Set->GroundFire.IsNone()) return Set;
	return CurrentLoadout ? CurrentLoadout->Ranged.Get() : nullptr;
}

void UGhostEquipmentComponent::SetFighter(UGhostMoveSetDataAsset* Alternate, UGhostLoadoutDataAsset* InLoadout)
{
	bQueuedChange = false;
	WheelStart = -1.;
	StopMorph();
	auto* Base = Alternate ? Alternate : Primary.Get();
	if (!Slots.IsEmpty() && Slots[0] != Base) Standby = Slots[0];
	CurrentLoadout = Alternate ? InLoadout : Loadout.Get();
	Slots.Reset();
	Slots.Add(Base);
	if (CurrentLoadout)
		for (const auto& Set : CurrentLoadout->AdditionalMelee)
			if (Set) Slots.AddUnique(Set);
	SelectedIndex = Choices.FindRef(Base);
	if (!Slots.IsValidIndex(SelectedIndex)) SelectedIndex = 0;
	Present(Selected());
}

const UGhostMoveSetDataAsset* UGhostEquipmentComponent::Neighbor(int32 Direction) const
{
	return Slots.IsEmpty() ? nullptr : Slots[(SelectedIndex + FMath::Sign(Direction) + Slots.Num()) % Slots.Num()].Get();
}

float UGhostEquipmentComponent::WheelAlpha() const
{
	return 1.f - FMath::SmoothStep(.47f, .7f, float(GetWorld()->GetRealTimeSeconds() - WheelStart));
}

void UGhostEquipmentComponent::Cycle(int32 Direction)
{
	if (Slots.Num() < 2 || !Direction) return;
	WheelStart = GetWorld()->GetRealTimeSeconds();
	SelectedIndex = (SelectedIndex + FMath::Sign(Direction) + Slots.Num()) % Slots.Num();
	Choices.Add(Slots[0], SelectedIndex);
	bQueuedChange = Selected() != Displayed;
}

int32 UGhostEquipmentComponent::ReserveSlotIndex() const
{
	return Standby ? Choices.FindRef(Standby) : 0;
}

void UGhostEquipmentComponent::RestoreSelection(int32 ActiveSlot, int32 ReserveSlot)
{
	bQueuedChange = false;
	WheelStart = -1.;
	StopMorph();
	Choices.Reset();
	SelectedIndex = Slots.IsValidIndex(ActiveSlot) ? ActiveSlot : 0;
	if (SelectedIndex) Choices.Add(Slots[0],SelectedIndex);
	// SetFighter validates the reserve index against that fighter's loadout on entry.
	if (Standby && ReserveSlot > 0) Choices.Add(Standby,ReserveSlot);
	Present(Selected());
}

void UGhostEquipmentComponent::ResetSelection()
{
	RestoreSelection(0,0);
}

void UGhostEquipmentComponent::Present(UGhostMoveSetDataAsset* Set)
{
	if (!Set || Set == Displayed) return;
	auto* Hero = CastChecked<AGhostCharacter>(GetOwner());
	const auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
	// Temporary grips during ranged attacks, character handoffs and executions
	// are never a weapon change. Consume only the queued choice at first display.
	const bool bReveal = bQueuedChange && Set == Selected() && Displayed && Hero->IsLocallyControlled()
		&& !UGhostExecutionComponent::Occupied(Hero) && (!Party || !Party->IsHandingOff());
	if (Set == Selected()) bQueuedChange = false;
	if (bReveal) SaveOldGrip();
	else StopMorph();
	Hero->SetKatanaVisible(Set == Primary);
	Displayed = Set;
	if (auto* Briar = Hero->FindComponentByClass<UGhostBriarComponent>()) Briar->Equip(Set->bBriar);
	if (auto* Orbit = Hero->FindComponentByClass<UGhostOrbitBladeComponent>()) Orbit->Equip(Set->OrbitProfile);
	for (int32 Index = 0; Index < Set->Parts.Num(); ++Index)
	{
		const auto& Part = Set->Parts[Index];
		if (!Parts.IsValidIndex(Index))
		{
			auto* PartMesh = NewObject<UStaticMeshComponent>(Hero);
			PartMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			PartMesh->SetGenerateOverlapEvents(false);
			PartMesh->SetCanEverAffectNavigation(false);
			PartMesh->RegisterComponent();
			Parts.Add(PartMesh);
		}
		auto* Visual = Parts[Index].Get();
		Visual->SetStaticMesh(Part.Mesh);
		Visual->AttachToComponent(Hero->GetMesh(), FAttachmentTransformRules::SnapToTargetIncludingScale, Part.Bone);
		Visual->SetRelativeTransform(Part.Offset);
		Visual->SetVisibility(true);
	}
	for (int32 Index = Set->Parts.Num(); Index < Parts.Num(); ++Index)
		Parts[Index]->SetVisibility(false);
	if (bReveal && !Set->bBriar) Reveal();
	else if (Set->bBriar) StopMorph();
}
