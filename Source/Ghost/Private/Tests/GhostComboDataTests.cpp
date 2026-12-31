#if WITH_DEV_AUTOMATION_TESTS

#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"
#include "Misc/AutomationTest.h"

namespace GhostComboDataTests
{
using C = EGhostCommand;
using T = EGhostTechnique;
using E = EGhostAction;

// Independent of the editor generator. The test loads the actual saved assets,
// including legacy links that an incremental upgrade preserves.
struct FWeapon
{
	const TCHAR* Name;
	FName Light[6], Pause[6], Heavy[6];
	FName Landing, Rush, RushHeavy;
	FName Air[3], AirPause, AirRush, Dive;
};

static const FWeapon Weapons[] = {
	{ TEXT("Katana"),
		{TEXT("Katana.Ground.Light01"), TEXT("Katana.Ground.Light02"), TEXT("Katana.Ground.Light03"),
		 TEXT("Katana.Ground.Light04"), TEXT("Katana.Ground.Light05"), TEXT("Katana.Ground.Light06")},
		{TEXT("Katana.Ground.Return"), TEXT("Katana.Ground.Flurry"), TEXT("Katana.Ground.ShortCut"),
		 TEXT("Katana.Ground.Sweep"), TEXT("Katana.Ground.Pursuit"), TEXT("Katana.Ground.CloseCut")},
		{TEXT("Katana.Ground.Finisher"), TEXT("Katana.Ground.Launcher"), TEXT("Katana.Ground.Cleave"),
		 TEXT("Katana.Ground.StrongCut"), TEXT("Katana.Ground.Launcher"), TEXT("Katana.Ground.Cleave")},
		TEXT("Katana.Landing"), TEXT("Katana.Ground.Rush"), TEXT("Katana.Ground.Finisher"),
		{TEXT("Katana.Air.Light01"), TEXT("Katana.Air.Light02"), TEXT("Katana.Air.Light03")},
		TEXT("Katana.Air.Twin"), TEXT("Katana.Air.Thrust"), TEXT("Katana.Air.DiveStart") },
	{ TEXT("Gauntlet"),
		{TEXT("Fist.JabL"), TEXT("Fist.JabR"), TEXT("Fist.Hook"), TEXT("Fist.Spin"), TEXT("Fist.Light5"), TEXT("Fist.Light6")},
		{TEXT("Fist.Elbow"), TEXT("Fist.Barrage"), TEXT("Fist.LowSweep"), TEXT("Fist.Double"), TEXT("Fist.SideKick"), TEXT("Fist.Body")},
		{TEXT("Fist.Finish"), TEXT("Fist.Launcher"), TEXT("Fist.Knee"), TEXT("Fist.Power"), TEXT("Fist.Launcher"), TEXT("Fist.Heavy")},
		TEXT("Fist.Landing"), TEXT("Fist.Rush"), TEXT("Fist.Finish"),
		{TEXT("Fist.Air1"), TEXT("Fist.Air2"), TEXT("Fist.Air3")},
		TEXT("Fist.Air.Spin"), TEXT("Fist.Air.Knee"), TEXT("Fist.Dive") },
	{ TEXT("Axe"),
		{TEXT("Axe.Light1"), TEXT("Axe.Light2"), TEXT("Axe.Light3"), TEXT("Axe.Light4"), TEXT("Axe.Light5"), TEXT("Axe.Light6")},
		{TEXT("Axe.Spin"), TEXT("Axe.Whirl"), TEXT("Axe.Reverse"), TEXT("Axe.Wheel"), TEXT("Axe.Haft"), TEXT("Axe.Press")},
		{TEXT("Axe.Tear"), TEXT("Axe.Launcher"), TEXT("Axe.Double"), TEXT("Axe.Crush"), TEXT("Axe.Launcher"), TEXT("Axe.Heavy")},
		TEXT("Axe.Landing"), TEXT("Axe.Rush"), TEXT("Axe.Heavy"),
		{TEXT("Axe.Drop"), NAME_None, NAME_None},
		NAME_None, NAME_None, TEXT("Axe.Dive") }
};

struct FCheck
{
	FAutomationTestBase& Test;
	const UGhostMoveSetDataAsset& Set;
	const FWeapon& W;

