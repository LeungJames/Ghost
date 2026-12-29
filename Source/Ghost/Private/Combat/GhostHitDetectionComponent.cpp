#include "Combat/GhostHitDetectionComponent.h"
#include "Training/GhostTrainingRules.h"
#include "Combat/GhostOrbitBladeComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Combat/GhostRangedAttack.h"
#include "Animation/AnimSequence.h"
#include "BonePose.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "DrawDebugHelpers.h"
#include "Misc/MemStack.h"
#include "MotionWarpingComponent.h"

namespace GhostHitDetection
{
	static FVector ImpactOrigin(const ACharacter& Owner, const FGhostHitWindow& Hit)
	{
		if (Hit.OriginOffset.IsZero()) return Owner.GetActorLocation();
		return Owner.GetActorLocation() - FVector::UpVector * Owner.GetSimpleCollisionHalfHeight()
			+ Owner.GetActorQuat().RotateVector(Hit.OriginOffset);
	}

	// Prediction and sub-frame sweeps extract the same limb chain without recoil or cosmetic hit offsets.
	static bool VisitPoses(const USkeletalMeshComponent& Mesh, const FGhostMoveDefinition& Move, FName Bone,
		int32 First, int32 Last, TFunctionRef<bool(int32, const FTransform&)> Visit)
	{
		auto* Asset = Mesh.GetSkeletalMeshAsset();
		if (First > Last || !Asset || !Move.Animation || !Move.Animation->GetSkeleton()) return false;
		const int32 BoneIndex = Asset->GetRefSkeleton().FindBoneIndex(Bone);
		if (BoneIndex == INDEX_NONE) return false;
		TArray<FBoneIndexType> Chain { static_cast<FBoneIndexType>(BoneIndex) };
		Asset->GetRefSkeleton().EnsureParentsExistAndSort(Chain);
		const FBoneContainer Bones(Chain, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Asset);
		const FCompactPoseBoneIndex Hand = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(BoneIndex));
		const float FPS = Move.FPS();
		for (int32 Frame = First; Frame <= Last; ++Frame)
		{
			FMemMark Mark(FMemStack::Get());
			FCSPose<FCompactPose> Pose;
			UMotionWarpingUtilities::ExtractComponentSpacePose(Move.Animation, Bones, Frame / FPS, false, Pose);
			if (Visit(Frame, Pose.GetComponentSpaceTransform(Hand))) return true;
		}
		return false;
	}

	// Prediction and live traces use the same grip, blade spacing and angular subdivision.
	template <typename TSweep>
	bool SweepHand(const UGhostMoveSetDataAsset& Set, const FGhostHitWindow& Hit,
		const FTransform& Previous, const FTransform& Now, float First, float Last, TSweep&& Sweep)
	{
		const bool bBlade = Hit.Shape == EGhostHitShape::Blade;
		const int32 Points = bBlade ? FMath::Clamp(FMath::CeilToInt(FVector::Distance(Set.BladeBase, Set.BladeTip) / Hit.Radius), 2, 24) : 1;
		const int32 Steps = bBlade ? FMath::Max(1, FMath::CeilToInt(Previous.GetRotation().AngularDistance(Now.GetRotation()) / .32)) : 1;
		auto PoseAt = [&](float Alpha)
		{
			FTransform Hand;
			Hand.Blend(Previous, Now, Alpha);
			return bBlade ? Set.Grip * Hand : Hand;
		};
		FTransform Before = PoseAt(First);
		for (int32 Step = 1; Step <= Steps; ++Step)
		{
			const float A = FMath::Lerp(First, Last, float(Step-1)/Steps);
			const float B = FMath::Lerp(First, Last, float(Step)/Steps);
			const FTransform After = PoseAt(B);
			for (int32 Point = 0; Point < Points; ++Point)
			{
				const FVector Local = bBlade ? FMath::Lerp(Set.BladeBase, Set.BladeTip, double(Point)/(Points-1)) : FVector::ZeroVector;
				if (Sweep(Before.TransformPosition(Local), After.TransformPosition(Local), A, B)) return true;
			}
			Before = After;
		}
		return false;
	}
}

