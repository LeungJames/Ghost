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
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "TimerManager.h"

namespace GhostAsh
{
	constexpr double PoseSeconds = .20;
	constexpr float Lifetime = .65f;
	constexpr int32 MaxGrains = 3200;
	constexpr int32 MaxBursts = 8;

	// Only read resident CPU buffers. Asking UE to switch a live character
	// to CPU skinning here would stall the render thread on the killing hit.
	static bool SampleSurface(USkeletalMeshComponent& Mesh, int32 Count, FRandomStream& Random,
		TFunctionRef<void(const FVector&, const FVector&)> Seed)
	{
		const auto* Data = Mesh.GetSkeletalMeshRenderData();
		if (!Data || Count <= 0) return false;
		const int32 LOD = Data->GetPendingFirstLODIdx(Mesh.GetPredictedLODLevel());
		if (!Data->LODRenderData.IsValidIndex(LOD)) return false;
		const auto& Body = Data->LODRenderData[LOD];
		const auto& Positions = Body.StaticVertexBuffers.PositionVertexBuffer;
		auto* Weights = Mesh.GetSkinWeightBuffer(LOD);
		const int32 N = int32(Positions.GetNumVertices());
		if (!N || Body.RenderSections.IsEmpty() || !Positions.GetAllowCPUAccess() || !Positions.GetVertexData() ||
			!Weights || !Weights->GetNeedsCPUAccess() || Weights->GetNumVertices() != Positions.GetNumVertices() ||
			!Weights->GetDataVertexBuffer()->GetWeightData() ||
			(Weights->GetVariableBonesPerVertex() && !Weights->GetLookupVertexBuffer()->GetLookupData())) return false;

		Count = FMath::Min(Count,N);
		const FTransform Pose = Mesh.GetComponentTransform();
		for (int32 I = 0; I < Count; ++I)
		{
			const int32 Index = Random.RandRange(int32(int64(I)*N/Count),int32(int64(I+1)*N/Count)-1);
			const FVector Local(USkinnedMeshComponent::GetSkinnedVertexPosition(&Mesh,Index,Body,*Weights));
			Seed(Pose.TransformPosition(Local),Random.VRand());
		}
		return true;
	}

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

void UGhostDeathBurst::Prepare(const FVector& At)
{
	auto* World = GetWorld();
	if (Surface || !FApp::CanEverRender() || World->GetNetMode() == NM_DedicatedServer) return;
	auto* Ink = GhostFeedback::Material(TEXT("M_KatanaSlash"));
	auto* Glow = GhostFeedback::Material(TEXT("M_ImpactGlow"));
	if (!Ink || !Glow) return;
	// World ownership keeps the particles visible when the pawn disappears.
	Surface = NewObject<UProceduralMeshComponent>(World->GetWorldSettings(),NAME_None,RF_Transient);
	Surface->SetCastShadow(false);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetMaterial(0,Ink);
	Surface->SetMaterial(1,Glow);
	Surface->RegisterComponentWithWorld(World);
	// A ranged opener can kill before any weapon trails have warmed these passes.
	// Submit both sections once, fully transparent, outside the first killing hit.
	GhostSlash::FBatch Primer;
	const FVector Top = At + FVector::UpVector * 108.;
	Primer.Star(Top,FVector::RightVector*8.,FVector::UpVector*8.,FLinearColor::Black,0.f);
	Primer.Star(Top,FVector::ForwardVector*8.,FVector::UpVector*8.,FLinearColor::Black,0.f);
	Primer.Apply(Surface,0);
	Primer.Apply(Surface,1);
	FTimerHandle Warmup;
	World->GetTimerManager().SetTimer(Warmup,FTimerDelegate::CreateWeakLambda(this,[this]
	{
		if (Bursts.IsEmpty() && IsValid(Surface)) Surface->ClearAllMeshSections();
	}),.25f,false);
}

void UGhostDeathBurst::Emit(const AGhostEnemyCharacter& Enemy, const FGhostHitContext* Contact)
{
	auto* World = GetWorld();
	auto* Mesh = Enemy.GetMesh();
	const float Density = GhostFeedback::ParticleScale();
	if (!Mesh || !Surface || Density <= 0.f || !GhostFeedback::Contact()) return;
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
	// This clock stops on pause but not during kill or execution slow motion.
	Burst.ReleaseAt = World->GetAudioTimeSeconds() + GhostAsh::PoseSeconds;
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
	Burst.Grains.Reserve(FMath::CeilToInt(1640.f*Density));
	FRandomStream Random(int32(Enemy.GetUniqueID() ^ GFrameCounter));
	auto Seed = [&](const FVector& P, const FVector& Out)
	{
		auto& G = Burst.Grains.AddDefaulted_GetRef();
		G.Start = P;
		const FVector Radial = (P-Origin).GetSafeNormal(UE_SMALL_NUMBER,Out);
		const float Heat = 1.f-FMath::Min(1.f,float((P-Origin).Size())/95.f);
		G.bEmber = Random.FRand() < .20f+.19f*Heat;
		G.bSmoke = !G.bEmber && Random.FRand() < .065f;
		G.Phase = Random.FRand()*UE_TWO_PI;
		G.Size = G.bSmoke ? Random.FRandRange(11.f,25.f) : G.bEmber ?
			Random.FRandRange(.38f,1.12f) : Random.FRandRange(.48f,2.45f);
		G.Life = G.bEmber ? Random.FRandRange(.32f,GhostAsh::Lifetime) :
			Random.FRandRange(.20f,G.bSmoke ? .39f : .50f);
		const float Speed = Random.FRandRange(170.f,550.f)*(G.bEmber ? 1.6f : G.bSmoke ? .65f : 1.f);
		G.Velocity = (Push*.93 + Radial*.43 + Out*.54 + Random.VRand()*.46) * Speed;
		G.Velocity.Z += Random.FRandRange(55.f,170.f);
	};
	// The posed surface describes the outline. Fill the interior along the
	// bones so sparse areas and cooked meshes without CPU data stay legible.
	const bool bSurface = GhostAsh::SampleSurface(*Mesh,FMath::RoundToInt(700.f*Density),Random,Seed);
	const float Fill = Density * (bSurface ? 1.f : 1.78f);
	auto Limb = [&](const FVector& A, const FVector& B, float Radius, int32 Count)
	{
		FVector U, V;
		(B-A).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector).FindBestAxisVectors(U,V);
		const int32 N = FMath::RoundToInt(Count*Fill);
		for (int32 I=0; I<N; ++I)
		{
			const float Phi = Random.FRand()*UE_TWO_PI;
			const FVector Out = U*FMath::Cos(Phi) + V*FMath::Sin(Phi);
			Seed(FMath::Lerp(A,B,Random.FRand()) + Out*(Radius*Random.FRandRange(.22f,1.08f)),Out);
		}
	};
	const FVector Neck = Bone(TEXT("neck_01"));
	const FVector Head = Bone(TEXT("head"));
	const FVector Pelvis = Bone(TEXT("pelvis"));
	Limb(Pelvis,Chest,16.f,213);
	Limb(Chest,Neck,10.f,44);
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
		Limb(Pelvis,Hip,9.f,18);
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
	const double Now = World->GetAudioTimeSeconds();
	Bursts.RemoveAll([Now](const FBurst& B){return !B.Victim.IsValid() || Now-B.ReleaseAt >= GhostAsh::Lifetime;});
	if (Bursts.IsEmpty() || !GhostFeedback::Contact() || GhostFeedback::ParticleScale() <= 0.f) return Stop();
	const auto* PC = World->GetFirstPlayerController();
	const FQuat View = PC && PC->PlayerCameraManager ?
		PC->PlayerCameraManager->GetCameraRotation().Quaternion() : FQuat::Identity;
	const FVector Right = View.GetRightVector(), Up = View.GetUpVector(), Forward = View.GetForwardVector();
	GhostSlash::FBatch Ash, Glow;
	{
		// Each frozen grain has exactly two soft layers. After release, only
		// the hot fraction emits light and most of the ash uses one triangle.
		int32 Held = 0, Flying = 0;
		for (const auto& B : Bursts)
		{
			if (Now < B.ReleaseAt) Held += B.Grains.Num();
			else Flying += B.Grains.Num();
		}
		Ash.V.Reserve(Held*5+Flying*3);
		Ash.C.Reserve(Held*5+Flying*3);
		Ash.Indices.Reserve(Held*12+Flying*4);
		Glow.V.Reserve(Held*5+Flying*3);
		Glow.C.Reserve(Held*5+Flying*3);
		Glow.Indices.Reserve(Held*12+Flying*7);
	}
	for (const FBurst& Burst : Bursts)
	{
		if (Now < Burst.ReleaseAt)
		{
			// No velocity tails, drift, smoke expansion or flicker in the frozen pose.
			// Every speck subsequently flies from its exact place on this silhouette.
			const float Spread = FMath::Clamp(FMath::Sqrt(1600.f/FMath::Max(1,Burst.Grains.Num())),.8f,1.5f);
			for (const auto& G : Burst.Grains)
			{
				const float Heat = G.Phase / UE_TWO_PI;
				const float Size = Spread * (1.1f + Heat * 1.43f);
				const FLinearColor Gold(1.f,.055f+.32f*Heat*Heat,.004f);
				Ash.Star(G.Start,Right*Size*2.,Up*Size*2.2,FLinearColor(.29f,.042f,.005f),.96f);
				Glow.Star(G.Start,Right*Size,Up*Size*1.12,Gold,G.bEmber ? .99f : .11f+.17f*Heat);
			}
			continue;
		}
		const int32 FirstSpark = Glow.V.Num();
		const float Age = float(Now-Burst.ReleaseAt);
		const float Flight = Age/(1.f+4.7f*Age);
		// Separate overlapping plumes only after release.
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
				const FLinearColor Gold(1.f,.10f+.24f*Fade+.09f*Sin,.004f+.006f*Fade);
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
				const float Shade = .024f+.10f*(G.Size/3.4f);
				const FLinearColor Coal(Shade,Shade*.52f,Shade*.21f);
				const float Size = G.Size*(1.f-.6f*T);
				const int32 A = Ash.V.Num();
				Ash.Point(P+Axis*Size,Coal,Fade);
				Ash.Point(P+(Cross-Axis*.8)*Size,Coal,.88f*Fade);
				Ash.Point(P-(Cross*.7+Axis*.45)*Size,Coal,.55f*Fade);
				Ash.Indices.Append({A,A+1,A+2});
			}
		}
		Glow.SparkGain(FirstSpark,8.75f);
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
