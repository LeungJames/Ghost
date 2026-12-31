#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimSequence.h"
#include "Animation/GhostAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Characters/GhostCharacter.h"
#include "Characters/GhostEnemyCharacter.h"
#include "Combat/GhostCombatComponent.h"
#include "Combat/GhostGrappleComponent.h"
#include "Combat/GhostHealthComponent.h"
#include "Combat/GhostPoiseComponent.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Training/GhostGymGameMode.h"

namespace GhostAirChainTests
{
enum class EStep
{
	Setup, Rise, Pair, RepeatRise, Hits, Descent, ReleasePair,
	Loop, Fall, Landing, Stop, AfterTick, BeforeTick, BeforeResult,
	StartHook, Pull, AfterHook, CheckBudget
};

static const FGhostBranch* Link(const UGhostCombatComponent& Hero)
{
	const auto* Move = Hero.CurrentSet()->Find(Hero.CurrentMove());
	if (!Move) return nullptr;
	return Move->Branches.FindByPredicate([&](const FGhostBranch& B)
	{
		return B.Command == EGhostCommand::Light && B.Technique == EGhostTechnique::Normal &&
			Hero.GetFrame() >= B.Start && Hero.GetFrame() < B.End + 1.f;
	});
}

class FGymScenario final : public IAutomationLatentCommand
{
public:
	explicit FGymScenario(FAutomationTestBase& InTest) : Test(InTest) {}
	virtual ~FGymScenario() override
	{
		FWorldDelegates::OnWorldPostActorTick.Remove(AfterTick);
		if (auto* Source = Observed.Get()) Source->OnResolvedHit.Remove(OnHit);
	}

