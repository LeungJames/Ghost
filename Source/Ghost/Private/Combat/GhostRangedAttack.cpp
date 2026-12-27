#include "Combat/GhostRangedAttack.h"

#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "Sound/SoundBase.h"
#include "TimerManager.h"

namespace GhostGun
{
	// Pawn capsules can ignore Visibility. Compare both queries so the first body or obstacle wins.
	static bool Trace(UWorld& World, FVector Start, FVector End, const FCollisionQueryParams& Params, FHitResult& Hit)
	{
		FHitResult Body;
		const bool bBlocked = World.LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
		if (World.LineTraceSingleByObjectType(Body, Start, End, FCollisionObjectQueryParams(ECC_Pawn), Params)
			&& (!bBlocked || Body.Time < Hit.Time))
		{
			Hit = Body;
			return true;
		}
		return bBlocked;
	}

	static void Flash(ACharacter& Owner, const FGhostHitWindow& Shot, FVector Start, FVector End)
	{
		if (Owner.GetNetMode() == NM_DedicatedServer) return;
		if (Shot.ShotSound)
		{
			const float Pitch = Shot.Bone == TEXT("hand_l") ? 1.035f : .965f;
			UGameplayStatics::PlaySoundAtLocation(&Owner, Shot.ShotSound, Start, .86f, Pitch);
#if !UE_BUILD_SHIPPING
			if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
				UE_LOG(LogTemp, Display, TEXT("GHOST_SFX frame=%llu id=%s volume=0.860 pitch=%.3f"),
					GFrameCounter, *Shot.ShotSound->GetName(), Pitch);
#endif
		}
		if (!Shot.TracerMaterial) return;
		// A short-lived world-space flash and tracer share a single additive mesh.
		const FVector View = Owner.GetControlRotation().Vector();
		const FVector Right = FVector::UpVector.Cross(View).GetSafeNormal(UE_SMALL_NUMBER, Owner.GetActorRightVector());
		const FVector Up = View.Cross(Right);
		const FVector Ray = End - Start;
		const FVector Side = Ray.Cross(View).GetSafeNormal(UE_SMALL_NUMBER, Right);
		TArray<FVector> Vertices;
		TArray<FColor> Colors;
		TArray<int32> Indices;
		auto Star = [&](FVector Center, FVector Axis, FVector Cross, FColor Tint)
		{
			const int32 I = Vertices.Num();
			Vertices.Append({Center, Center - Axis, Center - Cross, Center + Axis, Center + Cross});
			Colors.Add(Tint);
			Tint.A = 0;
			for (int32 J = 0; J < 4; ++J)
			{
				Colors.Add(Tint);
				Indices.Append({I, I+1+J, I+1+(J+1)%4});
			}
		};
		Star(Start + Ray*.5, Ray*.5, Side*1.45, FColor(255,134,34,150));
		Star(Start, Right*21, Up*3.5, FColor(255,218,117));
		Star(Start, Up*16, Right*4, FColor::White);
		Star(Start, Right*13, Up*13, FColor(255,90,18,183));
		auto* Mesh = NewObject<UProceduralMeshComponent>(&Owner, NAME_None, RF_Transient);
		Mesh->SetCastShadow(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetMaterial(0, Shot.TracerMaterial);
		Mesh->CreateMeshSection(0, Vertices, Indices, {}, {}, Colors, {}, false);
		Mesh->RegisterComponent();
		FTimerHandle Lifetime;
		Owner.GetWorldTimerManager().SetTimer(Lifetime, [Weak = TWeakObjectPtr<UProceduralMeshComponent>(Mesh)]()
		{
			if (Weak.IsValid()) Weak->DestroyComponent();
		}, .055f, false);
	}
}

bool FGhostRangedAttack::Fire(ACharacter* Owner, ACharacter* Target, const FGhostHitWindow& Hit,
	FName MoveID, int32 HitIndex, FGhostHitContext& Out)
{
	Out = {};
	if (!IsValid(Owner) || !Owner->GetWorld() || !Owner->GetMesh() || !Owner->GetMesh()->DoesSocketExist(Hit.Bone))
		return false;
	const FVector Muzzle = UGhostBoneImpactComponent::UnshakenHand(Owner->GetMesh(), Hit.Bone).TransformPosition(Hit.OriginOffset);
	const FVector Chest = UGhostTargetingComponent::AimPoint(*Owner);
	const FVector Forward = Owner->GetControlRotation().Vector();
	const auto* Health = IsValid(Target) ? Target->FindComponentByClass<UGhostHealthComponent>() : nullptr;
	const float Range = UGhostTargetingComponent::ShotRange;
	const bool bTrack = Health && !Health->IsDead() && Owner->GetDistanceTo(Target) <= Range;
	const FVector Direction = bTrack ? (UGhostTargetingComponent::AimPoint(*Target) - Muzzle).GetSafeNormal(UE_SMALL_NUMBER, Forward) : Forward;
	const FVector End = Muzzle + Direction * Range;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostGun), false, Owner);
	FHitResult Contact;
	// A hand can extend through thin cover, or inside a target at point-blank range.
	const bool bClipped = GhostGun::Trace(*Owner->GetWorld(), Chest, Muzzle, Params, Contact);
	const bool bHit = bClipped || GhostGun::Trace(*Owner->GetWorld(), Muzzle, End, Params, Contact);
	if (auto* Combat = Owner->FindComponentByClass<UGhostCombatComponent>())
	{
		const auto* Set = Combat->CurrentSet();
		const auto* Move = Set ? Set->Find(MoveID) : nullptr;
		const bool bVolley = Move && Move->Hits.ContainsByPredicate([&](const FGhostHitWindow& Other)
		{
			return Other.Shape == EGhostHitShape::Shot && Other.Bone != Hit.Bone && Other.Start == Hit.Start;
		});
		Combat->OnGunFired.Broadcast(Hit.Bone, bVolley);
	}
	GhostGun::Flash(*Owner, Hit, bClipped ? Contact.ImpactPoint : Muzzle, bHit ? Contact.ImpactPoint : End);
	auto* Victim = bHit ? Cast<ACharacter>(Contact.GetActor()) : nullptr;
	if (!Victim) return false;
	Out.Attacker = Owner;
	Out.Victim = Victim;
	Out.MoveID = MoveID;
	Out.HitIndex = HitIndex;
	Out.SourceBone = Hit.Bone;
	Out.AttackDirection = bClipped ? (Muzzle - Chest).GetSafeNormal(UE_SMALL_NUMBER, Forward) : Direction;
	Out.SlashDirection = Out.AttackDirection;
	Out.ImpactNormal = Contact.ImpactNormal.GetSafeNormal(UE_SMALL_NUMBER, -Out.AttackDirection);
	Out.ImpactPoint = Contact.ImpactPoint;
	FVector Bone;
	Out.HitBone = Victim->GetMesh()->FindClosestBone(Out.ImpactPoint, &Bone);
	if (!Out.HitBone.IsNone())
		Out.ImpactPoint = Bone + (Out.ImpactPoint - Bone).GetClampedToMaxSize(9.);
	return true;
}
