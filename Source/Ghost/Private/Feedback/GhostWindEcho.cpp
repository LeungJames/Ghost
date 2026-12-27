#include "Feedback/GhostWindEcho.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostCharacter.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/PlayerController.h"
#include "GhostSurfaceBatch.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"

void FGhostWindEcho::Prepare(AGhostCharacter& Hero)
{
	if (!FApp::CanEverRender() || Surface) return;
	auto* Base = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_GhostErosion.M_GhostErosion"));
	auto* Ink = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_KatanaSlash.M_KatanaSlash"));
	auto* Glow = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_ImpactGlow.M_ImpactGlow"));
	if (!Base || !Ink || !Glow) return;
	Skin = UMaterialInstanceDynamic::Create(Base,&Hero);
	Surface = NewObject<UProceduralMeshComponent>(&Hero,NAME_None,RF_Transient);
	Surface->SetCastShadow(false);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetMaterial(0,Ink);
	Surface->SetMaterial(1,Glow);
	Surface->SetTranslucentSortPriority(1);
	Surface->RegisterComponent();
}

void FGhostWindEcho::Start(AGhostCharacter& Hero, bool bMage, FVector Direction, const FLinearColor* Tint)
{
	bPainted = false;
	const auto* Mesh = Hero.GetMesh();
	const FVector Center = Mesh->GetSocketLocation(TEXT("spine_02"));
	GhostFeedback::Sound(&Hero,TEXT("Wind"),Center,.52f,bMage ? .87f : 1.f);
	if (!Skin || !Surface) return;
	Surface->ClearAllMeshSections();
	Wind = Direction.GetSafeNormal2D(UE_SMALL_NUMBER,Hero.GetActorRightVector());
	Hue = Tint ? *Tint : bMage ? FLinearColor(.53f,.17f,.95f) : FLinearColor(.13f,.56f,1.f);
	Skin->SetVectorParameterValue(TEXT("Anchor"),FLinearColor(Center.X,Center.Y,Center.Z));
	Skin->SetVectorParameterValue(TEXT("Wind"),FLinearColor(Wind.X,Wind.Y,Wind.Z));
	Skin->SetVectorParameterValue(TEXT("Tint"),Hue);
	Skin->SetScalarParameterValue(TEXT("Progress"),0.f);
	Chips.Reset();
	const float Scale = 1.42f*GhostFeedback::ParticleScale();
	if (Scale <= 0.f) return;
	FRandomStream Random(4716);
	// Sample the posed rig once. This avoids CPU skinning / a render thread
	// readback at the exact frame of a parry. Nothing follows a moving bone.
	auto Seed = [&](FVector P)
	{
		const FVector D = P-Center;
		const float Spread = FMath::Min(1.f,float((D*FVector(1,1,.66)).Size()*.016));
		const float Rough = FMath::Sin(D.Dot(FVector(.16,.21,.09))) * FMath::Cos(D.Dot(FVector(-.17,.04,.23)));
		auto& C = Chips.AddDefaulted_GetRef();
		C.Start = P;
		C.Detach = FMath::Clamp(.71f + .0036f*float(D.Dot(Wind)) - .36f*Spread + .092f*Rough,.14f,.72f);
		C.Phase = Random.FRand()*UE_TWO_PI;
		C.Weight = Random.FRand();
		C.Size = Random.FRandRange(.71f,2.27f)*(1.f+.8f*C.Weight*C.Weight);
		C.Drift = Wind * Random.FRandRange(167.f,411.f) + FVector::UpVector*Random.FRandRange(31.f,108.f)
			+ Random.VRand()*Random.FRandRange(4.f,49.f);
	};
	auto Limb = [&](FVector A, FVector B, float Radius, int32 Count)
	{
		FVector Width, Depth;
		(B-A).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector).FindBestAxisVectors(Width,Depth);
		const int32 N = FMath::RoundToInt(Count*Scale);
		for (int32 I=0; I<N; ++I)
		{
			const float T = Random.FRand(), Phi = Random.FRand()*UE_TWO_PI;
			const FVector Radial = Width*FMath::Cos(Phi)+Depth*FMath::Sin(Phi);
			Seed(FMath::Lerp(A,B,T) + Radial*(Radius*Random.FRandRange(.57f,1.16f)));
		}
	};
	auto Bone = [Mesh](FName Name){ return Mesh->GetSocketLocation(Name); };
	Limb(Bone(TEXT("pelvis")),Bone(TEXT("spine_04")),16.f,575);
	Limb(Bone(TEXT("neck_01")),Bone(TEXT("head")) + FVector::UpVector*13.,10.f,255);
	for (const bool bLeft : {false,true})
	{
		const FVector Shoulder = Bone(bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r"));
		const FVector Elbow = Bone(bLeft ? TEXT("lowerarm_l") : TEXT("lowerarm_r"));
		const FVector Hand = Bone(bLeft ? TEXT("hand_l") : TEXT("hand_r"));
		const FVector Hip = Bone(bLeft ? TEXT("thigh_l") : TEXT("thigh_r"));
		const FVector Knee = Bone(bLeft ? TEXT("calf_l") : TEXT("calf_r"));
		const FVector Ankle = Bone(bLeft ? TEXT("foot_l") : TEXT("foot_r"));
		Limb(Bone(TEXT("spine_04")),Shoulder,10.f,95);
		Limb(Shoulder,Elbow,6.8f,126);
		Limb(Elbow,Hand+(Hand-Elbow)*.28,5.f,154);
		Limb(Hip,Knee,9.f,163);
		Limb(Knee,Ankle,7.f,144);
		Limb(Ankle,Bone(bLeft ? TEXT("ball_l") : TEXT("ball_r")),6.f,60);
	}
	for (const auto& Item : Pose.Parts)
	{
		if (!Item || !Item->IsVisible() || !Item->GetStaticMesh()) continue;
		const FBox Bounds = Item->GetStaticMesh()->GetBoundingBox();
		const FTransform& Xf = Item->GetComponentTransform();
		const FVector E = Bounds.GetExtent()*Xf.GetScale3D().GetAbs();
		FVector Axis = FVector::ZeroVector;
		const int32 I = E.X > FMath::Max(E.Y,E.Z) ? 0 : E.Y > E.Z ? 1 : 2;
		Axis[I] = Bounds.GetExtent()[I];
		Limb(Xf.TransformPosition(Bounds.GetCenter()-Axis),Xf.TransformPosition(Bounds.GetCenter()+Axis),
			3.f, FMath::Clamp(int32(E[I]*3.),32,235));
	}
}

