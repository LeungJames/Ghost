#include "Combat/GhostExecutionComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Training/GhostQuickTraining.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Characters/GhostBossCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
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

namespace GhostExecutionStage
{
static EGhostExecutionWeapon Grip(const UGhostMoveSetDataAsset& Set, bool bMagic)
{
	using W = EGhostExecutionWeapon;
	if (bMagic) return Set.OrbitProfile ? W::Orbit : Set.bBriar ? W::Briar : W::Staff;
	if (Set.GroundLight == TEXT("Axe.Light1")) return W::Axe;
	if (Set.GroundLight == TEXT("Fist.JabL")) return W::Fist;
	return W::Katana;
}

static bool OnScreen(const APlayerController* PC, const FVector& Aim)
{
	if (!PC) return false;
	int32 Width, Height;
	PC->GetViewportSize(Width,Height);
	if (Width <= 0 || Height <= 0)
		return PC->GetControlRotation().Vector().Dot((Aim-PC->GetFocalLocation()).GetSafeNormal()) > .7;
	FVector2D Pixel;
	return PC->ProjectWorldLocationToScreen(Aim, Pixel, true) &&
		Pixel.X >= 0 && Pixel.X < Width && Pixel.Y >= 0 && Pixel.Y < Height;
}
}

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
	int32 Previous = -1;
	for (int32 Beat : Beats)
	{
		if (Beat <= Previous || Beat >= KillFrame) return false;
		Previous = Beat;
	}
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
	if (const auto* Lab = GhostPractice::Active(Enemy->GetWorld()); (Lab && Lab->Health != 0) || GhostQuick::Unlimited(Enemy->GetWorld())) return false;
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

bool UGhostExecutionComponent::Select(FStaging& Result, FName Requested, bool bPreview) const
{
	if (bExecuting || !Profile || !Hero || !Combat || Combat->IsStunned() || Occupied(Hero) ||
		!Hero->GetCharacterMovement()->IsMovingOnGround() || !Hero->GetMesh()->GetAnimInstance()) return false;
	const auto* Party = Hero->FindComponentByClass<UGhostPartyComponent>();
	if (Party && Party->IsSwitching()) return false;
	const bool bMagic = Party && Party->IsMage();
	const auto* Targeting = Hero->FindComponentByClass<UGhostTargetingComponent>();
	auto* Lock = Targeting ? Targeting->GetLockedTarget() : nullptr;
	if (Eligible(Lock) && Place(*Lock, bMagic, Result, Requested, bPreview)) return true;

	const auto* PC = Cast<APlayerController>(Hero->GetController());
	const APlayerCameraManager* Camera = PC ? PC->PlayerCameraManager.Get() : nullptr;
	const FVector Eye = Camera ? Camera->GetCameraLocation() : Hero->GetActorLocation();
	const FVector Look = Camera ? Camera->GetCameraRotation().Vector() : Hero->GetControlRotation().Vector();
	const float Range = bMagic ? Profile->MagicRange : FMath::Max3(Profile->GiantRange, Profile->SwordRange, Profile->GunRange);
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
		if (!Place(*Fighter,bMagic,Proposed,Requested,bPreview)) continue;
		const auto& Shot = Profile->Scenes[Proposed.Index];
		if (Shot.IsRanged() && !Shot.IsBoss() && !Proposed.bDuel && !GhostExecutionStage::OnScreen(PC,Aim)) continue;
		Result = Proposed;
		Best = Score;
	}
	return Result.Index != INDEX_NONE;
}

