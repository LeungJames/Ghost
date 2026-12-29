#include "Feedback/GhostDeathBurst.h"

#include "Camera/PlayerCameraManager.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/Data/GhostEffects.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "GhostSurfaceBatch.h"
#include "GhostImpactStyle.h"
#include "Misc/App.h"

namespace GhostAsh
{
	constexpr float Lifetime = .65f;
	constexpr int32 MaxGrains = 3200;
	constexpr int32 MaxBursts = 8;

	// Overlapping, uneven soft lobes keep the dark cloud legible behind the bright chips.
	static void Puff(GhostSlash::FBatch& Ash, const FVector& P, const FVector& X, const FVector& Y, float Alpha)
	{
		static constexpr float Edge[][2] = {
			{1.f,.1f},{.61f,.8f},{.05f,1.f},{-.8f,.63f},
			{-.9f,-.15f},{-.71f,-.7f},{.22f,-1.f},{.58f,-.55f}
		};
		const int32 A = Ash.V.Num();
		const FLinearColor Smoke(.029f,.026f,.024f);
		Ash.Point(P,Smoke,Alpha);
		for (const auto& E : Edge) Ash.Point(P+X*E[0]+Y*E[1],Smoke,0.f);
		for (int32 J=0; J<8; ++J) Ash.Indices.Append({A,A+1+J,A+1+(J+1)%8});
	}
}

