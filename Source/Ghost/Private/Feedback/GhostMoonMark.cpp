#include "Combat/GhostGravityMarkComponent.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "GhostSurfaceBatch.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

void UGhostGravityMarkComponent::BeginPlay()
{
	Super::BeginPlay();
	if (FApp::CanEverRender() && GetNetMode() != NM_DedicatedServer)
		Glow = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_ImpactGlow.M_ImpactGlow"));
}

void UGhostGravityMarkComponent::HideMark()
{
	if (!Glyph || !Glyph->IsVisible()) return;
	Glyph->SetVisibility(false);
	Glyph->ClearAllMeshSections();
}

void UGhostGravityMarkComponent::DrawMark()
{
	if (!Glow) return;
	const double Time = GetWorld()->GetTimeSeconds();
	if (Time >= Expires || !GhostFeedback::Attached())
	{
		HideMark();
		return;
	}
	if (!Glyph)
	{
		Glyph = NewObject<UProceduralMeshComponent>(GetOwner(),NAME_None,RF_Transient);
		Glyph->SetCastShadow(false);
		Glyph->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Glyph->SetGenerateOverlapEvents(false);
		Glyph->SetCanEverAffectNavigation(false);
		Glyph->SetMaterial(0,Glow);
		Glyph->RegisterComponent();
	}
	Glyph->SetVisibility(true);
	const auto* Body = CastChecked<ACharacter>(GetOwner());
	const auto* Mesh = Body->GetMesh();
	static const FName Spine(TEXT("spine_03"));
	const FVector Center = Mesh && Mesh->DoesSocketExist(Spine) ? Mesh->GetSocketLocation(Spine) : Body->GetActorLocation();
	const float Radius = Body->GetSimpleCollisionRadius()+12.f;
	// Retract the splinters towards the body as the real, game-time mark expires.
	// The final flicker is a cue only. It never consumes or extends the mark.
	const float Left = float(Expires-Time);
	const float Reach = FMath::SmoothStep(0.f,.43f,Left);
	const float Flicker = Left < .51f ? .67f+.33f*FMath::Cos(Left*31.f) : 1.f;
	const FLinearColor Violet(.34f,.035f,1.f), Pearl(.86f,.69f,1.f);
	const bool bDust = GhostFeedback::ParticleScale() > .25f;
	GhostSlash::FBatch Batch;
	Batch.V.Reserve(410);
	Batch.C.Reserve(410);
	Batch.Indices.Reserve(1440);
	for (int32 J=0; J<5; ++J)
	{
		const float Sign = J%2 ? -1.f : 1.f;
		const float Phase = J*2.39996f + Time*1.93f;
		const float Height = FMath::Sin(Time*2.4f+J*7.f)*.28f;
		for (int32 I=0; I<=12; ++I)
		{
			const float T = float(I)/12.f;
			const float Angle = Phase+(.29f+.06f*J)*T;
			const FVector D(FMath::Cos(Angle),FMath::Sin(Angle),0.);
			const FVector Side = FVector::UpVector.Cross(D);
			const FVector P = Center + D*(Radius*(.61f+Reach*(.36f+T*T*.25f)))
				+ FVector::UpVector*((Height+Sign*Reach*(.87f*T-.4f))*Radius);
			const float W = FMath::Sin(T*UE_PI)*Reach;
			const FVector Cross = (Side-FVector::UpVector*.62)*W;
			Batch.Point(P-Cross*5.,Violet,0.f);
			Batch.Point(P-Cross*1.7,Violet,Flicker*W*.56f);
			Batch.Point(P,Pearl,Flicker*W*.78f);
			Batch.Point(P+Cross*2.,Violet,0.f);
			if (I) Batch.Bridge(4);
		}
		if (!bDust) continue;
		const FVector D(FMath::Cos(Phase),FMath::Sin(Phase),0.);
		const FVector Side = FVector::UpVector.Cross(D);
		for (int32 I=0; I<6; ++I)
		{
			const float T = FMath::Frac(Time*1.96f+.218f*I+.45f*J);
			const FVector P = Center + D*(Radius*(1.f+T*.75f)*Reach)
				+ FVector::UpVector*(Radius*(Height+Sign*(T*.73f-.42f))) + Side*(T*T*28.);
			Batch.Star(P,D*7.+FVector::UpVector*(Sign*4.),Side*2.,I%3 ? Violet : Pearl,
				Flicker*Reach*FMath::Sin(T*UE_PI)*.76f);
		}
	}
	Batch.Apply(Glyph,0);
}