void UGhostHitDetectionComponent::ResetTrace()
{
	Previous.Reset();
}

void UGhostHitDetectionComponent::ResetAttack()
{
	ResetTrace();
	Victims.Reset();
	Fired.Reset();
}

void UGhostHitDetectionComponent::MarkResolved(int32 HitIndex, AActor* Victim)
{
	if (IsValid(Victim)) Victims.FindOrAdd(HitIndex).Add(Victim);
}

bool UGhostHitDetectionComponent::HasResolved(int32 HitIndex, AActor* Victim) const
{
	const auto* Actors = Victims.Find(HitIndex);
	return Actors && Actors->Contains(Victim);
}

bool UGhostHitDetectionComponent::WouldHit(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move,
	int32 HitIndex, float CurrentFrame, const ACharacter& Defender) const
{
	const auto* Attacker = Cast<ACharacter>(GetOwner());
	const auto* Capsule = Defender.GetCapsuleComponent();
	if (!Attacker || Attacker == &Defender || !GetWorld() || !Capsule || !Capsule->IsQueryCollisionEnabled()
		|| !Move.Hits.IsValidIndex(HitIndex) || !Move.Animation || Move.Rate <= 0.f) return false;
	if (const auto* Resolved = Victims.Find(HitIndex))
	{
		for (const auto& Actor : *Resolved)
			if (Actor.Get() == &Defender) return false;
	}

	const auto& Hit = Move.Hits[HitIndex];
	if (Hit.Shape == EGhostHitShape::OrbitBlade || Hit.Shape == EGhostHitShape::Shot ||
		Hit.Shape == EGhostHitShape::Spell || Hit.Shape == EGhostHitShape::Wave) return false;
	const float FPS = Move.FPS();
	if (FPS <= 0.f || Hit.Radius <= 0.f || Hit.Start < Move.StartFrame || Hit.Start > Hit.End
		|| Hit.End > Move.EndFrame || Hit.End >= Move.Animation->GetNumberOfSampledKeys()) return false;
	const FVector Origin = Attacker->GetActorLocation();
	const FVector Forward = Attacker->GetActorForwardVector().GetSafeNormal2D();
	const FVector Center = Capsule->GetComponentLocation();
	if (Hit.Shape == EGhostHitShape::Fist && Forward.Dot(Center - Origin) <= 0.) return false;
	FCollisionQueryParams Visibility(SCENE_QUERY_STAT(GhostDodge), false, Attacker);
	Visibility.AddIgnoredActor(&Defender);
	if (GetWorld()->LineTraceTestByChannel(Origin, Center, ECC_Visibility, Visibility)) return false;

	// Test where the defender was at dodge startup, before their dash carries them clear.
	const FVector Axis = Capsule->GetUpVector() * Capsule->GetScaledCapsuleHalfHeight_WithoutHemisphere();
	const float Reach = Hit.Radius + Capsule->GetScaledCapsuleRadius();
	auto Intersects = [&](FVector Start, FVector End, float, float)
	{
		FVector Weapon, Body;
		FMath::SegmentDistToSegmentSafe(Start, End, Center - Axis, Center + Axis, Weapon, Body);
		return FVector::DistSquared(Weapon, Body) <= FMath::Square(Reach);
	};

	// Enemy attacks use a forward constant-force step. Count only its unplayed portion.
	auto TravelAt = [&](float Frame)
	{
		if (Move.TravelSeconds <= 0.f) return 0.f;
		const float Elapsed = (Frame - Move.StartFrame) / (FPS * Move.Rate);
		return Move.Distance * FMath::Clamp((Elapsed - Move.TravelDelay) / Move.TravelSeconds, 0.f, 1.f);
	};
	const float Traveled = TravelAt(CurrentFrame);
	auto OffsetAt = [&](float Frame) { return Forward * (TravelAt(Frame) - Traveled); };
	if (Hit.Shape == EGhostHitShape::Impact)
	{
		const FVector Impact = GhostHitDetection::ImpactOrigin(*Attacker, Hit);
		return Intersects(Impact + OffsetAt(Hit.Start), Impact + OffsetAt(Hit.End), 0.f, 1.f);
	}

	FTransform Before;
	return GhostHitDetection::VisitPoses(*Attacker->GetMesh(), Move, Hit.Bone, Hit.Start, Hit.End,
		[&](int32 Frame, const FTransform& Pose)
		{
			FTransform After = Pose * Attacker->GetMesh()->GetComponentTransform();
			After.AddToTranslation(OffsetAt(Frame));
			if (Frame == Hit.Start) Before = After;
			const bool bHit = GhostHitDetection::SweepHand(Set, Hit, Before, After, 0.f, 1.f, Intersects);
			Before = After;
			return bHit;
		});
}