	const FGhostBranch* Link(FName From, C Command, FName Next, T Technique = T::Normal, bool bRequireHit = false) const
	{
		const FString Path = From.ToString() + TEXT(" -> ") + Next.ToString();
		const auto* M = Set.Find(From);
		const auto* Target = Set.Find(Next);
		if (!Test.TestTrue(Path + TEXT(" source and destination exist"), M && Target)) return nullptr;
		const FGhostBranch* Match = nullptr;
		for (const auto& B : M->Branches)
		{
			if (B.Command != Command || B.Technique != Technique) continue;
			Test.TestTrue(Path + TEXT(" unambiguous input"), !Match);
			Match = &B;
		}
		if (!Test.TestNotNull(Path + TEXT(" binding"), Match)) return nullptr;
		Test.TestEqual(Path + TEXT(" destination"), Match->Next, Next);
		Test.TestEqual(Path + TEXT(" hit confirmation"), Match->bRequireHit, bRequireHit);
		Test.TestTrue(Path + TEXT(" playable window"), M->LinkFrom >= M->StartFrame && Match->Start >= M->LinkFrom &&
			Match->Start <= Match->End && Match->End <= M->EndFrame && !M->Hits.IsEmpty() && Match->Start >= M->Hits.Last().End);
		Test.TestTrue(Path + TEXT(" compatible destination"), M->bAir == Target->bAir &&
			(Target->Action == E::DiveStart || Target->Action == E::Charge ||
				(!Target->Hits.IsEmpty() && Target->Hits[0].Damage > 0.f &&
				 (Target->Action == E::Strike || Target->Action == E::AirStrike || Target->Action == E::Launcher))));
		return Match;
	}

	void Ground() const
	{
		Test.TestEqual(Set.GetName() + TEXT(" fixed opener"), Set.GroundLight, W.Light[0]);
		Test.TestEqual(Set.GetName() + TEXT(" launcher"), Set.Launcher, W.Heavy[1]);
		for (int32 I=0; I<6; ++I)
		{
			const FName ID = W.Light[I];
			const auto* M = Set.LightAt(uint8(I+1));
			Test.TestTrue(ID.ToString() + TEXT(" shared ground beat"), M && M->ID == ID);
			const auto* Normal = Link(ID, C::Light, W.Light[(I+1)%6]);
			const auto* Pause = Link(ID, C::Light, W.Pause[I], T::Pause);
			Link(ID, C::Heavy, W.Heavy[I]);
			if (Normal && Pause)
				Test.TestTrue(ID.ToString() + TEXT(" distinct tap and delayed windows"), Normal->Start < Pause->Start &&
					Pause->Start < Pause->End && Pause->End <= Normal->End && Pause->Priority > Normal->Priority);
			if (!M) continue;
			if (W.Rush == TEXT("Axe.Rush") && !M->Hits.IsEmpty())
			{
				const float Anticipation = M->SecondsTo(M->Hits[0].Start);
				Test.TestTrue(ID.ToString() + TEXT(" slowly raises the axe before a quick cut"),
					M->SwingFrame > M->StartFrame && M->SwingFrame < M->Hits[0].Start &&
					M->Rate > M->WindupRate && M->Rate >= 1.5f && Anticipation >= .279f &&
					Anticipation <= (I<3 ? .321f : .4f));
			}
			Test.TestTrue(ID.ToString() + TEXT(" grounded locked clip"), !M->bAir && M->Animation &&
				M->Animation->bForceRootLock && !M->Animation->bEnableRootMotion);
			for (const auto& H : M->Hits)
				Test.TestTrue(ID.ToString() + TEXT(" keeps the enemy close"), H.Knockback == 0.f && H.LaunchSpeed == 0.f &&
					H.Reaction.PushDistance <= 20.f && H.Reaction.Type != EGhostReactionType::Heavy);
		}

		Link(W.Pause[0], C::Light, W.Light[2]);
		Link(W.Pause[0], C::Heavy, W.Rush == TEXT("Axe.Rush") ? Set.GroundHeavy : Set.Launcher);
		if (W.Rush == TEXT("Katana.Ground.Rush"))
		{
			Link(W.Heavy[0], C::Light, W.Pause[4]);
			Link(W.Pause[1], C::Light, W.Pause[3]);
			Link(W.Pause[1], C::Heavy, W.Heavy[2]);
		}
		else if (W.Rush == TEXT("Fist.Rush"))
			Link(W.Pause[1], C::Light, W.Pause[4]);
		else
		{
			Link(W.Pause[1], C::Light, W.Light[3]);
			Link(W.Pause[1], C::Heavy, TEXT("Axe.Charge"));
		}
		for (int32 I=2; I<6; ++I)
		{
			Link(W.Pause[I], C::Light, W.Light[I < 4 ? I+2 : 0]);
			Link(W.Pause[I], C::Heavy, W.Heavy[FMath::Min(I+1,5)]);
		}
		Link(W.Rush, C::Light, W.Light[1], T::Normal, true);
		Link(W.Rush, C::Heavy, W.RushHeavy, T::Normal, true);
	}

