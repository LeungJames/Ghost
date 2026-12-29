#include "Combat/GhostCombatProjectile.h"
#include "Training/GhostCombatRecorder.h"
#include "Feedback/GhostGuardFeedbackProfile.h"
#include "Combat/GhostGravityMarkComponent.h"
#include "Combat/GhostExecutionComponent.h"

#include "Characters/GhostCharacter.h"
#include "Characters/GhostHordeFighter.h"
#include "Combat/GhostClashSubsystem.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostThreat.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostWeaponFXComponent.h"

namespace GhostSpell
{
	static FVector Emitter(const ACharacter& Hero, const UGhostMoveSetDataAsset& Set, const FGhostHitWindow& H)
	{
		const auto Bone = Hero.GetMesh()->GetSocketTransform(H.Bone);
		if (!H.OriginOffset.IsNearlyZero()) return Bone.TransformPosition(H.OriginOffset);
		if (!Set.GroundFire.IsNone() && Set.Parts.Num() && Set.Parts[0].Mesh)
		{
			const auto& Staff = Set.Parts[0];
			const FVector Tip(0, 0, Staff.Mesh->GetBoundingBox().Max.Z * .91f);
			return Bone.TransformPosition(Staff.Offset.TransformPosition(Tip));
		}
		return Bone.GetLocation();
	}
	static bool Alive(ACharacter* Other)
	{
		const auto* HP = IsValid(Other) ? Other->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		return HP && !HP->IsDead();
	}
	static FVector Aim(const ACharacter& Other) { return UGhostTargetingComponent::AimPoint(Other); }
}

AGhostCombatProjectile::AGhostCombatProjectile()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	Surface = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Runes"));
	SetRootComponent(Surface);
	Surface->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Surface->SetCanEverAffectNavigation(false);
	Surface->SetCastShadow(false);
}

AGhostCombatProjectile* AGhostCombatProjectile::Create(UGhostCombatComponent& Owner, int32 Index)
{
	const auto& M = *Owner.Active;
	auto* Source = Owner.Character.Get();
	FActorSpawnParameters Params;
	Params.Owner = Source;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* P = Source->GetWorld()->SpawnActor<AGhostCombatProjectile>(Params);
	if (!P) return nullptr;
	P->Caster = &Owner;
	P->bPlayer = Source->IsA<AGhostCharacter>();
	P->Target = P->bPlayer ? Owner.Target.Get() : UGameplayStatics::GetPlayerCharacter(Source, 0);
	P->Serial = Owner.AttackSerial;
	P->ID = M.ID;
	P->Window = Index;
	if (M.Hits.IsValidIndex(Index)) P->Hit = M.Hits[Index];
	if (P->IsSwordWave()) return P;
	P->Radius = P->Hit.BlastRadius;
	P->Origin = GhostSpell::Emitter(*Source, *Owner.ActiveSet, P->Hit);
	P->Center = GhostSpell::Alive(P->Target.Get()) ? GhostSpell::Aim(*P->Target)
		: GhostSpell::Aim(*Source) + Source->GetActorForwardVector()*600;
	if (P->Hit.Spell == EGhostSpell::Nova) P->Center = Source->GetActorLocation();
	P->Last = P->Origin;
	if (FApp::CanEverRender())
	{
		P->Surface->SetMaterial(0, GhostFeedback::Material(TEXT("M_ImpactGlow")));
		P->Surface->SetMaterial(1,Owner.ActiveSet->Style.Slash);
		P->Sparks = LoadObject<UNiagaraSystem>(nullptr,P->bPlayer ? TEXT("/Game/Combat/FX/Niagara/NS_Arcane.NS_Arcane")
			: TEXT("/Game/Combat/FX/Niagara/NS_Ember.NS_Ember"));
	}
	return P;
}

AGhostCombatProjectile* AGhostCombatProjectile::Windup(UGhostCombatComponent& Owner)
{
	const auto& M = *Owner.Active;
	const bool bCharge = M.Action == EGhostAction::Charge && !Owner.ActiveSet->GroundFire.IsNone();
	if (!bCharge && (M.Hits.IsEmpty() || M.Hits[0].Shape != EGhostHitShape::Spell)) return nullptr;
	auto* P = Create(Owner,0);
	if (P) P->Duration = FMath::Max(.01f, ((bCharge ? M.EndFrame : M.Hits[0].Start)-M.StartFrame)/(M.Rate*M.FPS()));
	return P;
}

