#include "AI/GhostHordeDirector.h"

#include "AI/GhostMeleeCombo.h"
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
#include "Ghost/Ghost.h"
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
		return !Fighter.Health->IsDead() && !Fighter.IsPassive() && !Fighter.Combat->IsBusy() && !Fighter.IsRecoiling()
			&& !Fighter.GetCharacterMovement()->IsFalling();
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

	// Leave a navigable retreat corridor, preferring the back of the view.
	// Along a wall this becomes a side exit rather than a gap into the wall.
	static FVector EscapeRoute(UNavigationSystemV1& Nav, const APawn& Player, FVector Center, double Heading)
	{
		const FVector Lift = FVector::UpVector * Player.GetSimpleCollisionHalfHeight();
		const auto Probe = FCollisionShape::MakeSphere(Player.GetSimpleCollisionRadius());
		const FCollisionQueryParams Query(SCENE_QUERY_STAT(GhostEscape), false, &Player);
		for (const double Offset : {180.,135.,-135.,90.,-90.,45.,-45.,0.})
		{
			const FVector Point = Center + FRotator(0,Heading + Offset,0).Vector()*380.;
			FNavLocation Goal;
			if (!Nav.ProjectPointToNavigation(Point,Goal,FVector(38,38,95))) continue;
			if (!Player.GetWorld()->SweepTestByChannel(Center+Lift,Point+Lift,FQuat::Identity,ECC_Pawn,Probe,Query))
				return Point;
		}
		return Center;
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
	AttacksPausedUntil = 0.;
	LastBoltAt = -1.;
	bSuspended = false;
	auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
	const auto* Gym = CastChecked<AGhostGymGameMode>(GetOwner());
	if (Gym->GetWave() == 1)
	{
		SpecialReadyAt = 0.;
		bPreferCaster = false;
	}
	for (auto& Enemy : Gym->GetEnemies())
	{
		auto* Fighter = Cast<AGhostHordeFighter>(Enemy.Get());
		if (!Fighter) continue;
		Fighter->ClearRecoil();
		if (auto* Mage = Cast<AGhostRangedEnemyCharacter>(Fighter)) Mage->ResetSight();
		auto& Slot = Slots.AddDefaulted_GetRef();
		Slot.Actor = Fighter;
		Slot.ProgressFrom = Slot.Goal = Fighter->GetActorLocation();
		Slot.LastProgress = GetWorld()->GetTimeSeconds();
		Slot.Angle = Player ? float(FMath::FindDeltaAngleDegrees(Player->GetControlRotation().Yaw,
			(Slot.Goal - Player->GetActorLocation()).Rotation().Yaw)) : 0.f;
		const float Arc = Fighter->IsRanged() ? 36.f : 63.f;
		Slot.Angle = FMath::Clamp(Slot.Angle,-Arc,Arc);
		Slot.Side = Slot.Angle > 0.f ? -1 : 1;
		Slot.Ready = GetWorld()->GetTimeSeconds() + (Fighter->IsRanged() ? .80 : .42);
	}
}

void UGhostHordeDirector::Suspend(bool bPause)
{
	bSuspended = bPause;
	Arrivals.Reset();
	LastBoltAt = -1.;
	for (auto& Slot : Slots)
	{
		Slot.bHasGoal = Slot.bHasTurn = false;
		Slot.Committed = NAME_None;
		Slot.VisibleTicks = 0;
		Slot.RerouteUntil = Slot.FeintUntil = 0.;
		Slot.LastProgress = GetWorld()->GetTimeSeconds();
		if (auto* Fighter = Slot.Actor.Get()) Fighter->ClearRecoil();
		if (auto* Mage = Cast<AGhostRangedEnemyCharacter>(Slot.Actor.Get())) Mage->ResetSight();
		if (bPause && Slot.Actor.IsValid())
		{
			Slot.Goal = Slot.Actor->GetActorLocation() - FVector::UpVector * Slot.Actor->GetSimpleCollisionHalfHeight();
			if (auto* Controller = Slot.Actor->GetController(); Controller && GhostHorde::CanAct(*Slot.Actor))
				Controller->StopMovement();
		}
		Slot.Ready = GetWorld()->GetTimeSeconds() + .50;
	}
}