void UGhostHitDetectionComponent::Sample(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move,
	float From, float To, ACharacter* Aim, TFunctionRef<void(const FGhostHitContext&, float, FVector)> Collect)
{
	const ACharacter* Owner = CastChecked<ACharacter>(GetOwner());
	// Record every limb before its first active frame, even across gaps in a multi-hit string.
	TMap<FName, FTransform, TInlineSetAllocator<4>> Current;
	for (const auto& Hit : Move.Hits)
		if ((Hit.Shape == EGhostHitShape::Blade || Hit.Shape == EGhostHitShape::Fist) && !Current.Contains(Hit.Bone))
			Current.Add(Hit.Bone, UGhostBoneImpactComponent::UnshakenHand(Owner->GetMesh(), Hit.Bone));
	const auto* PC = GetWorld()->GetFirstPlayerController();
	auto* HUD = PC ? PC->GetHUD() : nullptr;
	const auto* Lab = GhostPractice::Active(GetWorld());
	const bool bDebug = (Lab && Lab->bTraces) || (HUD && HUD->ShouldDisplayDebug(TEXT("GhostCombat")));
	if (Lab && Lab->bTraces)
	{
		const FVector Start = Owner->GetActorLocation() - FVector(0.,0.,Owner->GetSimpleCollisionHalfHeight()-8.);
		DrawDebugDirectionalArrow(GetWorld(), Start, Start+Owner->GetActorForwardVector()*115., 25.f,
			Owner->IsPlayerControlled() ? FColor::Cyan : FColor::Orange, false, 0.f, 0, 2.f);
	}
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostWeapon), false, Owner);
	auto AlphaAt = [&](float Frame) { return FMath::Clamp((Frame - From)/FMath::Max(.001f, To-From), 0.f, 1.f); };
	for (int32 Index = 0; Index < Move.Hits.Num(); ++Index)
	{
		const auto& Hit = Move.Hits[Index];
		if (Hit.Shape == EGhostHitShape::Wave || Hit.Shape == EGhostHitShape::Spell || From >= Hit.End + 1.f || To < Hit.Start) continue;
		if (Hit.Shape == EGhostHitShape::OrbitBlade)
		{
			if (auto* Orbit = Owner->FindComponentByClass<UGhostOrbitBladeComponent>())
				Orbit->Sample(Move, Index, From, To, Aim, Collect);
			continue;
		}
		if (Hit.Shape == EGhostHitShape::Shot)
		{
			// Remember missed and blocked shots too, including both barrels on the same frame.
			if (!Fired.Contains(Index))
			{
				Fired.Add(Index);
				FGhostHitContext Contact;
				if (FGhostRangedAttack::Fire(CastChecked<ACharacter>(GetOwner()), Aim, Hit, Move.ID, Index, Contact))
					Collect(Contact, AlphaAt(Hit.Start), Contact.ImpactPoint);
			}
			continue;
		}
		const auto* HitActors = Victims.Find(Index);
		auto Sweep = [&](FVector Start, FVector End, float A, float B)
		{
			if (bDebug)
			{
				DrawDebugLine(GetWorld(), Start, End, FColor::Green, false, .15f, 0, 1.5f);
				DrawDebugSphere(GetWorld(), End, Hit.Radius, 8, FColor::Yellow, false, .06f);
			}
			TArray<FHitResult> Hits;
			GetWorld()->SweepMultiByObjectType(Hits, Start, End, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
				FCollisionShape::MakeSphere(Hit.Radius), Params);
			for (const FHitResult& Result : Hits)
			{
				AActor* Other = Result.GetActor();
				if (!Other || (HitActors && HitActors->Contains(Other))) continue;
				const float Time = FMath::Lerp(A, B, Result.Time);
				if (FMath::Lerp(From, To, Time) >= Hit.End + 1.f) continue;
				FCollisionQueryParams Visibility = Params;
				Visibility.AddIgnoredActor(Other);
				if (GetWorld()->LineTraceTestByChannel(Owner->GetActorLocation(), Other->GetActorLocation(), ECC_Visibility, Visibility)) continue;
				FGhostHitContext Contact;
				Contact.Attacker = GetOwner();
				Contact.Victim = Other;
				Contact.MoveID = Move.ID;
				Contact.HitIndex = Index;
				Contact.SourceBone = Hit.Bone;
				Contact.AttackDirection = Owner->GetActorForwardVector();
				Contact.SlashDirection = (End - Start).GetSafeNormal(UE_SMALL_NUMBER, Contact.AttackDirection);
				Contact.ImpactNormal = Result.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, -Contact.AttackDirection);
				const FVector Point = Result.bStartPenetrating ? Start : FVector(Result.ImpactPoint);
				Contact.ImpactPoint = Point;
				if (Hit.Shape == EGhostHitShape::Impact)
					Contact.ImpactPoint = !Hit.OriginOffset.IsZero() ? End : (Owner->GetActorLocation() - FVector(0,0,Owner->GetSimpleCollisionHalfHeight())) + Contact.AttackDirection * 48.f + FVector(0,0,6);
				Collect(Contact, Time, Point);
			}
			return false; // Live attacks may contact multiple targets in the same swing.
		};

		if (Hit.Shape == EGhostHitShape::Impact)
		{
			const FVector Center = GhostHitDetection::ImpactOrigin(*Owner, Hit);
			Sweep(Center, Center, AlphaAt(Hit.Start), AlphaAt(Hit.Start));
			continue;
		}

		const FTransform& Now = Current.FindChecked(Hit.Bone);
		const auto* Before = Previous.Find(Hit.Bone);
		// A fast arc can reverse between rendered poses. Split at crossed source keys
		// and remap sweep times back into this tick for clash arbitration.
		float SegmentStart = From;
		FTransform Hand = Before ? *Before : Now;
		auto Advance = [&](float Frame, const FTransform& After)
		{
			const float Span = FMath::Max(.001f, Frame - SegmentStart);
			const float Start = FMath::Clamp((Hit.Start - SegmentStart) / Span, 0.f, 1.f);
			const float End = FMath::Clamp((Hit.End + 1 - SegmentStart) / Span, 0.f, 1.f);
			GhostHitDetection::SweepHand(Set, Hit, Hand, After, Start, End,
				[&](FVector P, FVector Q, float A, float B)
				{
					return Sweep(P, Q, AlphaAt(SegmentStart + Span*A), AlphaAt(SegmentStart + Span*B));
				});
			Hand = After;
			SegmentStart = Frame;
		};
		if (Before && To - From > 1.f + UE_KINDA_SMALL_NUMBER && Hit.Shape == EGhostHitShape::Blade)
		{
			const int32 First = FMath::Max(Hit.Start, FMath::FloorToInt(From) + 1);
			const int32 Last = FMath::Min(Hit.End, FMath::CeilToInt(To) - 1);
			GhostHitDetection::VisitPoses(*Owner->GetMesh(), Move, Hit.Bone, First, Last,
				[&](int32 Frame, const FTransform& Pose)
				{
					FTransform Root;
					Root.Blend(PreviousRoot, Owner->GetMesh()->GetComponentTransform(), AlphaAt(Frame));
					Advance(Frame, Pose * Root);
					return false;
				});
		}
		Advance(To, Now);
	}
	PreviousRoot = Owner->GetMesh()->GetComponentTransform();
	for (const auto& Pair : Current) Previous.Add(Pair.Key, Pair.Value);
}
