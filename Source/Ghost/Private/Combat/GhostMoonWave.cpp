#include "Combat/GhostCombatProjectile.h"
#include "AI/GhostRivalProfile.h"
#include "Characters/GhostCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Feedback/GhostCombatFeedbackComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Feedback/GhostCombatTime.h"
#include "Feedback/GhostRivalVisualComponent.h"
#include "NiagaraSystem.h"
#include "ProceduralMeshComponent.h"
#include "Training/GhostCombatRecorder.h"

namespace GhostMoonWave
{
	// Only the reflected edge picks up the incoming fighter's element.
	static FLinearColor Tint(const UGhostCombatComponent& Hero)
	{
		const auto* Set = Hero.SelectedSet();
		if (!Set) return FLinearColor::White;
		if (Set->bBriar) return {.08f,1.f,.27f};
		if (Set->OrbitProfile) return {.62f,.53f,1.f};
		if (Set->GroundLight == TEXT("Mage.Light1")) return {.49f,.16f,1.f};
		if (Set->GroundLight == TEXT("Fist.JabL")) return {1.f,.25f,.04f};
		if (Set->GroundLight == TEXT("Axe.Light1")) return {1.f,.018f,.07f};
		return {.23f,.68f,1.f};
	}
}

void AGhostCombatProjectile::LaunchWave()
{
	// The capsule centre is behind the sword: even the first centimetres of
	// the release must sweep for cover. Snapshot a new line for each cut.
	const auto* Source = Caster->Character.Get();
	Origin = Last = Center = UGhostTargetingComponent::AimPoint(*Source);
	FVector Aim = Source->GetActorForwardVector();
	if (Target.IsValid())
	{
		// Footwork already committed the yaw. Never snap toward a sidestep.
		const FVector Line = UGhostTargetingComponent::AimPoint(*Target) - Origin;
		Aim.Z = FMath::Clamp(Line.Z / FMath::Max(Line.Size2D(),100.),-.55,.55);
		Aim.Normalize();
	}
	Velocity = Aim * Hit.ProjectileSpeed;
	const float Range = Caster->Active->WaveRange;
	Duration = (Hit.Cut == EGhostCutRole::HeavyWave ? Range : FMath::Min(Range,1800.f)) / FMath::Max(1.f,Hit.ProjectileSpeed);
	State = EState::Flying;
	if (FApp::CanEverRender())
	{
		Surface->SetMaterial(0,GhostFeedback::Material(TEXT("M_ImpactGlow")));
		Surface->SetMaterial(1,GhostFeedback::Material(TEXT("M_KatanaSlash")));
		Surface->SetTranslucentSortPriority(2);
		DrawWave();
	}
}

float AGhostCombatProjectile::TimeUntilPassed(const ACharacter& Hero) const
{
	if (!IsSwordWave() || !IsEnemyBoltInFlight()) return 0.f;
	// The hero can step back into the path after an initial sidestep. Allow the
	// trailing edge to clear the whole capsule before starting a rush.
	const float Along = FVector::DotProduct(Hero.GetActorLocation()-Center,Incoming());
	const float Behind = Hero.GetSimpleCollisionRadius()+8.f;
	return FMath::Clamp((Along+Behind)/FMath::Max(1.f,Hit.ProjectileSpeed),0.f,FMath::Max(0.f,Duration-Age));
}

bool AGhostCombatProjectile::EvadeWaves(UGhostCombatComponent& Hero, float Seconds)
{
	bool bEvadedAny = false;
	for (TActorIterator<AGhostCombatProjectile> It(Hero.GetWorld()); It; ++It)
	{
		if (!It->IsSwordWave() || !It->Caster.IsValid() || It->Target.Get() != Hero.Character.Get()) continue;
		const float ETA = It->TimeToContact(*Hero.Character);
		if (ETA <= UE_KINDA_SMALL_NUMBER || ETA > Seconds + UE_KINDA_SMALL_NUMBER) continue;
		It->bEvaded = true;
		bEvadedAny = true;
		UGhostCombatRecorder::Resolve(*It->Caster, It->Serial, It->Window, 1.f,
			EGhostRead::Dodge, ETA, Seconds, 0.f, It->Velocity);
	}
	return bEvadedAny;
}

void AGhostCombatProjectile::ReflectWave(UGhostCombatComponent& Hero, FVector Point, bool bAssist)
{
	// Preserve the original caster, serial and window for the entire round
	// trip. Switching or beginning another move must never retarget this hit.
	bPlayer = true;
	SetOwner(Hero.Character);
	Target = Caster->Character;
	const bool bHeavy = Hit.Cut == EGhostCutRole::HeavyWave;
	ReturnStrain = bAssist ? (bHeavy ? 25.f : 18.f) : (bHeavy ? 35.f : 25.f);
	ReturnTint = GhostMoonWave::Tint(Hero);
	const FVector Aim = UGhostTargetingComponent::AimPoint(*Target) - Point;
	Origin = Last = Center = Point;
	Velocity = Aim.GetSafeNormal(UE_SMALL_NUMBER,-Incoming()) * (Hit.ProjectileSpeed * 1.55f);
	Age = 0.f;
	Duration /= 1.55f;
	if (FApp::CanEverRender())
	{
		Sparks = LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Combat/FX/Niagara/NS_Assist.NS_Assist"));
		DrawWave();
	}
}

