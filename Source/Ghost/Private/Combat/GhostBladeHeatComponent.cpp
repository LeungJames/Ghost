#include "Combat/GhostBladeHeatComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "ProceduralMeshComponent.h"
#include "Misc/App.h"

UGhostBladeHeatComponent::UGhostBladeHeatComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UGhostBladeHeatComponent::BeginCharge()
{
	if (FApp::CanEverRender()) SetComponentTickEnabled(true);
}

void UGhostBladeHeatComponent::Reset()
{
	Waves.Reset();
	Afterglows.Reset();
	if (Surface) Surface->ClearAllMeshSections();
	if (Radiance) Radiance->SetVisibility(false);
	SetComponentTickEnabled(false);
}

void UGhostBladeHeatComponent::Fire(UGhostCombatComponent& C, const FGhostHitWindow& Hit)
{
	FGhostWave& Wave = Waves.AddDefaulted_GetRef();
	Wave.Pos = C.Character->GetActorLocation();
	Wave.Direction = C.AttackDirection.GetSafeNormal2D(UE_SMALL_NUMBER,C.Character->GetActorForwardVector());
	Wave.ID = C.Playing.ID;
	Wave.Serial = C.AttackSerial;
	Wave.Payload = Hit;
	Wave.Width = Hit.Radius;
	Wave.Remaining = C.Playing.WaveRange;
	SetComponentTickEnabled(true);
}

void UGhostBladeHeatComponent::TickComponent(float Delta, ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	auto* C = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (!C || C->Health->IsDead()) return Reset();
	// Walls clip the travelling crescent. Pawns are separately swept and deduplicated, including at the hilt.
	FCollisionQueryParams Walls(SCENE_QUERY_STAT(GhostWaveWall),false,GetOwner());
	if (!Waves.IsEmpty())
		for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It) Walls.AddIgnoredActor(*It);
	for (int32 I=Waves.Num()-1; I>=0; --I)
	{
		auto& Wave = Waves[I];
		const float Step = FMath::Min(Wave.Remaining,Delta*Wave.Payload.ProjectileSpeed);
		const FVector To = Wave.Pos+Wave.Direction*Step;
		FHitResult Wall;
		const FQuat Facing = Wave.Direction.Rotation().Quaternion();
		const bool bWall = GetWorld()->SweepSingleByChannel(Wall,Wave.Pos,To,Facing,ECC_Visibility,
			FCollisionShape::MakeBox(FVector(6,Wave.Width*.88,35)),Walls);
		const FVector End = bWall ? FVector(Wall.Location) : To;
		TArray<FHitResult> Hits;
		GetWorld()->SweepMultiByObjectType(Hits,Wave.Pos,End,Facing,FCollisionObjectQueryParams(ECC_Pawn),
			FCollisionShape::MakeBox(FVector(14,Wave.Width,54)),FCollisionQueryParams(SCENE_QUERY_STAT(GhostWave),false,GetOwner()));
		for (auto& H : Hits)
		{
			auto* Enemy = Cast<AGhostEnemyCharacter>(H.GetActor());
			if (!Enemy || Wave.Victims.Contains(Enemy) ||
				GetWorld()->LineTraceTestByChannel(Wave.Pos,Enemy->GetActorLocation(),ECC_Visibility,Walls)) continue;
			Wave.Victims.Add(Enemy);
			FGhostHitContext Contact;
			Contact.Attacker = C->Character;
			Contact.Victim = Enemy;
			Contact.MoveID = Wave.ID;
			Contact.HitIndex = 0;
			Contact.SourceBone = TEXT("hand_r");
			Contact.ImpactPoint = H.bStartPenetrating ? Enemy->GetActorLocation() : FVector(H.ImpactPoint);
			Contact.ImpactNormal = -Wave.Direction;
			Contact.AttackDirection = Wave.Direction;
			Contact.SlashDirection = FVector::UpVector.Cross(Wave.Direction);
			Contact.HitBone = Enemy->GetMesh()->FindClosestBone(Contact.ImpactPoint);
			const uint32 ResetSerial = C->ResetSerial;
			const auto Payload = Wave.Payload;
			const bool bApplied = C->ApplyHit(Contact,Payload,Wave.Serial,!Wave.bHit);
			if (C->ResetSerial != ResetSerial || !Waves.IsValidIndex(I)) return;
			Wave.bHit |= bApplied;
		}
		Wave.Pos = End;
		Wave.Travel += Step;
		Wave.Remaining -= Step;
		if (bWall || Wave.Remaining<=0.f)
		{
			if (FApp::CanEverRender())
			{
				Afterglows.Add({End,Wave.Direction,Wave.Travel,Wave.Width,
					Wave.ID==TEXT("Katana.FullWave"),GetWorld()->GetAudioTimeSeconds()});
			}
			Waves.RemoveAtSwap(I);
		}
	}
	const bool bAnimating = FApp::CanEverRender() && Draw(*C);
	if (Waves.IsEmpty() && !bAnimating) SetComponentTickEnabled(false);
}
