#include "Combat/GhostWoundComponent.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostHealthComponent.h"
#include "GameFramework/Character.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "../Feedback/GhostSurfaceBatch.h"
#include "Misc/App.h"

UGhostWoundComponent::UGhostWoundComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

int32 UGhostWoundComponent::Stacks() const
{
	return Layers && GetWorld()->GetTimeSeconds() < Until ? Layers : 0;
}

float UGhostWoundComponent::Remaining() const
{
	return Layers ? FMath::Clamp(float(Until-GetWorld()->GetTimeSeconds())/FMath::Max(.001f,Lifetime),0.f,1.f) : 0.f;
}

void UGhostWoundComponent::Mark(AActor* Attacker, uint32 Serial, UGhostMoveSetDataAsset* Set)
{
	if (Last == Serial && Source == Attacker) return;
	Last = Serial;
	Source = Attacker;
	Layers = FMath::Min(3,Stacks()+1);
	Until = GetWorld()->GetTimeSeconds()+Lifetime;
	if (FApp::CanEverRender() && Set && !Surface)
	{
		Surface = NewObject<UProceduralMeshComponent>(GetOwner(),NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetTranslucentSortPriority(2);
		Surface->SetMaterial(0,Set->Style.Slash);
		Surface->SetMaterial(1,Set->Style.Glow);
		Surface->RegisterComponent();
	}
	SetComponentTickEnabled(true);
}

void UGhostWoundComponent::Clear()
{
	if (Layers && Surface) Surface->ClearAllMeshSections();
	Source.Reset();
	Last = Layers = 0;
	SetComponentTickEnabled(false);
}

void UGhostWoundComponent::TickComponent(float Delta, ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	const auto* HP = GetOwner()->FindComponentByClass<UGhostHealthComponent>();
	if (!Stacks() || !HP || HP->IsDead()) return Clear();
	if (!Surface) return;
	const auto* Actor = CastChecked<ACharacter>(GetOwner());
	const FTransform Chest = Actor->GetMesh()->GetSocketTransform(TEXT("spine_04"));
	const FVector Right = Actor->GetActorRightVector(), Up = Actor->GetActorUpVector();
	const FVector P = Chest.GetLocation() + Actor->GetActorForwardVector()*Actor->GetSimpleCollisionRadius()*.66;
	const float Scale = Actor->GetSimpleCollisionHalfHeight()/90.f;
	const float Fade = FMath::Min(1.f,float(Until-GetWorld()->GetTimeSeconds())*2.f);
	const float Pulse = (.66f+.22f*FMath::Sin(11.f*GetWorld()->GetTimeSeconds()))*Fade;
	const FLinearColor Crimson(1.f,.004f,.037f);
	GhostSlash::FBatch Ink, Glow;
	for (int32 I=0; I<Layers; ++I)
	{
		const FVector Axis = (Up + Right*(I==0 ? .83 : I==1 ? -.79 : -.12)).GetSafeNormal();
		const FVector Side = Axis.Cross(Actor->GetActorForwardVector());
		for (int32 J=0; J<=12; ++J)
		{
			const float F = J/12.f;
			const float W = FMath::Sin(F*UE_PI);
			const FVector At = P + (Axis*((F-.5)*48.)+Side*(1.8*FMath::Sin(J*2.4+I)))*Scale;
			const FVector R = Side*(Scale*W);
			Ink.Point(At-R*3.5,FLinearColor::Black,0);
			Ink.Point(At,FLinearColor::Black,Fade);
			Ink.Point(At+R*3.5,FLinearColor::Black,0);
			Glow.Point(At-R*2.,Crimson,0);
			Glow.Point(At,Crimson,Pulse);
			Glow.Point(At+R*2.,Crimson,0);
			if (J) { Ink.Bridge(3); Glow.Bridge(3); }
		}
	}
	Ink.Apply(Surface,0);
	Glow.Apply(Surface,1);
}