void UGhostHordeDirector::NotifyMeleeBreak(AGhostEnemyCharacter& Broken)
{
	if (bSuspended || Broken.Health->IsDead()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	AttacksPausedUntil = FMath::Max(AttacksPausedUntil, Now + 1.);
	for (auto& Slot : Slots)
	{
		auto* Fighter = Slot.Actor.Get();
		if (!Fighter) continue;
		Fighter->ReceiveBreakWave(Broken);
		if (Fighter->IsRecoiling()) Slot.bHasGoal = false;
	}
	UE_LOG(LogGhost,Verbose,TEXT("Horde %s broken at %.3f, new attacks paused until %.3f"),
		*Broken.GetName(),Now,AttacksPausedUntil);
}

bool UGhostHordeDirector::Destination(const AGhostEnemyCharacter& Fighter, FVector& Out) const
{
	for (const auto& Slot : Slots)
		if (Slot.Actor.Get() == &Fighter && Slot.bHasGoal)
		{
			Out = Slot.Goal;
			return true;
		}
	return false;
}

void UGhostHordeDirector::PathFailed(const AGhostEnemyCharacter& Fighter)
{
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto& Slot : Slots)
	{
		if (Slot.Actor.Get() != &Fighter || !Slot.Committed.IsNone()) continue;
		// A blocked approach yields its turn. Failing a subsequent idle sidestep
		// must not keep renewing that penalty when an attack is already in range.
		if (Slot.bHasTurn) Slot.Ready = FMath::Max(Slot.Ready, Now + .85);
		Slot.bHasGoal = Slot.bHasTurn = false;
		Slot.FeintUntil = 0.;
		Slot.Side = -Slot.Side;
		Slot.RerouteUntil = Now + .68;
		Slot.ProgressFrom = Fighter.GetActorLocation();
		Slot.LastProgress = Now;
		if (auto* AI = Fighter.GetController(); AI && GhostHorde::CanAct(*Slot.Actor)) AI->StopMovement();
		return;
	}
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
	if (Now < AttacksPausedUntil) return NAME_None;
	const auto* Slot = Slots.FindByPredicate([&](const FSlot& S){ return S.Actor.Get() == &Fighter; });
	if (!Slot || !Slot->bHasTurn || Now >= Slot->AssignedUntil || !Slot->Committed.IsNone() || Slot->VisibleTicks < 2
		|| !GhostHorde::FView(Player).Readable(Fighter)) return NAME_None;
	for (const auto& Booking : Arrivals)
		if (Booking.bSpecial && Now < Booking.End + FGhostThreat::GroupSeparation) return NAME_None;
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
	else if (Distance <= 144.) ID = Fighter.Combat->UsesMeleePoise() ? GhostMelee::Fast1 : FName(TEXT("Enemy.Punch"));
	else if (Now < Slot->FeintUntil) return NAME_None;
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
			double DangerEnd = LastBoltAt;
			for (const auto& Booking : Arrivals) DangerEnd = FMath::Max(DangerEnd,Booking.End);
			if (DangerEnd <= Now && Start - DangerEnd >= FGhostThreat::GroupSeparation &&
				!GhostHorde::HasEnemyBolt(GetWorld()))
				return Variant;
		}
	}
	return CanReserve(Fighter,Player,*Move) ? ID : NAME_None;
}