void AGhostCombatProjectile::Release(UGhostCombatComponent& Owner, int32 Index)
{
	auto* P = Create(Owner,Index);
	if (!P) return;
	if (P->IsSwordWave())
	{
		P->LaunchWave();
		return;
	}
	auto* Source = Owner.Character.Get();
	if (auto* Warning = Owner.Telegraph.Get())
	{
		// The damage circle must remain exactly where the enemy telegraphed it.
		if (!P->bPlayer && P->Hit.Spell == EGhostSpell::Blast) P->Center = Warning->Center;
		Warning->Destroy();
		Owner.Telegraph.Reset();
	}
	const FVector Chest = GhostSpell::Aim(*Source);
	if (!P->LineClear(Chest,P->Origin,nullptr)) P->Origin = Chest;
	P->Last = P->Origin;
	if (P->Hit.Spell == EGhostSpell::Bolt)
	{
		if (!GhostSpell::Alive(P->Target.Get()))
		{
			const FVector Direction = P->bPlayer ? Source->GetControlRotation().Vector() : Source->GetActorForwardVector();
			P->Center = Chest + Direction*2200;
		}
		else if (const auto* Mage = Cast<AGhostRangedEnemyCharacter>(Source))
			P->Center = Mage->BoltAim(P->Origin,P->Center,P->Hit.ProjectileSpeed);
		if ((P->Center - P->Origin).Dot(Source->GetActorForwardVector()) < 0.) P->Origin = Chest;
		P->Velocity = (P->Center-P->Origin).GetSafeNormal(UE_SMALL_NUMBER,Source->GetActorForwardVector()) * P->Hit.ProjectileSpeed;
		P->Center = P->Origin;
		P->State = EState::Flying;
		P->Duration = 2400.f / FMath::Max(1.f,P->Hit.ProjectileSpeed);
		P->Burst();
	}
	else
	{
		if (!P->LineClear(Chest,P->Center,P->Target.Get())) { P->Destroy(); return; }
		P->Area();
	}
}

bool AGhostCombatProjectile::LineClear(FVector A, FVector B, const AActor* Ignore) const
{
	FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostSpellLOS),false,GetOwner());
	if (Ignore) Query.AddIgnoredActor(Ignore);
	return !GetWorld()->LineTraceTestByChannel(A,B,ECC_Visibility,Query);
}

