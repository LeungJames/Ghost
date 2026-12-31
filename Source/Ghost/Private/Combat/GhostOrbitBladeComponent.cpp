#include "Combat/GhostOrbitBladeComponent.h"
#include "Combat/Data/GhostBladeTrajectoryProfile.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostClashSubsystem.h"
#include "Combat/GhostGravityMarkComponent.h"
#include "Combat/GhostBriarComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "EngineUtils.h"
#include "Feedback/GhostMoonFXComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostHitDetectionComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Curves/CurveFloat.h"
#include "DrawDebugHelpers.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"

namespace GhostOrbit
{
	using Path = EGhostOrbitPath;
	// The physical sweep and the two visible blades interpolate the same samples.
	constexpr int32 Segments = 24;

	static bool IsRecall(Path Kind)
	{
		return Kind == Path::Recall || Kind == Path::Crush || Kind == Path::Lift;
	}

	static FTransform Evaluate(const TArray<FTransform>& Keys, float Time)
	{
		const float Key = FMath::Clamp(Time, 0.f, 1.f) * Segments;
		const int32 I = FMath::Min(Segments - 1, FMath::FloorToInt(Key));
		FTransform Result;
		Result.Blend(Keys[I], Keys[I+1], Key-I);
		return Result;
	}

	static bool Barrier(const AActor& Owner, FVector From, FVector To, float Radius, FHitResult& Hit)
	{
		FCollisionObjectQueryParams Objects(ECC_WorldStatic);
		Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
		return Owner.GetWorld()->SweepSingleByObjectType(Hit, From, To, FQuat::Identity, Objects,
			FCollisionShape::MakeSphere(Radius), FCollisionQueryParams(SCENE_QUERY_STAT(OrbitBarrier), false, &Owner));
	}
}

UGhostOrbitBladeComponent::UGhostOrbitBladeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UGhostOrbitBladeComponent::BeginPlay()
{
	Super::BeginPlay();
	FX = GetOwner()->FindComponentByClass<UGhostMoonFXComponent>();
	OwnerCombat = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (OwnerCombat) AddTickPrerequisiteComponent(OwnerCombat);
}

void UGhostOrbitBladeComponent::Equip(UGhostBladeTrajectoryProfile* NewProfile)
{
	if (NewProfile == Profile || (bLeaving && !NewProfile)) return;
	ResetBlades(true);
	Profile = NewProfile;
	SetComponentTickEnabled(Profile != nullptr);
	if (Profile)
	{
		for (int32 I = 0; I < 2; ++I)
		{
			Pose[I] = Home(I);
			if (!FApp::CanEverRender()) continue;
			if (!Meshes.IsValidIndex(I))
			{
				auto* Part = NewObject<UStaticMeshComponent>(GetOwner());
				Part->ComponentTags.Add(TEXT("GhostFloatingGrip"));
				Part->SetCanEverAffectNavigation(false);
				Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				Part->SetGenerateOverlapEvents(false);
				Part->SetCastShadow(false);
				Part->RegisterComponent();
				Meshes.Add(Part);
			}
			Meshes[I]->SetStaticMesh(Profile->Mesh);
		}
		Present();
	}
	for (auto& Part : Meshes) Part->SetVisibility(Profile != nullptr);
}

void UGhostOrbitBladeComponent::ResetBlades(bool bKeepDebris)
{
	bExecutionPose = false;
	if (FX)
	{
		if (bKeepDebris) FX->EndPaths();
		else FX->Reset();
	}
	if (bLeaving)
	{
		bLeaving = false;
		Profile = nullptr;
		for (auto& Part : Meshes) Part->SetVisibility(false);
		SetComponentTickEnabled(false);
	}
	Released = {};
	Resolved.Reset();
	Pass = {};
	ReturnPoint.Reset();
	Remaining = 0.f;
	if (Profile)
	{
		for (int32 I = 0; I < 2; ++I) Pose[I] = Home(I);
		for (auto& Part : Meshes) Part->SetVisibility(!OwnerCombat || !OwnerCombat->Health->IsDead());
	}
}

