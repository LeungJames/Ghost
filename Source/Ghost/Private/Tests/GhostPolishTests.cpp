#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "Feedback/GhostBoneImpactComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

// Inspect the montage actually selected at impact rather than only the source
// definition. No changes to the gym's saved reaction or weapon data.
class FGhostPolishGymFixture final : public IAutomationLatentCommand
{
	FAutomationTestBase& Test;
	enum class EStep { Setup, Falling, Landed, Relaunched, Killed };
	EStep Step = EStep::Setup;
	bool bPoise = false, bPassive = false;
	double Started = 0.;
public:
	explicit FGhostPolishGymFixture(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual bool Update() override
	{
		using R = EGhostReactionType;
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Player = PC ? PC->GetPawn() : nullptr;
		auto* Combat = Enemy ? Enemy->Combat.Get() : nullptr;
		auto* Body = Enemy ? Enemy->FindComponentByClass<UGhostBoneImpactComponent>() : nullptr;
		if (!Enemy || !Combat || !Combat->MoveSet || !Body || !Player)
		{
			Test.AddError(TEXT("Missing reaction gym"));
			return true;
		}
		const auto& Reactions = Combat->MoveSet->Reactions;
		auto* Motion = Enemy->GetCharacterMovement();
		auto Done = [&]()
		{
			Gym->ResetGym();
			Enemy->SetPassive(bPassive);
			Combat->SetMeleePoiseEnabled(bPoise);
			return true;
		};
		if (Step != EStep::Setup && World->GetTimeSeconds()-Started > 3.)
		{
			Test.AddError(TEXT("Slam reaction timed out"));
			return Done();
		}
		FGhostHitWindow Hit;
		Hit.HitStop = 0.f;
		Hit.Damage = 1.f;
		Hit.Stun = .65f;
		auto React = [&](R Type, const UAnimSequence* Override)
		{
			Hit.Reaction.Type = Type;
			if (!Combat->ReceiveHit(Player, Hit)) return false;
			auto* Instance = Enemy->GetMesh()->GetAnimInstance();
			const auto* Montage = Instance ? Instance->GetCurrentActiveMontage() : nullptr;
			const auto* Move = Combat->MoveSet->Find(Reactions.Moves.FindRef(Type));
			if (!Move || !Montage || Montage->SlotAnimTracks.IsEmpty()) return false;
			const auto& Segments = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments;
			const auto* Expected = Override ? Override : Move->Animation.Get();
			const auto* Actual = Segments.IsEmpty() ? nullptr : Segments[0].GetAnimReference().Get();
			const double RearDot = Enemy->GetActorForwardVector().Dot((Enemy->GetActorLocation()-Player->GetActorLocation()).GetSafeNormal2D());
			Test.AddInfo(FString::Printf(TEXT("Impact rearDot=%.3f falling=%d expected=%s/%s played=%s/%s"),
				RearDot, int32(Motion->IsFalling()), *Move->ID.ToString(), *GetNameSafe(Expected),
				*Combat->CurrentMove().ToString(), *GetNameSafe(Actual)));
			return Combat->CurrentMove() == Move->ID && Actual == Expected;
		};
		switch (Step)
		{
		case EStep::Setup:
		{
			bPoise = Combat->UsesMeleePoise();
			bPassive = Enemy->IsPassive();
			Started = World->GetTimeSeconds();
			Gym->ResetGym();
			Enemy->SetPassive(true);
			Combat->SetMeleePoiseEnabled(false);
			const FVector Forward = (Enemy->GetActorLocation()-Player->GetActorLocation()).GetSafeNormal2D();
			Enemy->SetActorRotation((-Forward).Rotation());
			if (!Test.TestTrue(TEXT("Front impact uses the authored medium reaction"), React(R::Medium,nullptr))) return Done();
			Enemy->SetActorRotation(Forward.Rotation());
			if (!Test.TestTrue(TEXT("A light back hit respects explicit direction"), React(R::LightLeft,nullptr)) ||
				!Test.TestTrue(TEXT("Rear hit substitutes only the additive clip"),
					Reactions.GroundBack && React(R::Medium,Reactions.GroundBack.Get()))) return Done();
			Enemy->SetActorLocation(Enemy->GetActorLocation()+FVector(0.,0.,180.),false,nullptr,ETeleportType::TeleportPhysics);
			Motion->SetMovementMode(MOVE_Falling);
			if (!Test.TestTrue(TEXT("Air back hit uses the locked variant"),
				Reactions.AirBack && React(R::Air,Reactions.AirBack.Get()))) return Done();
			Step = EStep::Falling;
			break;
		}
		case EStep::Falling:
			if (!Test.TestTrue(TEXT("Slam cannot start the floor pose before touchdown"),
				Motion->IsFalling() && React(R::Slam,nullptr) && !Body->Landing && Motion->Velocity.Z <= -900.)) return Done();
			Step = EStep::Landed;
			break;
		case EStep::Landed:
			if (Motion->IsFalling()) break;
			if (!Test.TestTrue(TEXT("Real floor contact leaves only a short visual load, no follow-up move"),
				Body->Landing && Body->Landing == Reactions.SlamLanding && Combat->CurrentMove().IsNone() && Combat->IsStunned())) return Done();
			Hit.LaunchSpeed = 820.f;
			if (!Test.TestTrue(TEXT("A launcher immediately replaces the load"), React(R::Launch,nullptr) &&
				Motion->IsFalling() && !Body->Landing && Motion->Velocity.Z > 0.)) return Done();
			Step = EStep::Relaunched;
			break;
		case EStep::Relaunched:
			if (!Test.TestTrue(TEXT("The second slam starts clean"), React(R::Slam,nullptr) && !Body->Landing)) return Done();
			Hit.Damage = Enemy->Health->MaxHealth + 1.f;
			if (!Test.TestTrue(TEXT("Death supersedes the interrupted slam"),Combat->ReceiveHit(Player,Hit) &&
				Enemy->Health->IsDead() && Combat->CurrentMove()==Reactions.Moves.FindRef(R::Death))) return Done();
			Step = EStep::Killed;
			break;
		case EStep::Killed:
			// The death burst removes collision. No subsequent floor contact is required.
			Test.TestTrue(TEXT("Dispersal cannot restart the floor load or queue a get-up"), !Body->Landing &&
				Enemy->Health->IsDead() && !Enemy->GetActorEnableCollision() &&
				Combat->CurrentMove()!=TEXT("Enemy.GetUp"));
			return Done();
		}
		return false;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostPolishGymTest, "Ghost.Combat.Polish.Reactions",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostPolishGymTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FGhostPolishGymFixture(*this));
	return true;
}

#endif
