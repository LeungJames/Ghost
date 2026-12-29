#include "Feedback/GhostRivalVisualComponent.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostWeaponFXComponent.h"
#include "GhostRivalArmor.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

namespace GhostRivalArt
{
	enum ECue : int32 { Unsheathe, Clash, Ring, Rupture, Bass, Return };

	static UGhostCombatFeedbackComponent* Feedback(const UObject* Context)
	{
		const auto* Player = UGameplayStatics::GetPlayerPawn(Context,0);
		return Player ? Player->FindComponentByClass<UGhostCombatFeedbackComponent>() : nullptr;
	}
}

UGhostRivalVisualComponent::UGhostRivalVisualComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Blade(TEXT("/Game/Katana/Weapon/SM_KatanaSword"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sleeve(TEXT("/Game/Katana/Weapon/SM_KatanaSheath"));
	static ConstructorHelpers::FObjectFinder<UAnimSequence> Draw(TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_Start_Seq"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Dark(TEXT("/Game/Combat/FX/Materials/M_KatanaSlash"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Light(TEXT("/Game/Combat/FX/Materials/M_ImpactGlow"));
	SwordModel = Blade.Object;
	Scabbard = Sleeve.Object;
	Salute = Draw.Object;
	Ink = Dark.Object;
	Glow = Light.Object;
	for (const TCHAR* Path : {TEXT("/Game/Combat/Guards/M_GuardCarbon"), TEXT("/Game/Combat/Axe/M_AxeIron"),
		TEXT("/Game/Combat/Guards/M_GuardSteel"), TEXT("/Game/Combat/Moon/M_MoonPearl")})
		Finishes.Add(ConstructorHelpers::FObjectFinder<UMaterialInterface>(Path).Object);
	for (const TCHAR* Path : {TEXT("/Game/Combat/Audio/S_Draw"), TEXT("/Game/Combat/Audio/S_ClashMetal"),
		TEXT("/Game/Combat/Audio/S_ClashRing"), TEXT("/Game/Combat/Audio/S_ClashShatter"),
		TEXT("/Game/Combat/Audio/S_ClashThump"), TEXT("/Game/Combat/Audio/S_Sheathe")})
		Cues.Add(ConstructorHelpers::FObjectFinder<USoundBase>(Path).Object);
}

void UGhostRivalVisualComponent::BeginPlay()
{
	Super::BeginPlay();
	Rival = CastChecked<AGhostEnemyCharacter>(GetOwner());
	Guard = Rival->FindComponentByClass<UGhostGuardComponent>();
	FX = Rival->FindComponentByClass<UGhostWeaponFXComponent>();
	Rival->Combat->OnCombatReset.AddUniqueDynamic(this,&UGhostRivalVisualComponent::Reset);
	Rival->Combat->OnMoveStarted.AddUniqueDynamic(this,&UGhostRivalVisualComponent::StartMove);
	Rival->Combat->OnResolvedHit.AddUObject(this,&UGhostRivalVisualComponent::Resolved);
	if (Guard)
	{
		Guard->OnBroken.AddUObject(this,&UGhostRivalVisualComponent::Broken);
	}
	if (!FApp::CanEverRender() || GetNetMode()==NM_DedicatedServer) return;
	auto* Body = Rival->GetMesh();
	auto Model = [&](UStaticMesh* Mesh,USceneComponent* Parent,FName Socket)
	{
		auto* Part = NewObject<UStaticMeshComponent>(Rival,NAME_None,RF_Transient);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetStaticMesh(Mesh);
		Part->SetupAttachment(Parent,Socket);
		Part->RegisterComponent();
		return Part;
	};
	Sheath = Model(Scabbard,Body,TEXT("hand_l"));
	Sheath->SetMaterial(0,Finishes[GhostRivalArmor::Lacquer]);
	Sheath->SetRelativeLocationAndRotation(FVector(8.28,-3.60,.33),
		FQuat(.01999815,-.00273576,.99979627,-.00005467).GetNormalized());
	Sword = Model(SwordModel,Sheath,NAME_None);
	Sword->SetMaterial(0,Finishes[GhostRivalArmor::Iron]);
	Sword->SetRelativeLocation(FVector(-.79005,0.,-19.74124));
	GhostRivalArmor::Fit(*Body,*Sword,*Sheath,Finishes);
	Surface = NewObject<UProceduralMeshComponent>(Rival,NAME_None,RF_Transient);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetCastShadow(false);
	Surface->SetMaterial(0,Ink);
	Surface->SetMaterial(1,Glow);
	Surface->SetTranslucentSortPriority(2);
	Surface->RegisterComponent();
	if (auto* Anim = Body->GetAnimInstance(); Anim && Salute && IsDrawing())
		SaluteTrack = Anim->PlaySlotAnimationAsDynamicMontage(Salute,TEXT("DefaultSlot"),.14f,.16f,Salute->GetPlayLength()/1.8f);
}

void UGhostRivalVisualComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (IsValid(Guard))
	{
		Guard->OnBroken.RemoveAll(this);
	}
	if (IsValid(Rival) && IsValid(Rival->Combat))
	{
		Rival->Combat->OnCombatReset.RemoveDynamic(this,&UGhostRivalVisualComponent::Reset);
		Rival->Combat->OnMoveStarted.RemoveDynamic(this,&UGhostRivalVisualComponent::StartMove);
		Rival->Combat->OnResolvedHit.RemoveAll(this);
	}
	Super::EndPlay(Reason);
}

void UGhostRivalVisualComponent::Grip(bool bDraw)
{
	if (bDrawn==bDraw || !Sword || !Rival->Combat->MoveSet) return;
	bDrawn = bDraw;
	if (bDraw)
	{
		Sword->AttachToComponent(Rival->GetMesh(),FAttachmentTransformRules::SnapToTargetIncludingScale,TEXT("hand_r"));
		Sword->SetRelativeTransform(Rival->Combat->MoveSet->Grip);
	}
	else
	{
		Sword->AttachToComponent(Sheath,FAttachmentTransformRules::SnapToTargetIncludingScale);
		Sword->SetRelativeLocation(FVector(-.79005,0.,-19.74124));
	}
}

void UGhostRivalVisualComponent::Disarm(bool bHide)
{
	if (bHidden==bHide) return;
	bHidden = bHide;
	if (Sword) Sword->SetVisibility(!bHide,true);
}

void UGhostRivalVisualComponent::EndOpening()
{
	if (!IsDrawing()) return;
	Opening = 1.8f;
	if (SaluteTrack.IsValid())
		if (auto* Anim = Rival->GetMesh()->GetAnimInstance()) Anim->Montage_Stop(.08f,SaluteTrack.Get());
	SaluteTrack.Reset();
	Grip(true);
}

void UGhostRivalVisualComponent::Reset()
{
	EndOpening();
	Disarm(false);
	Grip(true);
	bChimed = false;
	LastWindow = INDEX_NONE;
	Trail.Reset();
	Sparks.Reset();
	if (Surface) Surface->ClearAllMeshSections();
}

void UGhostRivalVisualComponent::StartMove(FName ID)
{
	EndOpening();
	LastWindow = INDEX_NONE;
	bChimed = false;
	AnnouncedCut = INDEX_NONE;
	++StrokeID;
}

void UGhostRivalVisualComponent::Accent(int32 Index, FVector At, float Level, float Pitch)
{
	if (GhostFeedback::Audio() && FX && Cues.IsValidIndex(Index))
		FX->Play(Cues[Index],Level*(GhostFeedback::Full() ? 1.f : .65f),Pitch,&At);
}

void UGhostRivalVisualComponent::Blocked(FVector At, bool bHeavy, bool bDirect)
{
	const bool bLeft = (At-Rival->GetActorLocation()).Dot(Rival->GetActorRightVector()) < 0.;
	Scatter(At,Rival->GetActorRightVector()*(bLeft ? 1. : -1.), bHeavy ? 1.5f : .95f);
	Accent(GhostRivalArt::Clash,At,bHeavy ? .84f : .66f,bHeavy ? .78f : bLeft ? .97f : 1.06f);
	Accent(GhostRivalArt::Ring,At,.28f,bHeavy ? 1.03f : 1.31f);
	if (!bDirect)
		if (auto* Feedback = GhostRivalArt::Feedback(this)) Feedback->PulseFOV(-1.45f,.135f,.18f);
}

void UGhostRivalVisualComponent::Broken()
{
	const FVector At = Rival->GetActorLocation()+Rival->GetActorForwardVector()*36.+FVector::UpVector*38.;
	Scatter(At,Rival->GetActorForwardVector(),2.18f);
	Accent(GhostRivalArt::Rupture,At,.91f,.85f);
	Accent(GhostRivalArt::Bass,At,.74f,.76f);
	if (auto* Feedback = GhostRivalArt::Feedback(this)) Feedback->PulseFOV(-6.4f,.32f,.16f);
}

void UGhostRivalVisualComponent::ExecutionBeat(bool bFinal, bool bMagic, FVector At)
{
	if (!bFinal)
	{
		Scatter(At,Rival->GetActorRightVector(),1.06f,bMagic);
		Accent(bMagic ? GhostRivalArt::Ring : GhostRivalArt::Clash,At,.63f,1.f);
		return;
	}
	if (bMagic)
	{
		if (Sword)
		{
			const auto Blade = Sword->GetComponentTransform();
			for (int32 I=0; I<4; ++I)
				Scatter(Blade.TransformPosition(FVector(0,0,I*26.)),Blade.GetUnitAxis(EAxis::Z),.93f,true);
		}
		Disarm(true);
	}
	else Grip(false);
	Scatter(At,Rival->GetActorForwardVector(),1.63f,bMagic);
	Accent(GhostRivalArt::Rupture,At,.84f,bMagic ? 1.29f : .78f);
}

void UGhostRivalVisualComponent::Resolved(const FGhostResolvedHit& Hit)
{
	if (Hit.Contact.Victim.Get()==Rival.Get()) EndOpening();
	if (Hit.Contact.Attacker.Get()==Rival.Get() && Hit.bFirstInWindow)
		Scatter(Hit.Contact.ImpactPoint,Hit.Contact.SlashDirection,.83f);
}

void UGhostRivalVisualComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (!Rival || !Rival->Combat->MoveSet) return;
	if (IsDrawing())
	{
		const float Previous = Opening;
		Opening += Delta;
		if (Previous<.63f && Opening>=.63f)
		{
			Grip(true);
			const FVector At = Rival->GetMesh()->GetSocketLocation(TEXT("hand_l"));
			Accent(GhostRivalArt::Unsheathe,At,.64f,.78f);
			Scatter(At,Rival->GetActorRightVector(),.69f);
		}
	}
	else if (!Rival->Health->IsDead() && !UGhostExecutionComponent::Occupied(Rival))
	{
		const auto& Combat = *Rival->Combat;
		const auto* Move = Combat.MoveSet->Find(Combat.CurrentMove());
		const bool bReady = !Move || Move->DrawFrame < 0 || Combat.GetFrame()>=Move->DrawFrame;
		if (!bReady && !bChimed && Combat.GetFrame() >= Move->DrawFrame*.47f)
		{
			bChimed = true;
			const FVector At = Rival->GetMesh()->GetSocketLocation(TEXT("hand_l"));
			const bool bQuick = Move->ID==TEXT("Rival.Quick");
			Accent(GhostRivalArt::Return,At,.58f,bQuick ? 1.39f : .72f);
			if (!bQuick) Accent(GhostRivalArt::Ring,At,.22f,.84f);
		}
		Grip(bReady);
		if (Move && !Combat.IsFrozen())
		{
			for (int32 I=AnnouncedCut+1; I<Move->Hits.Num(); ++I)
			{
				const auto& Hit = Move->Hits[I];
				const bool bTail = Hit.IsDecisive() && Hit.Threat == EGhostThreatType::Normal;
				if (Combat.GetFrame() < Hit.Start-(bTail ? 13 : 4)) break;
				AnnouncedCut = I;
				if (Hit.Cut == EGhostCutRole::Normal) continue;
				const FVector P = Rival->GetMesh()->GetSocketLocation(TEXT("hand_r"));
				if (bTail) Accent(GhostRivalArt::Ring,P,.47f,Hit.Cut == EGhostCutRole::HeavyFinisher ? .81f : 1.19f);
				else if (Hit.IsSwordWave()) Accent(GhostRivalArt::Unsheathe,P,.52f,Hit.Cut == EGhostCutRole::Wave ? 1.14f : .75f);
				else if (I && Hit.IsFlurryCut()) Accent(GhostRivalArt::Unsheathe,P,.18f,I%2 ? 1.32f : 1.14f);
			}
		}
	}
	if (Surface)
	{
		SampleBlade(Delta);
		DrawArc();
	}
}