void UGhostDeathBurst::Emit(const AGhostEnemyCharacter& Enemy, const FGhostHitContext* Contact)
{
	auto* World = GetWorld();
	const auto* Mesh = Enemy.GetMesh();
	const float Density = GhostFeedback::ParticleScale();
	if (!Mesh || !FApp::CanEverRender() || World->GetNetMode() == NM_DedicatedServer ||
		Density <= 0.f || !GhostFeedback::Contact()) return;
	if (!Surface)
	{
		auto* Ink = GhostFeedback::Material(TEXT("M_KatanaSlash"));
		auto* Glow = GhostFeedback::Material(TEXT("M_ImpactGlow"));
		if (!Ink || !Glow) return;
		// Use the same world owner as a detached Niagara spawn. Hiding the pawn cannot hide the ash.
		Surface = NewObject<UProceduralMeshComponent>(World->GetWorldSettings(),NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetGenerateOverlapEvents(false);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0,Ink);
		Surface->SetMaterial(1,Glow);
		Surface->RegisterComponentWithWorld(World);
	}

	const FVector Center = Enemy.GetActorLocation();
	auto Bone = [Mesh,Center](FName Name)
	{
		return Mesh->GetBoneIndex(Name) != INDEX_NONE ? Mesh->GetSocketLocation(Name) : Center;
	};
	const FVector Chest = Bone(TEXT("spine_04"));
	// Ground shock contacts can lie outside the silhouette. Keep the impulse inside the body.
	FVector Origin = Chest, Push = -Enemy.GetActorForwardVector();
	if (Contact)
	{
		if (!Contact->ImpactPoint.ContainsNaN())
			Origin += (Contact->ImpactPoint-Chest).GetClampedToMaxSize(65.);
		if (!Contact->AttackDirection.ContainsNaN())
			Push = Contact->AttackDirection.GetSafeNormal(UE_SMALL_NUMBER,Push);
		if (!Contact->SlashDirection.ContainsNaN())
			Push = (Push*.42 + Contact->SlashDirection*.58).GetSafeNormal(UE_SMALL_NUMBER,Push);
	}
	if (Bursts.Num() >= GhostAsh::MaxBursts) Bursts.RemoveAt(0);
	auto& Burst = Bursts.AddDefaulted_GetRef();
	Burst.Victim = &Enemy;
	Burst.Born = World->GetTimeSeconds();
	Burst.Frame = GFrameCounter;
	Burst.Pivot = Chest;
	if (GhostFeedback::SpatialImpacts() && Bursts.Num() > 1)
	{
		FVector Sum = FVector::ZeroVector;
		int32 Count = 0;
		for (const auto& B : Bursts)
			if (B.Frame == Burst.Frame) { Sum += B.Pivot; ++Count; }
		if (Count > 1)
		{
			// A pull often lines bodies up in depth. Bias the two plumes apart
			// once at emission, never steering old debris with the camera.
			const auto* PC = World->GetFirstPlayerController();
			const FVector Side = PC && PC->PlayerCameraManager ?
				PC->PlayerCameraManager->GetCameraRotation().Quaternion().GetRightVector().GetSafeNormal2D() :
				FVector::RightVector;
			int32 Index = 0;
			for (auto& B : Bursts)
			{
				if (B.Frame != Burst.Frame) continue;
				const FVector Offset = B.Pivot-Sum/Count;
				const double Across = Offset.Dot(Side);
				const double Sign = FMath::Abs(Across) < .001 ? (Index%2 ? 1. : -1.) : FMath::Sign(Across);
				B.Outward = (Offset.GetSafeNormal2D() + Side*Sign*1.45).GetSafeNormal();
				++Index;
			}
		}
	}
	Burst.Grains.Reserve(FMath::CeilToInt(850.f*Density));
	FRandomStream Random(int32(Enemy.GetUniqueID() ^ GFrameCounter));
	// Capture the killing pose once, before the death animation or the next paired frame.
	auto Limb = [&](const FVector& A, const FVector& B, float Radius, int32 Count)
	{
		FVector U, V;
		(B-A).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector).FindBestAxisVectors(U,V);
		const int32 N = FMath::RoundToInt(Count*Density);
		for (int32 I=0; I<N; ++I)
		{
			const float Phi = Random.FRand()*UE_TWO_PI;
			const FVector Out = U*FMath::Cos(Phi) + V*FMath::Sin(Phi);
			auto& G = Burst.Grains.AddDefaulted_GetRef();
			G.Start = FMath::Lerp(A,B,Random.FRand()) + Out*(Radius*Random.FRandRange(.22f,1.08f));
			const FVector Radial = (G.Start-Origin).GetSafeNormal(UE_SMALL_NUMBER,Out);
			const float Heat = 1.f-FMath::Min(1.f,float((G.Start-Origin).Size())/95.f);
			G.bEmber = Random.FRand() < .12f+.18f*Heat;
			G.bSmoke = !G.bEmber && Random.FRand() < .12f;
			G.Phase = Random.FRand()*UE_TWO_PI;
			G.Size = G.bSmoke ? Random.FRandRange(11.f,25.f) : G.bEmber ?
				Random.FRandRange(.23f,.91f) : Random.FRandRange(.48f,2.45f);
			G.Life = G.bEmber ? Random.FRandRange(.32f,GhostAsh::Lifetime) :
				Random.FRandRange(.20f,G.bSmoke ? .39f : .50f);
			const float Speed = Random.FRandRange(170.f,550.f)*(G.bEmber ? 1.6f : G.bSmoke ? .65f : 1.f);
			G.Velocity = (Push*.93 + Radial*.43 + Out*.54 + Random.VRand()*.46) * Speed;
			G.Velocity.Z += Random.FRandRange(55.f,170.f);
		}
	};
	const FVector Neck = Bone(TEXT("neck_01"));
	const FVector Head = Bone(TEXT("head"));
	Limb(Bone(TEXT("pelvis")),Chest,16.f,213);
	Limb(Neck,Head+(Head-Neck).GetSafeNormal()*13.,10.f,80);
	for (const bool bLeft : {false,true})
	{
		const FVector Shoulder = Bone(bLeft ? TEXT("upperarm_l") : TEXT("upperarm_r"));
		const FVector Elbow = Bone(bLeft ? TEXT("lowerarm_l") : TEXT("lowerarm_r"));
		const FVector Hand = Bone(bLeft ? TEXT("hand_l") : TEXT("hand_r"));
		const FVector Hip = Bone(bLeft ? TEXT("thigh_l") : TEXT("thigh_r"));
		const FVector Knee = Bone(bLeft ? TEXT("calf_l") : TEXT("calf_r"));
		const FVector Ankle = Bone(bLeft ? TEXT("foot_l") : TEXT("foot_r"));
		Limb(Chest,Shoulder,10.f,28);
		Limb(Shoulder,Elbow,7.f,42);
		Limb(Elbow,Hand+(Hand-Elbow)*.26,5.5f,46);
		Limb(Hip,Knee,9.f,67);
		Limb(Knee,Ankle,7.f,56);
		Limb(Ankle,Bone(bLeft ? TEXT("ball_l") : TEXT("ball_r")),6.f,23);
	}
	// Thin each silhouette only when a new burst needs room. Previously culled
	// grains must not pop back in when another cloud expires or the gym resets.
	const int32 Budget = GhostAsh::MaxGrains / Bursts.Num();
	for (auto& B : Bursts)
		while (B.Grains.Num() > Budget)
			B.Grains.RemoveAtSwap(Random.RandRange(0,B.Grains.Num()-1),1,EAllowShrinking::No);
	// Melee clashes resolve in TickObjects. Flush after them and camera updates, once per frame.
	if (!AfterTick.IsValid())
		AfterTick = FWorldDelegates::OnWorldPostActorTick.AddUObject(this,&UGhostDeathBurst::Draw);
}

