#include "AI/GhostHordeDirector.h"

#include "Characters/GhostHordeFighter.h"
#include "Camera/PlayerCameraManager.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Combat/GhostThreat.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "NavigationSystem.h"
#include "Training/GhostGymGameMode.h"

namespace GhostHorde
{
	// Test the torso against the camera frustum, including a margin for the
	// windup. Avoid render timestamps so the same decisions work under NullRHI.
	struct FView
	{
		FVector Eye;
		FRotator Rotation;
		double Width = 1., Height = .5625;

		explicit FView(const APawn& Player)
		{
			Rotation = Player.GetControlRotation();
			Eye = Player.GetActorLocation()-Rotation.Vector()*360.;
			if (const auto* PC = Cast<APlayerController>(Player.GetController()); PC && PC->PlayerCameraManager)
			{
				PC->GetPlayerViewPoint(Eye,Rotation);
				const float FOV = FMath::Clamp(PC->PlayerCameraManager->GetFOVAngle(),40.f,130.f);
				Width = FMath::Tan(FMath::DegreesToRadians(FOV*.5f));
				int32 X = 0, Y = 0;
				PC->GetViewportSize(X,Y);
				Height = Width * (X > 0 && Y > 0 ? double(Y)/X : .5625);
			}
		}

		bool Readable(const ACharacter& Fighter) const
		{
			return Readable(UGhostTargetingComponent::AimPoint(Fighter));
		}

		bool Readable(FVector Point) const
		{
			const FVector Local = Rotation.UnrotateVector(Point-Eye);
			return Local.X > 85. && FMath::Abs(Local.Y) < Local.X*Width*.87 && FMath::Abs(Local.Z) < Local.X*Height*.90;
		}
	};

	static bool HasEnemyBolt(UWorld* World)
	{
		for (TActorIterator<AGhostCombatProjectile> It(World); It; ++It)
			if (It->IsEnemyBoltInFlight()) return true;
		return false;
	}

	static bool CanAct(const AGhostHordeFighter& Fighter)
	{
		return !Fighter.IsPassive() && !Fighter.Combat->IsBusy() && !Fighter.GetCharacterMovement()->IsFalling();
	}

	static bool ClearShotFrom(const AGhostHordeFighter& Fighter, const APawn& Player, FVector From)
	{
		const FVector To = Player.GetActorLocation() + FVector::UpVector * Player.GetSimpleCollisionHalfHeight()*.26;
		FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostCastLane), false, &Fighter);
		Query.AddIgnoredActor(&Player);
		auto* World = Fighter.GetWorld();
		return !World->LineTraceTestByChannel(From, To, ECC_Visibility, Query)
			&& !World->SweepTestByObjectType(From, To, FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn),
				FCollisionShape::MakeSphere(31.f), Query);
	}

	static bool ClearShot(const AGhostHordeFighter& Fighter, const APawn& Player)
	{
		return ClearShotFrom(Fighter,Player,UGhostTargetingComponent::AimPoint(Fighter));
	}
}

UGhostHordeDirector::UGhostHordeDirector()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = .10f;
}

void UGhostHordeDirector::ResetFormation()
{
	Slots.Reset();
	Arrivals.Reset();
	LastDangerEnd = -1.;
	bSuspended = false;
	auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
	const auto* Gym = CastChecked<AGhostGymGameMode>(GetOwner());
	if (Gym->GetWave() == 1)
	{
		SpecialReadyAt = QuietUntil = 0.;
		bPreferCaster = false;
	}
	for (auto& Enemy : Gym->GetEnemies())
	{
		auto* Fighter = Cast<AGhostHordeFighter>(Enemy.Get());
		if (!Fighter) continue;
		auto& Slot = Slots.AddDefaulted_GetRef();
		Slot.Actor = Fighter;
		Slot.Goal = Fighter->GetActorLocation();
		Slot.Angle = Player ? float(FMath::FindDeltaAngleDegrees(Player->GetControlRotation().Yaw,
			(Slot.Goal - Player->GetActorLocation()).Rotation().Yaw)) : 0.f;
		const float Arc = Fighter->IsRanged() ? 36.f : 63.f;
		Slot.Angle = FMath::Clamp(Slot.Angle,-Arc,Arc);
		Slot.Ready = GetWorld()->GetTimeSeconds() + (Fighter->IsRanged() ? .80 : .42);
	}
}

