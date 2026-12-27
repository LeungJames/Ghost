#include "Feedback/GhostWeaponFXComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/Data/GhostPerfectDodgeSettings.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraSystem.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundBase.h"

UGhostWeaponFXComponent::UGhostWeaponFXComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	Poses.SetNum(PerfectEchoSlot + 1);
	PoseMaterials.SetNum(PerfectEchoSlot + 1);
}

void UGhostWeaponFXComponent::BeginPlay()
{
	Super::BeginPlay();
	OwnerCharacter = CastChecked<ACharacter>(GetOwner());
	Combat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
}

void UGhostWeaponFXComponent::Play(USoundBase* Sound, float Volume, float Pitch)
{
	if (!Sound) return;
	UGameplayStatics::PlaySoundAtLocation(this, Sound, GetOwner()->GetActorLocation(), Volume, Pitch);
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
		UE_LOG(LogTemp, Display, TEXT("GHOST_SFX frame=%llu id=%s volume=%.3f pitch=%.3f"),
			GFrameCounter, *Sound->GetName(), Volume, Pitch);
#endif
}

void UGhostWeaponFXComponent::Draw(bool bDraw)
{
	if (Combat && Combat->CurrentSet())
		Play(bDraw ? Combat->CurrentSet()->Style.Draw : Combat->CurrentSet()->Style.Sheathe, bDraw ? .52f : .32f);
	Trail.Reset();
}

void UGhostWeaponFXComponent::AirChanged(bool bAir)
{
	if (Combat && Combat->CurrentSet()) Play(bAir ? Combat->CurrentSet()->Style.Jump : Combat->CurrentSet()->Style.Land, .75f);
}

void UGhostWeaponFXComponent::Start(const FGhostMoveDefinition& Move, float Travel, const FGhostPerfectDodgeSettings* Perfect)
{
	Swing = Move.Effects;
	bSwingSound = Perfect != nullptr;
	bArcSpawned = false;
	bEcho = !Perfect && (Swing.bEcho || Travel > Combat->CurrentSet()->Style.EchoThreshold);
	EchoCount = 0;
	EchoCooldown = 0;
	if (Perfect)
	{
		ResetPerfectDodge();
		Play(Swing.Sound, 1.f, Swing.Pitch * .72f);
		PerfectEchoAt = GetWorld()->GetTimeSeconds() + FMath::Max(0.f, Perfect->EchoDelay);
		PerfectEchoLifetime = Perfect->EchoLifetime;
	}
	if (bEcho) SpawnEcho();
}

void UGhostWeaponFXComponent::EndSwing()
{
	Trail.Reset();
	ArcAge = -1.f;
	bEcho = false;
}

void UGhostWeaponFXComponent::Sample(const FGhostMoveDefinition& Move, float From, float To, bool Drawn)
{
	if (!bSwingSound && Swing.Sound && To >= Swing.SoundFrame)
	{
		Play(Swing.Sound, .85f, Swing.Pitch);
		bSwingSound = true;
	}
	if (!Drawn || Swing.Start < 0 || To < Swing.Start || From > Swing.End) return;
	if (Move.Hits.Num() > 1)
	{
		bool bTracing = false;
		for (int32 Index = 0; Index < Move.Hits.Num(); ++Index)
		{
			const auto& Hit = Move.Hits[Index];
			if (Hit.Shape == EGhostHitShape::Fist) continue;
			const float Start = Hit.Start - 2.f;
			if (Index > 0 && Start > Swing.SoundFrame + 4 && From < Start && To >= Start)
				Play(Swing.Sound, .85f, Swing.Pitch);
			bTracing |= To >= Start && From <= Hit.End + 2.f;
		}
		if (!bTracing)
		{
			Trail.Reset();
			bArcSpawned = false;
			return;
		}
	}
	const auto& Set = *Combat->CurrentSet();
	// Sample the same arc as the trace, so wrist recoil cannot kink the trail on thaw.
	const FTransform Blade = Set.Grip * UGhostBoneImpactComponent::UnshakenHand(OwnerCharacter->GetMesh());
	const FVector Base = Blade.TransformPosition(Set.BladeBase);
	const FVector Tip = Blade.TransformPosition(Set.BladeTip);
	if (Trail.IsEmpty()) Trail.Add({Base,Tip,0});
	else if (!Trail.Last().Tip.Equals(Tip, .5))
	{
		const FEdge Prev = Trail.Last();
		const FVector Axis = Prev.Tip - Prev.Base;
		const FQuat Change = FQuat::FindBetweenVectors(Axis, Tip - Base);
		const int32 Steps = FMath::Clamp(FMath::CeilToInt(Change.GetAngle() / .22), 1, 16);
		for (int32 I = 1; I <= Steps; ++I)
		{
			const double T = double(I) / Steps;
			const FVector P = FMath::Lerp(Prev.Base, Base, T);
			const FVector D = FQuat::Slerp(FQuat::Identity, Change, T).RotateVector(Axis);
			Trail.Add({P, P + D, float(Prev.Age * (1-T))});
		}
	}
	if (!bArcSpawned && To >= Swing.Start + 1)
	{
		bArcSpawned = true;
		ArcAge = 0.f;
		Forward = OwnerCharacter->GetActorForwardVector();
		Side = OwnerCharacter->GetActorRightVector().RotateAngleAxis(Swing.ArcTilt, Forward);
		if (Swing.bReverse) Side *= -1;
		ArcOrigin = OwnerCharacter->GetActorLocation() + FVector(0,0,18);
	}
}