bool AGhostCombatProjectile::Strike(ACharacter* Other, FVector Point, float Fraction)
{
	using namespace GhostSpell;
	if (!Alive(Other) || UGhostExecutionComponent::Protected(Other) || bPlayer == Other->IsA<AGhostCharacter>() || Contacts.Contains(Other) || !Caster.IsValid()) return false;
	auto* Victim = Other->FindComponentByClass<UGhostCombatComponent>();
	auto* Source = Caster.Get();
	if (!Victim) return false;
	Contacts.Add(Other);
	FGhostHitContext C;
	C.Attacker = Source->GetOwner();
	C.Victim = Other;
	C.SourceBone = Hit.Bone;
	C.MoveID = ID;
	C.HitIndex = Window;
	C.AttackDirection = (Point-Origin).GetSafeNormal(UE_SMALL_NUMBER, C.Attacker->GetActorForwardVector());
	C.SlashDirection = Hit.Spell == EGhostSpell::Bolt ? C.AttackDirection : FVector::UpVector;
	C.ImpactPoint = Point;
	C.ImpactNormal = -C.AttackDirection;
	C.HitBone = Other->GetMesh()->FindClosestBone(Point);
	if (!bPlayer && State == EState::Flying && Hit.Spell == EGhostSpell::Bolt && Hit.bCanBeClashed)
	{
		auto* Party = Other->FindComponentByClass<UGhostPartyComponent>();
		if (Party && Party->TryAssist(*Source, C, true, Fraction))
		{
			if (!IsValid(this) || !Caster.IsValid() || !IsValid(Source->Character)) return false;
			UGhostCombatRecorder::Resolve(*Source,Serial,Window,Fraction,EGhostRead::Assist);
			// Reverse the original projectile, keeping its remaining travel subject to cover.
			bReflected = bPlayer = true;
			Caster = Victim;
			Target = Source->Character;
			SetOwner(Other);
			Serial = MAX_uint32;
			ID = TEXT("Assist.Reflection");
			Hit.Damage = 18.f;
			Hit.PoiseDamage = 5.f;
			Hit.Presentation = LoadObject<UGhostCombatPresentationProfile>(nullptr,
				TEXT("/Game/Combat/Feedback/DA_ArcaneBolt.DA_ArcaneBolt"));
			Hit.HitStop = 0.f;
			Hit.bCanBeClashed = false;
			Contacts.Reset();
			Last = Origin = Center = Point;
			Velocity = (Aim(*Target) - Point).GetSafeNormal() * Hit.ProjectileSpeed * 1.6f;
			Age = 0.f;
			if (FApp::CanEverRender())
				Sparks = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Combat/FX/Niagara/NS_Assist.NS_Assist"));
			Burst();
			return false;
		}
	}
	const uint32 SourceReset = Source->ResetSerial, VictimReset = Victim->ResetSerial;
	FGhostGuardResult Guard;
	const bool bApplied = Source->ApplyHit(C, Hit, Serial, bFirst, false, Fraction, &Guard);
	if (!bPlayer && SourceReset==Source->ResetSerial && VictimReset==Victim->ResetSerial)
		UGhostCombatRecorder::Contact(*Source,Serial,Window,State==EState::Flying ? Fraction : 1.f,bApplied,Guard);
	if (!bApplied) return false;
	// A hit subscriber can reset the encounter while ApplyHit broadcasts.
	if (!IsValid(this) || !IsValid(Source) || !IsValid(Victim) ||
		Source->ResetSerial != SourceReset || Victim->ResetSerial != VictimReset) return true;
	bFirst = false;
	if (bPlayer && Hit.Spell == EGhostSpell::Chain) ChainHits.Add(Other);
	// Mark even an armored opponent. Pull resistance only affects displacement.
	if (bPlayer && Hit.Spell == EGhostSpell::Gravity && Alive(Other))
		if (auto* Mark = Other->FindComponentByClass<UGhostGravityMarkComponent>()) Mark->Mark(*Source);
	if (Hit.Spell == EGhostSpell::Gravity && !Victim->ResistsControl() && Alive(Other) && !FGhostThreat::IsSpecialAttack(Other) &&
		GetWorld()->GetTimeSeconds() >= Victim->GravityImmuneUntil)
	{
		Victim->GravityImmuneUntil = GetWorld()->GetTimeSeconds()+2.f;
		Pulls.Add({Other,280.f});
	}
	return true;
}

bool AGhostCombatProjectile::InArea(const ACharacter& Other) const
{
	return FVector::Dist2D(Other.GetActorLocation(),Center) <= Radius + Other.GetSimpleCollisionRadius() &&
		FMath::Abs(Other.GetActorLocation().Z-Center.Z) <= Radius + Other.GetSimpleCollisionHalfHeight() &&
		LineClear(Center, GhostSpell::Aim(Other), &Other);
}

bool AGhostCombatProjectile::WouldBlast(const ACharacter& Defender) const
{
	return State == EState::Charging && !bPlayer && Hit.Spell == EGhostSpell::Blast &&
		Hit.Threat == EGhostThreatType::Red && Caster.IsValid() && IsValid(Caster->Character) &&
		LineClear(GhostSpell::Aim(*Caster->Character),Center,Target.Get()) && InArea(Defender);
}