void UGhostHordeDirector::Suspend(bool bPause)
{
	bSuspended = bPause;
	Arrivals.Reset();
	for (auto& Slot : Slots)
	{
		Slot.bHasTurn = false;
		Slot.Committed = NAME_None;
		Slot.VisibleTicks = 0;
		if (bPause && Slot.Actor.IsValid())
		{
			Slot.Goal = Slot.Actor->GetActorLocation() - FVector::UpVector * Slot.Actor->GetSimpleCollisionHalfHeight();
			if (auto* Controller = Slot.Actor->GetController(); Controller && GhostHorde::CanAct(*Slot.Actor))
				Controller->StopMovement();
		}
		Slot.Ready = GetWorld()->GetTimeSeconds() + .50;
	}
}

bool UGhostHordeDirector::Destination(const AGhostEnemyCharacter& Fighter, FVector& Out) const
{
	for (const auto& Slot : Slots)
		if (Slot.Actor.Get() == &Fighter)
		{
			Out = Slot.Goal;
			return true;
		}
	return false;
}

double UGhostHordeDirector::Arrival(const FGhostMoveDefinition& Move, const FGhostHitWindow& Hit, double Distance)
{
	const bool bProjectile = Hit.Shape == EGhostHitShape::Spell && Hit.Spell == EGhostSpell::Bolt;
	const double Flight = bProjectile ? FMath::Max(0., Distance - 70.) / FMath::Max(1.f, Hit.ProjectileSpeed) : 0.;
	return (Hit.Start - Move.StartFrame) / FMath::Max(1.f,Move.FPS()*Move.Rate) + Flight;
}

FName UGhostHordeDirector::ProposedAttack(const AGhostHordeFighter& Fighter, const APawn& Player) const
{
	if (bSuspended || !GhostHorde::CanAct(Fighter)) return NAME_None;
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now < QuietUntil) return NAME_None;
	const auto* Slot = Slots.FindByPredicate([&](const FSlot& S){ return S.Actor.Get() == &Fighter; });
	if (!Slot || !Slot->bHasTurn || !Slot->Committed.IsNone() || Slot->VisibleTicks < 2
		|| !GhostHorde::FView(Player).Readable(Fighter)) return NAME_None;
	const double Distance = Fighter.GetHorizontalDistanceTo(&Player);
	FName ID;
	if (Fighter.IsRanged())
	{
		if (Distance <= 204.) ID = TEXT("Enemy.Mage.Push");
		else
		{
			if (Distance < 650. || Distance > 1200. || !GhostHorde::ClearShot(Fighter,Player)) return NAME_None;
			static const FName Spells[] = { TEXT("Enemy.Mage.Bolt"), TEXT("Enemy.Mage.Volley1"),
				TEXT("Enemy.Mage.Blast"), TEXT("Enemy.Mage.Volley2"), TEXT("Enemy.Mage.Volley3") };
			ID = Spells[Slot->Turns % UE_ARRAY_COUNT(Spells)];
		}
	}
	else if (Distance <= 144.) ID = TEXT("Enemy.Punch");
	else if (Distance >= 187. && Distance <= 310. && Slot->Turns % 2 == 0) ID = TEXT("Enemy.Lunge");
	const auto* Set = Fighter.Combat->CurrentSet();
	const auto* Move = Set && !ID.IsNone() ? Set->Find(ID) : nullptr;
	if (!Move) return NAME_None;
	// A special uses the same turn, sight line and camera gates as its ordinary equivalent.
	// Give the opposite role first refusal for two seconds, then allow a lone survivor.
	if (Now >= SpecialReadyAt && (Fighter.IsRanged() == bPreferCaster || Now >= SpecialReadyAt + 2.) &&
		(ID == TEXT("Enemy.Lunge") || (Fighter.IsRanged() && Distance >= 650.)))
	{
		const FName Variant = Fighter.IsRanged() ? TEXT("Enemy.Mage.Blast.Red") : TEXT("Enemy.Lunge.Blue");
		if (const auto* Threat = Set->Find(Variant); Threat && !Threat->Hits.IsEmpty())
		{
			const double Start = Now + Arrival(*Threat,Threat->Hits[0],Distance);
			// No old volley may arrive during the tell or overlap the response window.
			if (LastDangerEnd <= Now && Start - LastDangerEnd >= FGhostThreat::GroupSeparation &&
				!GhostHorde::HasEnemyBolt(GetWorld()))
				return Variant;
		}
	}
	// A volley is one commitment. Keep every one of its predicted arrivals
	// clear of the other role, including projectiles already in the air.
	for (const auto& Hit : Move->Hits)
	{
		const double At = Now + Arrival(*Move, Hit, Distance);
		for (double Booked : Arrivals)
			if (FMath::Abs(Booked - At) < .65) return NAME_None;
	}
	return ID;
}