bool UGhostExecutionComponent::Place(ACharacter& Target, bool bMagic, FStaging& Result, FName Requested, bool bPreview) const
{
	using W = EGhostExecutionWeapon;
	const auto* Selected = Combat->SelectedSet();
	if (!Selected || !Target.GetMesh()->GetAnimInstance()) return false;
	const bool bBoss = Target.IsA<AGhostBossCharacter>();
	FStaging Plan;
	Plan.Target = &Target;
	Plan.bDuel = Target.FindComponentByClass<UGhostGuardComponent>() != nullptr;
	Plan.InitialYaw = Target.GetActorRotation().Yaw;
	Plan.Origin = Hero->GetActorLocation();
	Plan.TargetOrigin = Target.GetActorLocation();
	const FVector Offset = Plan.TargetOrigin - Plan.Origin;
	Plan.Distance = float(Offset.Size2D());
	const bool bSpecial = Plan.bDuel || bBoss;
	const bool bGuns = !bMagic && !bSpecial && Plan.Distance > Profile->SwordRange;
	if (bGuns && (!Combat->Equipment || !Combat->Equipment->Ranged())) return false;
	const float Limit = bMagic ? Profile->MagicRange : bBoss ? Profile->GiantRange :
		bGuns ? Profile->GunRange : Profile->SwordRange;
	const double Rise = Offset.Z + Hero->GetSimpleCollisionHalfHeight() - Target.GetSimpleCollisionHalfHeight();
	if (Plan.Distance < 1 || Plan.Distance > Limit || FMath::Abs(Rise) > (bMagic || bGuns ? 160. : 24.)) return false;
	Plan.Forward = Offset.GetSafeNormal2D();
	Plan.Right = FVector::CrossProduct(FVector::UpVector,Plan.Forward);
	// A final face-to-face interception needs a frontal pair, even after a flank.
	const W Grip = bGuns ? W::Guns : GhostExecutionStage::Grip(*Selected,bMagic);
	const bool bBehind = !bSpecial && Grip == W::Katana && Target.GetActorForwardVector().Dot(Plan.Forward) > .25;
	const W Pool = (bSpecial || bBehind) ? W::Legacy : Grip;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostExecutionSight), false, Hero);
	Params.AddIgnoredActor(&Target);
	if (GetWorld()->LineTraceTestByChannel(UGhostTargetingComponent::AimPoint(*Hero),
		UGhostTargetingComponent::AimPoint(Target), ECC_Visibility, Params)) return false;

	// Only dedicated encounters retain their distance-based choreography. HUD polling never draws a sample.
	double Best = DBL_MAX;
	for (int32 I = 0; I < Profile->Scenes.Num(); ++I)
	{
		const auto& Shot = Profile->Scenes[I];
		if (Shot.Weapon != Pool || Shot.bFromBehind != bBehind || Shot.IsMage() != bMagic || Shot.IsBoss() != bBoss ||
			(!Requested.IsNone() && Shot.ID != Requested) || !Shot.IsComplete()) continue;
		const double Cost = (Shot.ID == LastPlayed ? 320. : 0.) + FMath::Abs(Plan.Distance-Shot.StartGap);
		if (bSpecial && Cost >= Best) continue;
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
		if (bSpecial) Plan.Choices.Reset();
		Plan.Choices.Add({I,Plan.Settle});
		Best = Cost;
		if (bPreview) break;
	}
	if (Plan.Choices.IsEmpty()) return false;
	Plan.Index = Plan.Choices[0].Index;
	Result = MoveTemp(Plan);
	return true;
}

void UGhostExecutionComponent::ChooseShot(FStaging& Plan)
{
	const auto& Pick = Plan.Choices[Plan.Choices.Num() == 1 ? 0 : Variants.RandRange(0, Plan.Choices.Num()-1)];
	Plan.Index = Pick.Index;
	Plan.Settle = Pick.Settle;
	const auto& Shot = Profile->Scenes[Plan.Index];
	const bool bRanged = Shot.IsRanged();
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostExecutionSight), false, Hero);
	Params.AddIgnoredActor(Plan.Target.Get());

	// Choose a stable side once. Continuous camera collision is handled on the resulting orbit.
	const FVector Point = FMath::Lerp(Plan.Origin,Plan.TargetOrigin,bRanged ? .46 : .5);
	auto Clearance = [&](float Side)
	{
		// The orbit subtracts its rotated forward vector from the focus.
		const float Orbit = FMath::Clamp(Shot.OrbitAngle,30.f,55.f) + (Plan.bDuel && !bRanged ? 11.f : 0.f);
		const float Reach = bRanged ? 397.f + Plan.Distance*.56f : 273.f + Plan.Distance*.37f;
		const FVector End = Point - Plan.Forward.RotateAngleAxis(Side * Orbit,FVector::UpVector)*Reach + FVector::UpVector*54;
		FHitResult Wall;
		return GetWorld()->SweepSingleByChannel(Wall, Point, End, FQuat::Identity, ECC_Camera,
			FCollisionShape::MakeSphere(12.f),Params) ? Wall.Time : 1.f;
	};
	const float Sign = Shot.PreferredSide < 0 ? -1.f : 1.f;
	Plan.Side = Clearance(-Sign) > Clearance(Sign) + .04f ? -Sign : Sign;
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
