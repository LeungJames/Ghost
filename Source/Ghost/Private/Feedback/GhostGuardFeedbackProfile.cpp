#include "Feedback/GhostGuardFeedbackProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/GhostBladeHeatComponent.h"
#include "Characters/GhostBossCharacter.h"
#include "GameFramework/Actor.h"

UGhostGuardFeedbackProfile::UGhostGuardFeedbackProfile()
{
	using F = EGhostGuardForce;
	// Motion (centimetres, brake, travel, recovery), then the independent camera and spark cue.
	Blocks.Add(F::Rapid,      FGhostGuardTuning{{10,.045f,.080f,.130f},.065f,.55f,-3.f, 1.f,.22f, 6});
	Blocks.Add(F::Projectile, FGhostGuardTuning{{ 7,.030f,.060f,.100f},.070f,.65f,-3.f, 1.f,.23f, 8});
	Blocks.Add(F::Fist,       FGhostGuardTuning{{18,.060f,.100f,.155f},.090f,.80f,-4.f, 1.f,.32f,10});
	Blocks.Add(F::Blade,      FGhostGuardTuning{{23,.065f,.115f,.170f},.110f,.85f,-5.f, 2.f,.39f,14});
	Blocks.Add(F::Heavy,      FGhostGuardTuning{{38,.090f,.145f,.220f},.160f,2.2f,-10.f,5.f,.68f,20});
	Blocks.Add(F::Rush,       FGhostGuardTuning{{48,.100f,.165f,.250f},.160f,2.2f,-10.f,5.f,.68f,20});
	Blocks.Add(F::Massive,    FGhostGuardTuning{{55,.115f,.190f,.280f},.200f,2.5f,-14.f,8.f,.83f,26});
	MoveOverrides.Add(TEXT("Rival.Rush"),F::Rush);
	MoveOverrides.Add(TEXT("Rival.Mirror"),F::Rush);
	Parry = {{},.30f,-9.f,24.f,0.f,.90f,36};
	ParryMotion.Add(F::Rapid,      FGhostGuardMotion{ 5,.030f,.050f,.090f});
	ParryMotion.Add(F::Projectile, FGhostGuardMotion{ 5,.030f,.050f,.090f});
	ParryMotion.Add(F::Fist,       FGhostGuardMotion{ 8,.035f,.055f,.090f});
	ParryMotion.Add(F::Blade,      FGhostGuardMotion{12,.045f,.070f,.120f});
	ParryMotion.Add(F::Heavy,      FGhostGuardMotion{22,.055f,.090f,.160f});
	ParryMotion.Add(F::Rush,       FGhostGuardMotion{30,.065f,.095f,.190f});
	ParryMotion.Add(F::Massive,    FGhostGuardMotion{36,.080f,.130f,.220f});
	Break = {{},.29f,3.6f,-15.f,10.f,1.1f,28};
}

void UGhostGuardFeedbackProfile::Configure(FGhostGuardResult& Result, const FGhostHitWindow& Hit,
	const UGhostMoveSetDataAsset* Set) const
{
	using F = EGhostGuardForce;
	using W = EGhostWeaponFeel;
	using S = EGhostGuardStyle;
	const auto& C = Result.Contact;
	const auto Cue = Hit.Presentation ? Hit.Presentation->Cue : FGhostPresentationCue();
	if (const auto* Force = MoveOverrides.Find(C.MoveID)) Result.Force = *Force;
	else if (Hit.GuardCostOverride >= 0.f) Result.Force = Hit.bMeleeFinisher ? F::Heavy : F::Rapid;
	else if (Hit.Shape == EGhostHitShape::Shot || Hit.Shape == EGhostHitShape::Spell) Result.Force = F::Projectile;
	else if (Cue.bRapid && !Cue.bHeavy) Result.Force = F::Rapid;
	else if (Cue.Weapon == W::Boss || Cue.Weapon == W::Axe ||
		(C.Attacker && C.Attacker->IsA<AGhostBossCharacter>())) Result.Force = F::Massive;
	else if (Cue.bHeavy || Cue.bCharged || Cue.bCounter || Cue.bLaunch || Cue.bSlam ||
		Hit.Reaction.Type == EGhostReactionType::Heavy || Hit.Shape == EGhostHitShape::Wave) Result.Force = F::Heavy;
	else if (Hit.Shape == EGhostHitShape::Fist || Cue.Weapon == W::Fist) Result.Force = F::Fist;
	else Result.Force = F::Blade;

	if (Set && Set->bBriar) Result.Style = S::Briar;
	else if (Set && Set->GroundLight == TEXT("Orbit.Light1")) Result.Style = S::Orbit;
	else if (Set && Set->GroundLight == TEXT("Mage.Light1")) Result.Style = S::Staff;
	else if (Set && Set->GroundLight == TEXT("Axe.Light1")) Result.Style = S::Axe;
	else if (Set && Set->GroundLight == TEXT("Fist.JabL")) Result.Style = S::Fist;
	else if (const auto* Heat = C.Victim->FindComponentByClass<UGhostBladeHeatComponent>(); Heat && Heat->Cells() > 0)
		Result.Style = S::Ember;

	if (Result.Outcome == EGhostGuardOutcome::Parry)
	{
		Result.Tuning = Parry;
		const auto* Motion = ParryMotion.Find(Result.Force);
		Result.Tuning.Motion = Motion ? *Motion : GetDefault<UGhostGuardFeedbackProfile>()->ParryMotion.FindChecked(Result.Force);
	}
	else if (Result.Outcome == EGhostGuardOutcome::Break) Result.Tuning = Break;
	else if (const auto* Tuning = Blocks.Find(Result.Force)) Result.Tuning = *Tuning;
	else Result.Tuning = GetDefault<UGhostGuardFeedbackProfile>()->Blocks.FindChecked(Result.Force);
}