FTransform UGhostOrbitBladeComponent::Home(int32 Side) const
{
	const float S = Side ? 1.f : -1.f;
	const float T = GetWorld()->GetTimeSeconds()*2.8f + S;
	const FVector Offset(-37.f + 8.f*FMath::Sin(T), S*(Profile->OrbitRadius + 5.f*FMath::Cos(T)), 48.f + 7.f*FMath::Sin(T));
	const auto& Root = GetOwner()->GetActorTransform();
	return FTransform(Root.GetRotation()*FRotator(-64., S*105., S*72.).Quaternion(), Root.TransformPositionNoScale(Offset));
}

void UGhostOrbitBladeComponent::Present()
{
	for (int32 I=0; I<Meshes.Num(); ++I) Meshes[I]->SetWorldTransform(Pose[I]);
	if (FX)
	{
		const bool bCut = Pass.Window != INDEX_NONE && Pass.Progress < 1.f &&
			(bLeaving || (OwnerCombat && OwnerCombat->Active && OwnerCombat->AttackSerial == Pass.Serial));
		FX->Update(Pose[0],Pose[1],bCut,bCut && Pass.bRecall,HasAnchor() && Remaining <= .5f);
	}
}

void UGhostOrbitBladeComponent::PoseExecution(const FTransform& Left, const FTransform& Right, float Weight, bool bReturn)
{
	if (!Profile || !UGhostExecutionComponent::Occupied(GetOwner())) return;
	if (!bExecutionPose)
	{
		ResetBlades();
		if (!Profile) return;
		bExecutionPose = true;
	}
	Pose[0].Blend(Home(0),Left,Weight);
	Pose[1].Blend(Home(1),Right,Weight);
	for (int32 I=0; I<Meshes.Num(); ++I) Meshes[I]->SetWorldTransform(Pose[I]);
	if (FX) FX->Update(Pose[0],Pose[1],Weight>.01f,Weight>.01f && bReturn,false);
}

void UGhostOrbitBladeComponent::EndExecutionPose()
{
	if (!bExecutionPose) return;
	ResetBlades();
	if (Profile) Present();
}

void UGhostOrbitBladeComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	if (!Profile || !OwnerCombat || bExecutionPose) return;
	if (bLeaving)
	{
		if (Pass.Progress >= 1.f || UGhostExecutionComponent::Occupied(GetOwner()) || OwnerCombat->Health->IsDead())
		{
			ResetBlades(!OwnerCombat->Health->IsDead() && !UGhostExecutionComponent::Occupied(GetOwner()));
			return;
		}
		const float First = Pass.Progress;
		const float Span = Delta*ReleasedRate;
		auto* Resolver = GetWorld()->GetSubsystem<UGhostClashSubsystem>();
		if (Resolver && Span > 0.f)
			Advance(First, FMath::Min(1.f,First+Span), Released, ReleasedMove,
				[&](const FGhostHitContext& Contact, float Time, FVector)
				{
					if (!Resolved.Contains(Contact.Victim.Get()))
						Resolver->QueueBlade(*this,Contact,Pass.Serial,(Time-First)/Span);
				});
		return;
	}
	if (OwnerCombat->IsFrozen() || OwnerCombat->Health->IsDead()) return;
	if (FX) FX->Windup(OwnerCombat->Active,OwnerCombat->Target.Get(),OwnerCombat->AttackSerial,OwnerCombat->Frame);
	const bool bPlaying = Pass.Window != INDEX_NONE && Pass.Serial == OwnerCombat->AttackSerial && OwnerCombat->Active;
	if (!bPlaying || Pass.Progress >= 1.f)
	{
		if (HasAnchor())
		{
			const auto* Active = OwnerCombat->Active;
			const bool bCommitted = Active && (Active->Action == EGhostAction::Charge ||
				Active->Hits.ContainsByPredicate([](const auto& H){ return H.bGravityBurst; }));
			if (!bCommitted) Remaining = FMath::Max(0.f, Remaining - Delta);
			for (const auto& P : Pose)
				if (FVector::DistSquared(P.GetLocation(),GetOwner()->GetActorLocation()) > FMath::Square(Profile->Leash))
					Remaining = 0.f;
		}
		if (!HasAnchor())
			for (int32 I=0; I<2; ++I)
				Pose[I].Blend(Pose[I], Home(I), 1.f - FMath::Exp(-Delta*24.f));
	}
	Present();
}