void UGhostDeathBurst::Draw(UWorld* World, ELevelTick TickType, float Delta)
{
	if (World != GetWorld()) return;
	const double Now = World->GetTimeSeconds();
	Bursts.RemoveAll([Now](const FBurst& B){return !B.Victim.IsValid() || Now-B.Born >= GhostAsh::Lifetime;});
	if (Bursts.IsEmpty() || !GhostFeedback::Contact() || GhostFeedback::ParticleScale() <= 0.f) return Stop();
	const auto* PC = World->GetFirstPlayerController();
	const FQuat View = PC && PC->PlayerCameraManager ?
		PC->PlayerCameraManager->GetCameraRotation().Quaternion() : FQuat::Identity;
	const FVector Right = View.GetRightVector(), Up = View.GetUpVector(), Forward = View.GetForwardVector();
	GhostSlash::FBatch Ash, Glow;
	if (Bursts.Num() > 1 && GhostFeedback::SpatialImpacts())
	{
		// Two simultaneous silhouettes used to repeatedly grow each array
		// during the most expensive frames. Size to the remaining grain budget.
		int32 Grains = 0;
		for (const auto& B : Bursts) Grains += B.Grains.Num();
		Ash.V.Reserve(Grains*4);
		Ash.C.Reserve(Grains*4);
		Ash.Indices.Reserve(Grains*6);
		Glow.V.Reserve(Grains*2);
		Glow.C.Reserve(Grains*2);
		Glow.Indices.Reserve(Grains*5);
	}
	for (const FBurst& Burst : Bursts)
	{
		const float Age = float(Now-Burst.Born);
		const float Flight = Age/(1.f+4.7f*Age);
		// Hold the sampled body silhouettes for the first beat, then separate the plumes.
		const bool bSplit = !Burst.Outward.IsNearlyZero();
		const FVector Plume = Burst.Outward*(610.*Flight*FMath::SmoothStep(.018f,.125f,Age));
		for (const auto& G : Burst.Grains)
		{
			const float T = Age/G.Life;
			if (T >= 1.f) continue;
			const float Fade = 1.f-FMath::SmoothStep(.19f,1.f,T);
			// Preserve every body sample and hot streak. Cull only the nearly
			// transparent ends of overlapping smoke (below one 8-bit alpha step).
			if (bSplit && G.bSmoke && .36f*Fade*Fade < 1.f/255.f) continue;
			const float Angle = G.Phase + Age*12.f;
			float Sin, Cos;
			FMath::SinCos(&Sin,&Cos,Angle);
			const FVector Axis = Right*Cos + Up*Sin;
			const FVector Cross = Axis.Cross(Forward);
			const FVector Drift(Cos*9.,Sin*9.,G.bEmber ? 54. : G.bSmoke ? 32. : -36.*T);
			const FVector P = G.Start + G.Velocity*Flight + Drift*Age + Plume*(G.bSmoke ? 1.35 : .88);
			if (G.bEmber)
			{
				const FVector Tail = FVector::VectorPlaneProject(G.Velocity,Forward)*(.010f*(1.f-T)*(1.f-T));
				const FLinearColor Gold = bSplit ? FLinearColor(1.f,.058f+.21f*Fade,.008f) :
					FLinearColor(1.f,.23f+.31f*Fade,.022f+.055f*Fade);
				const float Fire = Fade*(.79f+.21f*FMath::Sin(Angle*2.f));
				const FVector Streak = Tail + Axis*G.Size;
				Glow.Star(P,Streak,Streak.Cross(Forward).GetSafeNormal(UE_SMALL_NUMBER,Cross)*G.Size*.76,Gold,Fire);
				// Keep the secondary soft halo on the larger embers. The smaller
				// ones retain their full, velocity-aligned primary spark.
				if (!bSplit || G.Size > .72f)
					Glow.Star(P,Right*G.Size*2.6,Up*G.Size*2.6,Gold,.07f*Fire);
			}
			else if (G.bSmoke)
			{
				const float Width = G.Size*(1.f+T);
				GhostAsh::Puff(Ash,P,Axis*Width,Cross*Width*1.27,.36f*Fade*(bSplit ? Fade : 1.f));
			}
			else
			{
				const float Shade = .008f+.055f*(G.Size/3.4f);
				const FLinearColor Coal(Shade,Shade*.91f,Shade*.84f);
				const float Size = G.Size*(1.f-.6f*T);
				const int32 A = Ash.V.Num();
				Ash.Point(P+Axis*Size,Coal,Fade);
				Ash.Point(P+(Cross-Axis*.8)*Size,Coal,.88f*Fade);
				Ash.Point(P-(Cross*.7+Axis*.45)*Size,Coal,.55f*Fade);
				Ash.Indices.Append({A,A+1,A+2});
			}
		}
	}
	Ash.Apply(Surface,0);
	Glow.Apply(Surface,1);
}

void UGhostDeathBurst::Cancel(const AGhostEnemyCharacter& Enemy)
{
	if (Bursts.RemoveAll([&](const FBurst& B){return B.Victim.Get() == &Enemy;}) && Bursts.IsEmpty()) Stop();
}

void UGhostDeathBurst::Stop()
{
	FWorldDelegates::OnWorldPostActorTick.Remove(AfterTick);
	AfterTick.Reset();
	Bursts.Reset();
	if (IsValid(Surface)) Surface->ClearAllMeshSections();
}

void UGhostDeathBurst::Deinitialize()
{
	Stop();
	if (IsValid(Surface)) Surface->DestroyComponent();
	Surface = nullptr;
	Super::Deinitialize();
}
