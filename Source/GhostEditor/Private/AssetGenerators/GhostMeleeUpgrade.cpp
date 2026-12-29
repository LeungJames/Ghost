#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"
#include "HAL/IConsoleManager.h"

namespace GhostCombatAssets
{
	UAnimSequence* Locked(const FString& Source);
	bool Save(UObject* Asset);
}
namespace GhostWarpAssets { UAnimSequence* CreateClip(const FGhostMoveDefinition& Move, int32 EndFrame); }
namespace GhostGauntletAssets { bool UpgradeAirStrikes(UGhostMoveSetDataAsset& Set, bool& bDirty); }
bool ApplyGhostComboMoves(UGhostMoveSetDataAsset& Set, bool& bDirty);

namespace GhostMeleeUpgrade
{
static const TCHAR* Slash = TEXT("/Game/Katana/Animations/02_Attack/01_Combo_Attack_01/AS_Combo_Attack_01_Seq");
static UGhostMoveSetDataAsset* LoadSet(const TCHAR* Weapon)
{
	const FString Name = FString::Printf(TEXT("DA_%sMoveSet"), Weapon);
	return LoadObject<UGhostMoveSetDataAsset>(nullptr, *(TEXT("/Game/Combat/Data/") + Name + TEXT(".") + Name));
}

// The original wind-up uses the first 49 frames of Power_Attack. Only replace the three
// releases. In the locked clip the blade crosses the front of the capsule at frames 13-16.
static bool Releases(UGhostMoveSetDataAsset& Set, bool& bDirty)
{
	const auto* Charge = Set.Find(Set.WaveCharge);
	if (!Charge || Charge->PartialRelease.IsNone()) return false;
	for (FName ID : {Charge->TapMove, Charge->PartialRelease, Charge->FollowUp})
	{
		auto* M = Set.Moves.FindByPredicate([ID](const auto& Move) { return Move.ID == ID; });
		if (!M || !M->Animation || M->Hits.Num() != 1) return false;
		if (M->Animation->GetFName() != TEXT("AS_Power_Attack_Seq_Locked")) continue;
		const bool bWave = M->WaveRange > 0;
		M->Animation = GhostCombatAssets::Locked(Slash);
		if (!M->Animation) return false;
		M->StartFrame = M->DrawFrame = 4;
		M->EndFrame = 36;
		M->Rate = .95f;
		M->BlendIn = .065f;
		M->BlendOut = .08f;
		M->CommitFrame = 10;
		M->BeatFrame = 22;
		M->DodgeFrom = 20;
		M->LinkFrom = 23;
		M->Effects.SoundFrame = 6;
		M->Effects.Start = 10;
		M->Effects.End = 20;
		M->Effects.ArcTilt = 25;
		auto& Hit = M->Hits[0];
		Hit.Start = bWave ? 14 : 12;
		Hit.End = bWave ? 14 : 18;
		M->Warp = {};
		if (!bWave)
		{
			auto& W = M->Warp;
			W.bEnabled = true;
			W.EndFrame = 14;
			W.MaxDistance = 220.f;
			W.MissDistance = M->Distance;
			W.Source = M->Animation.Get();
			W.Animation = GhostWarpAssets::CreateClip(*M, W.EndFrame);
			if (!W.IsValidFor(*M)) return false;
		}
		UE_LOG(LogTemp, Display, TEXT("PlayerCombos %s release %s [%d,%d]"), *ID.ToString(), *M->Animation->GetName(), Hit.Start, Hit.End);
		bDirty = true;
	}
	return true;
}

static bool Validate(UGhostMoveSetDataAsset& Set)
{
	TArray<FText> Errors;
	const bool bOK = Set.CheckMoves(Errors);
	for (const FText& Error : Errors) UE_LOG(LogTemp,Error,TEXT("PlayerCombos %s"),*Error.ToString());
	return bOK;
}

static bool UpgradeRelease()
{
	auto* Set = LoadSet(TEXT("Katana"));
	bool bDirty = false;
	return Set && Releases(*Set,bDirty) && Validate(*Set) && (!bDirty || GhostCombatAssets::Save(Set));
}
static FAutoConsoleCommand ReleaseCommand(TEXT("Ghost.BuildKatanaRelease"), TEXT("Update slash and wave releases after Ghost.BuildIgnition"),
	FConsoleCommandDelegate::CreateLambda([] {
		const bool bOK = UpgradeRelease();
		UE_LOG(LogTemp, Display, TEXT("PlayerCombos releases %s"), bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));

// Run after base moves, skills and ignition, for both a new install and an existing project.
// Validate the whole graph before saving any changed move sets.
static bool Upgrade()
{
	TArray<UGhostMoveSetDataAsset*> Changed;
	for (const TCHAR* Weapon : {TEXT("Katana"), TEXT("Gauntlet"), TEXT("Axe")})
	{
		auto* Set = LoadSet(Weapon);
		if (!Set) return false;
		bool bDirty = false;
		const int32 Before = Set->Moves.Num();
		if (!GhostGauntletAssets::UpgradeAirStrikes(*Set, bDirty)) return false;
		if ((!Set->WaveCharge.IsNone() && !Releases(*Set,bDirty)) || !ApplyGhostComboMoves(*Set,bDirty) ||
			!Validate(*Set) || !Set->LightAt(6) || Set->LandingLight.IsNone())
		{
			UE_LOG(LogTemp,Error,TEXT("PlayerCombos failed building %s"), Weapon);
			return false;
		}
		UE_LOG(LogTemp, Display, TEXT("PlayerCombos %s added=%d dirty=%d"), Weapon, Set->Moves.Num()-Before, bDirty);
		if (bDirty) Changed.Add(Set);
	}
	for (auto* Set : Changed)
		if (!GhostCombatAssets::Save(Set)) return false;
	return true;
}

static FAutoConsoleCommand ComboCommand(TEXT("Ghost.BuildPlayerCombos"), TEXT("Upgrade player move sets after skills, axe, reactions and ignition"),
	FConsoleCommandDelegate::CreateLambda([] {
		const bool bOK = Upgrade();
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildPlayerCombos %s"), bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));
}