bool UGhostWeaponFXComponent::CapturePose(int32 Slot, const FLinearColor& Tint)
{
	const auto& Style = Combat->CurrentSet()->Style;
	if (!Style.Silhouette) return false;
	auto* Mesh = OwnerCharacter->GetMesh();
	if (!Poses[Slot])
	{
		auto* Pose = NewObject<UPoseableMeshComponent>(GetOwner());
		auto* Mat = UMaterialInstanceDynamic::Create(Style.Silhouette, Pose);
		Poses[Slot] = Pose;
		PoseMaterials[Slot] = Mat;
		Pose->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Pose->SetGenerateOverlapEvents(false);
		Pose->SetCanEverAffectNavigation(false);
		Pose->SetCastShadow(false);
		Pose->SetSkinnedAssetAndUpdate(Mesh->GetSkeletalMeshAsset());
		for (int32 Index = 0; Index < Pose->GetNumMaterials(); ++Index) Pose->SetMaterial(Index, Mat);
		Pose->RegisterComponent();
	}
	auto* Pose = Poses[Slot].Get();
	Pose->SetWorldTransform(Mesh->GetComponentTransform());
	Pose->CopyPoseFromSkeletalComponent(Mesh);
	Pose->SetVisibility(true);
	PoseMaterials[Slot]->SetVectorParameterValue(TEXT("Tint"), Tint);
	return true;
}

void UGhostWeaponFXComponent::SpawnEcho()
{
	if (EchoCount >= MaxSwingEchoes || !CapturePose(EchoCount, Combat->CurrentSet()->Style.Tint)) return;
	EchoAges[EchoCount++] = 0;
	EchoCooldown = .052f;
}

void UGhostWeaponFXComponent::UpdatePerfectEcho()
{
	if (PerfectEchoLifetime <= 0.f) return;
	const float Age = float(GetWorld()->GetTimeSeconds() - PerfectEchoAt);
	if (Age < -UE_KINDA_SMALL_NUMBER) return;
	if (Age >= PerfectEchoLifetime)
	{
		ResetPerfectDodge();
		return;
	}
	// This tick runs after the mesh update. Copy once and leave the pose fixed in world space.
	if (!Poses[PerfectEchoSlot] || !Poses[PerfectEchoSlot]->IsVisible())
	{
		if (!CapturePose(PerfectEchoSlot, FLinearColor(.36f, .92f, 1.f)))
		{
			ResetPerfectDodge();
			return;
		}
	}
	const float Fade = 1.f - FMath::SmoothStep(0.f, PerfectEchoLifetime, Age);
	PoseMaterials[PerfectEchoSlot]->SetScalarParameterValue(TEXT("Opacity"), .68f * Fade);
}

void UGhostWeaponFXComponent::ResetPerfectDodge()
{
	PerfectEchoLifetime = 0.f;
	if (IsValid(Poses[PerfectEchoSlot])) Poses[PerfectEchoSlot]->SetVisibility(false);
}