bool UGhostHordeDirector::CanReserve(const AGhostHordeFighter& Fighter, const APawn& Player,
	const FGhostMoveDefinition& Move, FArrival* HeldFinish) const
{
	if (Move.Hits.IsEmpty()) return false;
	const double Now = GetWorld()->GetTimeSeconds();
	const double Distance = Fighter.GetHorizontalDistanceTo(&Player);
	auto Clear = [&](double At)
	{
		for (const auto& Booking : Arrivals)
			if (Booking.Actor.Get() != &Fighter && FMath::Abs(Booking.At - At) < .65) return false;
		// A retreat can delay a bolt past its original reservation.
		if (const auto* Hero = Cast<ACharacter>(&Player))
			for (TActorIterator<AGhostCombatProjectile> It(GetWorld()); It; ++It)
				if (It->IsEnemyBoltInFlight() && FMath::Abs(Now + It->TimeToContact(*Hero) - At) < .65)
					return false;
		return true;
	};
	for (const auto& Hit : Move.Hits)
		if (!Clear(Now + Arrival(Move,Hit,Distance))) return false;
	if (!Fighter.Combat->UsesMeleePoise() || !GhostMelee::CanLink(Move.ID)) return true;

	// Don't spend the only available ending on another jab. Protect one
	// possible finisher until the actual hit result and distance are known.
	const auto* Set = Fighter.Combat->CurrentSet();
	const double LinkAt = Now + (Move.Hits.Last().End + 1. - Move.StartFrame) / FMath::Max(1.f,Move.FPS()*Move.Rate);
	for (FName ID : {GhostMelee::FinishFast, GhostMelee::FinishSlow})
	{
		const auto* End = Set ? Set->Find(ID) : nullptr;
		if (!End || !End->Animation || !GhostMelee::IsFinisher(*End)) continue;
		const auto& Hit = End->Hits.Last();
		const double At = LinkAt + Arrival(*End,Hit,Distance);
		if (!Clear(At)) continue;
		if (HeldFinish)
		{
			HeldFinish->At = At;
			HeldFinish->End = At + (Hit.End + 1. - Hit.Start) / FMath::Max(1.f,End->FPS()*End->Rate);
		}
		return true;
	}
	return false;
}

FName UGhostHordeDirector::ChooseContinuation(const AGhostHordeFighter& Fighter, const APawn& Player,
	TConstArrayView<FName> Choices) const
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (bSuspended || Now < AttacksPausedUntil || Fighter.IsRanged() || Fighter.IsRecoiling()) return NAME_None;
	const auto* Slot = Slots.FindByPredicate([&](const FSlot& S){ return S.Actor.Get() == &Fighter; });
	if (!Slot || Slot->Committed.IsNone() || Slot->Committed != Fighter.Combat->CurrentMove() ||
		Slot->VisibleTicks < 2 || !GhostHorde::FView(Player).Readable(Fighter)) return NAME_None;
	for (const auto& Booking : Arrivals)
		if (Booking.bSpecial && Now < Booking.End + FGhostThreat::GroupSeparation) return NAME_None;
	const auto* Set = Fighter.Combat->CurrentSet();
	for (FName ID : Choices)
		if (const auto* Move = Set ? Set->Find(ID) : nullptr; Move && CanReserve(Fighter,Player,*Move)) return ID;
	return NAME_None;
}

