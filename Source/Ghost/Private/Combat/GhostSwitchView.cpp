#include "Combat/GhostPartyComponent.h"

#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostPartyProfile.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace GhostSwitchView
{
	template<class T>
	static T* Visual(AActor& Owner, USceneComponent* Parent = nullptr)
	{
		auto* Part = NewObject<T>(&Owner);
		if (Parent) Part->SetupAttachment(Parent);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCanEverAffectNavigation(false);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCastShadow(false);
		Part->RegisterComponent();
		return Part;
	}

	static float Clearance(const ACharacter& Hero, FVector From, FVector To, float Radius)
	{
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostSwitchCamera), false, &Hero);
		FHitResult Hit;
		return Hero.GetWorld()->SweepSingleByChannel(Hit, From, To, FQuat::Identity, ECC_Camera,
			FCollisionShape::MakeSphere(Radius), Query) ? FMath::Max(0.f, Hit.Time - .04f) : 1.f;
	}
}

void FGhostSwitchPose::Capture(AGhostCharacter& Hero)
{
	using namespace GhostSwitchView;
	auto* Mesh = Hero.GetMesh();
	if (!Body)
	{
		Body = Visual<UPoseableMeshComponent>(Hero);
		Body->SetSkinnedAssetAndUpdate(Mesh->GetSkeletalMeshAsset());
	}
	for (int32 I = 0; I < Mesh->GetNumMaterials(); ++I) Body->SetMaterial(I, Mesh->GetMaterial(I));
	Sources.Reset();
	TInlineComponentArray<UStaticMeshComponent*> Attached(&Hero);
	for (auto* Weapon : Attached)
	{
		// Include a sword attached to the sheath as well as weapons on either hand.
		if (!Weapon->GetStaticMesh() || !Weapon->IsVisible() || !Weapon->IsAttachedTo(Mesh)) continue;
		const int32 I = Sources.Add(Weapon);
		if (!Parts.IsValidIndex(I)) Parts.Add(Visual<UStaticMeshComponent>(Hero, Body));
		auto* Copy = Parts[I].Get();
		Copy->SetStaticMesh(Weapon->GetStaticMesh());
		Copy->EmptyOverrideMaterials();
		for (int32 Slot = 0; Slot < Weapon->GetNumMaterials(); ++Slot) Copy->SetMaterial(Slot, Weapon->GetMaterial(Slot));
		Copy->SetVisibility(true);
	}
	for (int32 I = Sources.Num(); I < Parts.Num(); ++I) Parts[I]->SetVisibility(false);
	Body->SetVisibility(true);
	Follow(Hero);
}

void FGhostSwitchPose::Follow(AGhostCharacter& Hero)
{
	Body->SetWorldTransform(Hero.GetMesh()->GetComponentTransform());
	Body->CopyPoseFromSkeletalComponent(Hero.GetMesh());
	for (int32 I = 0; I < Sources.Num(); ++I)
		if (auto* Source = Sources[I].Get()) Parts[I]->SetWorldTransform(Source->GetComponentTransform());
}

void FGhostSwitchPose::Paint(UMaterialInterface* Material)
{
	for (int32 I = 0; I < Body->GetNumMaterials(); ++I) Body->SetMaterial(I, Material);
	for (auto& Part : Parts)
		for (int32 I = 0; I < Part->GetNumMaterials(); ++I) Part->SetMaterial(I, Material);
}

void FGhostSwitchPose::Hide()
{
	if (IsValid(Body)) Body->SetVisibility(false, true);
	Sources.Reset();
}

void UGhostPartyComponent::ChooseSide()
{
	using namespace GhostSwitchView;
	const FVector Origin = Hero->GetActorLocation();
	Facing = Hero->GetActorForwardVector().GetSafeNormal2D();
	const FVector Right = Hero->GetActorRightVector();
	const auto* PC = Cast<APlayerController>(Hero->GetController());
	const FVector View = PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : Origin - Facing * 400.;
	const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostSwitchLOS), false, Hero);
	float Best = -1.f;
	for (float Sign : {1.f, -1.f})
	{
		auto Candidate = [&](float Lateral, float Back)
		{
			FVector Offset = (Right * Lateral - Facing * Back) * Profile->SideDistance;
			Offset *= Clearance(*Hero, Origin, Origin + Offset, 34.f);
			if (GetWorld()->LineTraceTestByChannel(View, Origin + Offset, ECC_Visibility, Query))
				Offset = FVector::ZeroVector;
			return Offset;
		};
		const FVector In = Candidate(Sign, .67f);
		const FVector Out = Candidate(-Sign, .86f);
		const double Width = FVector::CrossProduct(In - Out, (Origin - View).GetSafeNormal()).Size();
		const float Score = float(In.Size() + Out.Size() * .6 + Width);
		if (Score <= Best) continue;
		Best = Score;
		Side = Sign;
		Entrance = In;
		Exit = Out;
	}
}

