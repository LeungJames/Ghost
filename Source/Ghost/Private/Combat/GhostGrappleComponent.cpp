#include "Combat/GhostGrappleComponent.h"

#include "Characters/GhostCharacter.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostThreat.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "../Feedback/GhostSurfaceBatch.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

float UGhostGrappleComponent::Cooldown() const
{
	return FMath::Max(0.f,float(Ready-GetWorld()->GetTimeSeconds()));
}

bool UGhostGrappleComponent::TryLaunch()
{
	auto* C = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	const auto* Party = GetOwner()->FindComponentByClass<UGhostPartyComponent>();
	if (Pulling() || !C || !C->Targeting || C->IsFrozen() || C->IsStunned() || (Party && Party->IsMage()) ||
		UGhostExecutionComponent::Occupied(GetOwner())) return false;
	if (C->Active && (C->Active->bUninterruptible || C->Active->LinkFrom < 0 || C->Frame < C->Active->LinkFrom)) return false;
	const bool bAir = C->Movement->IsFalling();
	if (bAir ? bAirSpent : Cooldown()>0.f) return false;
	auto* Hero = C->Character.Get();
	auto* Other = C->Targeting->SelectTarget(Hero->GetControlRotation().Vector(),false,C->Target.Get(),Range);
	if (!Other || FGhostThreat::IsSpecialAttack(Other) || UGhostExecutionComponent::Protected(Other)) return false;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = ImmuneUntil.CreateIterator(); It; ++It)
		if (!It.Key().IsValid() || It.Value() <= Now) It.RemoveCurrent();
	if (ImmuneUntil.Contains(Other)) return false;
	bPullSelf = Other->FindComponentByClass<UGhostPoiseComponent>() != nullptr;
	const FVector Aim = (Other->GetActorLocation()-Hero->GetActorLocation()).GetSafeNormal2D();
	Stop = bPullSelf ? Hero->GetSimpleCollisionRadius()+Other->GetSimpleCollisionRadius()+FMath::Max(12.f,C->SelectedSet()->ChaseGap) : 120.f;
	if (Hero->GetDistanceTo(Other)<Stop-15.f || Aim.IsNearlyZero()) return false;
	C->FinishMove(false);
	C->Pending = {};
	C->ClearCounter();
	C->ResetDirection();
	C->bShootDown = false;
	C->Target = Other;
	C->Movement->StopMovementImmediately();
	Hero->SetActorRotation(Aim.Rotation());
	Elapsed = 0.f;
	bCaught = false;
	Target = Other;
	Duration = .12f + FMath::Clamp((Hero->GetDistanceTo(Other)-Stop)/3100.f,.115f,.48f);
	if (bAir)
	{
		bAirSpent = true;
		C->SetHang(Duration);
	}
	else Ready = Now+GroundDelay;
	GhostFeedback::Sound(Hero,TEXT("MorphIce"),Hero->GetActorLocation(),.54f,.74f);
	return true;
}

void UGhostGrappleComponent::Cancel()
{
	if (!Pulling()) return;
	if (Surface) Surface->ClearAllMeshSections();
	Duration = 0.f;
	Target.Reset();
}

void UGhostGrappleComponent::Reset()
{
	Cancel();
	Ready = 0.;
	bAirSpent = false;
	ImmuneUntil.Reset();
}

