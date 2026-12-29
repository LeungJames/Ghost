#include "Combat/GhostBriarComponent.h"

#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostThreat.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Feedback/GhostBriarFXComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"

namespace GhostBriar
{
	constexpr float Duration = 5.f;
	constexpr float Handoff = 3.f;
	constexpr float MaxSpan = 1250.f;
	constexpr float Resist = 2.f;
	constexpr float CastRange = 1650.f;

	static bool Live(AGhostEnemyCharacter* Enemy)
	{
		return IsValid(Enemy) && Enemy->Health && !Enemy->Health->IsDead() && !UGhostExecutionComponent::Protected(Enemy);
	}
}

UGhostBriarComponent::UGhostBriarComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UGhostBriarComponent::Equip(bool bActive)
{
	if (!FX) FX = GetOwner()->FindComponentByClass<UGhostBriarFXComponent>();
	if (bEquipped && !bActive) Expires = FMath::Min(Expires, GetWorld()->GetTimeSeconds()+GhostBriar::Handoff);
	bEquipped = bActive;
	if (FX) FX->ShowRing(bActive);
}

float UGhostBriarComponent::Remaining() const
{
	return FMath::Max(0.f,float(Expires-GetWorld()->GetTimeSeconds()));
}

void UGhostBriarComponent::ClearField()
{
	Seeds.Reset();
	Bound.Reset();
	Expires = 0.;
	if (FX) FX->SetSeeds(Seeds);
	SetComponentTickEnabled(false);
}

void UGhostBriarComponent::Reset()
{
	ClearField();
	Immunity.Reset();
	BloomProfile = nullptr;
	bEquipped = false;
	if (FX) FX->Reset();
}

bool UGhostBriarComponent::Visible(FVector From, FVector To) const
{
	// Other victims never shield each other from a field. Scenery still blocks it.
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostBriar),false,GetOwner());
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It) Query.AddIgnoredActor(*It);
	return !GetWorld()->LineTraceTestByChannel(From,To,ECC_Visibility,Query);
}

bool UGhostBriarComponent::Plant(FVector Center, bool bAppendOnly)
{
	using namespace GhostBriar;
	if (bAppendOnly && (Seeds.Num() >= 2 || (!Seeds.IsEmpty() && FVector::Dist2D(Center, Seeds.Last()) < 80.f)))
		return false;
	const FVector Caster = GetOwner()->GetActorLocation();
	FVector Point = Center;
	// On a stationary opponent, carry the caster's lateral displacement into the next seed.
	if (!Seeds.IsEmpty() && FVector::Dist2D(Center,Seeds.Last()) < 80.f)
	{
		const FVector Delta = (Caster-LastCaster)*FVector(1,1,0);
		if (Delta.SizeSquared2D() >= FMath::Square(80.))
			Point += Delta.GetClampedToMaxSize(360.f);
		else
		{
			Expires = GetWorld()->GetTimeSeconds()+Duration;
			return true;
		}
	}
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostBriarFloor),false,GetOwner());
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It) Query.AddIgnoredActor(*It);
	FHitResult Floor;
	if (!Visible(Center,Point) || !GetWorld()->LineTraceSingleByChannel(Floor,Point,Point-FVector::UpVector*950.f,
		ECC_Visibility,Query) || Floor.ImpactNormal.Z < .68f) return false;
	Point = Floor.ImpactPoint + FVector::UpVector*3.f;
	const FVector Offset = FVector::UpVector*28.f;
	if (!Seeds.IsEmpty() && (FVector::Dist2D(Seeds.Last(),Point) > MaxSpan ||
		!Visible(Seeds.Last()+Offset,Point+Offset)))
	{
		if (bAppendOnly) return false;
		Seeds.Reset();
	}
	if (Seeds.Num() == 2) Seeds.RemoveAt(0);
	Seeds.Add(Point);
	LastCaster = Caster;
	Expires = GetWorld()->GetTimeSeconds()+Duration;
	Bound.Reset();
	if (FX) FX->SetSeeds(Seeds);
	GhostFeedback::Sound(GetOwner(),TEXT("Wind"),Point,Seeds.Num()==2 ? .38f : .26f,Seeds.Num()==2 ? 1.52f : 1.24f);
	SetComponentTickEnabled(true);
	return true;
}

