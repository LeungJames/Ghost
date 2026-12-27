#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"
#include "HAL/IConsoleManager.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostIgnition
{
static bool Upgrade()
{
	auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr,TEXT("/Game/Combat/Data/DA_KatanaMoveSet.DA_KatanaMoveSet"));
	if (!Set) return false;
	bool bDirty = false;
	const auto* Heavy = Set->Find(Set->GroundHeavy);
	if (!Heavy || Heavy->Hits.IsEmpty()) return false;
	const auto Template = *Heavy;
	const FName Charge(TEXT("Katana.Charge")), Wave(TEXT("Katana.Wave")), Full(TEXT("Katana.FullWave"));
	if (Set->WaveCharge.IsNone()) { Set->WaveCharge = Charge; bDirty = true; }
	if (!Set->Find(Charge))
	{
		auto& M = Set->Moves.AddDefaulted_GetRef();
		M.ID = Charge;
		M.Action = EGhostAction::Charge;
		M.Animation = Template.Animation;
		M.StartFrame = M.DrawFrame = M.DodgeFrom = 0;
		M.EndFrame = 49;
		M.Rate = 49.f/(.85f*M.FPS());
		M.TapMove = Set->GroundHeavy;
		M.PartialRelease = Wave;
		M.FollowUp = Full;
		bDirty = true;
	}
	for (bool bFull : {false,true})
	{
		const FName ID = bFull ? Full : Wave;
		if (Set->Find(ID)) continue;
		auto& M = Set->Moves.Add_GetRef(Template);
		M.ID = ID;
		M.Distance = 0.f;
		M.Warp.bEnabled = false;
		M.StartFrame = M.DrawFrame = 55;
		M.Rate = 1.23f;
		M.WaveRange = bFull ? 1800.f : 1200.f;
		M.Hits.SetNum(1);
		auto& Hit = M.Hits[0];
		Hit.End = Hit.Start;
		Hit.Shape = EGhostHitShape::Wave;
		Hit.Damage = bFull ? 65.f : 40.f;
		Hit.PoiseDamage = bFull ? 21.f : 12.f;
		Hit.Radius = bFull ? 111.f : 77.f;
		Hit.ProjectileSpeed = bFull ? 2500.f : 2140.f;
		Hit.bCanClash = Hit.bCanBeClashed = false;
		M.Branches.Reset();
		M.LinkFrom = 82;
		M.DodgeFrom = 77;
		bDirty = true;
	}
	for (auto& M : Set->Moves)
	{
		if (M.CommitFrame>=0 || M.bUninterruptible || M.Action==EGhostAction::Reaction) continue;
		const bool bDive = M.Action==EGhostAction::DiveStart;
		if (M.Hits.IsEmpty() && !bDive) continue;
		M.CommitFrame = bDive ? M.StartFrame : FMath::Max(M.StartFrame,M.Hits[0].Start-2);
		const FString ID = M.ID.ToString();
		M.bSpendAll = bDive || M.WaveRange>0 || M.Action==EGhostAction::Launcher ||
			M.Action==EGhostAction::DiveLand || ID.Contains(TEXT("Counter")) || ID.EndsWith(TEXT(".Heavy")) ||
			ID.EndsWith(TEXT(".Finisher")) || ID.EndsWith(TEXT(".Cleave")) || ID.EndsWith(TEXT(".Draw"));
		if (!bDive)
		{
			const int32 LastHit = M.Hits.Last().End;
			int32 Center = LastHit+FMath::RoundToInt(.106f*M.Rate*M.FPS());
			for (const auto& B : M.Branches)
				if (B.Technique==EGhostTechnique::Normal && B.Start>LastHit) Center=FMath::Min(Center,B.Start-1);
			M.BeatFrame = FMath::Clamp(Center,LastHit,M.EndFrame-1);
		}
		bDirty = true;
	}
	TArray<FText> Errors;
	if (!Set->CheckMoves(Errors))
	{
		for (const auto& Error : Errors) UE_LOG(LogTemp,Error,TEXT("%s"),*Error.ToString());
		return false;
	}
	return !bDirty || GhostCombatAssets::Save(Set);
}
static FAutoConsoleCommand Register(TEXT("Ghost.BuildIgnition"),TEXT("Install sword waves and cadence timing"),
	FConsoleCommandDelegate::CreateLambda([] {
		const bool OK = Upgrade();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildIgnition %s"),OK ? TEXT("PASS") : TEXT("FAIL"));
	}));
}
