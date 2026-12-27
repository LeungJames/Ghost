#include "Feedback/GhostMoonFXComponent.h"
#include "GhostMoonVisuals.h"
#include "Camera/PlayerCameraManager.h"
#include "Combat/Data/GhostBladeTrajectoryProfile.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGravityMarkComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Components/PointLightComponent.h"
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
static bool Focus(AActor* Owner, FVector& TipPosition)
{
	const auto* Hero = Cast<ACharacter>(Owner);
	if (!Hero || !Hero->GetMesh()) return false;
	const auto* Combat = Hero->FindComponentByClass<UGhostCombatComponent>();
	const auto* Set = Combat ? Combat->CurrentSet() : nullptr;
	if (Set && Set->OrbitProfile && !Set->Parts.IsEmpty() && Set->Parts[0].Mesh)
	{
		const auto& Wand = Set->Parts[0];
		const auto Hand = Hero->GetMesh()->GetSocketTransform(Wand.Bone);
		const FVector Tip(0.,0.,Wand.Mesh->GetBoundingBox().Max.Z*.91);
		TipPosition = Hand.TransformPosition(Wand.Offset.TransformPosition(Tip));
		return true;
	}
	return false;
}

void FBlade::Sample(const FTransform& Next, double Now, double Last, bool bCut, bool bRecall, bool bConnect)
{
	const auto Previous = Pose;
	Pose = Next;
	const double Distance = FVector::Dist(Previous.GetLocation(), Next.GetLocation());
	// Reconstruct the curved tip path between real poses. A teleport or a change of stroke
	// must never join two distant samples, even while the old ribbon is still fading.
	const bool bRecent = Last >= 0. && Now-Last < .1 && Distance < 235.;
	if (!bRecent) Sweep = FVector::ZeroVector;
	else if (Distance > .05) Sweep = Next.GetLocation() - Previous.GetLocation();
	if (!bCut) return;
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
	auto* Glass = GhostFeedback::Glass();
	Surface->SetMaterial(1,Glass ? Glass : Ink);
	Surface->SetMaterial(2,Glow);
	Surface->SetTranslucentSortPriority(4);
	Surface->RegisterComponent();
	RiftLight = NewObject<UPointLightComponent>(GetOwner(),NAME_None,RF_Transient);
	RiftLight->SetMobility(EComponentMobility::Movable);
	RiftLight->SetCastShadows(false);
	RiftLight->SetLightColor(FLinearColor(.53f,.23f,1.f));
	RiftLight->SetAttenuationRadius(720.f);
	RiftLight->SetVisibility(false);
	RiftLight->RegisterComponent();
}

