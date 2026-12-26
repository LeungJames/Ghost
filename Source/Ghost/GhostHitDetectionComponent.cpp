#include "GhostHitDetectionComponent.h"
#include "GhostBoneImpactComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "DrawDebugHelpers.h"

void UGhostHitDetectionComponent::ResetTrace()
{
	bHasPrevious = false;
	Victims.Reset();
}

void UGhostHitDetectionComponent::Sample(const UGhostMoveSetDataAsset& Set, const FGhostMoveDefinition& Move,
	float From, float To, TFunctionRef<bool(const FGhostHitContext&, const FGhostHitWindow&)> OnHit)
{
	const ACharacter* Owner = CastChecked<ACharacter>(GetOwner());
	const FTransform Now = UGhostBoneImpactComponent::UnshakenHand(Owner->GetMesh());
	if (!bHasPrevious) Previous = Now;
	const auto* PC = GetWorld()->GetFirstPlayerController();
	auto* HUD = PC ? PC->GetHUD() : nullptr;
	const bool bDebug = HUD && HUD->ShouldDisplayDebug(TEXT("GhostCombat"));
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostWeapon), false, Owner);
	for (int32 Index = 0; Index < Move.Hits.Num(); ++Index)
	{
		const auto& Hit = Move.Hits[Index];
		if (From > Hit.End || To < Hit.Start) continue;
		auto& HitActors = Victims.FindOrAdd(Index);
		auto Sweep = [&](FVector Start, FVector End)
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
				if (!Other || HitActors.Contains(Other)) continue;
				FCollisionQueryParams Visibility = Params;
				Visibility.AddIgnoredActor(Other);
				if (GetWorld()->LineTraceTestByChannel(Owner->GetActorLocation(), Other->GetActorLocation(), ECC_Visibility, Visibility)) continue;
				FGhostHitContext Contact;
				Contact.Attacker = GetOwner();
				Contact.Victim = Other;
				Contact.MoveID = Move.ID;
				Contact.HitIndex = Index;
				Contact.AttackDirection = Owner->GetActorForwardVector();
				Contact.SlashDirection = (End - Start).GetSafeNormal(UE_SMALL_NUMBER, Contact.AttackDirection);
				Contact.ImpactNormal = Result.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, -Contact.AttackDirection);
				Contact.ImpactPoint = Result.bStartPenetrating ? End : FVector(Result.ImpactPoint);
				// Capsules are wider than the body. Project the spark towards the nearest limb.
				if (const ACharacter* Victim = Cast<ACharacter>(Other))
				{
					auto* Mesh = Victim->GetMesh();
					FVector Bone;
					if (Hit.Shape == EGhostHitShape::Impact)
						Contact.ImpactPoint = (Owner->GetActorLocation() - FVector(0,0,Owner->GetSimpleCollisionHalfHeight())) + Contact.AttackDirection * 48.f + FVector(0,0,6);
					else
					{
						Contact.HitBone = Mesh->FindClosestBone(Contact.ImpactPoint, &Bone);
						if (!Contact.HitBone.IsNone())
							Contact.ImpactPoint = Bone + (Contact.ImpactPoint - Bone).GetClampedToMaxSize(9.);
					}
				}
				if (OnHit(Contact, Hit)) HitActors.Add(Other);
			}
		};

		if (Hit.Shape == EGhostHitShape::Impact)
		{
			Sweep(Owner->GetActorLocation(), Owner->GetActorLocation());
			continue;
		}

		const bool bBlade = Hit.Shape == EGhostHitShape::Blade;
		const int32 Points = bBlade ? FMath::Clamp(FMath::CeilToInt(FVector::Distance(Set.BladeBase,Set.BladeTip)/Hit.Radius), 2, 24) : 1;
		const int32 Steps = bBlade ? FMath::Max(1, FMath::CeilToInt(Previous.GetRotation().AngularDistance(Now.GetRotation()) / .32)) : 1;
		auto PoseAt = [&](float Alpha)
		{
			FTransform Hand;
			Hand.Blend(Previous, Now, Alpha);
			return bBlade ? Set.Grip * Hand : Hand;
		};
		auto AlphaAt = [&](float Frame) { return FMath::Clamp((Frame - From)/FMath::Max(.001f, To-From), 0.f, 1.f); };
		const float First = AlphaAt(Hit.Start), Last = AlphaAt(Hit.End + 1);
		FTransform Before = PoseAt(First);
		for (int32 Step = 1; Step <= Steps; ++Step)
		{
			const FTransform After = PoseAt(FMath::Lerp(First, Last, float(Step)/Steps));
			for (int32 Point = 0; Point < Points; ++Point)
			{
				const FVector Local = bBlade ? FMath::Lerp(Set.BladeBase, Set.BladeTip, double(Point)/(Points-1)) : FVector::ZeroVector;
				Sweep(Before.TransformPosition(Local), After.TransformPosition(Local));
			}
			Before = After;
		}
	}
	Previous = Now;
	bHasPrevious = true;
}
