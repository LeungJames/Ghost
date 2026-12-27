#include "Combat/GhostExecutionComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostBossCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Animation/AnimSequence.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

const FGhostExecutionSegment* FGhostExecutionTrack::Segment(float Time) const
{
	for (int32 I = Segments.Num()-1; I >= 0; --I)
		if (Time >= Segments[I].Begin) return &Segments[I];
	return nullptr;
}

FVector FGhostExecutionTrack::Position(float Time) const
{
	if (Root.IsEmpty()) return FVector::ZeroVector;
	const float Key = FMath::Clamp(Time, 0.f, float(Root.Num()-1));
	const int32 I = FMath::FloorToInt(Key);
	return FMath::Lerp(Root[I], Root[FMath::Min(I+1, Root.Num()-1)], Key-I);
}

bool FGhostExecutionScene::IsComplete() const
{
	auto Valid = [this](const FGhostExecutionTrack& Track)
	{
		if (!Track.Root.IsEmpty() && Track.Root.Num() != LastFrame+1) return false;
		int32 Next = 0;
		for (const auto& S : Track.Segments)
		{
			if (!S.Clip || S.Begin != Next || S.End <= S.Begin || S.FirstKey < 0 ||
				S.LastKey < S.FirstKey || S.LastKey >= S.Clip->GetNumberOfSampledKeys()) return false;
			Next = S.End;
		}
		return Next == LastFrame;
	};
	for (const FIntPoint& Sweep : Swings)
		if (Sweep.X < 0 || Sweep.Y <= Sweep.X || Sweep.Y > LastFrame) return false;
	return !ID.IsNone() && KillFrame > 0 && LastFrame > KillFrame && PlayRate > 0.f &&
		(MatchFrame == 0 || (MatchFrame > 0 && Hero.Root.IsValidIndex(MatchFrame))) &&
		Valid(Hero) && Valid(Victim) && (Style != EGhostExecutionStyle::Paired ||
		(StartGap > 0 && MatchFrame > 0 && MatchFrame < KillFrame && !Hero.Root.IsEmpty() && !Victim.Root.IsEmpty()));
}

bool UGhostExecutionComponent::Eligible(ACharacter* Target)
{
	const auto* Enemy = Cast<AGhostEnemyCharacter>(Target);
	if (!IsValid(Enemy) || !Enemy->Health || Enemy->Health->IsDead() || Occupied(Enemy) ||
		!Enemy->GetCharacterMovement()->IsMovingOnGround()) return false;
	if (const auto* Lab = GhostPractice::Active(Enemy->GetWorld()); Lab && Lab->Health != 0) return false;
	if (const auto* Guard = Enemy->FindComponentByClass<UGhostGuardComponent>()) return Guard->CanExecute();
	const auto* Boss = Cast<AGhostBossCharacter>(Enemy);
	const float Fraction = Boss ? .10f : .20f;
	return Enemy->Health->Health <= Enemy->Health->MaxHealth*Fraction &&
		(!Boss || (Boss->Poise && Boss->Poise->IsBroken()));
}

ACharacter* UGhostExecutionComponent::Candidate() const
{
	FStaging Result;
	return Select(Result) ? Result.Target.Get() : nullptr;
}

bool UGhostExecutionComponent::Select(FStaging& Result) const
{
	if (bExecuting || !Profile || !Hero || !Combat || Combat->IsStunned() || Occupied(Hero) ||
		!Hero->GetCharacterMovement()->IsMovingOnGround() || !Hero->GetMesh()->GetAnimInstance()) return false;
	const auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
	if (Party && Party->IsSwitching()) return false;
	const bool bMagic = Party && Party->IsMage();
	const auto* Targeting = Hero->FindComponentByClass<UGhostTargetingComponent>();
	auto* Lock = Targeting ? Targeting->GetLockedTarget() : nullptr;
	if (Eligible(Lock) && Place(*Lock, bMagic, Result)) return true;

	const auto* PC = Cast<APlayerController>(Hero->GetController());
	const APlayerCameraManager* Camera = PC ? PC->PlayerCameraManager.Get() : nullptr;
	const FVector Eye = Camera ? Camera->GetCameraLocation() : Hero->GetActorLocation();
	const FVector Look = Camera ? Camera->GetCameraRotation().Vector() : Hero->GetControlRotation().Vector();
	const float Range = bMagic ? Profile->MagicRange : FMath::Max(Profile->GiantRange, Profile->SwordRange);
	const FVector Origin = Hero->GetActorLocation();
	TArray<FOverlapResult> Found;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostExecutionTargets), false, Hero);
	GetWorld()->OverlapMultiByObjectType(Found, Origin, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
		FCollisionShape::MakeSphere(Range), Params);
	double Best = -DBL_MAX;
	for (const auto& Hit : Found)
	{
		auto* Fighter = Cast<ACharacter>(Hit.GetActor());
		if (!Fighter || Fighter == Lock || Fighter == Result.Target.Get() || !Eligible(Fighter)) continue;
		const FVector Aim = UGhostTargetingComponent::AimPoint(*Fighter);
		const double Score = Look.Dot((Aim-Eye).GetSafeNormal()) - .4*FVector::Dist2D(Origin,Aim)/Range;
		if (Score <= Best) continue;
		FStaging Proposed;
		if (!Place(*Fighter,bMagic,Proposed)) continue;
		Result = Proposed;
		Best = Score;
	}
	return Result.Index != INDEX_NONE;
}

