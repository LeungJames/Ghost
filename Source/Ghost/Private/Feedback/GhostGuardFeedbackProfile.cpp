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
	Blocks.Add(F::Rapid,      FGhostGuardTuning{{16,.075f,.105f,.175f},.065f,.55f,-3.f, 1.f,.22f, 6});
	Blocks.Add(F::Projectile, FGhostGuardTuning{{ 9,.040f,.075f,.120f},.070f,.65f,-3.f, 1.f,.23f, 8});
	Blocks.Add(F::Fist,       FGhostGuardTuning{{24,.085f,.120f,.200f},.090f,.80f,-4.f, 1.f,.32f,10});
	Blocks.Add(F::Blade,      FGhostGuardTuning{{30,.095f,.145f,.210f},.110f,.85f,-5.f, 2.f,.39f,14});
	Blocks.Add(F::Heavy,      FGhostGuardTuning{{48,.120f,.175f,.265f},.160f,2.2f,-10.f,5.f,.68f,20});
	Blocks.Add(F::Rush,       FGhostGuardTuning{{60,.145f,.200f,.300f},.160f,2.2f,-10.f,5.f,.68f,20});
	Blocks.Add(F::Massive,    FGhostGuardTuning{{68,.155f,.225f,.330f},.200f,2.5f,-14.f,8.f,.83f,26});
	MoveOverrides.Add(TEXT("Rival.Rush"),F::Rush);
	MoveOverrides.Add(TEXT("Rival.Mirror"),F::Rush);
	Parry = {{},.30f,-9.f,24.f,0.f,.90f,36};
	ParryMotion.Add(F::Rapid,      FGhostGuardMotion{ 9,.045f,.065f,.120f});
	ParryMotion.Add(F::Projectile, FGhostGuardMotion{ 7,.040f,.060f,.105f});
	ParryMotion.Add(F::Fist,       FGhostGuardMotion{11,.055f,.075f,.130f});
	ParryMotion.Add(F::Blade,      FGhostGuardMotion{17,.065f,.095f,.160f});
	ParryMotion.Add(F::Heavy,      FGhostGuardMotion{28,.075f,.115f,.195f});
	ParryMotion.Add(F::Rush,       FGhostGuardMotion{38,.095f,.130f,.235f});
	ParryMotion.Add(F::Massive,    FGhostGuardMotion{44,.110f,.155f,.260f});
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
	Result.Cut = Hit.Cut;
	Result.bIntermediate = Hit.IsFlurryCut() && !Result.bShatter && Result.Outcome != EGhostGuardOutcome::Break;
	if (Hit.IsDecisive() || Hit.Cut == EGhostCutRole::HeavyWave || Result.bShatter) Result.Force = F::Heavy;
	else if (Hit.IsSwordWave()) Result.Force = F::Projectile;
	else if (const auto* Force = MoveOverrides.Find(C.MoveID)) Result.Force = *Force;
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
	if (Result.bIntermediate)
	{
		const bool bParry = Result.Outcome == EGhostGuardOutcome::Parry;
		Result.Tuning = {{bParry ? 3.f : 5.f,.036f,.071f,.105f},.085f,bParry ? -1.25f : .45f,
			bParry ? 4.f : -2.f, .5f,.23f,bParry ? 14 : 7,.78f,.32f};
	}
	else if (Hit.IsDecisive() && Result.Outcome == EGhostGuardOutcome::Parry)
	{
		Result.Tuning.Seconds = .4f;
		Result.Tuning.Sparks = 52;
		Result.Tuning.FOV = -11.f;
		Result.Tuning.Shake = 1.08f;
	}
}
