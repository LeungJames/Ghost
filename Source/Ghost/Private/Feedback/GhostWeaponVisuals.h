#pragma once

#include "Feedback/GhostCombatPresentationProfile.h"
#include "GhostSurfaceBatch.h"

namespace GhostWeaponVisuals
{
using EWeapon = EGhostWeaponFeel;
using GhostSlash::FBatch;

inline FLinearColor Hue(EWeapon Weapon)
{
	switch (Weapon)
	{
	case EWeapon::Mage: return FLinearColor(.48f, .11f, 1.f);
	case EWeapon::Fist: return FLinearColor(1.f, .012f, .016f);
	case EWeapon::Boss: return FLinearColor(.95f, .041f, .006f);
	case EWeapon::Gun: return FLinearColor(1.f, .4f, .04f);
	case EWeapon::Katana: return FLinearColor(.016f, .48f, 1.f);
	default: return FLinearColor(1.f, .25f, .04f);
	}
}

// Small chronological buffers, independent of the animation currently selected.
// Every entry is a world-space snapshot. Nothing keeps a victim or montage alive.
template<int32 Limit, class Item>
Item& Push(TArray<Item>& Items)
{
	if (Items.Num() >= Limit) Items.RemoveAt(0, 1, EAllowShrinking::No);
	return Items.AddDefaulted_GetRef();
}

struct FEdge
{
	FVector Base, Tip;
	uint32 Stroke;
	EWeapon Weapon;
	float Age, Life;
};

struct FCut
{
	FVector Origin, Forward, Side;
	EWeapon Weapon;
	float Radius, Spread, Width, Density, Age = 0, Life;
	int32 Seed;
};

struct FBurst
{
	FVector Origin, Axis, Normal;
	EWeapon Weapon;
	float Size, Radius, Density, Age = 0, Life = .38f;
	int32 Seed;
	bool bGround = false, bArmor = false, bBreak = false, bHeavy = false, bWall = false;
};

struct FRound
{
	FVector Start, End;
	float Age = 0, Life = .21f;
	bool bVolley;
	int32 Seed;
};

struct FSkid
{
	FVector Origin, Along;
	float Width, Age = 0, Life = .34f;
	int32 Seed;
};

struct FState
{
	TArray<FEdge> Path;
	TArray<FCut> Cuts;
	TArray<FBurst> Bursts;
	TArray<FRound> Rounds;
	TArray<FSkid> Skids;
	FBatch Ink, Light;
	uint32 Stroke = 0;
	int32 Window = INDEX_NONE, LastShock = INDEX_NONE;
	int32 Seed = 231;
	float Charge = 0, Warning = 0, SkidTime = 0, Drift = 0;
	FVector Fist, BladeBase, BladeTip, LastFeet;
	bool bSliding = false, bPlanted = false, bPhaseTwo = false;

	void EndStroke()
	{
		++Stroke;
		Window = LastShock = INDEX_NONE;
		Warning = Charge = 0.f;
		bSliding = false;
	}
	bool IsVisible() const
	{
		return Warning > 0 || Charge > 0 || !Cuts.IsEmpty() || !Path.IsEmpty() ||
			!Bursts.IsEmpty() || !Rounds.IsEmpty() || !Skids.IsEmpty();
	}
	void Age(float Dt, float SwingDt)
	{
		auto Advance = [](auto& Items, float Time)
		{
			Items.RemoveAll([Time](auto& Item){ return (Item.Age += Time) >= Item.Life; });
		};
		Advance(Path, SwingDt);
		Advance(Cuts, SwingDt);
		Advance(Bursts, Dt);
		Advance(Rounds, Dt);
		Advance(Skids, Dt);
	}
};

// All five types of effect share two persistent surface sections per fighter.
struct FView
{
	FBatch& Ink;
	FBatch& Light;
	FVector ToEye, Right, Up;
	float Scale;

	int32 Count(float N) const { return FMath::RoundToInt(N * Scale); }
	void Ribbon(const TArray<FEdge>& Path) const;
	void Slash(const FCut& Cut) const;
	void Windup(const FState& State) const;
	void Impact(const FBurst& Hit) const;
	void Shock(const FBurst& Hit) const;
	void Tracer(const FRound& Shot) const;
	void Skid(const FSkid& Dust) const;
	void Smoke(FVector P, float Size, float Alpha) const;
	void Fragment(FVector At, FVector Ray, float Width, FLinearColor Tint, float Fade, bool bHot) const;
};
}
