#include "Combat/GhostEquipmentComponent.h"
#include "Characters/GhostCharacter.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/PackageName.h"

void UGhostEquipmentComponent::Initialize(UGhostMoveSetDataAsset* Primary)
{
	static const FString DefaultPath(TEXT("/Game/Combat/Data/DA_PlayerLoadout"));
	if (!Loadout && FPackageName::DoesPackageExist(DefaultPath))
		Loadout = LoadObject<UGhostLoadoutDataAsset>(nullptr, *(DefaultPath + TEXT(".DA_PlayerLoadout")));
	Slots.Reset();
	Slots.Add(Primary);
	if (Loadout)
		for (const auto& Set : Loadout->AdditionalMelee)
			if (Set) Slots.AddUnique(Set);
	ResetSelection();
}

UGhostMoveSetDataAsset* UGhostEquipmentComponent::Selected() const
{
	if (Mage) return Mage;
	return Slots.IsValidIndex(SelectedIndex) ? Slots[SelectedIndex].Get() : nullptr;
}

UGhostMoveSetDataAsset* UGhostEquipmentComponent::Ranged() const
{
	if (Mage) return Mage;
	return Loadout ? Loadout->Ranged.Get() : nullptr;
}

void UGhostEquipmentComponent::SetFighter(UGhostMoveSetDataAsset* InMage)
{
	Mage = InMage;
	Present(Selected());
}

void UGhostEquipmentComponent::Cycle()
{
	if (!Mage && !Slots.IsEmpty()) SelectedIndex = (SelectedIndex + 1) % Slots.Num();
}

void UGhostEquipmentComponent::ResetSelection()
{
	SelectedIndex = 0;
	Present(Selected());
}

void UGhostEquipmentComponent::Present(UGhostMoveSetDataAsset* Set)
{
	if (!Set || Set == Displayed) return;
	auto* Hero = CastChecked<AGhostCharacter>(GetOwner());
	Hero->SetKatanaVisible(Set == Slots[0]);
	Displayed = Set;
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
}
