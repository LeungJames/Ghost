#include "GhostSkillBuilder.h"
#include "HAL/IConsoleManager.h"

namespace GhostSwapAssets
{
using namespace GhostSkillAssets;

struct FSlice
{
	FName Source;
	int32 LeadKeys;
	float LeadSeconds;
	float Advance;
};

struct FWeapon
{
	const TCHAR* Asset;
	const TCHAR* Prefix;
	EGhostHitShape Shape;
	FSlice Ground;
	FSlice Air;
};

// Reuse the original swept contact frames and socket calibration. The short
// lead is timed in seconds because the packs use different sampling rates.
using Shape = EGhostHitShape;
static const FWeapon Weapons[] = {
	{TEXT("Katana"), TEXT("Katana"), Shape::Blade,
		{TEXT("Katana.Ground.ShortCut"), 8, .100f, 43.f}, {TEXT("Katana.Air.Light01"), 6, .090f, 32.f}},
	{TEXT("Gauntlet"), TEXT("Fist"), Shape::Fist,
		{TEXT("Fist.Body"), 5, .085f, 46.f}, {TEXT("Fist.Air1"), 4, .085f, 36.f}},
	{TEXT("Axe"), TEXT("Axe"), Shape::Blade,
		{TEXT("Axe.Haft"), 9, .115f, 40.f}, {TEXT("Axe.Drop"), 0, 0.f, 0.f}},
	{TEXT("Mage"), TEXT("Mage"), Shape::Spell,
		{TEXT("Mage.Light1"), 5, .090f, 0.f}, {TEXT("Mage.Air1"), 5, .090f, 0.f}},
	{TEXT("Orbit"), TEXT("Orbit"), Shape::OrbitBlade,
		{TEXT("Orbit.Light1"), 6, .090f, 0.f}, {TEXT("Orbit.Air1"), 6, .090f, 0.f}},
	{TEXT("Briar"), TEXT("Briar"), Shape::Spell,
		{TEXT("Briar.Light2"), 5, .095f, 0.f}, {TEXT("Briar.Air2"), 5, .095f, 0.f}}
};

static bool Install(UGhostMoveSetDataAsset& Set, const FWeapon& Weapon, bool bAir)
{
	const auto& Slice = bAir ? Weapon.Air : Weapon.Ground;
	FName& Entry = bAir ? Set.AirSwap : Set.GroundSwap;
	// Only the axe reuses a complete move, including its existing dive loop and landing.
	const bool bDrop = Slice.Source == TEXT("Axe.Drop");
	const FName ID = bDrop ? Slice.Source :
		FName(*(FString(Weapon.Prefix) + (bAir ? TEXT(".AirSwap") : TEXT(".Swap"))));
	if (!Entry.IsNone() && Entry != ID)
	{
		UE_LOG(LogTemp, Error, TEXT("%s already uses %s instead of %s"), *Set.GetName(), *Entry.ToString(), *ID.ToString());
		return false;
	}
	Entry = ID;
	if (const auto* Existing = Set.Find(ID))
		return Existing->Hits.Num() == 1 && Existing->Hits[0].Shape == Weapon.Shape &&
			(!bDrop || (ID == Set.AirLight && Existing->AxeSlam == EGhostAxeSlam::Light));

	const auto* Source = Set.Find(Slice.Source);
	const auto* Light = Set.Find(bAir ? Set.AirLight : Set.GroundLight);
	const auto Action = bAir ? E::AirStrike : E::Strike;
	if (bDrop || !Source || Source->Action != Action || Source->bAir != bAir || Source->FPS() <= 0.f ||
		Source->Hits.Num() != 1 || Source->Hits[0].Shape != Weapon.Shape || Source->Hits[0].Start < Slice.LeadKeys ||
		!Light || Light->Hits.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Cannot seed %s from %s"), *ID.ToString(), *Slice.Source.ToString());
		return false;
	}

	// Never inherit the source's combo ordinal, ignition, split axe windup,
	// root-motion warp or follow-ups. Runtime resolves the preserved route.
	FMove M;
	M.ID = ID;
	M.Animation = Source->Animation;
	M.Action = Action;
	M.bAir = bAir;
	auto& Hit = M.Hits.Add_GetRef(Source->Hits[0]);
	M.StartFrame = Hit.Start - Slice.LeadKeys;
	const float KeysPerSecond = Slice.LeadKeys / Slice.LeadSeconds;
	M.Rate = KeysPerSecond / M.FPS();
	M.LinkFrom = M.DodgeFrom = Hit.End + 1;
	M.EndFrame = FMath::Min(M.Animation->GetNumberOfSampledKeys() - 1,
		M.LinkFrom + FMath::CeilToInt(.12f * KeysPerSecond));
	M.BlendIn = .035f;
	M.BlendOut = .085f;
	M.Distance = Slice.Advance;
	M.TravelSeconds = Slice.LeadSeconds;
	M.ApproachGap = Source->ApproachGap;
	M.BufferSeconds = FMath::Max(.2f, M.SecondsTo(M.LinkFrom) + .035f);
	M.DrawFrame = Weapon.Shape == Shape::Blade ? M.StartFrame : -1;
	M.Effects = Source->Effects;
	if (M.Effects.Start >= 0)
	{
		M.Effects.Start = FMath::Max(M.StartFrame, M.Effects.Start);
		M.Effects.End = FMath::Min(M.EndFrame, M.Effects.End);
	}
	if (M.Effects.SoundFrame >= 0) M.Effects.SoundFrame = FMath::Max(M.StartFrame, M.Effects.SoundFrame);

	const auto& Budget = Light->Hits[0];
	Hit.Damage = Budget.Damage * .5f;
	// A negative value derives poise from damage on the defender, already halved above.
	Hit.PoiseDamage = Budget.PoiseDamage < 0.f ? -1.f : Budget.PoiseDamage * .5f;
	Hit.PresentationScale *= .72f;
	Hit.ShakeScale *= .65f;
	Hit.Modifier = nullptr;
	Hit.Wound = EGhostWoundAction::None;
	Hit.Knockback = Hit.LaunchSpeed = Hit.BlastRadius = 0.f;
	Hit.bGravityBurst = false;
	Hit.Reaction.PushDistance = 0.f;
	Set.Moves.Add(MoveTemp(M));
	return true;
}

static bool Build()
{
	for (const auto& Weapon : Weapons)
	{
		const FString Path = FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet"), Weapon.Asset);
		auto* Set = Load<UGhostMoveSetDataAsset>(Path);
		if (!Set)
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot load swap destination %s"), *Path);
			return false;
		}
		const int32 Before = Set->Moves.Num();
		const FName Ground = Set->GroundSwap, Air = Set->AirSwap;
		TArray<FText> Errors;
		const bool bValid = Install(*Set, Weapon, false) && Install(*Set, Weapon, true) && Set->CheckMoves(Errors);
		const bool bChanged = Before != Set->Moves.Num() || Ground != Set->GroundSwap || Air != Set->AirSwap;
		if (!bValid || (bChanged && !GhostCombatAssets::Save(Set)))
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot install swap entries for %s"), *Path);
			for (const auto& Error : Errors) UE_LOG(LogTemp, Error, TEXT("%s"), *Error.ToString());
			Set->Moves.SetNum(Before);
			Set->GroundSwap = Ground;
			Set->AirSwap = Air;
			return false;
		}
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildSwapMoves %s %s"), *Path, bChanged ? TEXT("installed") : TEXT("unchanged"));
	}
	return true;
}
}

static FAutoConsoleCommand GhostBuildSwapMovesCommand(TEXT("Ghost.BuildSwapMoves"),
	TEXT("Install ground and air weapon-change attacks on the six primary weapon sets."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool bOK = GhostSwapAssets::Build();
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildSwapMoves %s"), bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));