void UGhostHordeDirector::Commit(AGhostHordeFighter& Fighter, FName MoveID, bool bContinuation)
{
	const auto* Player = UGameplayStatics::GetPlayerPawn(this,0);
	const auto* Set = Fighter.Combat->CurrentSet();
	const auto* Move = Set ? Set->Find(MoveID) : nullptr;
	if (bSuspended || !Move || !Player || Move->Hits.IsEmpty()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	for (auto& Slot : Slots)
		if (Slot.Actor.Get() == &Fighter && Slot.Committed.IsNone() != bContinuation)
		{
			Slot.Committed = MoveID;
			Slot.bHasTurn = Slot.bHasGoal = false;
			if (!bContinuation) ++Slot.Turns;
			const float FPS = FMath::Max(1.f,Move->FPS()*Move->Rate);
			const bool bSpecial = FGhostThreat::IsSpecial(*Move);
			if (Fighter.Combat->UsesMeleePoise() && GhostMelee::CanLink(MoveID))
			{
				FArrival Ender{Slot.Actor,MAX_int32,0.,0.,false};
				if (CanReserve(Fighter,*Player,*Move,&Ender)) Arrivals.Add(Ender);
			}
			for (const auto& Hit : Move->Hits)
			{
				const double At = Now + Arrival(*Move, Hit, Fighter.GetHorizontalDistanceTo(Player));
				Arrivals.Add({Slot.Actor,Hit.Start,At,At + (Hit.End + 1. - Hit.Start) / FPS,bSpecial});
				UE_LOG(LogGhost,Verbose,TEXT("Horde %s turn=%d move=%s start=%.3f arrival=%.3f"),
					*Fighter.GetName(),Slot.Turns,*MoveID.ToString(),Now,At);
			}
			if (bSpecial)
			{
				SpecialReadyAt = Now + FGhostThreat::GroupCooldown;
				bPreferCaster = !Fighter.IsRanged();
			}
			return;
		}
}

void UGhostHordeDirector::FinishAttack(const AGhostHordeFighter& Fighter, FName MoveID, bool bContinuation)
{
	for (auto& Slot : Slots)
	{
		if (Slot.Actor.Get() != &Fighter || MoveID.IsNone() || Slot.Committed != MoveID) continue;
		const float Frame = Fighter.Combat->GetFrame();
		const double Now = GetWorld()->GetTimeSeconds();
		for (int32 I = Arrivals.Num()-1; I >= 0; --I)
		{
			auto& Booking = Arrivals[I];
			if (Booking.Actor != Slot.Actor) continue;
			// Perfect dodge resolves a red sigil *before* its release. Retain the
			// player's response interval without reserving the cancelled spell.
			if (Frame < Booking.ReleaseFrame)
			{
				if (Booking.bSpecial && Booking.At - Now <= .25)
					Booking.At = Booking.End = Now;
				else
				{
					Arrivals.RemoveAtSwap(I);
					continue;
				}
			}
			if (bContinuation) Booking.ReleaseFrame = INDEX_NONE;
			else Booking.Actor.Reset();
		}
		if (bContinuation) return;
		Slot.Committed = NAME_None;
		Slot.bHasTurn = false;
		Slot.Ready = Now + Fighter.AttackRecovery();
		return;
	}
}

void UGhostHordeDirector::Assign(bool bRanged, const APawn& Player, double Now)
{
	if (Now < AttacksPausedUntil) return;
	FSlot* Next = nullptr;
	double Best = TNumericLimits<double>::Max();
	for (auto& Slot : Slots)
	{
		const auto* Fighter = Slot.Actor.Get();
		if (!Fighter || Fighter->IsRanged() != bRanged) continue;
		if (!Slot.Committed.IsNone())
		{
			if (Fighter->Combat->CurrentMove() == Slot.Committed && !Fighter->Health->IsDead()) return;
			FinishAttack(*Fighter, Slot.Committed);
		}
		if (Slot.bHasTurn)
		{
			if (GhostHorde::CanAct(*Fighter) && Slot.VisibleTicks > 0 && Now < Slot.AssignedUntil) return;
			Slot.bHasTurn = false;
			Slot.Ready = Now + .55;
		}
		if (Now < Slot.Ready || Slot.VisibleTicks < 2 || !GhostHorde::CanAct(*Fighter)) continue;
		const double Distance = Fighter->GetHorizontalDistanceTo(&Player);
		// Prefer a clear line over forcing the other caster to wait behind cover.
		const double Penalty = bRanged && Distance > 204. && !GhostHorde::ClearShot(*Fighter, Player) ? 4700. : 0.;
		const double Wait = FMath::Min(4., Now-Slot.Ready);
		const double Score = Slot.Turns * 4000. + Distance + Penalty - Wait*180.;
		if (Score < Best) { Best = Score; Next = &Slot; }
	}
	if (Next)
	{
		Next->bHasTurn = true;
		Next->AssignedUntil = Now + (bRanged ? 2.5 : 3.5);
		Next->LastProgress = Now;
		Next->ProgressFrom = Next->Actor->GetActorLocation();
		Next->FeintUntil = 0.;
		// Alternate a direct entry with a short diagonal probe. This movement
		// has no hit window and never shortens the subsequent attack warning.
		const FVector Offset = Next->ProgressFrom - Player.GetActorLocation();
		if (!bRanged && Next->Turns % 2 == 1 && FMath::IsWithinInclusive(Offset.Size2D(),235.,520.))
		{
			Next->FeintUntil = Now + .34;
			Next->FeintAngle = float(Offset.Rotation().Yaw) + Next->Side*23.f;
			Next->Side = -Next->Side;
		}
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
	const FVector Exit = bSuspended ? Center : GhostHorde::EscapeRoute(*Nav,Player,Center,Heading);
	const auto* Targeting = Player.FindComponentByClass<UGhostTargetingComponent>();
	const auto* Locked = Targeting ? Targeting->GetLockedTarget() : nullptr;
	FVector Partner = Center;
	TArray<FVector,TInlineAllocator<5>> Reserved;
	struct FLane { FVector From, To; };
	TArray<FLane,TInlineAllocator<2>> FiringLanes;
	for (const auto& Slot : Slots)
	{
		const auto* Actor = Slot.Actor.Get();
		if (bSuspended && Actor && UGhostExecutionComponent::Occupied(Actor))
		{
			Partner = Actor->GetActorLocation();
			Partner.Z = Center.Z;
		}
		if (!Actor || Actor->Health->IsDead() || (!Slot.bHasTurn && Slot.Committed.IsNone())) continue;
		// Reserve the caster's lane during approach too. Waiting melee units can then
		// move clear before the cast starts instead of displacing the caster repeatedly.
		if (!Slot.Committed.IsNone()) Reserved.Add(Actor->GetActorLocation());
		if (Actor->IsRanged() && Slot.Committed != TEXT("Enemy.Mage.Blast") &&
			Slot.Committed != TEXT("Enemy.Mage.Blast.Red") && Slot.Committed != TEXT("Enemy.Mage.Push"))
		{
			FVector From = Actor->GetActorLocation();
			From.Z = Center.Z;
			FiringLanes.Add({From,Center});
			if (const auto* Mage = Cast<AGhostRangedEnemyCharacter>(Actor))
			{
				FVector To = Mage->BoltAim(From,Center,1100.f);
				To.Z = Center.Z;
				if (FVector::DistSquared2D(To,Center) > FMath::Square(50.)) FiringLanes.Add({From,To});
			}
		}
	}
	for (int32 I=0; I<Slots.Num(); ++I)
	{
		auto& Slot = Slots[I];
		const auto* Fighter = Slot.Actor.Get();
		Slot.bHasGoal = false;
		if (!Fighter || !Slot.Committed.IsNone() || !GhostHorde::CanAct(*Fighter)) continue;
		const bool bAiming = Fighter->IsRanged() && Slot.bHasTurn;
		const bool bClear = Fighter->IsRanged() && GhostHorde::ClearShot(*Fighter,Player);
		if (bAiming && bClear && FMath::IsWithinInclusive(Fighter->GetHorizontalDistanceTo(&Player),650.f,1200.f)
			&& View.Readable(*Fighter))
		{
			// Hold a clear shot while waiting for the previous impact reservation.
			Slot.Goal = Fighter->GetActorLocation() - FVector::UpVector * Fighter->GetSimpleCollisionHalfHeight();
			Slot.bHasGoal = true;
			Reserved.Add(Slot.Goal);
			continue;
		}
		const bool bApproach = !bSuspended && !Fighter->IsRanged() && Slot.bHasTurn;
		const bool bFeint = bApproach && Now < Slot.FeintUntil;
		const float Radius = bFeint ? 238.f : bApproach ? 108.f : Fighter->IsRanged() ? 870.f + (I%2)*112.f :
			bSuspended ? 380.f + (I%3)*30.f : 310.f + (I%3)*48.f;
		const double Current = (Fighter->GetActorLocation()-Center).Rotation().Yaw;
		const double Sway = (Fighter->IsRanged() ? 12. : 22.) * FMath::Sin(Now*.86 + I*1.7);
		// Advance along the arc. A player sprinting past a formation should
		// never send every enemy straight back through the player's capsule.
		// The focused actor drives camera yaw. Don't feed that yaw back into its own bearing.
		double Angle = bApproach || (!bSuspended && Locked == Fighter) ? Current :
			FMath::FixedTurn(Current,Heading+Slot.Angle+Sway,48.);
		if (bFeint) Angle = Slot.FeintAngle;
		else if (Now < Slot.RerouteUntil) Angle += Slot.Side*35.;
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
			if (Exit != Center && FMath::PointDistToSegmentSquared(Flat,Center,Exit) < FMath::Square(94.))
				continue;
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
			if (!bAiming && FiringLanes.ContainsByPredicate([&](const FLane& Lane)
				{ return FMath::PointDistToSegmentSquared(Flat,Lane.From,Lane.To) < FMath::Square(76.f); })) continue;
			// A waiting caster can already clear its next firing line. If no clear
			// route exists allow it to keep circling rather than freezing in place.
			if (bAiming || (!bSuspended && Fighter->IsRanged() && !bClear && Try < 8))
			{
				const FVector Aim = Goal.Location + FVector::UpVector * Fighter->GetSimpleCollisionHalfHeight() * 1.26;
				if (!View.Readable(Aim) || !GhostHorde::ClearShotFrom(*Fighter,Player,Aim)) continue;
			}
			Slot.Goal = Goal.Location;
			Slot.bHasGoal = true;
			Reserved.Add(Slot.Goal);
			break;
		}
		if (!bSuspended && !Slot.bHasGoal && Slot.bHasTurn && Now - Slot.LastProgress >= .5)
			PathFailed(*Fighter);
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
	{
		auto* Fighter = Slot.Actor.Get();
		Slot.VisibleTicks = Fighter && !Fighter->Health->IsDead() && View.Readable(*Fighter)
			? FMath::Min(Slot.VisibleTicks+1,2) : 0;
		if (!Fighter) continue;
		if (auto* Mage = Cast<AGhostRangedEnemyCharacter>(Fighter)) Mage->Observe(*Player,Now);
		// A successful path request can still stall against a moving teammate.
		// Check displacement, not distance to the continuously moving formation.
		const FVector Here = Fighter->GetActorLocation();
		if (!GhostHorde::CanAct(*Fighter) || (!Slot.bHasGoal && !Slot.bHasTurn)
			|| (Slot.bHasGoal && FVector::DistSquared2D(Here,Slot.Goal) < FMath::Square(50.))
			|| FVector::DistSquared2D(Here,Slot.ProgressFrom) >= FMath::Square(24.))
		{
			Slot.LastProgress = Now;
			Slot.ProgressFrom = Here;
		}
		else if (Now - Slot.LastProgress > .62) PathFailed(*Fighter);
	}
	// The player may retreat after booking. Cover the last unsampled fraction
	// when an in-flight bolt disappears between director ticks.
	if (GhostHorde::HasEnemyBolt(GetWorld()))
		LastBoltAt = Now + PrimaryComponentTick.TickInterval;
	Arrivals.RemoveAll([Now](const FArrival& Booking){ return Booking.End + FGhostThreat::GroupSeparation < Now; });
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
