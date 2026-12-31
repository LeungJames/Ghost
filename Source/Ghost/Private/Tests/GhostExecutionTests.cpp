#if WITH_DEV_AUTOMATION_TESTS
#include "Combat/GhostExecutionComponent.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostGuardComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Characters/GhostBossCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

namespace GhostExecutionChecks
{
using W = EGhostExecutionWeapon;
struct FPool
{
	W Weapon;
	const TCHAR* Name;
	int32 Slot;
	float Distance;
	bool bMage;
};

static const FPool Pools[] = {
	{W::Katana,TEXT("Katana"),0,220,false}, {W::Fist,TEXT("Fist"),1,160,false},
	{W::Axe,TEXT("Axe"),2,190,false}, {W::Guns,TEXT("Guns"),2,670,false},
	{W::Staff,TEXT("Staff"),0,450,true}, {W::Orbit,TEXT("Orbit"),1,450,true},
	{W::Briar,TEXT("Briar"),2,450,true}
};

static FName ID(const FPool& Pool, bool bComplex)
{
	return FName(*FString::Printf(TEXT("Execute.%s.%s"),Pool.Name,bComplex ? TEXT("B") : TEXT("A")));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostExecutionDataTest,"Ghost.Combat.Execution.Data",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FGhostExecutionDataTest::RunTest(const FString&)
{
	using namespace GhostExecutionChecks;
	auto* Profile = LoadObject<UGhostExecutionProfile>(nullptr,TEXT("/Game/Combat/Data/DA_Executions.DA_Executions"));
	if (!TestNotNull(TEXT("Saved execution library"),Profile)) return false;
	TSet<FName> IDs;
	for (const auto& Shot : Profile->Scenes)
	{
		TestFalse(TEXT("No duplicate scene"),IDs.Contains(Shot.ID));
		IDs.Add(Shot.ID);
		TestTrue(Shot.ID.ToString()+TEXT(" valid paired playback"), Shot.IsComplete());
		int32 Previous = -1;
		for (int32 Beat : Shot.Beats)
		{
			TestTrue(Shot.ID.ToString()+TEXT(" beat before lethal frame"),Beat > Previous && Beat < Shot.KillFrame);
			Previous = Beat;
		}
	}
	for (const auto& Pool : Pools)
	{
		int32 Count = 0;
		for (const auto& Shot : Profile->Scenes)
		{
			if (Shot.Weapon != Pool.Weapon) continue;
			++Count;
			TestEqual(TEXT("Scene variant"),Shot.ID,ID(Pool,Shot.bComplex));
			TestTrue(TEXT("Common frontal eligibility"), !Shot.bFromBehind && !Shot.IsBoss());
			TestEqual(TEXT("Caster"),Shot.IsMage(),Pool.bMage);
			TestEqual(TEXT("Reach"),Shot.IsRanged(),Pool.bMage || Pool.Weapon == W::Guns);
			TestEqual(TEXT("Sword visibility"),Shot.DrawsSword(),Pool.Weapon == W::Katana);
			if (Shot.bComplex) TestTrue(TEXT("Setup before finishing blow"),!Shot.Beats.IsEmpty());
		}
		TestEqual(FString(Pool.Name)+TEXT(" pool size"),Count,2);
	}
	for (const TCHAR* Name : {TEXT("Front06"),TEXT("Front08"),TEXT("Back01"),TEXT("Back04"),
		TEXT("StarCage"),TEXT("VoidCollapse"),TEXT("GiantBlade"),TEXT("ThunderCourt")})
		TestTrue(TEXT("Legacy scene retained"),IDs.Contains(FName(*(FString(TEXT("Execute."))+Name))));
	return true;
}

class FGhostExecutionGymTestCase final : public IAutomationLatentCommand
{
	FAutomationTestBase& Test;
	TWeakObjectPtr<UGhostCombatComponent> Observed;
	FDelegateHandle Handle;
	FName Expected;
	int32 Take = 0, Lethals = 0;
	bool bWasPassive = false, bSpecial = false;
	enum class EPhase { Setup, Ready, Playing } Phase = EPhase::Setup;
	double Start = 0.;

public:
	explicit FGhostExecutionGymTestCase(FAutomationTestBase& InTest, bool bSpecialMap = false)
		: Test(InTest), bSpecial(bSpecialMap) {}
	virtual ~FGhostExecutionGymTestCase() override
	{
		if (auto* C = Observed.Get()) C->OnResolvedHit.Remove(Handle);
	}
	virtual bool Update() override
	{
		using namespace GhostExecutionChecks;
		using X = UGhostExecutionComponent;
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Hero = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
		auto* C = Hero ? Hero->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* E = Hero ? Hero->FindComponentByClass<X>() : nullptr;
		auto* Equip = Hero ? Hero->FindComponentByClass<UGhostEquipmentComponent>() : nullptr;
		auto* Party = Hero ? Hero->FindComponentByClass<UGhostPartyComponent>() : nullptr;
		if (!Gym || !Enemy || !C || !E || !E->Profile || !Equip || !Party)
		{
			Test.AddError(TEXT("Expected combat gym and execution profile"));
			return true;
		}
		if (bSpecial) return CheckEncounter(*E,*Enemy,*Gym);
		if (!Handle.IsValid())
		{
			bWasPassive = Enemy->IsPassive();
			Observed = C;
			Handle = C->OnResolvedHit.AddLambda([this](const FGhostResolvedHit& Hit)
			{
				if (Hit.bKilled)
				{
					++Lethals;
					Test.TestEqual(TEXT("Death attributed to chosen take"),Hit.Contact.MoveID,Expected);
				}
			});
		}
		auto Cleanup = [&]()
		{
			C->OnResolvedHit.Remove(Handle);
			Gym->ResetGym();
			Enemy->SetPassive(bWasPassive);
			return true;
		};
		// Exercise all 14 scenes, two gun interrupts, and real executions from a live shot at both ranges.
		constexpr int32 Total = UE_ARRAY_COUNT(Pools)*2;
		if (Take == Total+4) return Cleanup();
		const bool bShooting = Take >= Total+2;
		const auto& Pool = Pools[Take < Total ? Take/2 : Take == Total+2 ? 2 : 3];
		const double Now = World->GetTimeSeconds();
		if (Phase == EPhase::Setup)
		{
			Gym->ResetGym();
			Test.TestTrue(TEXT("Reset restores a hittable body"), !Enemy->IsHidden() && Enemy->GetActorEnableCollision());
			Enemy->SetPassive(true);
			Hero->SetActorRotation(FRotator::ZeroRotator);
			PC->SetControlRotation(FRotator::ZeroRotator);
			Enemy->SetActorLocationAndRotation(Hero->GetActorLocation()+FVector(Pool.Distance,0,
				Enemy->GetSimpleCollisionHalfHeight()-Hero->GetSimpleCollisionHalfHeight()),
				FRotator(0,180,0),false,nullptr,ETeleportType::TeleportPhysics);
			Enemy->Health->Health = Enemy->Health->MaxHealth*.2f;
			if (Pool.bMage && !Test.TestTrue(TEXT("Enter mage"),Party->TrySwitch())) return Cleanup();
			Equip->RestoreSelection(Pool.Slot,0);
			Start = Now;
			Phase = EPhase::Ready;
			return false;
		}
		if (Now-Start > 6. || GetCurrentRunTime() > 120.)
		{
			Test.AddError(FString::Printf(TEXT("Timeout in take %d, scene %s"),Take,*Expected.ToString()));
			return Cleanup();
		}
		if (Phase == EPhase::Ready)
		{
			if (Party->IsSwitching() || Now-Start < .12) return false;
			if (Take == 0 && !Boundaries(*E,*Enemy,*Gym,*Equip)) return Cleanup();
			Expected = ID(Pool,(Take & 1) != 0);
			X::FStaging Plan;
			if (!Test.TestTrue(Expected.ToString()+TEXT(" available"),E->Select(Plan,NAME_None,false))) return Cleanup();
			Test.TestEqual(TEXT("Two eligible poses in same spot"),Plan.Choices.Num(),2);
			E->Variants.Initialize(101);
			const int32 Before = E->Variants.GetCurrentSeed();
			for (int32 I=0; I<100; ++I) E->Candidate();
			Test.TestEqual(TEXT("HUD has no RNG side effects"),E->Variants.GetCurrentSeed(),Before);
			TSet<FName> Seen;
			for (int32 I=0; I<24; ++I)
			{
				E->ChooseShot(Plan);
				Seen.Add(E->Profile->Scenes[Plan.Index].ID);
			}
			Test.TestTrue(FString(Pool.Name)+TEXT(" both draws possible"),Seen.Contains(ID(Pool,false)) && Seen.Contains(ID(Pool,true)));
			Lethals = 0;
			if (Take == 0)
			{
				C->SubmitGuard();
				Test.TestTrue(TEXT("Guard held before katana execution"),C->IsGuardHeld());
			}
			if (bShooting)
			{
				C->SubmitCommand(EGhostCommand::Shoot);
				Test.TestTrue(TEXT("Active gunshot with axe selected"),C->IsBusy() && C->CurrentSet()==Equip->Ranged());
				if (!Test.TestTrue(TEXT("Ordinary execution interrupts shooting"),E->TryExecute())) return Cleanup();
				Expected = E->CurrentScene();
				Test.TestTrue(TEXT("Distance selects correct pool while firing"),Seen.Contains(Expected));
			}
			else if (!Test.TestTrue(Expected.ToString()+TEXT(" starts"), E->StartExecution(Expected))) return Cleanup();
			Test.TestTrue(TEXT("Correct visible weapon"),Equip->PresentedSet() == (Pool.Weapon == W::Guns ? Equip->Ranged() : Equip->Selected()));
			Test.TestFalse(TEXT("No second entry"), E->TryExecute());
			Phase = EPhase::Playing;
			return false;
		}
		if (E->IsExecuting())
		{
			if (Take == 0 && E->Frame > 1.f)
			{
				const auto* Blade = FindObjectFast<UStaticMeshComponent>(Hero,TEXT("KatanaSword"));
				Test.TestTrue(TEXT("Guard cannot re-sheathe the execution blade"),!C->IsGuardHeld() &&
					Blade && Blade->GetAttachSocketName()==TEXT("hand_r"));
			}
			Test.TestEqual(TEXT("Damage only at kill frame"),Lethals,int32(E->Frame >= E->Scene.KillFrame));
			Test.TestTrue(TEXT("The victim vanishes on the killing frame only"),Enemy->IsHidden() == (Lethals > 0));
			if (Lethals) Test.TestFalse(TEXT("No invisible execution blocker"),Enemy->GetActorEnableCollision());
			if (!Lethals) Test.TestTrue(TEXT("Setup blows preserve health"), FMath::IsNearlyEqual(Enemy->Health->Health,Enemy->Health->MaxHealth*.2f));
			if (Take == Total || (Take == Total+1 && Lethals)) E->ResetExecution();
			else return false;
		}
		Test.TestEqual(Expected.ToString()+TEXT(" lethal count"),Lethals,Take == Total ? 0 : 1);
		if (Take != Total && Take != Total+1)
			Test.TestEqual(TEXT("Follow-through reaches the last frame"),E->LastPlayed,Expected);
		Test.TestTrue(TEXT("Only lethal executions leave the victim hidden"),Enemy->IsHidden() == (Lethals > 0));
		Test.TestTrue(TEXT("No hidden montage held after release"),E->DeathPoses.IsEmpty());
		Test.TestTrue(TEXT("Correct grip restored"),Equip->PresentedSet() == Equip->Selected() && Equip->SlotIndex()==Pool.Slot);
		Test.TestTrue(TEXT("Movement restored"),!X::Occupied(Hero) && !X::Occupied(Enemy) &&
			Hero->GetCharacterMovement()->IsComponentTickEnabled() && Enemy->GetCharacterMovement()->IsComponentTickEnabled());
		Test.AddInfo(FString::Printf(TEXT("%s completed at %.3fs, %d lethal"),*Expected.ToString(),Now-Start,Lethals));
		++Take;
		Phase = EPhase::Setup;
		return false;
	}

private:
	bool CheckEncounter(UGhostExecutionComponent& E, AGhostEnemyCharacter& Enemy, AGhostGymGameMode& Gym)
	{
		const auto* Boss = Cast<AGhostBossCharacter>(&Enemy);
		auto* Guard = Enemy.FindComponentByClass<UGhostGuardComponent>();
		auto Finish = [&]()
		{
			Gym.ResetGym();
			Enemy.SetPassive(bWasPassive);
			return true;
		};
		if (Phase == EPhase::Setup)
		{
			bWasPassive = Enemy.IsPassive();
			Enemy.SetPassive(true);
			if (!Boss && !Guard) { Test.AddError(TEXT("Expected a rival or giant")); return Finish(); }
			Start = Gym.GetWorld()->GetTimeSeconds();
			Phase = EPhase::Ready;
		}
		const double Elapsed = Gym.GetWorld()->GetTimeSeconds()-Start;
		if (Elapsed > 8. || GetCurrentRunTime() > 60.) { Test.AddError(TEXT("Special execution timeout")); return Finish(); }
		if (Elapsed < .25) return false;
		if (Phase == EPhase::Ready)
		{
			const FVector Origin = E.Hero->GetActorLocation();
			auto At = [&](float Cm)
			{
				Enemy.SetActorLocationAndRotation(Origin+FVector(Cm,0,
					Enemy.GetSimpleCollisionHalfHeight()-E.Hero->GetSimpleCollisionHalfHeight()),
					FRotator(0,Boss ? 180 : 0,0),false,nullptr,ETeleportType::TeleportPhysics);
			};
			Enemy.Health->Health = Enemy.Health->MaxHealth*.1f;
			Test.TestFalse(TEXT("Low health alone cannot start a special execution"),E.Eligible(&Enemy));
			if (Boss)
			{
				FGhostHitWindow Hit;
				Hit.PoiseDamage = Boss->Poise->Maximum;
				Enemy.Combat->ReceiveHit(nullptr,Hit);
			}
			else Guard->Expose(3.f);
			Enemy.Health->Health = Enemy.Health->MaxHealth*(Boss ? .11f : .15f);
			Test.TestFalse(TEXT("Special opponent health gate"),E.Eligible(&Enemy));
			Enemy.Health->Health = Enemy.Health->MaxHealth*(Boss ? .10f : .14f);
			Test.TestTrue(TEXT("Low and vulnerable"),E.Eligible(&Enemy));
			At(Boss ? 401.f : 301.f);
			Test.TestNull(TEXT("Dual guns cannot extend special range"),E.Candidate());
			At(Boss ? 350.f : 220.f);
			if (!Test.TestTrue(TEXT("Special execution starts"),E.TryExecute())) return Finish();
			Test.TestTrue(TEXT("Dedicated library retained"),E.Scene.Weapon == EGhostExecutionWeapon::Legacy);
			if (Boss) Test.TestEqual(TEXT("Giant execution"),E.CurrentScene(),FName(TEXT("Execute.GiantBlade")));
			else Test.TestTrue(TEXT("Flanking a rival still opens with their dedicated deflection"),
				E.Stage.bDuel && !E.Scene.bFromBehind && E.Scene.Victim.Segments.Num() == 3 &&
				E.Other.Clip.Get() == E.DuelParry.Get() && E.Scene.Victim.Segments.Last().Clip == E.DuelKneel);
			Test.AddInfo(FString::Printf(TEXT("Special encounter %s"),*E.CurrentScene().ToString()));
			Phase = EPhase::Playing;
			return false;
		}
		if (E.IsExecuting()) return false;
		Test.TestTrue(TEXT("Special execution finished"),Enemy.Health->IsDead() && !E.Occupied(&Enemy) && !E.Occupied(E.Hero));
		Test.TestFalse(TEXT("Rival and giant keep their death poses"),Enemy.IsHidden());
		return Finish();
	}

	bool Boundaries(UGhostExecutionComponent& E, AGhostEnemyCharacter& Enemy, AGhostGymGameMode& Gym,
		UGhostEquipmentComponent& Equip)
	{
		using namespace GhostExecutionChecks;
		const FVector Origin = E.Hero->GetActorLocation();
		auto Check = [&](float Distance, W Expected, int32 Count)
		{
			Enemy.SetActorLocation(Origin+FVector(Distance,0,
				Enemy.GetSimpleCollisionHalfHeight()-E.Hero->GetSimpleCollisionHalfHeight()),false,nullptr,ETeleportType::TeleportPhysics);
			UGhostExecutionComponent::FStaging Plan;
			const bool bValid = E.Place(Enemy,false,Plan,NAME_None,false);
			const FString Label = FString::Printf(TEXT("Range %.0fcm, expected %d choices"),Distance,Count);
			bool bOk = Test.TestEqual(Label,Plan.Choices.Num(),Count) && Test.TestEqual(Label,bValid,Count>0);
			for (const auto& Choice : Plan.Choices)
				bOk &= Test.TestTrue(Label,E.Profile->Scenes[Choice.Index].Weapon == Expected);
			return bOk;
		};
		bool bOk = Check(299,W::Katana,2) && Check(300,W::Katana,2) &&
			Check(301,W::Guns,2) && Check(1000,W::Guns,2) && Check(1001,W::Guns,0);
		Enemy.SetActorRotation(FRotator::ZeroRotator);
		bOk &= Check(210,W::Legacy,2);
		Equip.RestoreSelection(2,0);
		bOk &= Check(210,W::Axe,2);
		Enemy.SetActorRotation(FRotator(0,180,0));
		Equip.RestoreSelection(0,0);
		Enemy.Health->Health = Enemy.Health->MaxHealth*.21f;
		bOk &= Test.TestFalse(TEXT("Over threshold"),E.Eligible(&Enemy));
		Enemy.Health->Health = Enemy.Health->MaxHealth*.2f;
		auto* Wall = NewObject<UBoxComponent>(&Gym);
		Wall->SetBoxExtent(FVector(5,130,200));
		Wall->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Wall->SetCollisionResponseToAllChannels(ECR_Ignore);
		Wall->SetCollisionResponseToChannel(ECC_Visibility,ECR_Block);
		Wall->SetWorldLocation(Origin+FVector(120,0,0));
		Wall->RegisterComponent();
		bOk &= Check(500,W::Guns,0);
		Wall->DestroyComponent();
		// A single eligible choreography must survive filtering without rerolling a blocked one.
		auto* Library = E.Profile.Get();
		E.Profile = DuplicateObject<UGhostExecutionProfile>(Library,&E);
		E.Profile->Scenes.RemoveAll([](const FGhostExecutionScene& S) {return S.Weapon==W::Katana && S.bComplex;});
		bOk &= Check(220,W::Katana,1);
		E.Profile = Library;
		return bOk;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostExecutionGymTest,"Ghost.Combat.Execution.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
bool FGhostExecutionGymTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FGhostExecutionGymTestCase(*this));
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FGhostExecutionSpecialTest,"Ghost.Combat.Execution.Special",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)
void FGhostExecutionSpecialTest::GetTests(TArray<FString>& Names,TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("Lvl_EclipseBoss"),TEXT("Lvl_EclipseRival")})
	{
		Names.Add(Name);
		Commands.Add(FString(TEXT("/Game/Combat/Maps/")) + Name);
	}
}
bool FGhostExecutionSpecialTest::RunTest(const FString& Map)
{
	if (!AutomationOpenMap(Map)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FGhostExecutionGymTestCase(*this,true));
	return true;
}
#endif