void FGhostWindEcho::Sample(AGhostCharacter& Hero, float Progress)
{
	if (!Skin || !Surface || !Pose.Body) return;
	if (!bPainted && Progress >= .105f)
	{
		Pose.Paint(Skin);
		bPainted = true;
	}
	Skin->SetScalarParameterValue(TEXT("Progress"),Progress);
	if (Progress < .14f || Chips.IsEmpty()) return;
	const auto* PC = Cast<APlayerController>(Hero.GetController());
	const FQuat View = PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation().Quaternion() : Hero.GetActorQuat();
	const FVector Right = View.GetRightVector(), Up = View.GetUpVector(), Side = Wind.Cross(FVector::UpVector);
	GhostSlash::FBatch Ash, Light;
	for (int32 I=0; I<Chips.Num(); ++I)
	{
		const auto& C = Chips[I];
		const float Age = Progress-C.Detach;
		const float Life = FMath::Min(1.f-C.Detach,.38f+.24f*C.Weight);
		if (Age < 0.f || Age >= Life) continue;
		const float T = Age/Life;
		const float Fade = 1.f-FMath::SmoothStep(.26f,1.f,T);
		const float Swirl = C.Phase+Age*(14.f+7.f*C.Weight);
		const FVector Curl = Side*FMath::Sin(Swirl)+FVector::UpVector*FMath::Cos(Swirl);
		const FVector P = C.Start + C.Drift*(Age*(.27f+.84f*T)) + Curl*(Age*35)
			- FVector::UpVector*(C.Weight*Age*Age*198);
		const FVector Axis = (Right*FMath::Sin(Swirl)+Up*FMath::Cos(Swirl)) * C.Size;
		const FVector Cross = Axis.Cross(View.GetForwardVector());
		const bool bSpark = I%3 == 0;
		auto& Layer = bSpark ? Light : Ash;
		if (!(I%27))
		{
			const FVector Tail = (C.Drift + Curl*64) * (.091f*Fade);
			Layer.Star(P,Tail,Cross*.72,Hue,.66f*Fade);
			continue;
		}
		const FLinearColor Tint = bSpark ? Hue : Hue*(I%3 ? .033f : .32f);
		const int32 A = Layer.V.Num();
		Layer.Point(P + Axis*(I%11 ? 1.16 : 2.7),bSpark && I%2 ? FLinearColor::White : Tint, Fade);
		Layer.Point(P-Axis+Cross*.85,Tint,Fade*.96f);
		Layer.Point(P-Axis*.47-Cross*.64,Tint,Fade*.49f);
		Layer.Indices.Append({A,A+1,A+2});
	}
	Ash.Apply(Surface,0);
	Light.Apply(Surface,1);
}

void FGhostWindEcho::Clear()
{
	Pose.Hide();
	if (IsValid(Surface)) Surface->ClearAllMeshSections();
	Chips.Reset();
	bPainted = false;
}
