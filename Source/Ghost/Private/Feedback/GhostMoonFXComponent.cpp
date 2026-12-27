#include "Feedback/GhostMoonFXComponent.h"
#include "GhostMoonVisuals.h"
#include "Camera/PlayerCameraManager.h"
#include "Combat/Data/GhostBladeTrajectoryProfile.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"

namespace GhostMoonVisuals
{
static FVector Focus(AActor* Owner)
{
	const auto* Hero = Cast<ACharacter>(Owner);
	if (!Hero || !Hero->GetMesh()) return Owner->GetActorLocation();
	const auto* Equipment = Hero->FindComponentByClass<UGhostEquipmentComponent>();
	const auto* Set = Equipment ? Equipment->Selected() : nullptr;
	if (Set && Set->OrbitProfile && !Set->Parts.IsEmpty() && Set->Parts[0].Mesh)
	{
		const auto& Wand = Set->Parts[0];
		const auto Hand = Hero->GetMesh()->GetSocketTransform(Wand.Bone);
		const FVector Tip(0.,0.,Wand.Mesh->GetBoundingBox().Max.Z*.91);
		return Hand.TransformPosition(Wand.Offset.TransformPosition(Tip));
	}
	return Hero->GetMesh()->GetSocketLocation(TEXT("hand_r"));
}

void FBlade::Sample(const FTransform& Next, double Now, double Last, bool bCut, bool bRecall, bool bConnect)
{
	const auto Previous = Pose;
	Pose = Next;
	if (!bCut) return;
	const double Distance = FVector::Dist(Previous.GetLocation(), Next.GetLocation());
	// Reconstruct the curved tip path between real poses. A teleport or a change of stroke
	// must never join two distant samples, even while the old ribbon is still fading.
	const bool bRecent = Last >= 0. && Now-Last < .1 && Distance < 235.;
	bConnect = bConnect && !Samples.IsEmpty() && bRecent;
	if (!bConnect) ++Stroke;
	const double Angle = Previous.GetRotation().AngularDistance(Next.GetRotation());
	if (bConnect && Distance < .2 && Angle < .01) return;
	const int32 Steps = bRecent ? FMath::Clamp(FMath::CeilToInt32(FMath::Max(Angle/.27,Distance/27.)),1,10) : 1;
	const int32 First = bRecent && !bConnect ? 0 : 1;
	const int32 Excess = Samples.Num() + (Steps+1-First) - 64;
	if (Excess > 0) Samples.RemoveAt(0,Excess,EAllowShrinking::No);
	for (int32 I = First; I <= Steps; ++I)
	{
		const double T = double(I)/Steps;
		FTransform P = Next;
		if (I != Steps) P.Blend(Previous, Next, float(T));
		auto& S = Samples.AddDefaulted_GetRef();
		S.Center = P.GetLocation();
		S.Tip[0] = P.TransformPosition(FVector(-40,-13.84,0));
		S.Tip[1] = P.TransformPosition(FVector( 40,-13.84,0));
		S.Start = FMath::Lerp(Last,Now,T);
		S.Stroke = Stroke;
		S.bRecall = bRecall;
	}
}
}

UGhostMoonFXComponent::UGhostMoonFXComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UGhostMoonFXComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!FApp::CanEverRender() || GetOwner()->GetNetMode() == NM_DedicatedServer) return;
	auto* Ink = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_KatanaSlash.M_KatanaSlash"));
	auto* Glow = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Combat/FX/Materials/M_ImpactGlow.M_ImpactGlow"));
	if (!Ink || !Glow) return;
	HitSystem = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Combat/FX/Niagara/NS_MoonHit.NS_MoonHit"));
	BurstSystem = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Combat/FX/Niagara/NS_MoonBurst.NS_MoonBurst"));
	Visuals = MakeShared<GhostMoonVisuals::FState>();
	Surface = NewObject<UProceduralMeshComponent>(GetOwner(), NAME_None, RF_Transient);
	Surface->SetCastShadow(false);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Surface->SetGenerateOverlapEvents(false);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetMaterial(0,Ink);
	Surface->SetMaterial(1,Glow);
	Surface->SetTranslucentSortPriority(4);
	Surface->RegisterComponent();
}

void UGhostMoonFXComponent::Update(const FTransform& Left, const FTransform& Right,
	bool bAttacking, bool bRecall, bool bExpiring)
{
	if (!Visuals) return;
	auto& V = *Visuals;
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bCut = bAttacking || bRecall;
	const bool bReturnStroke = bCut ? bRecall : V.bRecall;
	const bool bConnect = V.bCut && V.bRecall == bReturnStroke;
	V.Blades[0].Sample(Left, Now,V.LastPose,bCut || V.bCut,bReturnStroke,bConnect);
	V.Blades[1].Sample(Right,Now,V.LastPose,bCut || V.bCut,bReturnStroke,bConnect);
	V.bCut = bCut;
	V.bRecall = bRecall;
	V.LastPose = Now;
	if (!bExpiring) V.ExpiringSince = -1.;
	else if (V.ExpiringSince < 0.) V.ExpiringSince = Now;
	if (!IsComponentTickEnabled()) SetComponentTickEnabled(true);
}