	void AirAndLanding() const
	{
		Test.TestEqual(Set.GetName() + TEXT(" air opener"), Set.AirLight, W.Air[0]);
		Test.TestEqual(Set.GetName() + TEXT(" manual dive"), Set.AirHeavy, W.Dive);
		if (W.Air[1].IsNone()) AxeSlams();
		else AirLinks();
		Test.TestEqual(Set.GetName() + TEXT(" natural landing"), Set.LandingLight, W.Landing);
		const auto* Land = Set.Find(W.Landing);
		Test.TestTrue(W.Landing.ToString() + TEXT(" single close strike"), Land && Land->Hits.Num() == 1 &&
			Land->Hits[0].Shape != EGhostHitShape::Impact && Land->Hits[0].Reaction.PushDistance <= 20.f &&
			Land->Hits[0].Knockback == 0.f && Land->Hits[0].LaunchSpeed == 0.f);
		Link(W.Landing, C::Light, W.Light[0]);
	}

	void AirLinks() const
	{
		for (int32 I=0; I<3; ++I)
		{
			Link(W.Air[I], C::Light, W.Air[(I+1)%3]);
			Link(W.Air[I], C::Heavy, W.Dive);
		}
		Link(W.Air[0], C::Light, W.AirPause, T::Pause);
		Link(W.AirPause, C::Light, W.Air[2]);
		Link(W.AirPause, C::Heavy, W.Dive);
		Link(W.AirRush, C::Light, W.Air[1], T::Normal, true);
		Link(W.AirRush, C::Heavy, W.Dive);
	}

	void AxeSlams() const
	{
		for (const TCHAR* ID : { TEXT("Axe.Tear"), TEXT("Axe.Double"), TEXT("Axe.Launcher"), TEXT("Axe.Spin"),
			TEXT("Axe.Whirl"), TEXT("Axe.Reverse"), TEXT("Axe.Wheel"), TEXT("Axe.Haft"), TEXT("Axe.Press"),
			TEXT("Axe.Crush"), TEXT("Axe.Heavy") })
		{
			const auto* M = Set.Find(ID);
			Test.TestTrue(FString(ID) + TEXT(" prepares before accelerating through contact"), M && !M->Hits.IsEmpty() &&
				M->SwingFrame > M->StartFrame && M->SwingFrame < M->Hits[0].Start && M->WindupRate < M->Rate &&
				M->SecondsTo(M->Hits[0].Start) >= .22f);
		}
		for (const TCHAR* ID : { TEXT("Axe.Charge"), TEXT("Axe.Breaker"), TEXT("Axe.Rush"), TEXT("Axe.Roll"), TEXT("Axe.Counter") })
		{
			const auto* M = Set.Find(ID);
			Test.TestTrue(FString(ID) + TEXT(" keeps its original play clock"),M && M->SwingFrame < 0);
		}
		for (const TCHAR* ID : { TEXT("Axe.Air1"), TEXT("Axe.Air2"), TEXT("Axe.Air3"), TEXT("Axe.AirWhirl"), TEXT("Axe.Leap") })
			Test.TestTrue(FString(ID) + TEXT(" retired"), !Set.Find(ID));
		Test.TestTrue(TEXT("Forward-forward light falls back to drop"), !Set.FindSkill(T::ForwardForward,C::Light,true));
		const auto* Rise = Set.Find(TEXT("Axe.Rise"));
		for (const auto Command : { C::Light, C::Heavy })
			Test.TestTrue(TEXT("Both launcher exits plunge"), Rise && Rise->Branches.ContainsByPredicate([&](const auto& B)
			{
				return B.Command == Command && B.Next == (Command == C::Light ? Set.AirLight : Set.AirHeavy);
			}));
		for (const FName ID : { Set.AirLight, Set.AirHeavy, FName(TEXT("Axe.Meteor")), FName(TEXT("Axe.CounterDive")) })
		{
			const auto* Start = Set.Find(ID);
			const auto* Loop = Start ? Set.Find(Start->FollowUp) : nullptr;
			const auto* Land = Loop ? Set.Find(Loop->FollowUp) : nullptr;
			if (!Test.TestTrue(ID.ToString() + TEXT(" start -> fall -> impact"), Start && Start->Action == E::DiveStart &&
				Loop && Loop->Action == E::DiveLoop && Land && Land->Action == E::DiveLand && Land->Hits.Num() == 1 &&
				Start->AxeSlam != EGhostAxeSlam::None && Start->AxeSlam == Loop->AxeSlam && Loop->AxeSlam == Land->AxeSlam)) continue;
			Test.TestTrue(TEXT("One close landing hit"), Land->Hits[0].bMeleeImpact && Land->Hits[0].Knockback == 0.f &&
				Land->Hits[0].Reaction.PushDistance == 0.f && Loop->Hits.IsEmpty());
			if (ID == Set.AirLight || ID == Set.AirHeavy)
				Test.TestTrue(TEXT("Only the landing detonates wounds"), Land->Hits[0].Wound == EGhostWoundAction::Detonate &&
					(ID == Set.AirLight ? Start->Hits.Num() == 1 && Start->Hits[0].Shape == EGhostHitShape::Blade &&
						Start->Hits[0].Wound == EGhostWoundAction::None : Start->Hits.IsEmpty()));
			Link(Land->ID,C::Light,Set.GroundLight);
		}
	}