void UGhostOrbitBladeComponent::Plan(const FGhostMoveDefinition& Move, int32 Window, ACharacter* Aim)
{
	using namespace GhostOrbit;
	const auto Kind = Move.Hits[Window].Orbit;
	Pass.Window = Window;
	Pass.Serial = OwnerCombat->AttackSerial;
	Pass.bRecall = IsRecall(Kind);
	Pass.bReturnHome = Pass.bRecall || Kind == Path::Guard;
	Pass.Progress = 0.f;
	const FVector Origin = GetOwner()->GetActorLocation();
	const FVector End = ReturnPoint.Get(Origin);
	const FVector ToAim = IsValid(Aim) ? Aim->GetActorLocation()-Origin : FVector::ZeroVector;
	// A moving target must not steer a planted return while the heavy input is buffered or held.
	const bool bFromAnchor = HasAnchor() && Kind != Path::Surge;
	const FVector F = Pass.bRecall && bFromAnchor
		? ((Anchor(0)+Anchor(1))*.5-End).GetSafeNormal2D(UE_SMALL_NUMBER, Pose[0].GetRotation().GetForwardVector())
		: ToAim.GetSafeNormal2D(UE_SMALL_NUMBER, GetOwner()->GetActorForwardVector());
	const FVector R = FVector::UpVector.Cross(F);
	const double Limit = Move.Distance > 0 ? Profile->DashReach : Profile->Reach;
	const double Range = FMath::Clamp(IsValid(Aim) ? ToAim.Size2D() : Limit-Profile->Behind, 68., Limit);
	const double Height = FMath::Clamp(ToAim.Z,-95.,95.);
	const FVector Target = Origin + F*Range + FVector::UpVector*(Height+15.);
	const bool bFallback = Pass.bRecall && !bFromAnchor;
	// Assign opposite lanes as a pair even when strafing past both anchors.
	const bool bSwapped = bFromAnchor && (Anchor(0)-Anchor(1)).Dot(R) > 0.;
	for (int32 I=0; I<2; ++I)
	{
		auto& Keys = Pass.Poses[I];
		Keys.Reset(Segments+1);
		const double Side = I ? 1. : -1.;
		const FVector Start = Pose[I].GetLocation();
		const double Sign = bSwapped ? -Side : Side;
		const FVector Dock = Target + F*Profile->Behind - R*(Sign*Profile->Spread) + FVector::UpVector*(Side*19.);
		const FVector Return = End + R*(Sign*(bFallback ? 38. : -38.)) + FVector::UpVector*25.;
		const UCurveFloat* Curve = Pass.bRecall ? Profile->Inbound : Profile->Outbound;
		bool bBlocked = false;
		for (int32 J=0; J<=Segments; ++J)
		{
			const float Time = float(J)/Segments;
			const double U = Curve ? FMath::Clamp(Curve->GetFloatValue(Time),0.f,1.f) : Time;
			const double Wave = FMath::Sin(UE_DOUBLE_PI*U);
			FVector P;
			if (Pass.bRecall)
			{
				// A tap without a planted blade folds the outbound and return arcs into one cut.
				P = bFallback && U<.36 ? FMath::Lerp(Start,Dock,U/.36)
					: FMath::Lerp(bFallback ? Dock : Start, Return, bFallback ? (U-.36)/.64 : U);
				if (Kind == Path::Lift) P.Z += 55.*FMath::Sin(UE_DOUBLE_PI*(2.*U-1.))*Wave;
				if (Kind == Path::Crush) P.Z += 41.*Wave;
			}
			else if (Kind == Path::Guard)
			{
				const double Angle = 2.*UE_DOUBLE_PI*U;
				const FVector Around = Origin + Side*Profile->GuardRadius*(R*FMath::Cos(Angle)+F*FMath::Sin(Angle));
				P = FMath::Lerp(Start, Around, FMath::Min(U*5.,1.));
			}
			else
			{
				P = FMath::Lerp(Start,Dock,U);
				if (bFromAnchor) P -= F*(Profile->Behind*Wave);
				if (Kind == Path::Wheel || Kind == Path::Split)
				{
					const double Angle = (Kind == Path::Wheel ? 2. : 1.)*UE_DOUBLE_PI*U;
					P += Wave*Sign*(R*FMath::Cos(Angle)*97. + F*FMath::Sin(Angle)*54.);
				}
				else P.Z += Side*28.*Wave;
			}
			if (J==0) { Keys.Add(Pose[I]); continue; }
			if (bBlocked) { Keys.Add(FTransform(Keys.Last())); continue; }
			FHitResult Stop;
			const FVector Previous = Keys.Last().GetLocation();
			if (Barrier(*GetOwner(),Previous,P,9.f,Stop))
			{
				P = Stop.Location;
				bBlocked = true;
			}
			const FRotator Rotation(21.*Side*Wave, F.Rotation().Yaw + Side*(70.+205.*U), Side*Profile->Roll*Wave);
			Keys.Add(FTransform(Rotation, P));
		}
	}
	Remaining = 0.f;
}

