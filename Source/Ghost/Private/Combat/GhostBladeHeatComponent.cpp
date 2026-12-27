#include "Combat/GhostBladeHeatComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "../Feedback/GhostSurfaceBatch.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

UGhostBladeHeatComponent::UGhostBladeHeatComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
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
	if (Gain) IgnitedAt = GetWorld()->GetAudioTimeSeconds();
	GhostFeedback::Sound(GetOwner(),Gain ? TEXT("MorphFire") : TEXT("MorphIce"),
		GetOwner()->GetActorLocation(),Gain ? .5f : .15f,.74f+.17f*Gain);
}

void UGhostBladeHeatComponent::Open(const FGhostMoveDefinition& Move, bool bCarry)
{
	bAttempted = Move.BeatFrame < 0;
	bSpent = bCarry;
	if (!bCarry) Level = 0;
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
	if (Surface) Surface->ClearAllMeshSections();
	SetComponentTickEnabled(false);
}

void UGhostBladeHeatComponent::Advance(UGhostCombatComponent& C)
{
	auto& M = C.Playing;
	if (M.CommitFrame<0 || C.Frame < M.CommitFrame) return;
	if (!bSpent)
	{
		bSpent = true;
		Level = M.bSpendAll ? Energy : FMath::Min(Energy,1);
		Energy -= Level;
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
		if (bWall || Wave.Remaining<=0.f) Waves.RemoveAtSwap(I);
	}
	if (FApp::CanEverRender()) Draw();
	if (!Waves.Num()) SetComponentTickEnabled(false);
}

void UGhostBladeHeatComponent::Draw()
{
	if (!Surface && Waves.IsEmpty()) return;
	if (!Surface)
	{
		auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr,TEXT("/Game/Combat/Data/DA_KatanaMoveSet.DA_KatanaMoveSet"));
		if (!Set) return;
		Surface = NewObject<UProceduralMeshComponent>(GetOwner(),NAME_None,RF_Transient);
		Surface->SetCastShadow(false);
		Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Surface->SetCanEverAffectNavigation(false);
		Surface->SetMaterial(0,Set->Style.Slash);
		Surface->SetMaterial(1,Set->Style.Glow);
		Surface->RegisterComponent();
	}
	if (!Waves.Num()) { Surface->ClearAllMeshSections(); return; }
	GhostSlash::FBatch Ink, Light;
	for (const auto& Wave : Waves)
	{
		const bool bFire = Wave.Payload.Ignition>0;
		const FVector X = Wave.Direction;
		const FVector Y = FVector::UpVector.Cross(X);
		const FVector Span = (Y+FVector::UpVector*.34).GetSafeNormal();
		const FLinearColor Tint = bFire ? FLinearColor(1.f,.087f,.002f) : FLinearColor(.012f,.56f,1.f);
		for (int I=0; I<=48; ++I)
		{
			const float U = I/24.f-1.f, Weight = 1.f-U*U;
			const FVector P = Wave.Pos+Span*(U*Wave.Width)-X*(U*U*Wave.Width*.55);
			const float Flicker = FMath::Sin(Wave.Travel*.12f+I*2.6f);
			const float Depth = Weight*(76+26*Flicker);
			Ink.Point(P-X*Depth,Tint,0);
			Ink.Point(P-X*Depth*.55,bFire ? FLinearColor(.024f,0,0) : Tint*.32f,Weight*.82f);
			Ink.Point(P-X*6,Tint,Weight);
			Ink.Point(P,FLinearColor::White,Weight);
			Light.Point(P-X*Depth*.82,Tint,0);
			Light.Point(P-X*8,Tint,Weight*.82f);
			Light.Point(P,FLinearColor::White,Weight);
			Light.Point(P+X*9,Tint,0);
			if (I) { Ink.Bridge(4); Light.Bridge(4); }
			if (I%2 && GhostFeedback::ParticleScale()>0)
				Light.Star(P-X*Depth,X*(Depth*.51),Span*4,Tint,Weight*.74f);
		}
	}
	Ink.Apply(Surface,0);
	Light.Apply(Surface,1);
}