void UGhostMoonFXComponent::Impact(FVector Point, bool bBurst)
{
	if (!Visuals) return;
	auto& V = *Visuals;
	const double Now = GetWorld()->GetTimeSeconds();
	for (const auto& Hit : V.Hits)
		if (Hit.bBurst == bBurst && Now-Hit.Start < .04 &&
			FVector::DistSquared(Point,Hit.Point) < FMath::Square(bBurst ? 110. : 27.)) return;
	if (V.Hits.Num() >= 8) V.Hits.RemoveAt(0,1,EAllowShrinking::No);
	V.Hits.Add({Point,Now,++V.Seed,bBurst});
	if (!IsComponentTickEnabled()) SetComponentTickEnabled(true);
}

void UGhostMoonFXComponent::Emit(FVector At, bool bBurst, float Density)
{
	UNiagaraSystem* System = bBurst ? BurstSystem.Get() : HitSystem.Get();
	if (!System || Density <= 0.f || Systems.Num() >= (Density < .75f ? 3 : 6)) return;
	const FVector Out = (At - GetOwner()->GetActorLocation()).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
	const auto Axis = FRotationMatrix::MakeFromZ(Out + FVector::UpVector*.41).Rotator();
	const FVector Size = FVector::OneVector * FMath::Clamp(FMath::Sqrt(Density),.42f,1.2f);
	if (auto* FX = UNiagaraFunctionLibrary::SpawnSystemAtLocation(this,System,At,Axis,Size,
		true,true,ENCPoolMethod::None))
		Systems.Add(FX);
}

void UGhostMoonFXComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	if (!Visuals || !Surface) return;
	auto& V = *Visuals;
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bCurrent = V.LastPose >= 0. && Now-V.LastPose <= .12;
	auto Expired = [Now](const auto& E){ return Now-E.Start >= E.Life(); };
	V.Hits.RemoveAll(Expired);
	for (auto& Blade : V.Blades) Blade.Samples.RemoveAll(Expired);
	Systems.RemoveAll([](const auto& Ref){ return !Ref.IsValid(); });
	if (!bCurrent && V.Hits.IsEmpty() && V.Blades[0].Samples.IsEmpty() && V.Blades[1].Samples.IsEmpty())
	{
		Reset();
		return;
	}
	const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this,0);
	const FQuat Eye = Camera ? Camera->GetCameraRotation().Quaternion() : GetOwner()->GetActorQuat();
	const float Density = GhostFeedback::ParticleScale();
	GhostMoonVisuals::FView View{V.Ink,V.Light,-Eye.GetForwardVector(),Eye.GetRightVector(),
		Eye.GetUpVector(),Now,Density};
	for (auto* Batch : {&V.Ink,&V.Light})
	{
		Batch->V.Reset();
		Batch->C.Reset();
		Batch->Indices.Reset();
	}
	const bool bTether = bCurrent && V.bCut && Density > 0.f;
	const FVector Focus = bTether ? GhostMoonVisuals::Focus(GetOwner()) : FVector::ZeroVector;
	for (int32 I = 0; I < 2; ++I)
	{
		const auto& Blade = V.Blades[I];
		View.Trail(Blade);
		if (bCurrent) View.Edge(Blade.Pose,V.bCut,V.bRecall,V.ExpiringSince);
		if (bTether) View.Tether(Focus,Blade.Pose.GetLocation(),I,V.bRecall);
	}
	for (auto& Hit : V.Hits)
	{
		if (!Hit.bEmitted && (!Hit.bBurst || Now-Hit.Start >= GhostMoonVisuals::Converge))
		{
			Hit.bEmitted = true;
			Emit(Hit.Point,Hit.bBurst,Density);
		}
		View.Contact(Hit);
	}
	if (!V.Ink.Indices.IsEmpty() || !V.Light.Indices.IsEmpty())
	{
		V.Ink.Apply(Surface,0);
		V.Light.Apply(Surface,1);
		V.bHasSurface = true;
	}
	else if (V.bHasSurface)
	{
		Surface->ClearAllMeshSections();
		V.bHasSurface = false;
	}
}

void UGhostMoonFXComponent::Reset()
{
	SetComponentTickEnabled(false);
	for (auto& Ref : Systems)
		if (auto* FX = Ref.Get()) FX->DeactivateImmediate();
	Systems.Reset();
	if (!Visuals) return;
	if (Surface && Visuals->bHasSurface) Surface->ClearAllMeshSections();
	*Visuals = GhostMoonVisuals::FState();
}

void UGhostMoonFXComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Reset();
	Visuals.Reset();
	if (IsValid(Surface)) Surface->DestroyComponent();
	Surface = nullptr;
	Super::EndPlay(Reason);
}
