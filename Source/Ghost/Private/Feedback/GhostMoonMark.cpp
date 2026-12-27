#include "Combat/GhostGravityMarkComponent.h"

#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GhostSurfaceBatch.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

void UGhostGravityMarkComponent::DrawMark()
{
	if (!FApp::CanEverRender() || GetNetMode() == NM_DedicatedServer) return;
	const float Time = GetWorld()->GetTimeSeconds();
	if (Time >= Expires)
	{
		if (Ring) Ring->SetVisibility(false);
		return;
	}
	if (!Ring)
	{
		auto* Glow = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_ImpactGlow.M_ImpactGlow"));
		if (!Glow) return;
		Ring = NewObject<UProceduralMeshComponent>(GetOwner(),NAME_None,RF_Transient);
		Ring->SetCastShadow(false);
		Ring->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Ring->SetGenerateOverlapEvents(false);
		Ring->SetCanEverAffectNavigation(false);
		Ring->SetMaterial(0,Glow);
		Ring->RegisterComponent();
	}
	Ring->SetVisibility(true);
	const auto* Body = CastChecked<ACharacter>(GetOwner());
	const float Size = Body->GetSimpleCollisionRadius() + 27.f;
	const FVector Center = Body->GetActorLocation();
	const float Alpha = FMath::SmoothStep(0.f,.35f,float(Expires - Time));
	const FLinearColor Violet(.42f,.042f,1.f), Pearl(.89f,.72f,1.f);
	GhostSlash::FBatch Batch;
	for (int32 J=0; J<3; ++J)
	{
		const float Base = J * UE_TWO_PI/3.f + Time*2.2f;
		for (int32 I=0; I<=18; ++I)
		{
			const float Phi = Base + I*.092f;
			const FVector D(FMath::Cos(Phi),FMath::Sin(Phi),.28f*FMath::Cos(Phi+Time*2.f));
			const FVector P = Center + D*Size;
			const float W = (1.f-I/19.f)*Alpha;
			Batch.Point(P-FVector::UpVector*6.f,Violet,0.f);
			Batch.Point(P,Violet,W);
			Batch.Point(P+FVector::UpVector*2.4f,Pearl,W);
			Batch.Point(P+FVector::UpVector*5.f,Violet,0.f);
			if (I) Batch.Bridge(4);
			else if (GhostFeedback::ParticleScale() > 0.f)
			{
				const FVector Right = D.Cross(FVector::UpVector);
				Batch.Star(P,Right*6.,FVector::UpVector*10.,Pearl,Alpha);
				Batch.Halo(P,Right*11.,FVector::UpVector*14.,Violet,Alpha*.78f);
			}
		}
	}
	Batch.Apply(Ring,0);
}
