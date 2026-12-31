#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimInstance.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostHordeFighter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostCombatProjectile.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPartyComponent.h"
#include "Combat/GhostTargetingComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

namespace GhostAssistTests
{
enum class ECase { Ordinary, Staff, AirBriar, Wall, Sight, AirLedge, Reset, OrbitClose, OrbitBolt, FarBolt, Done };
enum class EPhase { Prepare, Windup, Flight, Contact, Recover, Idle };

/** Use the real clash resolver and a flying enemy bolt. Never inject an assist result. */
class FGymScenario final : public IAutomationLatentCommand
{
public:
	explicit FGymScenario(FAutomationTestBase& InTest) : Test(InTest) {}

	virtual bool Update() override
	{
		UWorld* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Hero = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Combat = Hero ? Hero->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* Team = Hero ? Hero->FindComponentByClass<UGhostPartyComponent>() : nullptr;
		auto* Aim = Hero ? Hero->FindComponentByClass<UGhostTargetingComponent>() : nullptr;
		auto* HP = Hero ? Hero->FindComponentByClass<UGhostHealthComponent>() : nullptr;
		if (!Enemy || !Enemy->Combat || !Combat || !Team || !Aim || !HP || !World->GetMapName().EndsWith(TEXT("Lvl_CombatGym")))
		{
			Test.AddError(TEXT("Expected the combat gym, party and sparring partner"));
			return true;
		}
		auto ClearTerrain = [&]() { if (Terrain.IsValid()) Terrain->DestroyComponent(); };
		auto Cleanup = [&]()
		{
			ClearTerrain();
			Combat->OnResolvedHit.Remove(Listener);
			Gym->UseTrainingEnemy(nullptr);
			Gym->ResetGym();
			Gym->GetEnemy()->SetPassive(bWasPassive);
			return true;
		};
		const double Now = World->GetTimeSeconds();
		auto Advance = [&](EPhase Next) { Phase = Next; Started = Now; };
		auto NextCase = [&]()
		{
			Case = ECase(int32(Case) + 1);
			Advance(EPhase::Prepare);
		};
		if (Case == ECase::Done) return Cleanup();
		if (Phase != EPhase::Prepare && (Now - Started > 4. || GetCurrentRunTime() > 60.))
		{
			Test.AddError(FString::Printf(TEXT("Assist timeout in case %d phase %d, %s / %s"), int32(Case), int32(Phase),
				*Combat->DebugString(), *Enemy->Combat->DebugString()));
			return Cleanup();
		}
		const bool bBolt = Case == ECase::OrbitBolt || Case == ECase::FarBolt;
		const bool bAir = Case == ECase::AirBriar || Case == ECase::AirLedge;
		auto Switch = [&]()
		{
			if (!Test.TestTrue(TEXT("Switch succeeds before impact"), Team->TrySwitch())) return false;
			// Set up the required assist grip without inserting an attack before the assist.
			for (int32 I = 0; I < 5 && !Combat->SelectedSet()->Find(Expected); ++I) Combat->SelectWeaponSilently();
			return Test.TestNotNull(TEXT("Expected assist is available"), Combat->SelectedSet()->Find(Expected));
		};
		switch (Phase)
		{
		case EPhase::Prepare:
		{
			if (!Listener.IsValid())
			{
				bWasPassive = Enemy->IsPassive();
				Listener = Combat->OnResolvedHit.AddLambda([Log = Hits](const FGhostResolvedHit& Hit)
				{
					Log->Emplace(Hit.Contact.MoveID, Hit.Contact.HitIndex);
				});
			}
			ClearTerrain();
			if (Case == ECase::OrbitBolt && !Test.TestTrue(TEXT("Load ranged opponent"),
				Gym->UseTrainingEnemy(AGhostRangedEnemyCharacter::StaticClass()))) return Cleanup();
			Enemy = Gym->GetEnemy();
			Enemy->SetPassive(true);
			Gym->ResetGym();
			PC->SetControlRotation(FRotator::ZeroRotator);
			Hero->SetActorRotation(FRotator::ZeroRotator);
			if (Case == ECase::Wall || Case == ECase::Sight || Case == ECase::AirLedge)
			{
				const bool bLedge = Case == ECase::AirLedge;
				if (bLedge) Hero->AddActorWorldOffset(FVector(0,0,150));
				auto* Box = NewObject<UBoxComponent>(Gym);
				Box->SetBoxExtent(bLedge ? FVector(200,200,15) : FVector(10,120,160));
				Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
				Box->SetCollisionResponseToAllChannels(Case == ECase::Sight ? ECR_Ignore : ECR_Block);
				Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
				Box->SetWorldLocation(Hero->GetActorLocation() + (bLedge ?
					FVector(120,0,-Hero->GetSimpleCollisionHalfHeight()-17.) : FVector(-140,0,0)));
				Box->RegisterComponent();
				Terrain = Box;
			}
			const float Range = Case == ECase::FarBolt ? 630.f : bBolt ? 275.f : 108.f;
			Enemy->SetActorLocationAndRotation(Hero->GetActorLocation() + FVector(Range,0,-6), FRotator(0,180,0),
				false, nullptr, ETeleportType::TeleportPhysics);
			Expected = bAir ? TEXT("Briar.Assist.Storm.Air") : Case == ECase::OrbitClose ? TEXT("Orbit.Assist") :
				Case == ECase::OrbitBolt ? TEXT("Orbit.Wave") : TEXT("Mage.Assist.Storm");
			Hits->Reset();
			Advance(EPhase::Windup);
			break;
		}
		case EPhase::Windup:
		{
			if (Now - Started < .15) break;
			Aim->ToggleLock();
			if (!Test.TestTrue(TEXT("Lock the opponent"), Aim->GetLockedTarget() == Enemy)) return Cleanup();
			Origin = Hero->GetActorLocation();
			if (Case == ECase::Ordinary)
			{
				if (!Switch()) return Cleanup();
				Advance(EPhase::Idle);
				break;
			}
			if (bAir)
			{
				Hero->AddActorWorldOffset(FVector(0,0,35));
				Hero->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
				Hero->GetCharacterMovement()->Velocity.Z = -110.;
			}
			if (!Test.TestTrue(TEXT("Start a live attack"), Enemy->Combat->TryStartMove(Enemy->Combat->MoveSet->GroundLight)))
				return Cleanup();
			if (bBolt)
			{
				Advance(EPhase::Flight);
				break;
			}
			auto* Anim = Enemy->GetMesh()->GetAnimInstance();
			Anim->Montage_SetPosition(Anim->GetCurrentActiveMontage(), 10.f / 30.f);
			if (!Switch()) return Cleanup();
			Advance(EPhase::Contact);
			break;
		}
		case EPhase::Flight:
			for (TActorIterator<AGhostCombatProjectile> It(World); It; ++It)
			{
				if (It->TimeToContact(*Hero) > .1f) continue;
				if (!Switch()) return Cleanup();
				Advance(EPhase::Contact);
				break;
			}
			break;
		case EPhase::Contact:
			if (Team->AssistAge() > .3f) break;
			if (!Test.TestEqual(TEXT("Collision chose the expected counter"), Combat->CurrentMove(), Expected)) return Cleanup();
			Distance = FMath::Clamp(400.f - Hero->GetHorizontalDistanceTo(Enemy), 0.f, bAir ? 250.f : 310.f);
			LastTravel = GapAtStop = 0.f;
			Advance(EPhase::Recover);
			break;
		case EPhase::Recover:
		{
			const float Travel = float(Origin.X - Hero->GetActorLocation().X);
			if (Travel > LastTravel)
			{
				LastTravel = Travel;
				GapAtStop = Hero->GetHorizontalDistanceTo(Enemy);
			}
			if (Case == ECase::Reset && Travel > 5.f)
			{
				Gym->ResetGym();
				Origin = Hero->GetActorLocation();
				Advance(EPhase::Idle);
				break;
			}
			if (Combat->CurrentMove() == Expected)
			{
				if (Combat->IsFrozen() && Combat->GetFrame() < 1.f)
					Test.TestTrue(TEXT("Hit stop freezes spacing"), FMath::Abs(Travel) < 1.f);
				break;
			}
			Test.TestTrue(TEXT("Lock survives the counter"), Aim->GetLockedTarget() == Enemy);
			Test.TestEqual(TEXT("No incoming damage"), HP->Health, HP->MaxHealth);
			if (Case == ECase::OrbitClose)
				Test.TestTrue(TEXT("The orbit close counter keeps its approach"), Travel <= 1.f);
			else if (Case == ECase::Wall)
				Test.TestTrue(TEXT("The capsule stops against cover"), Travel > 10.f && Travel < 120.f);
			else if (Case == ECase::Sight)
				Test.TestTrue(TEXT("A visibility-only screen limits travel"), Travel > 10.f && Travel < 130.f);
			else if (Case == ECase::AirLedge)
				Test.TestTrue(TEXT("Air retreat stays over its platform"), Travel > 10.f && Travel <= 80.f &&
					FMath::Abs(Hero->GetActorLocation().Z - Origin.Z) < 5.);
			else if (Case == ECase::OrbitBolt)
			{
				// Reflection also pushes the caster away. Measure both actors before the wave hits.
				Test.TestTrue(TEXT("The countershot respects the initial retreat budget"), Travel > 0.f && Travel <= Distance + 1.f);
				Test.TestTrue(FString::Printf(TEXT("Orbit stops at 400 cm after reflection, got %.1f"), GapAtStop),
					FMath::IsNearlyEqual(GapAtStop, 400.f, 3.f));
			}
			else
				Test.TestTrue(*FString::Printf(TEXT("%s retreated %.1f cm, expected %.1f"), *Expected.ToString(), Travel, Distance),
					FMath::IsNearlyEqual(Travel, Distance, 3.f));
			if (bAir) Test.TestTrue(TEXT("Landed during the cast"), Hero->GetCharacterMovement()->IsMovingOnGround());
			if (Case != ECase::OrbitClose)
			{
				const int32 Windows = Case == ECase::OrbitBolt ? 1 : 2;
				for (int32 I = 0; I < Windows; ++I)
					Test.TestEqual(TEXT("Each attack window connected exactly once"),
						Hits->FilterByPredicate([&](const auto& Hit){ return Hit.Key == Expected && Hit.Value == I; }).Num(), 1);
			}
			if (bBolt) Test.TestTrue(TEXT("The incoming bolt was reflected"),
				Hits->ContainsByPredicate([](const auto& Hit){ return Hit.Key == TEXT("Assist.Reflection"); }));
			NextCase();
			break;
		}
		case EPhase::Idle:
			if (Now - Started < .5) break;
			Test.TestTrue(TEXT("No retreat on an ordinary swap or after reset"), FVector::Dist2D(Origin, Hero->GetActorLocation()) < 1.);
			NextCase();
			break;
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	ECase Case = ECase::Ordinary;
	EPhase Phase = EPhase::Prepare;
	TWeakObjectPtr<UBoxComponent> Terrain;
	FDelegateHandle Listener;
	TSharedRef<TArray<TPair<FName, int32>>> Hits = MakeShared<TArray<TPair<FName, int32>>>();
	FName Expected;
	FVector Origin = FVector::ZeroVector;
	double Started = 0.;
	float Distance = 0.f, LastTravel = 0.f, GapAtStop = 0.f;
	bool bWasPassive = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostAssistSpacingTest, "Ghost.Combat.AssistSpacing.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostAssistSpacingTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostAssistTests::FGymScenario(*this));
	return true;
}

#endif