bool UGhostExecutionComponent::Place(ACharacter& Target, bool bMagic, FStaging& Result) const
{
	if (!Target.GetMesh()->GetAnimInstance()) return false;
	const bool bBoss = Target.IsA<AGhostBossCharacter>();
	const float Limit = bMagic ? Profile->MagicRange : bBoss ? Profile->GiantRange : Profile->SwordRange;
	FStaging Plan;
	Plan.Target = &Target;
	Plan.bDuel = Target.FindComponentByClass<UGhostGuardComponent>() != nullptr;
	Plan.Origin = Hero->GetActorLocation();
	Plan.TargetOrigin = Target.GetActorLocation();
	const FVector Offset = Plan.TargetOrigin - Plan.Origin;
	Plan.Distance = float(Offset.Size2D());
	const double Rise = Offset.Z + Hero->GetSimpleCollisionHalfHeight() - Target.GetSimpleCollisionHalfHeight();
	if (Plan.Distance < 1 || Plan.Distance > Limit || FMath::Abs(Rise) > (bMagic ? 160. : 24.)) return false;
	Plan.Forward = Offset.GetSafeNormal2D();
	Plan.Right = FVector::CrossProduct(FVector::UpVector,Plan.Forward);
	// A final face-to-face interception needs a frontal pair, even after a flank.
	const bool bBehind = !Plan.bDuel && !bMagic && !bBoss && Target.GetActorForwardVector().Dot(Plan.Forward) > .25;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostExecutionSight), false, Hero);
	Params.AddIgnoredActor(&Target);
	if (GetWorld()->LineTraceTestByChannel(UGhostTargetingComponent::AimPoint(*Hero),
		UGhostTargetingComponent::AimPoint(Target), ECC_Visibility, Params)) return false;

	// Vary the performance when both routes fit. An obstructed second choice can never force a snap.
	double Best = DBL_MAX;
	for (int32 I = 0; I < Profile->Scenes.Num(); ++I)
	{
		const auto& Shot = Profile->Scenes[I];
		if (Shot.bFromBehind != bBehind || Shot.IsMage() != bMagic || Shot.IsBoss() != bBoss || !Shot.IsComplete()) continue;
		const double Cost = (Shot.ID == LastPlayed ? 320. : 0.) + FMath::Abs(Plan.Distance-Shot.StartGap);
		if (Cost >= Best) continue;
		Plan.Settle = 0.f;
		if (Shot.Style == EGhostExecutionStyle::Paired)
		{
			// The short rear pairing ends inside capsule range. Add the missing separation only after the cut.
			const FVector Gap = Location(Plan,Shot,Shot.LastFrame,true) - Location(Plan,Shot,Shot.LastFrame,false);
			const float Required = Hero->GetSimpleCollisionRadius() + Target.GetSimpleCollisionRadius() + 6.f;
			if (Gap.SizeSquared2D() < FMath::Square(Required))
				Plan.Settle = FMath::Max(0.f,Required-float(Gap.Dot(Plan.Forward)));
		}
		if (!ClearStage(Plan,Shot)) continue;
		Plan.Index = I;
		Result = Plan;
		Best = Cost;
	}
	if (Result.Index == INDEX_NONE) return false;

	// Choose a stable side once. Continuous camera collision is handled on the resulting orbit.
	const auto& Shot = Profile->Scenes[Result.Index];
	const FVector Point = FMath::Lerp(Plan.Origin,Plan.TargetOrigin,bMagic ? .46 : .5);
	auto Clearance = [&](float Side)
	{
		// The orbit subtracts its rotated forward vector from the focus.
		const float Orbit = FMath::Clamp(Shot.OrbitAngle,30.f,55.f) + (Result.bDuel && !bMagic ? 11.f : 0.f);
		const float Reach = bMagic ? 397.f + Result.Distance*.56f : 273.f + Result.Distance*.37f;
		const FVector End = Point - Plan.Forward.RotateAngleAxis(Side * Orbit,FVector::UpVector)*Reach + FVector::UpVector*54;
		FHitResult Wall;
		return GetWorld()->SweepSingleByChannel(Wall, Point, End, FQuat::Identity, ECC_Camera,
			FCollisionShape::MakeSphere(12.f),Params) ? Wall.Time : 1.f;
	};
	const float Sign = Shot.PreferredSide < 0 ? -1.f : 1.f;
	Result.Side = Clearance(-Sign) > Clearance(Sign) + .04f ? -Sign : Sign;
	return true;
}

