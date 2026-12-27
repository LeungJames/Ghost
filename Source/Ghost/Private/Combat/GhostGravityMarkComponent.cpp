#include "Combat/GhostGravityMarkComponent.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "ProceduralMeshComponent.h"

UGhostGravityMarkComponent::UGhostGravityMarkComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UGhostGravityMarkComponent::Mark(UGhostCombatComponent& Source)
{
	Caster = &Source;
	SourceReset = Source.ResetSerial;
	Expires = GetWorld()->GetTimeSeconds()+3.;
	SetComponentTickEnabled(true);
}

bool UGhostGravityMarkComponent::MarkedBy(const UGhostCombatComponent& Source) const
{
	return Caster.Get() == &Source && Source.ResetSerial == SourceReset && Expires > GetWorld()->GetTimeSeconds();
}

void UGhostGravityMarkComponent::Clear()
{
	if (Ring) Ring->SetVisibility(false);
	Caster.Reset();
	Pull = FVector::ZeroVector;
	Expires = 0.;
	SetComponentTickEnabled(false);
}

void UGhostGravityMarkComponent::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta,Type,Tick);
	auto* Enemy = CastChecked<AGhostEnemyCharacter>(GetOwner());
	if (!Caster.IsValid() || Caster->ResetSerial != SourceReset || Enemy->Health->IsDead() ||
		UGhostExecutionComponent::Occupied(Enemy) || Caster->Health->IsDead())
	{
		Clear();
		return;
	}
	DrawMark();
	if (!Pull.IsNearlyZero())
	{
		if (Enemy->Combat->IsFrozen()) return;
		const FVector Step = Pull.GetClampedToMaxSize(420.f*Delta);
		Enemy->AddActorWorldOffset(Step,true);
		Pull -= Step;
	}
	else if (!MarkedBy(*Caster)) Clear();
}

bool UGhostGravityMarkComponent::Burst(UGhostCombatComponent& Source, const FGhostHitContext& Contact, const FGhostHitWindow& Cut)
{
	const auto* Anchor = Contact.Victim->FindComponentByClass<UGhostGravityMarkComponent>();
	if (!Anchor || !Anchor->MarkedBy(Source)) return false;
	const FVector Center = Contact.Victim->GetActorLocation();
	const uint32 Serial = Source.AttackSerial;
	const uint32 Reset = Source.ResetSerial;
	FGhostHitWindow Hit;
	Hit.Shape = EGhostHitShape::Impact;
	Hit.Damage = 18.f;
	Hit.PoiseDamage = 12.f;
	Hit.bLowStagger = true;
	Hit.HitStop = 0.f;
	Hit.bCanClash = Hit.bCanBeClashed = false;
	Hit.Presentation = Cut.Presentation;
	Hit.Impact = Cut.Impact;
	Hit.PresentationScale = .6f;
	bool bFirst = true;
	for (TActorIterator<AGhostEnemyCharacter> It(Source.GetWorld()); It; ++It)
	{
		if (Source.ResetSerial != Reset) break;
		auto* Enemy = *It;
		auto* Mark = Enemy->FindComponentByClass<UGhostGravityMarkComponent>();
		if (!Mark || !Mark->MarkedBy(Source) || UGhostExecutionComponent::Protected(Enemy)) continue;
		const FVector Offset = Center - Enemy->GetActorLocation();
		if (Offset.SizeSquared() > FMath::Square(320.)) continue;
		FCollisionQueryParams Query(SCENE_QUERY_STAT(OrbitBurst),false,Enemy);
		Query.AddIgnoredActor(Contact.Victim);
		Query.AddIgnoredActor(Source.Character);
		if (Source.GetWorld()->LineTraceTestByChannel(Center,Enemy->GetActorLocation(),ECC_Visibility,Query)) continue;
		Mark->Expires = 0.;
		if (Enemy->Health->IsDead()) continue;

		FGhostHitContext C = Contact;
		C.Victim = Enemy;
		C.MoveID = TEXT("Orbit.Burst");
		C.HitIndex = INDEX_NONE;
		C.ImpactPoint = Enemy->GetActorLocation();
		C.HitBone = TEXT("spine_03");
		C.SlashDirection = C.AttackDirection = Offset.GetSafeNormal2D(UE_SMALL_NUMBER,Contact.AttackDirection);
		if (!Source.ApplyHit(C,Hit,Serial,bFirst,true)) continue;
		bFirst = false;
		auto* Target = Enemy->Combat.Get();
		const float Now = Source.GetWorld()->GetTimeSeconds();
		if (Source.ResetSerial == Reset && !Target->Poise && Now >= Target->GravityImmuneUntil && !Enemy->Health->IsDead())
		{
			Target->GravityImmuneUntil = Now + 2.f;
			Mark->Pull = Offset.GetSafeNormal2D()*FMath::Clamp(Offset.Size2D()-72.,0.,70.);
		}
	}
	return true;
}
