#if WITH_DEV_AUTOMATION_TESTS

#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostApproachComponent.h"
#include "Combat/GhostBriarComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostSwapDataTest, "Ghost.Combat.Swap.Data",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostSwapDataTest::RunTest(const FString&)
{
	for (const TCHAR* Grip : {TEXT("Katana"), TEXT("Gauntlet"), TEXT("Axe"), TEXT("Mage"), TEXT("Orbit"), TEXT("Briar")})
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet.DA_%sMoveSet"), Grip, Grip);
		const auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr, *Path);
		if (!TestNotNull(Path, Set)) continue;
		TArray<FText> Errors;
		if (!Set->CheckMoves(Errors))
			for (const auto& Error : Errors) AddError(Error.ToString());
		for (bool bAir : {false,true})
		{
			const FString Label = Set->GetName() + (bAir ? TEXT(" air") : TEXT(" ground"));
			const auto* Entry = Set->Find(bAir ? Set->AirSwap : Set->GroundSwap);
			const auto* Light = Set->Find(bAir ? Set->AirLight : Set->GroundLight);
			if (!TestTrue(Label + TEXT(" has a single entry hit"), Entry && Entry->Hits.Num() == 1 &&
				Light && !Light->Hits.IsEmpty())) continue;
			if (bAir && Set->GroundLight == TEXT("Axe.Light1"))
			{
				TestEqual(Label + TEXT(" starts the regular slam"), Entry->ID, FName(TEXT("Axe.Drop")));
				continue;
			}
			const auto& Hit = Entry->Hits[0];
			const auto& Base = Light->Hits[0];
			TestTrue(Label + TEXT(" independent strike without a combo ordinal"),
				Entry != Light && Entry->GroundBeat == 0 && Entry->bAir == bAir);
			TestTrue(Label + TEXT(" lower damage, no push or launch"),
				Hit.Damage > 0.f && Hit.Damage < Base.Damage && Hit.Knockback == 0.f &&
				Hit.Reaction.PushDistance == 0.f && Hit.LaunchSpeed == 0.f);
			// Negative poise uses the scaled damage above instead of a flat value.
			TestTrue(Label + TEXT(" reduced posture damage"), Base.PoiseDamage < 0.f ? Hit.PoiseDamage < 0.f :
				Hit.PoiseDamage >= 0.f && (Base.PoiseDamage == 0.f ? Hit.PoiseDamage == 0.f : Hit.PoiseDamage < Base.PoiseDamage));
			TestTrue(Label + TEXT(" handoff input survives until the link window"), Entry->FPS() > 0.f &&
				Entry->Rate > 0.f && Entry->SecondsTo(Entry->LinkFrom) <= Entry->BufferSeconds);
		}
	}
	return !HasAnyErrors();
}