void UGhostHordeDirector::Commit(AGhostHordeFighter& Fighter, FName MoveID)
{
	const auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
	const auto* Move = Fighter.Combat->CurrentSet()->Find(MoveID);
	if (!Move || !Player) return;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto& Slot : Slots)
		if (Slot.Actor.Get() == &Fighter)
		{
			Slot.Committed = MoveID;
			++Slot.Turns;
			const float FPS = FMath::Max(1.f,Move->FPS()*Move->Rate);
			for (const auto& Hit : Move->Hits)
			{
				const double At = Now + Arrival(*Move, Hit, Fighter.GetHorizontalDistanceTo(Player));
				Arrivals.Add(At);
				LastDangerEnd = FMath::Max(LastDangerEnd, At + (Hit.End + 1. - Hit.Start) / FPS);
			}
			if (FGhostThreat::IsSpecial(*Move))
			{
				SpecialReadyAt = Now + FGhostThreat::GroupCooldown;
				bPreferCaster = !Fighter.IsRanged();
				QuietUntil = Now + (Move->Hits.Last().End + 1.f - Move->StartFrame) /
					FMath::Max(1.f,Move->FPS()*Move->Rate) + FGhostThreat::GroupSeparation;
			}
			return;
		}
}

void UGhostHordeDirector::Assign(bool bRanged, const APawn& Player, double Now)
{
	FSlot* Next = nullptr;
	double Best = TNumericLimits<double>::Max();
	for (auto& Slot : Slots)
	{
		const auto* Fighter = Slot.Actor.Get();
		if (!Fighter || Fighter->IsRanged() != bRanged) continue;
		if (!Slot.Committed.IsNone())
		{
			if (Fighter->Combat->CurrentMove() == Slot.Committed && !Fighter->Health->IsDead()) return;
			Slot.Committed = NAME_None;
			Slot.bHasTurn = false;
			Slot.Ready = Now + Fighter->AttackRecovery();
		}
		if (Slot.bHasTurn)
		{
			if (GhostHorde::CanAct(*Fighter) && Slot.VisibleTicks > 0 && Now < Slot.AssignedUntil) return;
			Slot.bHasTurn = false;
			Slot.Ready = Now + .55;
		}
		if (Now < Slot.Ready || Slot.VisibleTicks < 2 || !GhostHorde::CanAct(*Fighter)) continue;
		const double Distance = Fighter->GetHorizontalDistanceTo(&Player);
		// A temporarily blocked lane can break ties but must not cost an entire round.
		const double Penalty = bRanged && Distance > 204. && !GhostHorde::ClearShot(*Fighter, Player) ? 1400. : 0.;
		const double Score = Slot.Turns * 4000. + Distance + Penalty;
		if (Score < Best) { Best = Score; Next = &Slot; }
	}
	if (Next)
	{
		Next->bHasTurn = true;
		Next->AssignedUntil = Now + (bRanged ? 2.5 : 3.5);
	}
}