void UGhostPartyComponent::BeginTransition()
{
	EntrySeconds = PredictArrival();
	Departed = Outgoing.Body->GetComponentTransform();
	if (!Echo && Profile->Echo) Echo = UMaterialInstanceDynamic::Create(Profile->Echo, this);
	if (Echo) Echo->SetVectorParameterValue(TEXT("Tint"), bMage ?
		FLinearColor(.09f, .51f, 1.f) : FLinearColor(.62f, .19f, 1.f));
	Incoming.Capture(*Hero);
	Incoming.Body->SetWorldLocation(Departed.GetLocation() + Entrance);
	Incoming.Body->SetHiddenInGame(true, true);
	bArriving = true;
	Hero->GetMesh()->SetHiddenInGame(true, true);
	Burst(Profile->SwitchFX, Profile->SwitchSound, Hero->GetActorLocation());
	SetComponentTickEnabled(true);
}

void UGhostPartyComponent::EndArrival()
{
	if (!bArriving) return;
	bArriving = false;
	Incoming.Hide();
	if (IsValid(Hero) && Hero->GetMesh()) Hero->GetMesh()->SetHiddenInGame(false, true);
}

void UGhostPartyComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	const float Age = float(GetWorld()->GetAudioTimeSeconds() - SwitchedAt);
	if (Age >= .45f || Age < 0.f)
	{
		EndArrival();
		Outgoing.Hide();
		SetComponentTickEnabled(false);
		return;
	}
	const float Lead = EntrySeconds < .18f ? 0.f : .07f;
	if (bArriving && Age >= EntrySeconds) EndArrival();
	if (bArriving)
	{
		if (Age >= Lead) Incoming.Body->SetHiddenInGame(false, true);
		Incoming.Follow(*Hero);
		const float T = FMath::SmoothStep(Lead, EntrySeconds, Age);
		const FVector Origin = Hero->GetActorLocation();
		const FVector Offset = Entrance * (1.f - T);
		Incoming.Body->AddWorldOffset(Offset * GhostSwitchView::Clearance(*Hero, Origin, Origin + Offset, 32.f));
	}
	const float Leave = .46f * FMath::SmoothStep(Lead, EntrySeconds, Age) + .54f * FMath::SmoothStep(EntrySeconds, .31f, Age);
	const FVector Out = Departed.GetLocation() + Hero->GetActorLocation() - Hero->GetMesh()->GetComponentLocation();
	const float Space = GhostSwitchView::Clearance(*Hero, Out, Out + Exit * Leave, 32.f);
	Outgoing.Body->SetWorldLocation(Departed.GetLocation() + Exit * (Leave * Space));
	if (Age >= .30f && Echo)
	{
		if (!bFading)
		{
			Outgoing.Paint(Echo);
			bFading = true;
		}
		Echo->SetScalarParameterValue(TEXT("Opacity"), .51f * (1.f - FMath::SmoothStep(.30f, .45f, Age)));
	}
}

void UGhostPartyComponent::ModifyCamera(FMinimalViewInfo& View) const
{
	using namespace GhostSwitchView;
	if (!Hero || !IsSwitching()) return;
	const float Scale = GhostFeedback::CameraScale();
	if (Scale <= 0.f) return;
	const float Age = float(GetWorld()->GetAudioTimeSeconds() - SwitchedAt);
	const float Rear = FMath::SmoothStep(0.f, .08f, Age);
	const float Cross = FMath::SmoothStep(.08f, .20f, Age);
	const float Settle = 1.f - FMath::SmoothStep(.25f, .45f, Age);
	const float Weight = FMath::Min(1.f, Scale * Rear * Settle);
	const FVector Origin = Hero->GetActorLocation() + FVector(0, 0, 18);
	const FVector Right = FVector::CrossProduct(FVector::UpVector, Facing);
	const FVector Eye = View.Location;
	const double Distance = FMath::Max(270., FVector::Dist2D(Eye, Origin));
	const FVector Back = (Eye - Origin).GetSafeNormal2D();
	const float Behind = FMath::Clamp(float(Back.Dot(-Facing)), 0.f, 1.f) * .52f;
	const FVector Orbit = (FMath::Lerp(Back, -Facing, Behind) - Right * Side * Cross * .21).GetSafeNormal2D();
	FVector Desired = Origin + Orbit * (Distance + 63.);
	Desired.Z = Eye.Z + 14. - 21. * Cross;
	FVector Delta = (Desired - Eye).GetClampedToMaxSize(210.) * Weight;
	Delta *= Clearance(*Hero, Eye, Eye + Delta, 10.f);
	if (Clearance(*Hero, Origin, Eye + Delta, 5.f) < 1.f) Delta = FVector::ZeroVector;
	// Preserve the original screen-space position of the pivot. Never write controller yaw.
	View.Location += Delta;
	View.Rotation += ((Origin - View.Location).Rotation() - (Origin - Eye).Rotation()).GetNormalized();
	View.Rotation.Roll += Side * Weight * (1.3f - 2.45f * Cross);
	View.FOV = FMath::Clamp(View.FOV + (7.5f - Cross * 2.f) * Weight, 1.f, 179.f);
}