bool UGhostBriarComponent::Covers(FVector Center, float EndRadius, float Width) const
{
	if (Seeds.IsEmpty()) return false;
	FVector Nearest = Seeds[0];
	if (Seeds.Num() == 2)
	{
		const FVector Span = Seeds[1]-Seeds[0];
		const double T = FMath::Clamp((Center-Seeds[0]).Dot(Span*FVector(1,1,0))/FMath::Max(1.,Span.SizeSquared2D()),0.,1.);
		Nearest += T*Span;
	}
	if (FMath::Abs(Center.Z-Nearest.Z) > 340.) return false;
	if (FVector::Dist2D(Center,Nearest) > Width && FVector::Dist2D(Center,Seeds[0]) > EndRadius &&
		FVector::Dist2D(Center,Seeds.Last()) > EndRadius) return false;
	return Visible(Nearest+FVector::UpVector*28.f,Center);
}

void UGhostBriarComponent::TickComponent(float Delta,ELevelTick Type,FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	using namespace GhostBriar;
	if (const auto* Health = GetOwner()->FindComponentByClass<UGhostHealthComponent>(); !Health || Health->IsDead()) { Reset(); return; }
	if (Remaining() <= 0.f || UGhostExecutionComponent::Occupied(GetOwner())) { ClearField(); return; }
	if (Seeds.Num() != 2) return;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto It = Immunity.CreateIterator(); It; ++It)
		if (!It.Key().IsValid() || It.Value() <= Now) It.RemoveCurrent();
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
	{
		auto* Enemy = *It;
		if (!Live(Enemy) || Enemy->Combat->ResistsControl() || Bound.Contains(Enemy) || Immunity.Contains(Enemy) ||
			FGhostThreat::IsSpecialAttack(Enemy) || !Enemy->GetCharacterMovement()->IsMovingOnGround() ||
			!Covers(Enemy->GetActorLocation(),SeedRadius,LinkHalfWidth)) continue;
		Bound.Add(Enemy);
		Immunity.Add(Enemy,Now+Resist);
		if (auto* Controller = Enemy->GetController()) Controller->StopMovement();
		Enemy->Combat->InterruptMove();
		Enemy->Combat->StunRemaining = FMath::Max(Enemy->Combat->StunRemaining,BindTime);
		if (FX) FX->Bind(Enemy->GetActorLocation());
	}
}

bool UGhostBriarComponent::Strike(UGhostCombatComponent& Combat, AGhostEnemyCharacter& Target,
	const FGhostHitWindow& Hit,int32 Index,bool bFirst,bool bRecall)
{
	FGhostHitContext C;
	C.Attacker = GetOwner();
	C.Victim = &Target;
	C.MoveID = bRecall ? FName(TEXT("Briar.Recall")) : Combat.CurrentMove();
	C.HitIndex = Index;
	C.SourceBone = Hit.Bone;
	C.AttackDirection = (Target.GetActorLocation()-GetOwner()->GetActorLocation()).GetSafeNormal2D(UE_SMALL_NUMBER,GetOwner()->GetActorForwardVector());
	C.SlashDirection = FVector::UpVector;
	C.ImpactNormal = -C.AttackDirection;
	C.ImpactPoint = UGhostTargetingComponent::AimPoint(Target)-C.AttackDirection*Target.GetSimpleCollisionRadius()*.6f;
	C.HitBone = TEXT("spine_03");
	return Combat.ApplyHit(C,Hit,Combat.AttackSerial,bFirst,bRecall);
}