void AGhostCombatProjectile::Area()
{
	using namespace GhostSpell;
	State = Hit.Spell == EGhostSpell::Gravity ? EState::Field : EState::Flash;
	Age = 0;
	Duration = State == EState::Field ? .8f : .32f;
	Burst();
	// Release owns the spell location. It may hit zero or many actors, and none of the
	// short-lived flash/field actors needs to stay alive for the dissipating geometry.
	if (bPlayer && FApp::CanEverRender() && IsValid(GetOwner()))
	{
		if (auto* FX = GetOwner()->FindComponentByClass<UGhostWeaponFXComponent>())
		{
			if (Hit.Spell == EGhostSpell::Gravity) FX->GravityField(Center,Radius,IsStormAssist());
			else if (IsStormAssist())
			{
				FHitResult Floor;
				if (GetWorld()->LineTraceSingleByObjectType(Floor,Center,Center-FVector(0,0,980),
					FCollisionObjectQueryParams(ECC_WorldStatic)) && Floor.ImpactNormal.Z > .65)
				{
					SigilNormal = Floor.ImpactNormal;
					SigilCenter = Floor.ImpactPoint + SigilNormal*3.;
				}
			}
			if (ID == TEXT("Mage.Thunder") || ID == TEXT("Mage.Storm") || ID == TEXT("Mage.Counter") || ID == TEXT("Mage.Counter.Air"))
				FX->Storm(Center, ID == TEXT("Mage.Storm"));
		}
		if (ID == TEXT("Mage.Storm"))
			if (auto* Feedback = GetOwner()->FindComponentByClass<UGhostCombatFeedbackComponent>())
				Feedback->Storm(Center);
	}
	TArray<ACharacter*> Victims;
	for (TActorIterator<ACharacter> It(GetWorld()); It; ++It)
	{
		auto* Other = *It;
		if (Other->IsA<AGhostCharacter>() == bPlayer || !Alive(Other)) continue;
		if (InArea(*Other)) Victims.Add(Other);
	}
	Victims.Sort([this](const ACharacter& A, const ACharacter& B)
	{
		if ((Target.Get()==&A) != (Target.Get()==&B)) return Target.Get()==&A;
		return FVector::DistSquared(A.GetActorLocation(),Center) < FVector::DistSquared(B.GetActorLocation(),Center);
	});
	for (auto* V : Victims)
	{
		if (!IsValid(this) || (Hit.Spell == EGhostSpell::Chain && Contacts.Num() >= 3)) break;
		if (!IsValid(V)) continue;
		Strike(V,Aim(*V),0.f);
	}
}

float AGhostCombatProjectile::TimeToContact(const ACharacter& Hero) const
{
	if (!IsEnemyBoltInFlight() || !Hit.bCanBeClashed || bImpactPending) return BIG_NUMBER;
	if (IsSwordWave())
	{
		const float Remaining = Duration - Age;
		FHitResult First;
		if (Remaining > 0.f && SweepFlight(Center + Velocity * Remaining, First) && First.GetActor() == &Hero)
			return First.Time * Remaining;
		return BIG_NUMBER;
	}
	const FVector Aim = GhostSpell::Aim(Hero);
	const float Speed = float(Velocity.Size());
	if (Speed <= 1.f) return BIG_NUMBER;
	const float Distance = float((Aim - Center).Dot(Velocity) / Speed);
	const float RadiusSum = Hit.Radius + Hero.GetSimpleCollisionRadius();
	if (Distance <= 0.f || FVector::DistSquared2D(Aim, Center + Velocity * (Distance / Speed)) > FMath::Square(RadiusSum))
		return BIG_NUMBER;
	return FMath::Max(0.f, (Distance - RadiusSum) / Speed);
}

bool AGhostCombatProjectile::SweepFlight(FVector End, FHitResult& First) const
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GhostMagicBolt),false,GetOwner());
	if (bEvaded && Target.IsValid()) Params.AddIgnoredActor(Target.Get());
	FHitResult Body, Block;
	// The prediction and flight use exactly the same volume and obstruction order.
	const auto Shape = IsSwordWave() ? FCollisionShape::MakeBox(FVector(8., Hit.Radius, 17.))
		: FCollisionShape::MakeSphere(FMath::Max(1.f,Hit.Radius));
	const FQuat Facing = IsSwordWave() ? Velocity.Rotation().Quaternion() : FQuat::Identity;
	const bool bWall = GetWorld()->SweepSingleByChannel(Block,Center,End,Facing,ECC_Visibility,Shape,Params);
	const bool bBody = GetWorld()->SweepSingleByObjectType(Body,Center,End,Facing,
		FCollisionObjectQueryParams(ECC_Pawn),Shape,Params);
	if (!bWall && !bBody) return false;
	First = bBody && (!bWall || Body.Time <= Block.Time) ? Body : Block;
	return true;
}