FVector UGhostExecutionComponent::Location(const FStaging& Plan, const FGhostExecutionScene& Shot,
	float Time, bool bVictim)
{
	FVector Root = (bVictim ? Shot.Victim : Shot.Hero).Position(Time);
	if (Plan.bDuel && bVictim && !Shot.IsMage() && Time > Shot.KillFrame)
	{
		// Preserve the paired approach. A kneeling pose is floor relative, while
		// the ordinary defeat track would translate the root into a prone body.
		const FVector Mark = Shot.Victim.Position(Shot.KillFrame);
		Root.X = Mark.X;
		Root.Y = Mark.Y;
		Root.Z = Mark.Z * (1.-FMath::SmoothStep(double(Shot.KillFrame),Shot.KillFrame+5.,double(Time)));
	}
	if (!bVictim && Shot.MatchFrame > 0)
	{
		// Absorb range error into the approach only. From the first contact onward preserve both root curves.
		const float Reach = float(Shot.Hero.Root[Shot.MatchFrame].X);
		const float Match = Time >= Shot.MatchFrame ? 1.f : Reach > 1.f
			? FMath::Clamp(float(Root.X)/Reach,0.f,1.f) : FMath::SmoothStep(0.f,float(Shot.MatchFrame),Time);
		Root.X += (Plan.Distance - Shot.StartGap)*Match;
		Root.X -= Plan.Settle*FMath::SmoothStep(float(Shot.KillFrame),float(Shot.LastFrame),Time);
	}
	const double Sign = bVictim && !Shot.bFromBehind ? -1. : 1.;
	return (bVictim ? Plan.TargetOrigin : Plan.Origin) + Plan.Forward*(Sign*Root.X)
		+ Plan.Right*(Sign*Root.Y) + FVector::UpVector*Root.Z;
}

bool UGhostExecutionComponent::ClearStage(const FStaging& Proposed, const FGhostExecutionScene& Shot) const
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostExecutionPath), false, Hero);
	Params.AddIgnoredActor(Proposed.Target.Get());
	for (bool bVictim : {false,true})
	{
		const auto* Body = bVictim ? Proposed.Target.Get() : Hero.Get();
		const float H = Body->GetSimpleCollisionHalfHeight();
		const float R = Body->GetSimpleCollisionRadius();
		const FCollisionShape Capsule = FCollisionShape::MakeCapsule(R,H-3.f);
		FVector Previous = Body->GetActorLocation();
		// Check both full capsule paths. Include the crest of the vault and the landing behind the target.
		for (int32 I = 1; I <= Shot.LastFrame; ++I)
		{
			const FVector Next = Location(Proposed,Shot,float(I),bVictim);
			if (I != Shot.LastFrame && FVector::DistSquared(Next,Previous) < 100.) continue;
			if (GetWorld()->SweepTestByChannel(Previous,Next,FQuat::Identity,ECC_Pawn,Capsule,Params)) return false;
			if (FMath::Abs((Next-Body->GetActorLocation()).Z) < 5.)
			{
				const FVector Feet = Next - FVector::UpVector*H;
				FHitResult Floor;
				if (!GetWorld()->LineTraceSingleByChannel(Floor,Feet+FVector::UpVector*18,
					Feet-FVector::UpVector*24,ECC_Visibility,Params) || Floor.ImpactNormal.Z < .7f) return false;
			}
			Previous = Next;
		}
	}
	return true;
}