void UGhostOrbitBladeComponent::Sample(const FGhostMoveDefinition& Move, int32 Window, float From, float To,
	ACharacter* Aim, TFunctionRef<void(const FGhostHitContext&, float, FVector)> Collect)
{
	if (!Profile || !OwnerCombat) return;
	const auto& Hit = Move.Hits[Window];
	if (Pass.Serial != OwnerCombat->AttackSerial || Pass.Window != Window) Plan(Move, Window, Aim);
	const float Span = Hit.End+1.f-Hit.Start;
	const float First = FMath::Clamp((From-Hit.Start)/Span,0.f,1.f);
	const float Last = FMath::Clamp((To-Hit.Start)/Span,0.f,1.f);
	Advance(First, Last, Hit, Move.ID, [&](const FGhostHitContext& C, float T, FVector Point)
	{
		Collect(C, FMath::Clamp((Hit.Start+T*Span-From)/FMath::Max(To-From,.001f),0.f,1.f),Point);
	});
	if (Last>=1.f && !Pass.bReturnHome) Remaining = Profile->HoldSeconds;
}

void UGhostOrbitBladeComponent::Advance(float First, float Last, const FGhostHitWindow& Hit, FName ID,
	TFunctionRef<void(const FGhostHitContext&, float, FVector)> Collect)
{
	using namespace GhostOrbit;
	const auto* PC = GetWorld()->GetFirstPlayerController();
	const bool bDebug = PC && PC->GetHUD() && PC->GetHUD()->ShouldDisplayDebug(TEXT("GhostCombat"));
	FCollisionQueryParams Query(SCENE_QUERY_STAT(OrbitSweep), false, GetOwner());
	for (int32 I=0; I<2; ++I)
	{
		const auto& Keys = Pass.Poses[I];
		auto Before = Evaluate(Keys,First);
		for (int32 K = FMath::FloorToInt(First*Segments); K<Segments && float(K)/Segments<Last; ++K)
		{
			const float A = FMath::Max(First,float(K)/Segments);
			const float B = FMath::Min(Last,float(K+1)/Segments);
			const FTransform After = Evaluate(Keys,B);
			for (int32 Part=-2; Part<=2; ++Part)
			{
				const FVector Offset(Part*.5f*Profile->HalfBlade,0,0);
				const FVector P = Before.TransformPosition(Offset);
				const FVector Q = After.TransformPosition(Offset);
				if (bDebug) DrawDebugLine(GetWorld(),P,Q,FColor::Cyan,false,.12f);
				TArray<FHitResult> Results;
				GetWorld()->SweepMultiByObjectType(Results,P,Q,FQuat::Identity,FCollisionObjectQueryParams(ECC_Pawn),
					FCollisionShape::MakeSphere(Hit.Radius),Query);
				for (const auto& Result : Results)
				{
					auto* Other = Cast<ACharacter>(Result.GetActor());
					if (!Other || (!bLeaving && OwnerCombat->Trace->HasResolved(Pass.Window, Other))) continue;
					FCollisionQueryParams LOS = Query;
					LOS.AddIgnoredActor(Other);
					if (GetWorld()->LineTraceTestByChannel(Before.GetLocation(),Other->GetActorLocation(),ECC_Visibility,LOS)) continue;
					FGhostHitContext Contact;
					Contact.Attacker = GetOwner();
					Contact.Victim = Other;
					Contact.MoveID = ID;
					Contact.HitIndex = Pass.Window;
					Contact.SourceBone = Hit.Bone;
					Contact.AttackDirection = (Other->GetActorLocation()-GetOwner()->GetActorLocation()).GetSafeNormal2D();
					Contact.SlashDirection = (Q-P).GetSafeNormal(UE_SMALL_NUMBER, Contact.AttackDirection);
					Contact.ImpactNormal = Result.ImpactNormal;
					Contact.ImpactPoint = Result.bStartPenetrating ? P : FVector(Result.ImpactPoint);
					Collect(Contact,FMath::Lerp(A,B,Result.Time),Contact.ImpactPoint);
				}
			}
			Before = After;
		}
		Pose[I] = Evaluate(Keys,Last);
	}
	Pass.Progress = Last;
	Present();
}