	virtual bool Update() override
	{
		auto* World = AutomationCommon::GetAnyGameWorld();
		auto* Gym = World ? World->GetAuthGameMode<AGhostGymGameMode>() : nullptr;
		auto* Enemy = Gym ? Gym->GetEnemy() : nullptr;
		auto* PC = World ? World->GetFirstPlayerController() : nullptr;
		auto* Player = PC ? Cast<AGhostCharacter>(PC->GetPawn()) : nullptr;
		auto* Hero = Player ? Player->FindComponentByClass<UGhostCombatComponent>() : nullptr;
		auto* Hook = Player ? Player->FindComponentByClass<UGhostGrappleComponent>() : nullptr;
		auto* Meter = Enemy ? Enemy->FindComponentByClass<UGhostPoiseComponent>() : nullptr;
		if (!World || !World->GetMapName().EndsWith(TEXT("Lvl_CombatGym")) || !Enemy || !Enemy->Combat ||
			!Meter || !Hook || !Hero || !Hero->MoveSet || Hero->MoveSet->LandingLight.IsNone())
		{
			Test.AddError(TEXT("Expected the combat gym and migrated katana landing move"));
			return true;
		}
		auto* Move = Player->GetCharacterMovement();
		auto* FoeMove = Enemy->GetCharacterMovement();
		auto* Set = Hero->MoveSet.Get();
		const auto ID = Hero->CurrentMove();
		const double Z = Player->GetActorLocation().Z;
		const double Now = World->GetTimeSeconds();
		auto Finish = [&]()
		{
			FWorldDelegates::OnWorldPostActorTick.Remove(AfterTick);
			Gym->ResetGym();
			Enemy->Combat->SetMeleePoiseEnabled(bPoise);
			Enemy->SetPassive(bPassive);
			return true;
		};
		if (Step != EStep::Setup && (Now - Since > 8. || GetCurrentRunTime() > 65.))
		{
			Test.AddError(FString::Printf(TEXT("Air chain timeout at %d: %s / %s"), int32(Step),
				*Hero->DebugString(), *Enemy->Combat->DebugString()));
			return Finish();
		}
		auto Advance = [&]()
		{
			Step = static_cast<EStep>(int32(Step) + 1);
			Since = Now;
		};
		using C = EGhostCommand;
		auto Lift = [&]()
		{
			Gym->ResetGym();
			Enemy->Combat->SetMeleePoiseEnabled(true);
			Enemy->SetActorLocationAndRotation(Player->GetActorLocation() + FVector(108,0,-6), FRotator(0,180,0),
				false, nullptr, ETeleportType::TeleportPhysics);
			FGhostHitWindow Break;
			Break.Damage = 1.f;
			Break.PoiseDamage = Meter->Maximum;
			Break.HitStop = 0.f;
			Enemy->Combat->ReceiveHit(Player,Break);
			Hero->SubmitCommand(C::Launch);
		};
		// Isolate the airborne budget from hit confirmation and target movement.
		auto Solo = [&](float Height, bool bStrike = true)
		{
			Gym->ResetGym();
			FloorZ = Player->GetActorLocation().Z;
			Enemy->SetActorLocation(Player->GetActorLocation() + FVector(1100,0,-6));
			Player->AddActorWorldOffset(FVector(0,0,Height));
			Move->SetMovementMode(MOVE_Falling);
			if (!bStrike) return true;
			Hero->SubmitCommand(C::Light);
			Count = 1;
			HeldZ = Player->GetActorLocation().Z;
			return Test.TestEqual(TEXT("Air light starts immediately"), Hero->CurrentMove(), Set->AirLight);
		};
		switch (Step)
		{
		case EStep::Setup:
		{
			Gravity = Move->GravityScale;
			FoeGravity = FoeMove->GravityScale;
			Observed = Hero;
			OnHit = Hero->OnResolvedHit.AddLambda([this,Enemy](const FGhostResolvedHit& Hit)
			{
				if (Hit.Contact.Victim != Enemy || (Step != EStep::Hits && Step != EStep::Descent)) return;
				const auto* Combat = Enemy->Combat.Get();
				const auto* Response = Combat->CurrentSet()->Find(Combat->CurrentMove());
				Test.TestTrue(TEXT("Every juggle contact drives an anchored cue and a fresh full-body reaction"),
					Hit.bAirStrike && !Hit.Contact.HitBone.IsNone() && Response && Response->bAir &&
					Response->Action == EGhostAction::Reaction && Response->Animation &&
					Response->Animation->GetAdditiveAnimType() == AAT_None &&
					FMath::IsNearlyEqual(Combat->GetFrame(), float(Response->StartFrame)));
				++Reactions;
			});
			bPassive = Enemy->IsPassive();
			bPoise = Enemy->Combat->UsesMeleePoise();
			Enemy->SetPassive(true);
			Lift();
			Advance();
			break;
		}
		case EStep::Rise:
		case EStep::RepeatRise:
			if (ID != TEXT("Katana.Air.Rise") || !Link(*Hero)) break;
			Hero->ReleaseLaunch();
			Hero->SubmitCommand(C::Light);
			if (!Test.TestEqual(TEXT("Rise links to a real air attack"), Hero->CurrentMove(), Set->AirLight)) return Finish();
			HeldZ = Z;
			VictimZ = Enemy->GetActorLocation().Z;
			HealthBefore = Enemy->Health->Health;
			Advance();
			break;
		case EStep::Pair:
		case EStep::Hits:
		{
			if (!Test.TestTrue(TEXT("Both fighters hover continuously across the first three strikes"),
				FMath::Abs(Z-HeldZ) < 2. && FMath::Abs(Enemy->GetActorLocation().Z-VictimZ) < 2.)) return Finish();
			if (Hero->IsFrozen()) break;
			if (Step == EStep::Pair)
			{
				if (Enemy->Health->Health >= HealthBefore) break;
				Hero->InterruptMove();
				Test.TestTrue(TEXT("Interruption releases both gravities"), Move->GravityScale > 0.f && FoeMove->GravityScale > 0.f);
				Lift();
				Advance();
				break;
			}
			const auto* Next = Link(*Hero);
			if (!Next) break;
			if (!Test.TestTrue(FString::Printf(TEXT("%s hits the launched enemy"), *ID.ToString()),
				Enemy->Health->Health < HealthBefore && Enemy->Combat->IsMeleeBroken())) return Finish();
			HealthBefore = Enemy->Health->Health;
			const FName Expected = Next->Next;
			Hero->SubmitCommand(C::Light);
			if (!Test.TestEqual(TEXT("Linked hit advances the live juggle"), Hero->CurrentMove(), Expected)) return Finish();
			if (++Count == 4) Advance();
			break;
		}
		case EStep::Descent:
			if (!Link(*Hero)) break;
			Test.TestTrue(TEXT("Fourth hit connects while both descend"), ID == Set->AirLight && Hero->InAirDescent() &&
				Z < HeldZ && Move->Velocity.Z < 0. && Enemy->GetActorLocation().Z < VictimZ &&
				FoeMove->Velocity.Z < 0. && Enemy->Health->Health < HealthBefore);
			Test.TestEqual(TEXT("Three hovering hits and a falling hit each react once"), Reactions, 4);
			LastSpeed = Move->Velocity.Z;
			Advance();
			break;
		case EStep::ReleasePair:
			if (!Test.TestTrue(TEXT("Finishing a falling strike preserves downward speed"),
				Move->IsFalling() && Move->Velocity.Z <= LastSpeed + .01)) return Finish();
			LastSpeed = Move->Velocity.Z;
			if (!ID.IsNone()) break;
			if (!Test.TestTrue(TEXT("Paired fighters ease out of slow fall together"),
				FMath::IsNearlyEqual(Move->GravityScale / Gravity, FoeMove->GravityScale / FoeGravity) &&
				Move->GravityScale >= LastGravity && Move->GravityScale <= Gravity)) return Finish();
			LastGravity = Move->GravityScale;
			if (!FMath::IsNearlyEqual(LastGravity, Gravity))
			{
				bSawBlend = true;
				break;
			}
			Test.TestTrue(TEXT("Descent does not snap to full gravity"), bSawBlend);
			if (!Solo(360.f)) return Finish();
			Advance();
			break;
		case EStep::Loop:
		case EStep::StartHook:
		{
			if (Count <= 3)
			{
				if (!Test.TestTrue(TEXT("Even missed swings one through three hold height"),
					!Hero->InAirDescent() && FMath::Abs(Z-HeldZ) < 2.)) return Finish();
			}
			else if (!Test.TestTrue(TEXT("Further taps keep falling through the next swing"),
				Hero->InAirDescent() && Move->Velocity.Z < 0. && Z <= LastZ + .1)) return Finish();
			LastZ = Z;
			const auto* Next = Link(*Hero);
			if (!Next) break;
			if (Step == EStep::StartHook && Count == HookAfter)
			{
				const FVector Back = (Player->GetActorLocation()-Enemy->GetActorLocation()).GetSafeNormal2D();
				if (!Test.TestTrue(TEXT("Grapple links from a real strike"), Hook->TryLaunch(Back))) return Finish();
				Advance();
				break;
			}
			const FName Expected = Next->Next;
			Hero->SubmitCommand(C::Light);
			if (!Test.TestEqual(TEXT("Each manual press advances one air move"), Hero->CurrentMove(), Expected)) return Finish();
			++Count;
			if (Count == 4) Test.TestEqual(TEXT("Third strike loops to first"), Hero->CurrentMove(), Set->AirLight);
			if (Count == 5) Advance();
			break;
		}
		case EStep::Fall:
			if (!Test.TestTrue(TEXT("Continued attacks descend without another lift"), Z <= LastZ + .1)) return Finish();
			LastZ = Z;
			if (!Move->IsFalling())
			{
				Test.AddError(TEXT("Missed the near-ground input"));
				return Finish();
			}
			if (Z-FloorZ > -Move->Velocity.Z * .065) break;
			Hero->SubmitCommand(C::Light);
			Advance();
			break;
		case EStep::Landing:
			if (Move->IsFalling()) break;
			if (!Test.TestEqual(TEXT("A single late tap becomes the dedicated landing strike"), ID, Set->LandingLight)) return Finish();
			if (!Link(*Hero)) break;
			Hero->SubmitCommand(C::Light);
			Test.TestEqual(TEXT("Landing links back to the ground opener"), Hero->CurrentMove(), Set->GroundLight);
			if (!Solo(175.f)) return Finish();
			Advance();
			break;
		case EStep::Stop:
			if (Move->IsFalling())
			{
				if (!ID.IsNone() && ID != Set->AirLight)
				{
					Test.AddError(TEXT("An extra attack started without a new press"));
					return Finish();
				}
				if (ID.IsNone())
				{
					if (!bReleased)
					{
						ReleasedAt = Now;
						LastGravity = 0.f;
						LastSpeed = 0.;
						LastZ = HeldZ;
						if (!Test.TestTrue(TEXT("Stopped hover starts a gravity blend"),
							Move->GravityScale > 0.f && Move->GravityScale < Gravity)) return Finish();
					}
					else
					{
						const auto* Anim = Cast<UGhostAnimInstance>(Player->GetMesh()->GetAnimInstance());
						if (!Test.TestTrue(TEXT("Fall progresses without a pause, upward kick or idle pose"),
							Z < LastZ && Move->Velocity.Z < LastSpeed && Move->GravityScale >= LastGravity &&
							Move->GravityScale <= Gravity && Anim && Anim->LocomotionState == EGhostLocomotionState::Airborne &&
							(Now - ReleasedAt < .18 || FMath::IsNearlyEqual(Move->GravityScale, Gravity)))) return Finish();
					}
					LastGravity = Move->GravityScale;
					LastSpeed = Move->Velocity.Z;
					LastZ = Z;
					bReleased = true;
				}
				break;
			}
			Test.TestTrue(TEXT("Stopping leaves no auto-attack at touchdown"), bReleased && ID.IsNone() &&
				!Hero->IsReleasingAirStrike() && FMath::IsNearlyEqual(Move->GravityScale, Gravity));
			if (!Solo(175.f)) return Finish();
			AfterTick = FWorldDelegates::OnWorldPostActorTick.AddWeakLambda(Hero,
				[this,Hero,Move,World](UWorld* Ticked, ELevelTick, float)
				{
					if (Ticked != World || bPressed || !Move->IsMovingOnGround()) return;
					bPressed = true;
					Hero->SubmitCommand(EGhostCommand::Light);
				});
			Advance();
			break;
		case EStep::AfterTick:
			if (!bPressed) break;
			FWorldDelegates::OnWorldPostActorTick.Remove(AfterTick);
			Test.TestEqual(TEXT("Input after the landing tick uses the landing move"), ID, Set->LandingLight);
			if (!Solo(175.f)) return Finish();
			Advance();
			break;
		case EStep::BeforeTick:
		{
			if (Hero->GetFrame() < 4.f) break;
			// Simulate movement reporting ground before the combat tick receives
			// the input. Both orders must resolve the same single command.
			auto Here = Player->GetActorLocation();
			Here.Z = FloorZ;
			Player->SetActorLocation(Here);
			Move->SetMovementMode(MOVE_Walking);
			Hero->SubmitCommand(C::Light);
			Advance();
			break;
		}
		case EStep::BeforeResult:
			Test.TestEqual(TEXT("Input before the landing tick also transfers once"), ID, Set->LandingLight);
			if (!Solo(550.f)) return Finish();
			Advance();
			break;
		case EStep::Pull:
			if (HookAfter >= 3 && !Test.TestTrue(TEXT("Grapple preserves descent during the pull"),
				Hook->Pulling() && Hero->InAirDescent() && Move->Velocity.Z < 0. && Z <= LastZ)) return Finish();
			LastZ = Z;
			if (!Hook->CanBufferAttack()) break;
			Hero->SubmitCommand(C::Light);
			Advance();
			break;
		case EStep::AfterHook:
			if (Hook->Pulling()) break;
			Test.TestEqual(TEXT("Buffered light follows the grapple"), ID, Set->AirLight);
			Test.TestTrue(TEXT("The grapple spends its own airborne use"),Hook->AirSpent());
			if (HookAfter >= 3)
			{
				Test.TestTrue(TEXT("Grapple cannot reset the three suspended strikes"),
					Hero->InAirDescent() && Move->Velocity.Z < 0. && Z < LastZ);
				HookAfter = 2;
				if (!Solo(550.f)) return Finish();
				Step = EStep::StartHook;
				Since = Now;
				break;
			}
			Count = HookAfter + 1;
			HeldZ = Z;
			Advance();
			break;
		case EStep::CheckBudget:
			if (Count <= 3)
			{
				if (!Test.TestTrue(TEXT("Only the remaining attacks suspend after a hook"),
					!Hero->InAirDescent() && FMath::Abs(Z-HeldZ)<2.)) return Finish();
				if (!Link(*Hero) || Hero->IsFrozen()) break;
				Hero->SubmitCommand(C::Light);
				++Count;
				break;
			}
			if (!Test.TestTrue(TEXT("The fourth attack still descends"),Hero->InAirDescent() && Move->Velocity.Z < 0.))
				return Finish();
			if (!HookAfter) return Finish();
			HookAfter = 0;
			Solo(550.f, false);
			if (!Test.TestTrue(TEXT("A grapple can open the aerial chain"),
				Hook->TryLaunch((Player->GetActorLocation()-Enemy->GetActorLocation()).GetSafeNormal2D()))) return Finish();
			Step = EStep::Pull;
			Since = Now;
			break;
		}
		return false;
	}

private:
	FAutomationTestBase& Test;
	EStep Step = EStep::Setup;
	FDelegateHandle AfterTick;
	FDelegateHandle OnHit;
	TWeakObjectPtr<UGhostCombatComponent> Observed;
	double ReleasedAt = 0., LastSpeed = 0.;
	float Gravity = 0.f, FoeGravity = 0.f, LastGravity = 0.f;
	int32 Reactions = 0;
	bool bSawBlend = false;
	double Since = 0., HeldZ = 0., VictimZ = 0., LastZ = 0., FloorZ = 0.;
	float HealthBefore = 0.f;
	int32 Count = 1;
	int32 HookAfter = 4;
	bool bPassive = false, bPoise = false, bPressed = false, bReleased = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostAirResponseDataTest, "Ghost.Combat.AirChain.Reactions",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostAirResponseDataTest::RunTest(const FString&)
{
	using R = EGhostReactionType;
	for (const TCHAR* Profile : {TEXT("UnarmedEnemy"), TEXT("HordeMelee"), TEXT("HordeMage"), TEXT("Rival")})
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet.DA_%sMoveSet"), Profile, Profile);
		const auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr, *Path);
		if (!TestNotNull(Path, Set)) return false;
		TSet<const UAnimSequence*> Clips;
		for (const auto Type : {R::Launch, R::Air, R::AirLeft, R::AirRight})
		{
			const auto* M = Set->Find(Set->Reactions.Moves.FindRef(Type));
			if (!TestTrue(Path + TEXT(" has a playable full-body reaction"), M && M->Action == EGhostAction::Reaction &&
				M->bAir && M->Animation && M->Animation->GetAdditiveAnimType() == AAT_None &&
				M->Animation->bForceRootLock && !M->Animation->bEnableRootMotion &&
				M->EndFrame > M->StartFrame && M->EndFrame < M->Animation->GetNumberOfSampledKeys())) return false;
			Clips.Add(M->Animation.Get());
		}
		TestEqual(Path + TEXT(" uses distinct launch, front and side poses"), Clips.Num(), 4);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostAirChainGymTest, "Ghost.Combat.AirChain.Gym",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostAirChainGymTest::RunTest(const FString&)
{
	if (!AutomationOpenMap(TEXT("/Game/Combat/Maps/Lvl_CombatGym"))) return false;
	ADD_LATENT_AUTOMATION_COMMAND(GhostAirChainTests::FGymScenario(*this));
	return true;
}

#endif