void UGhostMoonFXComponent::Update(const FTransform& Left, const FTransform& Right,
	bool bAttacking, bool bRecall, bool bExpiring)
{
	if (!Visuals) return;
	auto& V = *Visuals;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	// An expiring anchor retracts without opening an attack window. Keep its
	// wake independent from ordinary character motion and confirmed contacts.
	if (bAttacking) V.AutoReturnUntil = -1.;
	else if (!bExpiring && V.ExpiringSince >= 0.) V.AutoReturnUntil = Now+.15;
	bRecall |= Now < V.AutoReturnUntil;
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

void UGhostMoonFXComponent::Windup(const FGhostMoveDefinition* Move, ACharacter* Target, uint32 Serial, float Frame)
{
	if (!Visuals) return;
	auto& V = *Visuals;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const bool bCharge = Move && Move->Action == EGhostAction::Charge;
	const auto* Source = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (V.Serial != Serial && Move)
	{
		V.Serial = Serial;
		V.ChargeTarget.Reset();
		if (Move->Action == EGhostAction::DiveLand && GhostFeedback::Ground())
		{
			const FVector From = GetOwner()->GetActorLocation();
			FHitResult Floor;
			if (GetWorld()->LineTraceSingleByChannel(Floor, From, From-FVector::UpVector*230., ECC_Visibility,
				FCollisionQueryParams(SCENE_QUERY_STAT(OrbitLand),false,GetOwner())))
			{
				const FVector N = Floor.ImpactNormal;
				const FVector F = FVector::VectorPlaneProject(GetOwner()->GetActorForwardVector(),N).GetSafeNormal();
				V.Hits.Add({Floor.ImpactPoint+N*4.,F,N,Now,++V.Seed,true,true});
			}
		}
		// A held charge doesn't commit a combat target. Use targeting's read-only
		// query once, then hand over to the release move's actual selection.
		if (bCharge)
			if (const auto* Aim = GetOwner()->FindComponentByClass<UGhostTargetingComponent>())
				V.ChargeTarget = Aim->SelectTarget(GetOwner()->GetActorForwardVector(),false,Target);
	}
	auto& Seq = V.Sequence;
	if (Seq.bReview || Seq.Burst >= 0.) return;
	AActor* Candidate = bCharge ? V.ChargeTarget.Get() : Target;
	const auto* Mark = Candidate ? Candidate->FindComponentByClass<UGhostGravityMarkComponent>() : nullptr;
	const auto* Release = bCharge && Source && Source->CurrentSet() ? Source->CurrentSet()->Find(Move->FollowUp) : Move;
	const bool bEligible = Release && Mark && Source && Mark->MarkedBy(*Source) &&
		Release->Hits.ContainsByPredicate([=](const auto& H){ return H.bGravityBurst && (bCharge || Frame < H.End+1.f); });
	if (!bEligible || !GhostFeedback::Trails() || UGhostExecutionComponent::Protected(Candidate))
	{
		Seq.Cancel(Now);
		return;
	}
	const FVector Point = Candidate->GetActorLocation();
	if (Seq.Target.Get() != Candidate || Seq.Cancelled >= 0.) Seq.Begin(Now,Point,Candidate);
	Seq.Center = Point;
}

#if !UE_BUILD_SHIPPING
void UGhostMoonFXComponent::ReviewRift(FVector Center)
{
	if (!Visuals) return;
	auto& Seq = Visuals->Sequence;
	Seq.Begin(GetWorld()->GetAudioTimeSeconds(),Center,nullptr);
	Seq.bReview = true;
	GhostFeedback::Sound(GetOwner(),TEXT("Wind"),Center,.32f,.62f);
	SetComponentTickEnabled(true);
}
#endif

void UGhostMoonFXComponent::Impact(FVector Point, bool bBurst, FVector Along, bool bHeavy)
{
	if (!Visuals) return;
	auto& V = *Visuals;
	const double Now = GetWorld()->GetAudioTimeSeconds();
	if (!IsComponentTickEnabled()) SetComponentTickEnabled(true);
	if (bBurst)
	{
		// Confirm is the only live source of this event, including group hits.
		V.Sequence.Shatter(GetOwner(),Now,Point);
		if (GhostFeedback::Contact()) Emit(Point,true,GhostFeedback::ParticleScale());
		return;
	}
	if (!GhostFeedback::Contact()) return;
	for (const auto& Hit : V.Hits)
		if (!Hit.bGround && Now-Hit.Start < .04 && FVector::DistSquared(Point,Hit.Point) < FMath::Square(27.)) return;
	if (V.Hits.Num() >= 8) V.Hits.RemoveAt(0,1,EAllowShrinking::No);
	const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this,0);
	const FVector N = Camera ? (Camera->GetCameraLocation()-Point).GetSafeNormal() : -GetOwner()->GetActorForwardVector();
	V.Hits.Add({Point,Along.GetSafeNormal(),N,Now,++V.Seed,bHeavy});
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
	const double Now = GetWorld()->GetAudioTimeSeconds();
	const bool bCurrent = V.LastPose >= 0. && Now-V.LastPose <= .12;
	auto Expired = [Now](const auto& E){ return Now-E.Start >= E.Life(); };
	V.Hits.RemoveAll(Expired);
	for (auto& Blade : V.Blades) Blade.Samples.RemoveAll(Expired);
	Systems.RemoveAll([](const auto& Ref){ return !Ref.IsValid(); });
	if (!bCurrent && !V.Sequence.Active() && V.Hits.IsEmpty() && V.Blades[0].Samples.IsEmpty() && V.Blades[1].Samples.IsEmpty())
	{
		Reset();
		return;
	}
	const auto* Camera = UGameplayStatics::GetPlayerCameraManager(this,0);
	const FQuat Eye = Camera ? Camera->GetCameraRotation().Quaternion() : GetOwner()->GetActorQuat();
	const float Density = GhostFeedback::ParticleScale();
	const FVector Location = Camera ? Camera->GetCameraLocation() : GetOwner()->GetActorLocation()-Eye.GetForwardVector()*400.;
	const float TanHalfFOV = Camera ? FMath::Tan(FMath::DegreesToRadians(Camera->GetFOVAngle()*.5f)) : 1.f;
	GhostMoonVisuals::FView View{V.Ink,V.Light,V.Glass,-Eye.GetForwardVector(),Eye.GetRightVector(),
		Eye.GetUpVector(),Location,Now,Density,TanHalfFOV};
	for (auto* Batch : {&V.Ink,&V.Light,&V.Glass})
	{
		Batch->V.Reset();
		Batch->C.Reset();
		Batch->Indices.Reset();
	}
	const bool bTrails = GhostFeedback::Trails();
	FVector Focus = FVector::ZeroVector;
	const bool bTether = bTrails && bCurrent && V.bCut && Density > 0.f && GhostMoonVisuals::Focus(GetOwner(),Focus);
	for (int32 I = 0; I < 2; ++I)
	{
		const auto& Blade = V.Blades[I];
		if (bTrails) View.Trail(Blade);
		if (bCurrent && (bTrails || V.ExpiringSince >= 0.)) View.Edge(Blade.Pose,V.bCut,V.bRecall,V.ExpiringSince);
		if (bTether) View.Tether(Focus,Blade.Pose.GetLocation(),I,V.bRecall);
	}
	for (auto& Hit : V.Hits)
	{
		if (!(Hit.bGround ? GhostFeedback::Ground() : GhostFeedback::Contact())) continue;
		if (!Hit.bEmitted)
		{
			Hit.bEmitted = true;
			Emit(Hit.Point,false,Density);
		}
		View.Contact(Hit);
	}
	auto& Seq = V.Sequence;
	if (Seq.Active() && (UGhostExecutionComponent::Occupied(GetOwner()) || !CastChecked<ACharacter>(GetOwner())->IsLocallyControlled()))
		Seq = {};
	const float Power = Seq.Active() ? View.Weave(GetOwner(),Seq,V.Blades) : 0.f;
	const bool bLit = GhostFeedback::Lights() && Power > .001f;
	if (bLit)
	{
		RiftLight->SetWorldLocation(Seq.Center + FVector::UpVector*61.);
		RiftLight->SetIntensity(16000.f*Power);
	}
	if (RiftLight->IsVisible() != bLit) RiftLight->SetVisibility(bLit);
	if (!V.Ink.Indices.IsEmpty() || !V.Light.Indices.IsEmpty() || !V.Glass.Indices.IsEmpty())
	{
		V.Ink.Apply(Surface,0);
		V.Glass.Apply(Surface,1);
		V.Light.Apply(Surface,2);
		V.bHasSurface = true;
	}
	else if (V.bHasSurface)
	{
		Surface->ClearAllMeshSections();
		V.bHasSurface = false;
	}
}

void UGhostMoonFXComponent::EndPaths()
{
	if (!Visuals) return;
	auto& V = *Visuals;
	V.LastPose = V.ExpiringSince = V.AutoReturnUntil = -1.;
	V.bCut = V.bRecall = false;
	V.Sequence.Cancel(GetWorld()->GetAudioTimeSeconds());
}

void UGhostMoonFXComponent::Reset()
{
	SetComponentTickEnabled(false);
	if (RiftLight) RiftLight->SetVisibility(false);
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
	if (IsValid(RiftLight)) RiftLight->DestroyComponent();
	RiftLight = nullptr;
	Super::EndPlay(Reason);
}