void AGhostCombatProjectile::Fly(float Delta)
{
	const float Travel = IsSwordWave() ? FMath::Clamp(Duration-Age+Delta,0.f,Delta) : Delta;
	const FVector Next = Center + Velocity*Travel;
	FHitResult First;
	Last = Center;
	if (!SweepFlight(Next,First))
	{
		Center = Next;
		if (Age >= Duration) ResolveImpact(nullptr, Center, 1.f);
		return;
	}
	if (Delta > 0.f) First.Time *= Travel / Delta;
	Center = First.Location;
	auto* Other = Cast<ACharacter>(First.GetActor());
	if (Other && bPlayer != Other->IsA<AGhostCharacter>())
	{
		auto* Victim = Other->FindComponentByClass<UGhostCombatComponent>();
		auto* Resolver = GetWorld()->GetSubsystem<UGhostClashSubsystem>();
		if (Victim && Resolver)
		{
			// Stop at first contact. A successful assist must redirect this very actor.
			bImpactPending = true;
			Resolver->QueueBolt(*this, *Victim, First.ImpactPoint, First.Time);
			return;
		}
	}
	ResolveImpact(Other, First.ImpactPoint, First.Time);
}

void AGhostCombatProjectile::ResolveImpact(ACharacter* Other, FVector Point, float Fraction)
{
	bImpactPending = false;
	if (IsSwordWave())
	{
		FinishWave(Other, Point, Fraction);
		return;
	}
	if (Other) Strike(Other,Point,Fraction);
	if (!IsValid(this)) return;
	if (bReflected) { bReflected = false; return; }
	if (Radius > 0.f && Other) Area();
	else
	{
		if (!bPlayer && Contacts.IsEmpty() && Caster.IsValid())
			UGhostCombatRecorder::Resolve(*Caster,Serial,Window,Fraction,EGhostRead::Miss);
		Burst();
		Destroy();
	}
}

void AGhostCombatProjectile::Tick(float Delta)
{
	Super::Tick(Delta);
	if (!Caster.IsValid() || !IsValid(GetOwner()) || (IsSwordWave() &&
		(!GhostSpell::Alive(Caster->Character) || !GhostSpell::Alive(Cast<ACharacter>(GetOwner())))))
	{
		Destroy();
		return;
	}
	if (bImpactPending) return;
	Age += Delta;
	if (State == EState::Charging)
	{
		if (!Caster->Active || Caster->AttackSerial != Serial) { Destroy(); return; }
		Origin = GhostSpell::Emitter(*Caster->Character, *Caster->ActiveSet, Hit);
	}
	else if (Age >= Duration && !IsSwordWave())
	{
		if (!bPlayer && State==EState::Flying && Contacts.IsEmpty())
			UGhostCombatRecorder::Resolve(*Caster,Serial,Window,1.f,EGhostRead::Miss);
		Destroy();
		return;
	}
	else if (State == EState::Flying) Fly(Delta);
	else if (State == EState::Field)
	{
		for (auto& Entry : Pulls)
		{
			ACharacter* V = Entry.Actor.Get();
			if (!GhostSpell::Alive(V) || UGhostExecutionComponent::Occupied(V) || Entry.Remaining <= 0.f) continue;
			auto* Combat = V->FindComponentByClass<UGhostCombatComponent>();
			if (!Combat || Combat->IsFrozen() || Combat->ResistsControl() || !LineClear(Center,GhostSpell::Aim(*V),V)) continue;
			if (FGhostThreat::IsSpecialAttack(V)) { Entry.Remaining = 0.f; continue; }
			FVector Offset = (Center - V->GetActorLocation()).GetSafeNormal2D();
			const float Gap = FVector::Dist2D(Center,V->GetActorLocation())-24.f;
			const float Step = FMath::Clamp(Gap,0.f,FMath::Min(Entry.Remaining,450.f*Delta));
			V->AddActorWorldOffset(Offset*Step,true);
			Entry.Remaining -= Step;
		}
	}
	if (!IsActorBeingDestroyed() && FApp::CanEverRender())
	{
		if (IsSwordWave()) DrawWave();
		else Draw();
	}
}

void AGhostCombatProjectile::Burst() const
{
	if (Sparks && GhostFeedback::ParticleScale() > 0.f)
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(),Sparks,Center,Velocity.Rotation(),FVector(.8f),
			true,true,ENCPoolMethod::AutoRelease);
}

void AGhostCombatProjectile::Clear(UWorld& World, AActor* Owner)
{
	for (TActorIterator<AGhostCombatProjectile> It(&World); It; ++It)
	{
		// A reflected sword wave belongs to both combatants for reset purposes.
		const bool bCaster = It->IsSwordWave() && It->Caster.IsValid() && It->Caster->GetOwner() == Owner;
		if (Owner ? (It->GetOwner() == Owner || bCaster) : (!It->bPlayer || It->IsSwordWave())) It->Destroy();
	}
}