void UGhostWeaponFXComponent::Impact(const FGhostHitContext& Context, const UGhostImpactProfile* Profile)
{
	if (!Profile) return;
	Play(Profile->Sound, 1.f, Swing.Pitch);
	const FVector At = Context.ImpactPoint;
	const FVector Along = Context.SlashDirection;
	Contacts.Add({At,Along,Profile->Color,Profile->Size,Profile->RingRadius,0,Profile->bGroundWave});
	if (Profile->Sparks)
	{
		const FVector Spray = Profile->bGroundWave ? FVector::UpVector :
			(Along + FVector::UpVector * .5 + Context.ImpactNormal * .4).GetSafeNormal();
		auto* System = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this, Profile->Sparks,
			At, FRotationMatrix::MakeFromZ(Spray).Rotator(), FVector::OneVector, true, true, ENCPoolMethod::None);
		Systems.RemoveAll([](const auto& Entry){ return !Entry.IsValid(); });
		if (System) Systems.Add(System);
	}
	auto* Receiver = Context.Victim->FindComponentByClass<UGhostWeaponFXComponent>();
	const auto& Style = Combat->CurrentSet()->Style;
	if (Receiver && Style.Silhouette && Profile->FlashSeconds > 0)
	{
		auto* Mesh = Receiver->OwnerCharacter->GetMesh();
		if (!Receiver->Overlay) Receiver->Overlay = UMaterialInstanceDynamic::Create(Style.Silhouette, Receiver);
		if (Mesh->GetOverlayMaterial() != Receiver->Overlay) Receiver->OldOverlay = Mesh->GetOverlayMaterial();
		Receiver->Overlay->SetVectorParameterValue(TEXT("Tint"), FLinearColor(1,.93f,.76f));
		Receiver->Overlay->SetScalarParameterValue(TEXT("Opacity"), .82f);
		Receiver->FlashLeft = Receiver->FlashDuration = Profile->FlashSeconds;
		Mesh->SetOverlayMaterial(Receiver->Overlay);
	}
}

void UGhostWeaponFXComponent::RestoreOverlay()
{
	if (Overlay && IsValid(OwnerCharacter) && OwnerCharacter->GetMesh()->GetOverlayMaterial() == Overlay)
		OwnerCharacter->GetMesh()->SetOverlayMaterial(OldOverlay);
	OldOverlay = nullptr;
	FlashLeft = 0;
}

void UGhostWeaponFXComponent::Reset()
{
	EndSwing();
	ResetPerfectDodge();
	for (auto& Pose : Poses) if (IsValid(Pose)) Pose->SetVisibility(false);
	for (auto& System : Systems) if (System.IsValid()) System->DeactivateImmediate();
	Systems.Reset();
	Contacts.Reset();
	if (Surface) Surface->ClearAllMeshSections();
	bHasGeometry = false;
	RestoreOverlay();
}

void UGhostWeaponFXComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Reset();
	Super::EndPlay(Reason);
}

void UGhostWeaponFXComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (!Combat || !Combat->CurrentSet()) return;
	if (FlashLeft > 0)
	{
		FlashLeft -= Delta;
		if (FlashLeft <= 0) RestoreOverlay();
		else Overlay->SetScalarParameterValue(TEXT("Opacity"), .85f * FlashLeft / FlashDuration);
	}
	UpdatePerfectEcho();
	if (bEcho && EchoCount < MaxSwingEchoes && !Combat->IsFrozen() && (EchoCooldown -= Delta) <= 0)
		SpawnEcho();
	for (int32 I = 0; I < MaxSwingEchoes; ++I)
	{
		if (!Poses[I] || !Poses[I]->IsVisible()) continue;
		const float Fade = 1 - (EchoAges[I] += Delta) / .19f;
		if (Fade <= 0) Poses[I]->SetVisibility(false);
		else PoseMaterials[I]->SetScalarParameterValue(TEXT("Opacity"), .42f * Fade);
	}
	if (ArcAge >= 0 || Trail.Num() > 1 || !Contacts.IsEmpty() || bHasGeometry) DrawSurface();
	const float Time = Combat->IsFrozen() ? Delta * .22f : Delta;
	if (ArcAge >= 0 && (ArcAge += Time) > Swing.TrailSeconds) ArcAge = -1.f;
	for (auto& Edge : Trail) Edge.Age += Time;
	Trail.RemoveAll([this](const FEdge& Edge){ return Edge.Age > Swing.TrailSeconds; });
	for (auto& Contact : Contacts) Contact.Age += Delta;
	Contacts.RemoveAll([](const FContact& C){ return C.Age >= .29f; });
}
