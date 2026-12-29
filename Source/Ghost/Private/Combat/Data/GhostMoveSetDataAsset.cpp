#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Combat/Data/GhostBladeTrajectoryProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Misc/DataValidation.h"

float FGhostMoveDefinition::FPS() const
{
	return Animation ? float(Animation->GetSamplingFrameRate().AsDecimal()) : 0.f;
}

const FGhostMoveDefinition* UGhostMoveSetDataAsset::Find(FName ID) const
{
	return Moves.FindByPredicate([ID](const auto& Move) { return Move.ID == ID; });
}

const FGhostMoveDefinition* UGhostMoveSetDataAsset::LightAt(uint8 Beat) const
{
	return Beat ? Moves.FindByPredicate([Beat](const auto& M) { return M.GroundBeat == Beat; }) : nullptr;
}

const FGhostSkillEntry* UGhostMoveSetDataAsset::FindSkill(EGhostTechnique Technique, EGhostCommand Command, bool bAir) const
{
	return Skills.FindByPredicate([=](const FGhostSkillEntry& Entry)
	{
		return Entry.Technique == Technique && Entry.Command == Command && Entry.bAir == bAir;
	});
}

bool UGhostMoveSetDataAsset::CheckMoves(TArray<FText>& Errors) const
{
	TSet<FName> Seen;
	auto Error = [&](FName ID, const TCHAR* Message)
	{
		Errors.Add(FText::FromString(FString::Printf(TEXT("%s / %s: %s"), *GetName(), *ID.ToString(), Message)));
	};
	auto CheckLink = [&](FName ID, FName Link)
	{
		if (Link.IsNone() || !Find(Link)) Error(ID, TEXT("Missing destination move"));
	};
	CheckLink(NAME_None, GroundLight);
	// Enemies, temporary sidearms and sets that predate the upgrade have neither entry.
	if (!GroundSwap.IsNone() || !AirSwap.IsNone())
	{
		for (bool bAir : {false, true})
		{
			const FName ID = bAir ? AirSwap : GroundSwap;
			const auto* M = Find(ID);
			if (ID.IsNone() || !M || M->bAir != bAir || M->GroundBeat)
			{
				Error(ID, TEXT("Missing or incompatible weapon swap entry"));
				continue;
			}
			// The axe commits to the existing drop or its heavy alternative during the raise.
			if (bAir && ID == AirLight && M->AxeSlam == EGhostAxeSlam::Light)
			{
				const auto* Heavy = Find(AirHeavy);
				if (M->Action != EGhostAction::DiveStart || !Heavy || Heavy->Action != EGhostAction::DiveStart ||
					Heavy->AxeSlam != EGhostAxeSlam::Heavy)
					Error(ID, TEXT("Expected a light and heavy axe drop"));
				continue;
			}
			if (ID == (bAir ? AirLight : GroundLight) || M->Action != (bAir ? EGhostAction::AirStrike : EGhostAction::Strike) ||
				M->Hits.Num() != 1 || !M->Branches.IsEmpty() || !M->FollowUp.IsNone() || M->bUninterruptible)
			{
				Error(ID, TEXT("Expected a standalone single-hit weapon swap"));
				continue;
			}
			const auto& Hit = M->Hits[0];
			if (Hit.Start <= M->StartFrame || M->LinkFrom <= Hit.End || M->LinkFrom >= M->EndFrame ||
				M->DodgeFrom <= Hit.End || M->DodgeFrom >= M->EndFrame)
				Error(ID, TEXT("Expected a swap windup and a recovery window after contact"));
			if (Hit.bGravityBurst || Hit.Wound != EGhostWoundAction::None || Hit.LaunchSpeed != 0.f ||
				(Hit.Shape == EGhostHitShape::Spell && Hit.Spell != (bBriar ? EGhostSpell::Seed : EGhostSpell::Bolt)) ||
				(Hit.Shape == EGhostHitShape::OrbitBlade && Hit.Orbit != EGhostOrbitPath::Send))
				Error(ID, TEXT("Weapon swap cannot launch, recall or detonate"));
		}
	}
	if (!LandingLight.IsNone())
	{
		const auto* Land = Find(LandingLight);
		if (!Land || Land->bAir || Land->Action != EGhostAction::Strike || Land->Hits.Num() != 1)
			Error(LandingLight, TEXT("Invalid natural landing light"));
	}
	if (PursuitLimit < 0.f) Error(NAME_None, TEXT("Invalid pursuit limit"));
	if (CommandTiming.Neutral >= CommandTiming.Engage || CommandTiming.Neutral < 0 || CommandTiming.Engage > 1 ||
		CommandTiming.DoubleTap <= 0 || CommandTiming.Reverse <= 0 || CommandTiming.ButtonGrace < 0)
		Error(NAME_None, TEXT("Invalid command timing or stick thresholds"));
	if (PerfectClash.HalfAngle < 0.f || PerfectClash.HalfAngle > 180.f || PerfectClash.HitStop < 0.f ||
		PerfectClash.CounterSeconds < 0.f || PerfectClash.StunSeconds < 0.f || PerfectClash.PoiseDamage < 0.f)
		Error(NAME_None, TEXT("Invalid clash parameters"));
	for (const FGhostSkillEntry& Entry : Skills)
	{
		if (Entry.Technique == EGhostTechnique::Normal || Entry.Technique == EGhostTechnique::Pause ||
			Entry.Command == EGhostCommand::None || Entry.Command == EGhostCommand::Dodge ||
			FindSkill(Entry.Technique, Entry.Command, Entry.bAir) != &Entry)
			Error(Entry.Move, TEXT("Invalid or duplicate skill input"));
		auto CheckSkill = [&](FName ID)
		{
			const auto* M = Find(ID);
			if (!M || M->bAir != Entry.bAir || (M->Action == EGhostAction::Shoot) != (Entry.Command == EGhostCommand::Shoot))
				Error(ID, TEXT("Invalid skill destination"));
		};
		CheckSkill(Entry.Move);
		if (!Entry.Alternate.IsNone()) CheckSkill(Entry.Alternate);
	}
	for (const auto& Part : Parts)
		if (!Part.Mesh || Part.Bone.IsNone()) Error(NAME_None, TEXT("Incomplete weapon attachment"));
	for (const auto* Loops : {&Walk, &Run})
		if (!Loops->IsEmpty() && (Loops->Num() != 8 || Loops->Contains(nullptr)))
			Error(NAME_None, TEXT("Expected eight locomotion clips"));
	for (const auto& It : Reactions.Moves)
	{
		const auto* Move = Find(It.Value);
		if (!Move || Move->Action != EGhostAction::Reaction) Error(It.Value, TEXT("Invalid reaction move"));
	}
	for (FName ID : {GroundFire, AirFire, GroundHeavy, Launcher, WaveCharge, AirLight, AirHeavy, GroundHit, AirHit})
		if (!ID.IsNone()) CheckLink(NAME_None, ID);
	for (const auto* List : {&GroundDodges, &AirDodges})
	{
		if (!List->IsEmpty() && List->Num() != 8) Error(NAME_None, TEXT("Expected eight dodge directions"));
		for (FName ID : *List) CheckLink(NAME_None, ID);
	}
	for (const FGhostMoveDefinition& M : Moves)
	{
		if (M.ID.IsNone() || Seen.Contains(M.ID)) Error(M.ID, TEXT("Missing or duplicate ID"));
		if (M.SwingFrame != -1 && (M.WindupRate <= 0.f || M.SwingFrame <= M.StartFrame ||
			M.Hits.IsEmpty() || M.SwingFrame >= M.Hits[0].Start || M.Warp.bEnabled))
			Error(M.ID, TEXT("Invalid split windup or incompatible warp"));
		if (M.AxeSlam != EGhostAxeSlam::None)
		{
			const bool bLand = M.Action == EGhostAction::DiveLand;
			const auto* Next = Find(M.FollowUp);
			if (M.bAir == bLand || (bLand ? M.Hits.Num() != 1 || M.Hits[0].Shape != EGhostHitShape::Impact || !M.Hits[0].bMeleeImpact :
				(M.Action != EGhostAction::DiveStart && M.Action != EGhostAction::DiveLoop) || !Next ||
				Next->Action != (M.Action == EGhostAction::DiveStart ? EGhostAction::DiveLoop : EGhostAction::DiveLand) ||
				Next->AxeSlam != M.AxeSlam || M.VerticalSpeed >= 0.f))
				Error(M.ID, TEXT("Invalid axe smash phase"));
		}
		Seen.Add(M.ID);
		if (M.GroundBeat && (M.GroundBeat > 6 || M.bAir || M.Action != EGhostAction::Strike ||
			LightAt(M.GroundBeat) != &M || (M.GroundBeat == 1 && M.ID != GroundLight)))
			Error(M.ID, TEXT("Invalid or duplicate ground light position"));
		auto Valid = [&](int32 A, int32 B) { return A >= M.StartFrame && B >= A && B <= M.EndFrame; };
		if ((M.RetreatDistance > 0.f && M.TravelDelay <= 0.f) || M.TravelDelay < 0.f || (M.Distance != 0.f && M.TravelSeconds <= 0.f))
			Error(M.ID, TEXT("Invalid movement timing"));
		if (M.Warp.bEnabled && M.Warp.Source.Get() == M.Animation && !M.Warp.IsValidFor(M))
			Error(M.ID, TEXT("Invalid warp clip, distance or window"));
		if (M.Effects.Start >= 0 && (!Valid(M.Effects.Start, M.Effects.End) || M.Effects.TrailSeconds <= 0))
			Error(M.ID, TEXT("Invalid blade trail window"));
		for (const auto& H : M.Hits)
		{
			if (!FMath::IsFinite(H.GuardCostOverride) || (H.GuardCostOverride < 0.f && H.GuardCostOverride != -1.f))
				Error(M.ID, TEXT("Guard cost must be -1 or non-negative"));
			if (H.bMeleeFinisher && (H.Threat != EGhostThreatType::Normal || !H.bCanBeClashed ||
				(H.Shape != EGhostHitShape::Fist && H.Shape != EGhostHitShape::Blade) || &H != &M.Hits.Last()))
				Error(M.ID, TEXT("Expected a guardable melee finisher on the last hit"));
			if (H.Shape == EGhostHitShape::OrbitBlade && (!OrbitProfile || !OrbitProfile->Mesh ||
				OrbitProfile->Reach <= 0.f || OrbitProfile->HalfBlade <= 0.f || OrbitProfile->HoldSeconds <= 0.f))
				Error(M.ID, TEXT("Missing or invalid orbit blade trajectory"));
			if (H.Shape == EGhostHitShape::Wave && (M.WaveRange <= 0.f || H.ProjectileSpeed <= 0.f || H.Start != H.End))
				Error(M.ID, TEXT("Invalid travelling wave"));
			if (H.Shape == EGhostHitShape::Spell && (H.ProjectileSpeed <= 0.f || H.BlastRadius < 0.f || H.Start != H.End))
				Error(M.ID, TEXT("Invalid spell parameters"));
			if (H.Presentation)
			{
				const auto& Cue = H.Presentation->Cue;
				if (Cue.Stop < 0.f || Cue.SlowSeconds < 0.f || Cue.SlowRate <= 0.f || Cue.SlowRate > 1.f ||
					Cue.Strength < 0.f || H.PresentationScale < 0.f || (H.Shape == EGhostHitShape::Shot && Cue.Stop != 0.f))
					Error(M.ID, TEXT("Invalid combat presentation timing or strength"));
			}
			if (H.Reaction.PushDistance < 0 || (H.Reaction.PushDistance > 0 && H.Reaction.PushSeconds <= 0))
				Error(M.ID, TEXT("Invalid hit displacement"));
		}
		if (!M.Animation || M.FPS() <= 0 || M.Rate <= 0 || M.StartFrame < 0 || M.StartFrame >= M.EndFrame ||
			M.EndFrame >= M.Animation->GetNumberOfSampledKeys())
			Error(M.ID, TEXT("Invalid animation, rate or frame range"));
		else if (!M.Animation->GetSkeleton() || M.Animation->GetSkeleton()->GetPathName() !=
			TEXT("/Game/Characters/Mannequins/Meshes/SK_Mannequin.SK_Mannequin"))
			Error(M.ID, TEXT("Animation must be retargeted to SK_Mannequin"));
		for (const auto& H : M.Hits)
			if (H.Shape == EGhostHitShape::Shot && (H.Start != H.End || H.Bone.IsNone() || M.Action != EGhostAction::Shoot))
				Error(M.ID, TEXT("Expected a single-frame shot on a shooting move"));
			else if (!Valid(H.Start,H.End) || H.Radius <= 0 || H.HitStop < 0 || H.Damage < 0) Error(M.ID,TEXT("Invalid hit window"));
		for (const auto& B : M.Branches)
		{
			CheckLink(M.ID, B.Next);
			if (!Valid(B.Start,B.End)) Error(M.ID,TEXT("Invalid branch window"));
		}
		for (int32 Frame : {M.CommitFrame, M.BeatFrame, M.LinkFrom, M.DodgeFrom, M.DrawFrame, M.SheatheFrame})
			if (Frame != -1 && !Valid(Frame,Frame)) Error(M.ID,TEXT("Action marker out of range"));
		if (M.Action == EGhostAction::Charge)
		{
			CheckLink(M.ID, M.TapMove);
			if (!M.PartialRelease.IsNone()) CheckLink(M.ID, M.PartialRelease);
			CheckLink(M.ID, M.FollowUp);
		}
		if (M.Action == EGhostAction::Launcher || M.Action == EGhostAction::DiveStart || M.Action == EGhostAction::DiveLoop || !M.FollowUp.IsNone())
			CheckLink(M.ID, M.FollowUp);
	}
	return Errors.IsEmpty();
}

#if WITH_EDITOR
EDataValidationResult UGhostMoveSetDataAsset::IsDataValid(FDataValidationContext& Context) const
{
	TArray<FText> Errors;
	CheckMoves(Errors);
	for (const auto& Error : Errors) Context.AddError(Error);
	return Errors.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid;
}
#endif