void UGhostHordeDirector::Position(const APawn& Player, double Now)
{
	auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!Nav) return;
	FVector Center = Player.GetActorLocation() - FVector::UpVector * Player.GetSimpleCollisionHalfHeight();
	FNavLocation Floor;
	if (Nav->ProjectPointToNavigation(Center,Floor,FVector(120.,120.,5000.))) Center.Z = Floor.Location.Z;
	const GhostHorde::FView View(Player);
	const double Heading = bSuspended ? Player.GetControlRotation().Yaw : View.Rotation.Yaw;
	const auto* Targeting = Player.FindComponentByClass<UGhostTargetingComponent>();
	const auto* Locked = Targeting ? Targeting->GetLockedTarget() : nullptr;
	FVector Partner = Center;
	TArray<FVector,TInlineAllocator<5>> Reserved;
	TArray<FVector,TInlineAllocator<2>> FiringLanes;
	for (const auto& Slot : Slots)
	{
		const auto* Actor = Slot.Actor.Get();
		if (bSuspended && Actor && UGhostExecutionComponent::Occupied(Actor))
		{
			Partner = Actor->GetActorLocation();
			Partner.Z = Center.Z;
		}
		if (!Actor || (!Slot.bHasTurn && Slot.Committed.IsNone())) continue;
		// Reserve the caster's lane during approach too. Waiting melee units can then
		// move clear before the cast starts instead of displacing the caster repeatedly.
		if (!Slot.Committed.IsNone()) Reserved.Add(Actor->GetActorLocation());
		if (Actor->IsRanged() && Slot.Committed != TEXT("Enemy.Mage.Blast") &&
			Slot.Committed != TEXT("Enemy.Mage.Blast.Red") && Slot.Committed != TEXT("Enemy.Mage.Push"))
		{
			const FVector From = Actor->GetActorLocation();
			FiringLanes.Add(FVector(From.X,From.Y,Center.Z));
		}
	}
	for (int32 I=0; I<Slots.Num(); ++I)
	{
		auto& Slot = Slots[I];
		const auto* Fighter = Slot.Actor.Get();
		if (!Fighter || !Slot.Committed.IsNone() || !GhostHorde::CanAct(*Fighter)) continue;
		const bool bAiming = Fighter->IsRanged() && Slot.bHasTurn;
		if (bAiming && FMath::IsWithinInclusive(Fighter->GetHorizontalDistanceTo(&Player),650.f,1200.f)
			&& View.Readable(*Fighter) && GhostHorde::ClearShot(*Fighter,Player))
		{
			// Hold a clear shot while waiting for the previous impact reservation.
			Slot.Goal = Fighter->GetActorLocation() - FVector::UpVector * Fighter->GetSimpleCollisionHalfHeight();
			Reserved.Add(Slot.Goal);
			continue;
		}
		const bool bApproach = !bSuspended && !Fighter->IsRanged() && Slot.bHasTurn;
		const float Radius = bApproach ? 108.f : Fighter->IsRanged() ? 870.f + (I%2)*112.f :
			bSuspended ? 380.f + (I%3)*30.f : 310.f + (I%3)*48.f;
		const double Current = (Fighter->GetActorLocation()-Center).Rotation().Yaw;
		const double Sway = (Fighter->IsRanged() ? 12. : 22.) * FMath::Sin(Now*.86 + I*1.7);
		// Advance along the arc. A player sprinting past a formation should
		// never send every enemy straight back through the player's capsule.
		// The focused actor drives camera yaw. Don't feed that yaw back into its own bearing.
		const double Angle = bApproach || (!bSuspended && Locked == Fighter) ? Current :
			FMath::FixedTurn(Current,Heading+Slot.Angle+Sway,48.);
		// Search adjacent slots when the hero is near a wall. The same member
		// keeps its nominal bearing, so units step aside instead of swapping lanes.
		for (int32 Try=0; Try<16; ++Try)
		{
			const float Yaw = Angle + ((Try+1)/2) * (Try%2 ? 22.5f : -22.5f);
			const FVector Point = Center + FRotator(0,Yaw,0).Vector()*Radius;
			FNavLocation Goal;
			if (!Nav->ProjectPointToNavigation(Point, Goal, FVector(48,48,180))) continue;
			const auto Crowded = [&](const FVector& Other)
			{
				return FVector::DistSquared2D(Goal.Location, Other) < FMath::Square(158.);
			};
			if (Reserved.ContainsByPredicate(Crowded)) continue;
			if (Slots.ContainsByPredicate([&](const FSlot& S)
				{ return &S != &Slot && S.Actor.IsValid() && !S.Actor->Health->IsDead() && Crowded(S.Actor->GetActorLocation()); }))
				continue;
			// Walk around a teammate's telegraphed bolt. A caster whose lane is
			// blocked also searches adjacent bearings before asking for another turn.
			const FVector Flat(Goal.Location.X,Goal.Location.Y,Center.Z);
			if (bSuspended)
			{
				if (FMath::PointDistToSegmentSquared(Flat,Center,Partner) < FMath::Square(205.f)) continue;
				// Clear the actual route as well as its endpoint. A spectator who
				// starts too close may move away, never deeper into the paired shot.
				FVector From = Fighter->GetActorLocation(), RoutePoint, StagePoint;
				From.Z = Center.Z;
				FMath::SegmentDistToSegmentSafe(From,Flat,Center,Partner,RoutePoint,StagePoint);
				const float StartGap = FMath::PointDistToSegmentSquared(From,Center,Partner);
				if (FVector::DistSquared(RoutePoint,StagePoint)+1. < FMath::Min(StartGap,FMath::Square(170.f))) continue;
			}
			// Only the active caster can walk along its own reserved lane.
			if (!bAiming && FiringLanes.ContainsByPredicate([&](const FVector& From)
				{ return FMath::PointDistToSegmentSquared(Flat,From,Center) < FMath::Square(76.f); })) continue;
			if (bAiming)
			{
				const FVector Aim = Goal.Location + FVector::UpVector * Fighter->GetSimpleCollisionHalfHeight() * 1.26;
				if (!View.Readable(Aim) || !GhostHorde::ClearShotFrom(*Fighter,Player,Aim)) continue;
			}
			Slot.Goal = Goal.Location;
			Reserved.Add(Slot.Goal);
			break;
		}
	}
}