void UGhostBriarComponent::Release(UGhostCombatComponent& Combat,int32 Index)
{
	using namespace GhostBriar;
	const FGhostHitWindow Hit = Combat.Active->Hits[Index];
	const bool bHarvest = Hit.Spell == EGhostSpell::Harvest;
	if (Remaining() <= 0.f && !Seeds.IsEmpty()) ClearField();
	if (bHarvest && !Seeds.IsEmpty())
	{
		Harvest(Combat,Hit,Index,false);
		return;
	}
	auto* Focus = Cast<AGhostEnemyCharacter>(Combat.Target.Get());
	const bool bLocal = Hit.Spell == EGhostSpell::Nova || Combat.Active->Action == EGhostAction::DiveLand;
	const FVector From = GetOwner()->GetActorLocation();
	const FVector Center = bLocal ? From : Live(Focus) ? Focus->GetActorLocation() : From+Combat.AttackDirection*550.f;
	if (FVector::Dist2D(From,Center)>CastRange || !Visible(From,Center)) return;
	if (FX) FX->Cast(Center,bHarvest);
	const uint32 ResetAt = Combat.ResetSerial, Attack = Combat.AttackSerial;
	bool bFirst = true;
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
	{
		auto* Enemy = *It;
		if (!Live(Enemy)) continue;
		const FVector P = Enemy->GetActorLocation();
		if (Enemy != Focus || bLocal)
		{
			if (Hit.BlastRadius <= 0.f || FVector::Dist(P,Center)>Hit.BlastRadius+Enemy->GetSimpleCollisionRadius() || !Visible(Center,P)) continue;
		}
		if (!Strike(Combat,*Enemy,Hit,Index,bFirst,false)) continue;
		if (ResetAt != Combat.ResetSerial || Attack != Combat.AttackSerial || !Combat.Active) return;
		if (Hit.Spell == EGhostSpell::Seed && (Focus == Enemy || (!Focus && bFirst)))
		{
			if (Plant(P, Combat.bSwapStrike)) BloomProfile = Hit.Presentation;
		}
		bFirst = false;
	}
	if (!bFirst && bHarvest)
	{
		if (FX) FX->Bloom(Center-FVector::UpVector*90.f,FMath::Max(140.f,Hit.BlastRadius));
		GhostFeedback::Sound(GetOwner(),TEXT("RiftCut"),Center,.49f,1.24f);
	}
}

void UGhostBriarComponent::Harvest(UGhostCombatComponent& Combat,const FGhostHitWindow& Hit,int32 Index,bool bRecall)
{
	const bool bLine = Seeds.Num()==2;
	const float Radius = bLine ? 200.f : 160.f;
	TArray<TWeakObjectPtr<AGhostEnemyCharacter>,TInlineAllocator<8>> Victims;
	for (TActorIterator<AGhostEnemyCharacter> It(GetWorld()); It; ++It)
		if (GhostBriar::Live(*It) && Covers(It->GetActorLocation(),Radius,105.f)) Victims.Add(*It);
	if (FX)
	{
		if (!bRecall) FX->Cast(Seeds.Last()+FVector::UpVector*55.f,true);
		else FX->RecallBloom((Seeds[0]+Seeds.Last())*.5);
		for (const auto& Seed : Seeds) FX->Bloom(Seed,Radius);
		if (bLine)
		{
			const int32 Steps = FMath::CeilToInt(FVector::Dist(Seeds[0],Seeds[1])/285.);
			for (int32 I=1; I<Steps; ++I) FX->Bloom(FMath::Lerp(Seeds[0],Seeds[1],double(I)/Steps),105.f);
		}
	}
	GhostFeedback::Sound(GetOwner(),TEXT("RiftBurst"),Seeds.Last(),.53f,1.36f);
	// Consume before damage broadcasts. A chain reaction cannot harvest this pair twice.
	ClearField();
	FGhostHitWindow Burst = Hit;
	Burst.Damage += bLine ? 12.f : 5.f;
	Burst.PoiseDamage += bLine ? 9.f : 4.f;
	const uint32 ResetAt = Combat.ResetSerial, Attack = Combat.AttackSerial;
	bool bFirst = true;
	for (auto Weak : Victims)
	{
		if (ResetAt != Combat.ResetSerial || Attack != Combat.AttackSerial || (!bRecall && !Combat.Active)) break;
		if (auto* Enemy = Weak.Get(); GhostBriar::Live(Enemy) && Strike(Combat,*Enemy,Burst,Index,bFirst,bRecall)) bFirst = false;
	}
}

void UGhostBriarComponent::Recall(UGhostCombatComponent& Combat,const FGhostHitContext& Contact)
{
	if (Remaining() <= 0.f || !Contact.Victim || !Covers(Contact.Victim->GetActorLocation(),Seeds.Num()==2 ? 200.f : 160.f,105.f)) return;
	FGhostHitWindow Hit;
	Hit.Shape = EGhostHitShape::Spell;
	Hit.Spell = EGhostSpell::Harvest;
	Hit.Damage = 11.f;
	Hit.PoiseDamage = 4.f;
	Hit.bLowStagger = true;
	Hit.HitStop = 0.f;
	Hit.Presentation = BloomProfile;
	Hit.bCanClash = Hit.bCanBeClashed = false;
	Harvest(Combat,Hit,INDEX_NONE,true);
}