namespace GhostSwapTests
{
using C = EGhostCommand;
enum class ECase { Contact, ButtonFirst, Miss, Pause, Knee, Wrap, Air, Wheel, Reset, Mage };
enum class EStep { Setup, First, Second, Swap, Follow, Fall, Roll, WaitAxe, FinishAxe, Quiet, Handoff, Cast, Recover, AirCast, AirWait };

// Run the input path at game speed. Only the initial positions and enemy posture are staged.
class FGym final : public IAutomationLatentCommand
{
	FAutomationTestBase& Test;
	ECase Case = ECase::Contact;
	EStep Step = EStep::Setup;
	bool bPassive = false, bPoise = false;
	double Since = 0., Height = 0.;
	float SeedLife = 0.f;
	int32 CastIndex = 0;
	FName Second, Entry;
	TArray<FName> Contacts;
	TWeakObjectPtr<UGhostCombatComponent> Observed;
	FDelegateHandle HitHandle;

public:
	explicit FGym(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual ~FGym() override
	{
		if (auto* Hero = Observed.Get()) Hero->OnResolvedHit.Remove(HitHandle);
	}
	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* Gear = Player ? Player->FindComponentByClass<UGhostEquipmentComponent>() : nullptr;
		auto* Party = Player ? Player->FindComponentByClass<UGhostPartyComponent>() : nullptr;
		auto* Briar = Player ? Player->FindComponentByClass<UGhostBriarComponent>() : nullptr;
		if (!Hero || !Hero->SelectedSet() || !Gear || !Party || !Briar || !Enemy || !Enemy->Combat)
		{
			Test.AddError(TEXT("Missing swap gym or combat components"));
			return true;
		}
		if (!Observed.IsValid())
		{
			bPassive = Enemy->IsPassive();
			bPoise = Enemy->Combat->UsesMeleePoise();
			Observed = Hero;
			HitHandle = Hero->OnResolvedHit.AddLambda([this,Enemy](const FGhostResolvedHit& Hit)
			{
				if (Hit.Contact.Victim == Enemy) Contacts.Add(Hit.Contact.MoveID);
			});
		}
		auto Finish = [&]()
		{
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			Enemy->Combat->SetMeleePoiseEnabled(bPoise);
			return true;
		};
		const double Now = World->GetTimeSeconds();
		const FName ID = Hero->CurrentMove();
		const auto* Set = Hero->SelectedSet();
		auto* Movement = Player->GetCharacterMovement();
		const bool bAir = Case == ECase::Air;
		const bool bContact = Case == ECase::Contact || Case == ECase::ButtonFirst;
		auto Advance = [&](EStep Next)
		{
			Step = Next;
			Since = Now;
		};
		auto NextCase = [&]()
		{
			Case = ECase(int32(Case)+1);
			Advance(EStep::Setup);
		};
		auto Place = [&](float Gap)
		{
			Enemy->SetActorLocationAndRotation(Player->GetActorLocation()+FVector(Gap,0,-6),
				FRotator(0,180,0), false,nullptr,ETeleportType::TeleportPhysics);
		};
		if ((Step != EStep::Setup && Now-Since > 3.) || GetCurrentRunTime() > 60.)
		{
			Test.AddError(FString::Printf(TEXT("Swap case %d step %d cast %d timeout: %s / %s"),
				int32(Case), int32(Step), CastIndex, *Hero->DebugString(), *Enemy->Combat->DebugString()));
			return Finish();
		}
		switch (Step)
		{
		case EStep::Setup:
			Gym->ResetGym();
			Enemy->SetPassive(true);
			Enemy->Combat->SetMeleePoiseEnabled(false);
			PC->SetControlRotation(FRotator::ZeroRotator);
			Player->SetActorRotation(FRotator::ZeroRotator);
			Contacts.Reset();
			Place(bContact ? 108.f : 1100.f);
			if (!Test.TestEqual(TEXT("Swordsman weapon slots"), Gear->SlotCount(), 3)) return Finish();
			if (Case == ECase::Mage)
			{
				if (!Test.TestTrue(TEXT("Switch to mage"), Party->TrySwitch())) return Finish();
				Advance(EStep::Handoff);
			}
			else if (Case == ECase::Wheel || Case == ECase::Reset)
			{
				Hero->CycleWeapon();
				if (Case == ECase::Reset) Gym->ResetGym();
				Advance(Case == ECase::Reset ? EStep::Quiet : EStep::Roll);
			}
			else
			{
				if (bAir)
				{
					Player->AddActorWorldOffset(FVector(0,0,450));
					Movement->SetMovementMode(MOVE_Falling);
					Height = Player->GetActorLocation().Z;
				}
				Hero->SubmitCommand(C::Light);
				Advance(EStep::First);
			}
			break;
		case EStep::First:
		{
			const auto* Move = Set->Find(ID);
			if (!Test.TestTrue(TEXT("First manual light"), Move && ID == (bAir ? Set->AirLight : Set->GroundLight))) return Finish();
			const auto* Link = Move->Branches.FindByPredicate([](const FGhostBranch& Branch)
				{ return Branch.Command == C::Light && Branch.Technique == EGhostTechnique::Normal; });
			if (!Test.TestNotNull(TEXT("Second manual light exists"), Link)) return Finish();
			if (Hero->IsFrozen() || Hero->GetFrame() < Link->Start) break;
			Second = Link->Next;
			Hero->SubmitCommand(C::Light);
			Advance(EStep::Second);
			break;
		}
		case EStep::Second:
		{
			const auto* Move = Set->Find(ID);
			if (!Test.TestTrue(TEXT("Manual light before the swap"), ID == Second && Move && !Move->Hits.IsEmpty())) return Finish();
			const int32 LastBeat = Case == ECase::Knee ? 3 : Case == ECase::Wrap ? 6 : 2;
			if (!bAir && Move->GroundBeat < LastBeat)
			{
				const auto* Link = Move->Branches.FindByPredicate([](const FGhostBranch& Branch)
					{ return Branch.Command == C::Light && Branch.Technique == EGhostTechnique::Normal; });
				if (!Test.TestNotNull(TEXT("Light chain continues"), Link)) return Finish();
				if (Hero->GetFrame() < Link->Start) break;
				Second = Link->Next;
				Hero->SubmitCommand(C::Light);
				break;
			}
			if (Case == ECase::ButtonFirst)
			{
				if (Hero->IsFrozen() || Hero->GetFrame() < Move->LinkFrom) break;
				Hero->QueuePlayerAttack(C::Heavy);
			}
			else if (Case == ECase::Pause)
			{
				const auto* Pause = Move->Branches.FindByPredicate([](const FGhostBranch& Branch)
					{ return Branch.Command == C::Light && Branch.Technique == EGhostTechnique::Pause; });
				if (!Test.TestNotNull(TEXT("The outgoing second light has a pause window"), Pause)) return Finish();
				if (Hero->GetFrame() < Pause->Start) break;
			}
			else if (Hero->GetFrame() < Move->Hits[0].Start - 2.f) break;
			Hero->CycleWeapon();
			const auto* Fist = Hero->SelectedSet();
			if (!Test.TestTrue(TEXT("Next grip is gauntlets"), Fist && Fist->Launcher == TEXT("Fist.Launcher"))) return Finish();
			Entry = bAir ? Fist->AirSwap : Fist->GroundSwap;
			if (!bAir)
			{
				if (Case != ECase::ButtonFirst) Hero->QueuePlayerAttack(bContact || Case == ECase::Knee ? C::Heavy : C::Light);
				Hero->ReleaseHeavy();
				Hero->FlushPlayerAttack();
			}
			Advance(EStep::Swap);
			break;
		}
		case EStep::Swap:
			if (ID == Second) break;
			if (!Test.TestEqual(TEXT("The swap plays before any buffered attack"), ID, Entry)) return Finish();
			// The entry may be committed and sampled in this same game tick.
			// Check the ordered contacts, independent of the observer's tick.
			if (bContact)
				Test.TestTrue(TEXT("Both outgoing cuts connected before the swap"),
					Contacts.Num() >= 2 && Contacts[0] == TEXT("Katana.Ground.Light01") && Contacts[1] == Second);
			if (bAir)
			{
				Test.TestTrue(TEXT("The swap uses the third hover"),
					!Hero->InAirDescent() && FMath::IsNearlyZero(Movement->GravityScale) &&
					FMath::Abs(Player->GetActorLocation().Z-Height) < 2.);
				Hero->SubmitCommand(C::Light);
			}
			Advance(EStep::Follow);
			break;
		case EStep::Follow:
			if (ID == Entry) break;
			// Six advancing whiffs can bring the enemy into auto-approach
			// range. The run-in owns the buffered opener until it starts.
			if (ID.IsNone())
			{
				const auto* Approach = Player->FindComponentByClass<UGhostApproachComponent>();
				if (Approach && Approach->Running()) break;
				Test.AddInfo(Hero->DebugString());
			}
			if (bAir)
			{
				if (!Test.TestEqual(TEXT("Third manual air beat survives the swap"), ID, FName(TEXT("Fist.Air3"))) ||
					!Test.TestTrue(TEXT("Fourth attack starts descending"), Hero->InAirDescent())) return Finish();
				Advance(EStep::Fall);
				break;
			}
			if (bContact)
			{
				Test.TestEqual(TEXT("Heavy after two katana lights launches instead of kneeing"), ID, Set->Launcher);
				Test.TestTrue(TEXT("Exactly one swap contact before the launcher"), Contacts.Num() == 3 && Contacts.Last() == Entry);
			}
			else if (Case == ECase::Knee)
				Test.TestEqual(TEXT("Heavy after three katana lights uses the knee"), ID, FName(TEXT("Fist.Knee")));
			else if (Case == ECase::Wrap)
				Test.TestEqual(TEXT("Swapping after light six wraps to the new opener"), ID, Set->GroundLight);
			else if (Case == ECase::Pause)
				Test.TestEqual(TEXT("A tap in the outgoing pause window picks the gauntlet pause route"),
					ID, FName(TEXT("Fist.Barrage")));
			else
			{
				const auto* Third = Set->LightAt(3);
				Test.TestTrue(TEXT("A missed swap preserves light three"), Third && ID == Third->ID && Contacts.IsEmpty());
			}
			NextCase();
			break;
		case EStep::Fall:
			if (Player->GetActorLocation().Z >= Height - 1.) break;
			Test.TestTrue(TEXT("Attack continues in free fall"), !ID.IsNone() && Movement->Velocity.Z < 0.);
			NextCase();
			break;
		case EStep::Roll:
			if (!Test.TestTrue(TEXT("First wheel tick has not committed an intermediate move"), ID.IsNone())) return Finish();
			// Roll again late in the punch windup, before its first hit.
			if (Now-Since < .063) break;
			Hero->CycleWeapon();
			Advance(EStep::WaitAxe);
			break;
		case EStep::WaitAxe:
			if (ID.IsNone()) break;
			if (!Test.TestTrue(TEXT("Two wheel ticks produce only the final axe strike without a target"),
				Set->GroundLight == TEXT("Axe.Light1") && ID == Set->GroundSwap)) return Finish();
			Advance(EStep::FinishAxe);
			break;
		case EStep::FinishAxe:
			if (ID == Set->GroundSwap) break;
			if (!Test.TestTrue(TEXT("No automatic follow-up"), ID.IsNone() && Contacts.IsEmpty())) return Finish();
			NextCase();
			break;
		case EStep::Quiet:
			if (!Test.TestTrue(TEXT("Gym reset removes the pending swap"), ID.IsNone() && Gear->SlotIndex() == 0)) return Finish();
			if (Now-Since >= .3) NextCase();
			break;
		case EStep::Handoff:
			if (!Test.TestTrue(TEXT("Party change alone causes no swap attack"), ID.IsNone())) return Finish();
			if (Party->IsSwitching()) break;
			if (!Test.TestEqual(TEXT("Mage weapon slots"), Gear->SlotCount(), 3)) return Finish();
			Advance(EStep::Cast);
			break;
		case EStep::Cast:
		{
			// Plant, switch to staff, plant a second seed, cast blades, then try a third location.
			static const int32 Directions[] = {-1, 1, -1, -1, 1};
			static const float Gaps[] = {250, 330, 410, 340, 580};
			Place(Gaps[CastIndex]);
			Contacts.Reset();
			SeedLife = Briar->Remaining();
			Hero->CycleWeapon(Directions[CastIndex]);
			Entry = Hero->SelectedSet()->GroundSwap;
			Advance(EStep::Recover);
			break;
		}
		case EStep::Recover:
			if (!ID.IsNone() && !Test.TestEqual(TEXT("Mage swap does not cast a normal combo"), ID, Entry)) return Finish();
			if (!ID.IsNone() || !Contacts.Contains(Entry)) break;
			Test.TestEqual(Entry.ToString() + TEXT(" produces one contact on the target"), Contacts.Num(), 1);
			Test.TestEqual(TEXT("Briar plants at most two seeds, other entries never harvest"),
				Briar->Count(), CastIndex < 2 ? 1 : 2);
			if (++CastIndex == 5)
			{
				Test.TestTrue(TEXT("Full field is preserved without replanting"), Briar->Remaining() <= SeedLife && SeedLife > 0.f);
				Player->AddActorWorldOffset(FVector(0,0,800));
				Movement->SetMovementMode(MOVE_Falling);
				Place(2600.f);
				Advance(EStep::AirCast);
				break;
			}
			Advance(EStep::Cast);
			break;
		case EStep::AirCast:
			if (!ID.IsNone()) break;
			Hero->CycleWeapon();
			Entry = Hero->SelectedSet()->AirSwap;
			Advance(EStep::AirWait);
			break;
		case EStep::AirWait:
			if (ID.IsNone()) break;
			if (!Test.TestEqual(TEXT("Airborne caster uses its independent entry"), ID, Entry)) return Finish();
			if (++CastIndex == 8) return Finish();
			Advance(EStep::AirCast);
			break;
		}
		return false;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostSwapGymTest, "Ghost.Combat.Swap.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostSwapGymTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostSwapTests::FGym(*this));
	return true;
}

// Use real grips, command collection and montage starts. Drive source-frame
// boundaries directly so the same ties can be exercised at every fixed rate.
class FGhostSwapShotFixture final : public IAutomationLatentCommand
{
	enum class ECase
	{
		Recorded, WheelFirst, ButtonFirst, Held, NoWheel, Back, Scroll, LateWheel,
		InvalidAirLaunch, AfterWheelShot, GroundLight, GroundLaunch, AfterEntry, Reset, Started
	};
	FAutomationTestBase& Test;
	ECase Case = ECase::Recorded;
	TWeakObjectPtr<UGhostCombatComponent> Observed;
	FDelegateHandle GunHandle;
	int32 Shots = 0;
	double StartedAt = -1.;
	bool bPassive = false;

public:
	explicit FGhostSwapShotFixture(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual ~FGhostSwapShotFixture() override
	{
		if (auto* Hero = Observed.Get()) Hero->OnGunFired.Remove(GunHandle);
	}
	virtual bool Update() override
	{
		using C = EGhostCommand;
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		if (!Enemy || !Hero || !Hero->Equipment)
		{
			Test.AddError(TEXT("Missing swap shot gym"));
			return true;
		}
		if (!Observed.IsValid())
		{
			bPassive = Enemy->IsPassive();
			Observed = Hero;
			GunHandle = Hero->OnGunFired.AddLambda([this](FName, bool) { ++Shots; });
		}
		auto Finish = [&]()
		{
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			return true;
		};
		if (StartedAt >= 0.)
		{
			if (World->GetTimeSeconds()-StartedAt > 2.)
			{
				Test.AddError(TEXT("Committed volley failed to reach axe dive: ") + Hero->DebugString());
				return Finish();
			}
			if (Hero->CurrentMove() == TEXT("Gun.Air.Volley")) return false;
			Test.TestEqual(TEXT("Both shots of a started volley fire before swapping"), Shots, 2);
			Test.TestEqual(TEXT("The requested dive follows the committed volley"), Hero->CurrentMove(), FName(TEXT("Axe.Dive")));
			return Finish();
		}
		Gym->ResetGym();
		Enemy->SetPassive(true);
		const bool bGround = Case == ECase::GroundLight || Case == ECase::GroundLaunch || Case == ECase::AfterEntry;
		if (bGround)
		{
			// Keep the opener in melee range, outside the automatic approach path.
			Enemy->SetActorLocation(Player->GetActorLocation()+FVector(108,0,-6), false, nullptr, ETeleportType::TeleportPhysics);
		}
		else
		{
			Hero->SelectWeaponSilently();
			Player->AddActorWorldOffset(FVector(0,0,650));
			Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
		}
		auto* Source = Hero->SelectedSet();
		if (!Test.TestTrue(TEXT("Start on the correct melee grip"), Source && (bGround ?
			Source->GroundLight == TEXT("Katana.Ground.Light01") : Source->GroundLight == TEXT("Fist.JabL")))) return Finish();
		if (Case == ECase::Started)
		{
			// No frame injection: let both authored windows actually emit shots.
			Hero->SubmitCommand(C::Shoot);
			Hero->ReleaseShoot();
			Hero->CycleWeapon();
			Hero->SubmitCommand(C::Heavy);
			Hero->ReleaseHeavy();
			if (!Test.TestEqual(TEXT("The first volley has started"), Hero->CurrentMove(), FName(TEXT("Gun.Air.Volley"))))
				return Finish();
			StartedAt = World->GetTimeSeconds();
			return false;
		}
		const FName Outgoing = bGround ? Source->GroundLight : FName(TEXT("Fist.Air3"));
		if (!Test.TestTrue(TEXT("Start real outgoing strike"), Hero->StartMove(Source, Outgoing))) return Finish();
		const auto Before = Hero->AttackSerial;
		const FString Label = FString::Printf(TEXT("Swap shot case %d "), int32(Case));
		if (Case == ECase::AfterWheelShot) Hero->CycleWeapon();
		// Recorded F234 fire / F247 release, while Air3 still owns the contact.
		Hero->SubmitCommand(C::Shoot);
		if (Case != ECase::Held) Hero->ReleaseShoot();
		if (!Test.TestTrue(Label + TEXT("gun is buffered only"), Hero->CurrentMove() == Outgoing &&
			Hero->Pending.Input == C::Shoot && Hero->AttackSerial == Before)) return Finish();
		const C Button = Case == ECase::GroundLight ? C::Light :
			Case == ECase::GroundLaunch || Case == ECase::InvalidAirLaunch ? C::Launch : C::Heavy;
		if (Case == ECase::ButtonFirst || Case == ECase::LateWheel)
		{
			Hero->QueuePlayerAttack(Button);
			if (Case == ECase::LateWheel) Hero->FlushPlayerAttack();
		}
		if (Case != ECase::NoWheel && Case != ECase::AfterWheelShot) Hero->CycleWeapon(); // F250
		if (Case == ECase::Recorded) Hero->SubmitCommand(Button); // Showcase F253
		else if (Case != ECase::ButtonFirst && Case != ECase::LateWheel && Case != ECase::AfterEntry)
			Hero->QueuePlayerAttack(Button);
		Hero->ReleaseHeavy();
		Hero->ReleaseLaunch();
		Hero->FlushPlayerAttack();
		if (Case == ECase::Back) Hero->CycleWeapon(-1);
		if (Case == ECase::Scroll) Hero->CycleWeapon();
		if (Case == ECase::Held) Hero->ReleaseShoot(); // Release after the attack edge is too late.
		Test.TestTrue(Label + TEXT("no early cancel"), Hero->CurrentMove() == Outgoing && Hero->AttackSerial == Before);
		if (Case == ECase::Reset)
		{
			Hero->InterruptMove();
			Test.TestTrue(TEXT("Interrupt discards the shot and the conditional attack"),
				!Hero->Change.Requested() && Hero->Pending.Input == C::None && Hero->Pending.OnSwap.Input == C::None);
		}
		else if (Case == ECase::NoWheel || Case == ECase::Back)
		{
			Hero->Frame = Hero->Active->LinkFrom;
			Test.TestTrue(Label + TEXT("no net change keeps the original volley"),
				!Hero->Change.Requested() && Hero->Consume(Hero->Frame) && Hero->CurrentMove() == TEXT("Gun.Air.Volley"));
		}
		else
		{
			Hero->Frame = Hero->Active->EndFrame;
			Hero->Change.Age = .16f;
			if (!Test.TestTrue(Label + TEXT("single swap commit"), Hero->Change.Requested() &&
				Hero->AdvanceWeaponChange() && Hero->AttackSerial == Before+1)) return Finish();
			if (Case == ECase::AfterEntry) Hero->SubmitCommand(Button);
			if (bGround || Case == ECase::Scroll)
			{
				const auto* Set = Hero->SelectedSet();
				Test.TestTrue(Label + TEXT("final grip owns exactly one follow-up"),
					Hero->CurrentMove() == (bGround ? Set->GroundSwap : Set->AirSwap) && Hero->Pending.Input == Button);
				const FName Expected = Case == ECase::GroundLight ? FName(TEXT("Fist.JabR")) :
					Case == ECase::GroundLaunch ? Set->Launcher : Case == ECase::AfterEntry ? FName(TEXT("Fist.Finish")) : Set->AirHeavy;
				Hero->Frame = Hero->Active->LinkFrom;
				Test.TestTrue(Label + TEXT("follow-up starts without another press"), Hero->Consume(Hero->Frame) &&
					Hero->CurrentSet() == Set && Hero->CurrentMove() == Expected && Hero->Pending.Input == C::None);
			}
			else
			{
				const bool bDive = Case == ECase::Recorded || Case == ECase::WheelFirst || Case == ECase::ButtonFirst;
				Test.TestEqual(Label + TEXT("correct slam"), Hero->CurrentMove(), FName(bDive ? TEXT("Axe.Dive") : TEXT("Axe.Drop")));
				Test.TestTrue(Label + TEXT("only the chosen command remains"),
					Hero->Pending.Input == (bDive ? C::None : C::Shoot));
			}
		}
		Test.TestEqual(Label + TEXT("no phantom shots"), Shots, 0);
		Case = ECase(int32(Case)+1);
		return false;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostSwapShotTest, "Ghost.Combat.Swap.ReleasedShot",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostSwapShotTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FGhostSwapShotFixture(*this));
	return true;
}
#endif
