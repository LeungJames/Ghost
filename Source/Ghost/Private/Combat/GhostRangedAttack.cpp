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
#include "Feedback/GhostWeaponFXComponent.h"
#include "Sound/SoundBase.h"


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

	static void Flash(ACharacter& Owner, const FGhostHitWindow& Shot, FVector Start, FVector End,
		const FHitResult* Scenery, bool bVolley)
	{
		if (Owner.GetNetMode() == NM_DedicatedServer) return;
		if (Shot.ShotSound)
		{
			const float Gain = bVolley ? .415f : .63f;
			const float Pitch = Shot.Bone == TEXT("hand_l") ? 1.035f : .965f;
			UGameplayStatics::PlaySoundAtLocation(&Owner, Shot.ShotSound, Start, Gain, Pitch);
#if !UE_BUILD_SHIPPING
			if (FParse::Param(FCommandLine::Get(), TEXT("GhostAudioLog")))
				UE_LOG(LogTemp, Display, TEXT("GHOST_SFX frame=%llu id=%s volume=%.3f pitch=%.3f"),
					GFrameCounter, *Shot.ShotSound->GetName(), Gain, Pitch);
#endif
		}
		if (auto* FX = Owner.FindComponentByClass<UGhostWeaponFXComponent>())
			FX->Gunshot(Shot, Start, End, Scenery, bVolley);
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
	bool bVolley = false;
	if (auto* Combat = Owner->FindComponentByClass<UGhostCombatComponent>())
	{
		const auto* Set = Combat->CurrentSet();
		const auto* Move = Set ? Set->Find(MoveID) : nullptr;
		bVolley = Move && Move->Hits.ContainsByPredicate([&](const FGhostHitWindow& Other)
		{
			return Other.Shape == EGhostHitShape::Shot && Other.Bone != Hit.Bone && Other.Start == Hit.Start;
		});
		Combat->OnGunFired.Broadcast(Hit.Bone, bVolley);
	}
	auto* Victim = bHit ? Cast<ACharacter>(Contact.GetActor()) : nullptr;
	GhostGun::Flash(*Owner, Hit, bClipped ? Contact.ImpactPoint : Muzzle, bHit ? Contact.ImpactPoint : End,
		bHit && !Victim ? &Contact : nullptr, bVolley);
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