void UGhostHordeDirector::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
	Super::TickComponent(Delta, Type, Tick);
	auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
	if (!Player) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (bSuspended)
	{
		const auto* Gym = CastChecked<AGhostGymGameMode>(GetOwner());
		if (Gym->bExecuting && !Gym->IsPassive() && !Gym->BetweenWaves()) Position(*Player,Now);
		return;
	}
	const GhostHorde::FView View(*Player);
	for (auto& Slot : Slots)
		Slot.VisibleTicks = Slot.Actor.IsValid() && View.Readable(*Slot.Actor) ? FMath::Min(Slot.VisibleTicks+1,2) : 0;
	// The player may retreat after booking. Cover the last unsampled fraction
	// when an in-flight bolt disappears between director ticks.
	if (GhostHorde::HasEnemyBolt(GetWorld()))
		LastDangerEnd = FMath::Max(LastDangerEnd, Now + PrimaryComponentTick.TickInterval);
	Arrivals.RemoveAll([Now](double At){ return At + FGhostThreat::GroupSeparation < Now; });
	Assign(false,*Player,Now);
	Assign(true,*Player,Now);
	Position(*Player,Now);
}

bool UGhostHordeDirector::Telegraph(const AGhostEnemyCharacter& Fighter, float& Progress)
{
	const auto* Set = Fighter.Combat->CurrentSet();
	const auto* Move = Set ? Set->Find(Fighter.Combat->CurrentMove()) : nullptr;
	if (!Move || Move->Hits.IsEmpty() || Fighter.Health->IsDead()) return false;
	const float Frame = Fighter.Combat->GetFrame();
	for (const auto& Hit : Move->Hits)
		if (Frame < Hit.Start)
		{
			Progress = FMath::Clamp((Frame-Move->StartFrame)/FMath::Max(1.f,float(Hit.Start-Move->StartFrame)),0.f,1.f);
			return true;
		}
	return false;
}