void UGhostGrappleComponent::Advance(UGhostCombatComponent& C, float Delta)
{
	auto* Other = Target.Get();
	auto* Enemy = Other ? Other->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	auto* Hero = C.Character.Get();
	auto Abort = [&] { Cancel(); C.SetHang(0.f); };
	if (!Enemy || FGhostThreat::IsSpecialAttack(Other) || Enemy->Health->IsDead() || UGhostExecutionComponent::Protected(Other) ||
		C.IsStunned() || Hero->GetDistanceTo(Other)>Range+50.f ||
		(C.Targeting->GetLockedTarget() && C.Targeting->GetLockedTarget()!=Other)) return Abort();
	FCollisionQueryParams Q(SCENE_QUERY_STAT(GhostChainLOS),false,Hero);
	Q.AddIgnoredActor(Other);
	if (GetWorld()->LineTraceTestByChannel(Hero->GetActorLocation(),Other->GetActorLocation(),ECC_Visibility,Q)) return Abort();
	Elapsed += Delta;
	if (FApp::CanEverRender()) Draw(*Hero,*Other);
	if (Elapsed < .12f) return;
	const bool bAir = C.Movement->IsFalling();
	if (!bCaught)
	{
		bCaught = true;
		if (!bPullSelf)
		{
			ImmuneUntil.Add(Other,GetWorld()->GetTimeSeconds()+Resistance);
			Enemy->InterruptMove();
			Enemy->Movement->StopMovementImmediately();
			Enemy->StunRemaining = FMath::Max(Enemy->StunRemaining,Duration+.08f);
			if (bAir || Enemy->Movement->IsFalling())
			{
				Enemy->Movement->SetMovementMode(MOVE_Falling);
				Enemy->SetHang(Duration);
			}
		}
	}
	auto& Mover = bPullSelf ? *Hero : *Other;
	FVector Gap = Other->GetActorLocation()-Hero->GetActorLocation()-Hero->GetActorForwardVector()*Stop;
	if (!bAir && (bPullSelf || !Enemy->Movement->IsFalling())) Gap.Z = 0.;
	if (bPullSelf && bAir) Gap.Z = FMath::Min(0.,Gap.Z);
	const FVector Step = Gap*(bPullSelf ? 1. : -1.)*FMath::Min(1.f,Delta/FMath::Max(.001f,Duration-Elapsed+Delta));
	if (!UGhostApproachComponent::SafeStep(Mover,Step,Mover.GetCharacterMovement()->IsMovingOnGround())) return Abort();
	if (Elapsed < Duration) return;
	Cancel();
	if (bAir)
	{
		C.SetHang(.19f);
		if (!bPullSelf) Enemy->SetHang(.22f);
	}
	GhostFeedback::Sound(Hero,TEXT("MorphIce"),Mover.GetActorLocation(),.45f,1.16f);
}

void UGhostGrappleComponent::Draw(ACharacter& Hero,ACharacter& Other)
{
	if (!Surface)
	{
		Surface = NewObject<UProceduralMeshComponent>(&Hero,NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCanEverAffectNavigation(false);
		Surface->RegisterComponent();
		const auto& Style = Hero.FindComponentByClass<UGhostCombatComponent>()->MoveSet->Style;
		Surface->SetMaterial(0,Style.Slash);
		Surface->SetMaterial(1,Style.Glow);
	}
	GhostSlash::FBatch Ink, Glow;
	const FVector Start = Hero.GetMesh()->GetSocketLocation(TEXT("hand_l"));
	const FVector End = FMath::Lerp(Start,UGhostTargetingComponent::AimPoint(Other), FMath::Clamp(Elapsed/.12f,0.f,1.f));
	const FVector Dir = (End-Start).GetSafeNormal();
	const FVector Normal = Hero.GetActorRightVector();
	const FVector Up = Dir.Cross(Normal);
	const int32 N = FMath::Clamp(FMath::CeilToInt((End-Start).Size()/13.),1,132);
	const FLinearColor Pale(.68f,.91f,1.f), Iron(.025f,.034f,.057f);
	for (int32 I=0; I<N; ++I)
	{
		const float T = (I+.5f)/N;
		const FVector At = FMath::Lerp(Start,End,T)-Up*(FMath::Sin(T*UE_PI)*(6.f+12.f*(1.f-FMath::Min(1.f,Elapsed/.18f))));
		const FVector Y = (I%2 ? Normal : Up);
		for (int32 J=0; J<=12; ++J)
		{
			const float Angle = UE_TWO_PI*J/12.f;
			const FVector Edge = Dir*(FMath::Cos(Angle)*9.)+Y*(FMath::Sin(Angle)*4.5);
			Ink.Point(At+Edge*.48,Iron,.96f);
			Ink.Point(At+Edge,Iron,1.f);
			Ink.Point(At+Edge*1.12,Pale,.94f);
			if (J) Ink.Bridge(3);
		}
	}
	for (float S : {-1.f,1.f})
	{
		const FVector Hook = End+Normal*(S*12)-Dir*9.;
		Glow.Star(Hook,Dir*24+Normal*(S*14),Up*7,Pale,1.f);
		Glow.Star(Hook+Dir*13,Dir*9-Normal*(S*10),Up*6,Pale,1.f);
	}
	Glow.Halo(End,Normal*28,Up*28,Pale,.84f);
	Ink.Apply(Surface,0);
	Glow.Apply(Surface,1);
}