	void Katana() const
	{
		const auto* Charge = Set.Find(Set.WaveCharge);
		if (!Test.TestNotNull(TEXT("Katana charge"), Charge)) return;
		Test.TestTrue(TEXT("Charge keeps original wind-up and no attack window"), Charge->ID == TEXT("Katana.Charge") &&
			Charge->Action == E::Charge && Charge->Animation && Charge->Animation->GetFName() == TEXT("AS_Power_Attack_Seq_Locked") &&
			Charge->StartFrame == 0 && Charge->EndFrame == 49 && Charge->Hits.IsEmpty());
		Test.TestTrue(TEXT("Tap, partial and full release IDs"), Charge->TapMove == TEXT("Katana.Ground.Heavy") &&
			Set.GroundHeavy == Charge->TapMove && Charge->PartialRelease == TEXT("Katana.Wave") && Charge->FollowUp == TEXT("Katana.FullWave"));
		for (FName ID : {Charge->TapMove, Charge->PartialRelease, Charge->FollowUp})
		{
			const auto* M = Set.Find(ID);
			if (!Test.TestTrue(ID.ToString() + TEXT(" one release hit"), M && M->Hits.Num() == 1)) continue;
			Test.TestTrue(ID.ToString() + TEXT(" short slash clip"), M->Animation && M->Animation->bForceRootLock &&
				M->Animation->GetFName() == TEXT("AS_Combo_Attack_01_Seq_Locked") && M->StartFrame == 4 && M->EndFrame == 36);
			const auto& H = M->Hits[0];
			if (ID == Charge->TapMove)
			{
				Test.TestTrue(TEXT("Tap blade frames 12-18"), H.Shape == EGhostHitShape::Blade && H.Start == 12 && H.End == 18 && M->WaveRange == 0.f);
				Test.TestTrue(TEXT("Tap warps the new slash by frame 14"), M->Warp.bEnabled && M->Warp.EndFrame == 14 &&
					M->Warp.IsValidFor(*M) && M->Warp.Animation->GetFName() == TEXT("AS_Combo_Attack_01_Seq_Warp"));
			}
			else
			{
				Test.TestTrue(ID.ToString() + TEXT(" single wave at frame 14"), H.Shape == EGhostHitShape::Wave && H.Start == 14 && H.End == 14 &&
					M->WaveRange == (ID == Charge->FollowUp ? 1800.f : 1200.f));
				Test.TestTrue(ID.ToString() + TEXT(" no stale warp"), !M->Warp.bEnabled && !M->Warp.Animation && M->Warp.Source.IsNull());
			}
		}
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGhostComboDataTest, "Ghost.Combat.Combo.Data",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

bool FGhostComboDataTest::RunTest(const FString&)
{
	for (const auto& W : GhostComboDataTests::Weapons)
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet.DA_%sMoveSet"), W.Name, W.Name);
		const auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr, *Path);
		if (!TestNotNull(Path, Set)) continue;
		TArray<FText> Errors;
		if (!Set->CheckMoves(Errors))
			for (const auto& Error : Errors) AddError(Error.ToString());
		const GhostComboDataTests::FCheck Check{*this, *Set, W};
		Check.Ground();
		Check.AirAndLanding();
		if (W.Rush == TEXT("Katana.Ground.Rush")) Check.Katana();
	}
	return !HasAnyErrors();
}

#endif