void AGhostCombatProjectile::FinishWave(ACharacter* Other, FVector Point, float Fraction)
{
	auto* Source = Caster.Get();
	if (!Source || !IsValid(Source->Character) || !Source->Health || Source->Health->IsDead())
	{
		Destroy();
		return;
	}
	const uint32 SourceReset = Source->ResetSerial;
	if (bPlayer)
	{
		float Spent = 0.f;
		if (Other && Other == Target.Get() && !UGhostExecutionComponent::Protected(Other))
		{
			if (auto* Stance = Other->FindComponentByClass<UGhostGuardComponent>(); Stance && !Stance->IsBroken())
			{
				const float Before = Stance->GetPosture();
				const bool bBroke = Stance->Strain(ReturnStrain, Incoming().GetSafeNormal2D());
				if (!IsValid(this) || Source->ResetSerial != SourceReset) return;
				Spent = Before-Stance->GetPosture();
				if (bBroke)
				{
					if (auto* FX = GetOwner()->FindComponentByClass<UGhostCombatFeedbackComponent>())
						FX->BreakContact(Point, Other);
				}
				else if (auto* Visual = Other->FindComponentByClass<UGhostRivalVisualComponent>())
					Visual->Blocked(Point,Hit.Cut == EGhostCutRole::HeavyWave,false);
			}
		}
		UGhostCombatRecorder::WaveReturned(*Source,Serial,Window,Spent);
		if (IsValid(this) && Other) Burst();
		Destroy();
		return;
	}
	auto* Hero = Other ? Other->FindComponentByClass<UGhostCombatComponent>() : nullptr;
	if (bEvaded || !Hero || !Other->IsA<AGhostCharacter>() || !Hero->Health || Hero->Health->IsDead() ||
		UGhostExecutionComponent::Protected(Other))
	{
		if (!bEvaded) UGhostCombatRecorder::Resolve(*Source,Serial,Window,Fraction,EGhostRead::Miss,0.f,0.f,0.f,Velocity);
		Destroy();
		return;
	}

	const uint32 HeroReset = Hero->ResetSerial;
	FGhostHitContext C;
	C.Attacker = Source->Character;
	C.Victim = Other;
	C.MoveID = ID;
	C.HitIndex = Window;
	C.SourceBone = Hit.Bone;
	C.AttackDirection = Incoming();
	C.ImpactNormal = -C.AttackDirection;
	C.SlashDirection = FVector::UpVector.Cross(C.AttackDirection) * (Window % 2 ? -1. : 1.);
	C.ImpactPoint = Point;
	C.HitBone = Other->GetMesh()->FindClosestBone(Point);
	auto* Party = Other->FindComponentByClass<UGhostPartyComponent>();
	const bool bAssist = Hit.bCanBeClashed && Party && Party->TryAssist(*Source,C,true,Fraction,true);
	if (!IsValid(this) || Source->ResetSerial != SourceReset || Hero->ResetSerial != HeroReset) return;
	if (!bAssist && Hero->bGuardDown && Hero->Active && Hero->SampleTick == GFrameCounter)
		Hero->TryRaiseGuard(FMath::Lerp(Hero->SampleStart,Hero->Frame,Fraction));
	const double Facing = -Incoming().GetSafeNormal2D().Dot(Other->GetActorForwardVector());
	if (bAssist || (Hit.bCanBeClashed && Hero->CanInstantGuard(Fraction,Facing)))
	{
		const FVector Incident = Velocity;
		ReflectWave(*Hero,Point,bAssist);
		// Stop only the pending threat route of this cast. Detached waves still
		// travel and reflect independently, even if a new attack has started.
		if (bAssist && Source->AttackSerial == Serial && Source->CurrentMove() == ID)
		{
			const auto* Set = Cast<UGhostRivalProfile>(Source->CurrentSet());
			const auto* Branch = Set ? Set->Finisher(ID) : nullptr;
			if (Branch && !Branch->Next(ID).IsNone()) Source->RetireFollowUps();
		}
		if (!bAssist)
		{
			// Consume exactly one press. Keep ordinary defense available for
			// the next projectile, without granting a melee riposte.
			Hero->GuardPressedAt = -1.;
			UGhostCombatTime::Parry(*Hero,Hit.Cut,Hit.Cut == EGhostCutRole::HeavyWave);
			if (auto* Guard = Other->FindComponentByClass<UGhostGuardComponent>())
				Guard->Parry(C,Hit,C.SlashDirection.Dot(Other->GetActorRightVector()) > 0.,false);
			Hero->OnPerfectClash.Broadcast(C);
		}
		if (IsValid(this) && Source->ResetSerial == SourceReset && Hero->ResetSerial == HeroReset)
			UGhostCombatRecorder::Resolve(*Source,Serial,Window,Fraction,bAssist ? EGhostRead::Assist : EGhostRead::Meet,
				0.f,0.f,0.f,Incident);
		return;
	}

	// A cast remains detached even when the caster is still winding up the
	// next wave. Its own hit stop and confirmation must not delay that wave.
	FGhostGuardResult Guard;
	const bool bApplied = Source->ApplyHit(C,Hit,Serial,true,true,Fraction,&Guard);
	if (IsValid(this) && Source->ResetSerial == SourceReset && Hero->ResetSerial == HeroReset)
		UGhostCombatRecorder::Contact(*Source,Serial,Window,Fraction,bApplied,Guard,Velocity);
	Destroy();
}