bool UGhostOrbitBladeComponent::IsRecalling() const
{
	return Profile && !bLeaving && OwnerCombat && OwnerCombat->Active && Pass.bRecall && Pass.Progress < 1.f &&
		OwnerCombat->AttackSerial == Pass.Serial && OwnerCombat->Active->Hits.IsValidIndex(Pass.Window);
}

void UGhostOrbitBladeComponent::LeaveFighter()
{
	if (!IsRecalling()) return;
	// Let the detached meshes finish the same visible stroke. They have lost
	// the owner's focus and can no longer continue priming the release.
	if (FX) FX->Windup(nullptr,nullptr,Pass.Serial,0.f);
	const auto& M = *OwnerCombat->Active;
	Released = M.Hits[Pass.Window];
	Released.bGravityBurst = Released.bCanClash = Released.bCanBeClashed = false;
	ReleasedMove = M.ID;
	ReleasedRate = M.FPS()*M.Rate / (Released.End+1.f-Released.Start);
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
		if (OwnerCombat->Trace->HasResolved(Pass.Window,*It)) Resolved.Add(*It);
	bLeaving = true;
}

void UGhostOrbitBladeComponent::ResolveDetached(const FGhostHitContext& Contact, uint32 Serial)
{
	if (!bLeaving || Serial != Pass.Serial || Resolved.Contains(Contact.Victim.Get())) return;
	const bool bFirst = Resolved.IsEmpty();
	Resolved.Add(Contact.Victim.Get());
	const uint32 Encounter = OwnerCombat->ResetSerial;
	if (OwnerCombat->ApplyHit(Contact,Released,Serial,bFirst,true) && FX && OwnerCombat->ResetSerial == Encounter)
		FX->Impact(Contact.ImpactPoint,false,Contact.SlashDirection,false);
}

void UGhostOrbitBladeComponent::Confirm(const FGhostHitContext& Contact, const FGhostHitWindow& Cut)
{
	// Capture the initiating victim before any secondary hit can move or destroy it.
	const FVector Center = Contact.Victim->GetActorLocation();
	const uint32 Encounter = OwnerCombat->ResetSerial;
	const bool bReady = Cut.bGravityBurst && BurstSerial != Pass.Serial;
	const bool bBurst = bReady && UGhostGravityMarkComponent::Burst(*OwnerCombat,Contact,Cut);
	if (OwnerCombat->ResetSerial != Encounter) return;
	if (bBurst) BurstSerial = Pass.Serial;
	if (Cut.bGravityBurst && Pass.bRecall && !bLeaving)
	{
		if (auto* Briar = GetOwner()->FindComponentByClass<UGhostBriarComponent>())
			Briar->Recall(*OwnerCombat, Contact);
		if (OwnerCombat->ResetSerial != Encounter) return;
	}
	const bool bHeavy = Cut.Presentation && (Cut.Presentation->Cue.bHeavy || Cut.Presentation->Cue.bCounter);
	if (FX) FX->Impact(bBurst ? Center : Contact.ImpactPoint,bBurst,Contact.SlashDirection,bHeavy);
}
