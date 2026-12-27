#include "Combat/GhostBladeHeatComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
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

int32 UGhostBladeHeatComponent::Cells() const
{
	const auto* Lab = GhostPractice::Active(GetWorld());
	return Lab && Lab->bHeat ? 3 : Energy;
}

int32 UGhostBladeHeatComponent::Award(float ErrorSeconds)
{
	const float Error = FMath::Abs(ErrorSeconds);
	return Error <= .035f ? 3 : Error <= .075f ? 2 : Error <= .120f ? 1 : 0;
}

float UGhostBladeHeatComponent::Pulse() const
{
	return 1.f-FMath::SmoothStep(.038f,.23f,float(GetWorld()->GetAudioTimeSeconds()-IgnitedAt));
}

void UGhostBladeHeatComponent::Ignite()
{
	auto* C = GetOwner()->FindComponentByClass<UGhostCombatComponent>();
	if (!C || !C->Active || C->Active->BeatFrame<0 || C->IsStunned() || bAttempted || PressFrame==GFrameCounter) return;
	PressFrame = GFrameCounter;
	bAttempted = true;
	const auto& M = *C->Active;
	const int32 Gain = Award((C->Frame-M.BeatFrame)/(M.FPS()*M.Rate));
	Energy = FMath::Min(3,Energy+Gain);
	if (Gain)
	{
		IgnitedAt = GetWorld()->GetAudioTimeSeconds();
		if (FApp::CanEverRender()) SetComponentTickEnabled(true);
	}
	GhostFeedback::Sound(GetOwner(),Gain ? TEXT("MorphFire") : TEXT("MorphIce"),
		GetOwner()->GetActorLocation(),Gain ? .5f : .15f,.74f+.17f*Gain);
}

void UGhostBladeHeatComponent::Open(const FGhostMoveDefinition& Move, bool bCarry)
{
	bAttempted = Move.BeatFrame < 0;
	bSpent = bCarry;
	if (!bCarry) Level = 0;
	if (Move.ID == TEXT("Katana.Charge") && FApp::CanEverRender()) SetComponentTickEnabled(true);
}

void UGhostBladeHeatComponent::Close()
{
	bAttempted = true;
	Level = 0;
}

void UGhostBladeHeatComponent::Reset()
{
	Close();
	Energy = 0;
	PressFrame = MAX_uint64;
	IgnitedAt = -2.;
	Waves.Reset();
	Afterglows.Reset();
	if (Surface) Surface->ClearAllMeshSections();
	if (Radiance) Radiance->SetVisibility(false);
	SetComponentTickEnabled(false);
}

void UGhostBladeHeatComponent::Advance(UGhostCombatComponent& C)
{
	auto& M = C.Playing;
	if (M.CommitFrame<0 || C.Frame < M.CommitFrame) return;
	if (!bSpent)
	{
		bSpent = true;
		Level = M.bSpendAll ? Cells() : FMath::Min(Cells(),1);
		Energy = FMath::Max(0,Energy-Level);
	}
	if (!Level) return;
	for (auto& Hit : M.Hits)
	{
		if (Hit.Ignition) continue;
		Hit.Ignition = Level;

		Hit.Damage *= 1.f + .15f*Level;
		if (M.bSpendAll && Hit.PoiseDamage>=0.f) Hit.PoiseDamage *= 1.f+.10f*Level;
		Hit.PresentationScale *= 1.f+.12f*Level;
	}
}

void UGhostBladeHeatComponent::Fire(UGhostCombatComponent& C, const FGhostHitWindow& Hit)
{
	FGhostWave& Wave = Waves.AddDefaulted_GetRef();
	Wave.Pos = C.Character->GetActorLocation();
	Wave.Direction = C.AttackDirection.GetSafeNormal2D(UE_SMALL_NUMBER,C.Character->GetActorForwardVector());
	Wave.ID = C.Playing.ID;
	Wave.Serial = C.AttackSerial;
	Wave.Payload = Hit;
	Wave.Width = Hit.Radius + Hit.Ignition*12.f;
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
				Afterglows.Add({End,Wave.Direction,Wave.Travel,Wave.Width,Wave.Payload.Ignition,
					Wave.ID==TEXT("Katana.FullWave"),GetWorld()->GetAudioTimeSeconds()});
			}
			Waves.RemoveAtSwap(I);
		}
	}
	const bool bAnimating = FApp::CanEverRender() && Draw(*C);
	if (Waves.IsEmpty() && !bAnimating) SetComponentTickEnabled(false);
}
