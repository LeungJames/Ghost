#pragma once

#include "Feedback/GhostCombatPresentationProfile.h"
#include "GhostSurfaceBatch.h"
#include "GhostImpactStyle.h"
#include "Combat/GhostThreat.h"

namespace GhostWeaponVisuals
{
using EWeapon = EGhostWeaponFeel;
using GhostSlash::FBatch;

inline FLinearColor Hue(EWeapon Weapon)
{
	switch (Weapon)
	{
	case EWeapon::Ember: return FLinearColor(1.f,.122f,.006f);
	case EWeapon::Axe: return FLinearColor(1.f,.003f,.033f);
	case EWeapon::Briar: return FLinearColor(.055f,1.f,.29f);
	case EWeapon::Mage: return FLinearColor(.48f, .11f, 1.f);
	case EWeapon::Fist: return FLinearColor(1.f, .16f, .008f);
	case EWeapon::Boss: return FLinearColor(.95f, .041f, .006f);
	case EWeapon::Gun: return FLinearColor(1.f, .4f, .04f);
	case EWeapon::Katana: return FLinearColor(.15f, .68f, 1.f);
	default: return FLinearColor(1.f, .25f, .04f);
	}
}

// Small chronological buffers, independent of the animation currently selected.
// Snapshots never keep the victim or montage alive.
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
	// Only group contacts from the same owner's simultaneous hit window.
	uint64 Frame = MAX_uint64;
	uint32 Serial = 0;
	int32 Window = INDEX_NONE;
	FVector Outward = FVector::ZeroVector;
	bool bCluster = false;
	EWeapon Weapon;
	float Size, Radius, Density, Age = 0, Life = .38f;
	int32 Seed;
	bool bGround = false, bArmor = false, bBreak = false, bHeavy = false, bWall = false;
	// Only the brief contact core follows a falling target. Fragments stay in world space.
	TWeakObjectPtr<USkeletalMeshComponent> AirMesh;
	FName AirBone;
	FVector AirOffset = FVector::ZeroVector;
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

enum class EField : uint8 { Frost, Tornado, Lava, Gravity, Thunder, Storm };

struct FRiftNode
{
	FVector At, Up;
	float Distance, Width;
};

struct FFissure
{
	TArray<FRiftNode, TInlineAllocator<9>> Nodes;
	float Speed;
};

struct FSpire
{
	FVector Root, Up, Tilt;
	float Height, Radius, Birth, Break;
};

struct FElementField
{
	EField Kind;
	bool bAssist = false;
	FVector Origin, Floor, Forward, Normal;
	double Started;
	float Life, Radius, Age = 0;
	int32 Seed, BreakSounds = 0;
	bool bHeavy;
	TArray<FFissure> Fissures;
	TArray<FSpire> Spires;
};

struct FAxeTooth
{
	FVector Root, Rise, Edge;
	float Width, Delay;
};

// One crown per confirmed cleave. Individual contacts still have their own sparks.
struct FAxeCrown
{
	FVector Center, Up, Forward;
	uint32 Serial;
	int32 Stacks, Seed;
	float Age = 0.f, Life = 1.16f;
	TArray<FAxeTooth, TInlineAllocator<9>> Teeth;
};

struct FHeat
{
	FName Bone;
	FVector Point = FVector::ZeroVector, Drift = FVector::ZeroVector;
	float Strength = 0;
	double LastSample = -1.;
};

struct FThreatSignal
{
	EGhostThreatType Type = EGhostThreatType::Normal;
	float Progress = 0.f, Radius = 0.f;
	FVector Crest = FVector::ZeroVector, Floor = FVector::ZeroVector;
};

struct FState
{
	FThreatSignal Signal;
	TArray<FEdge> Path;
	FTransform LastGrip = FTransform::Identity;
	TArray<FCut> Cuts;
	TArray<FBurst> Bursts;
	TArray<FRound> Rounds;
	TArray<FSkid> Skids;
	TArray<FElementField> Fields;
	TArray<FAxeCrown> Crowns;
	FHeat Heat;
	FBatch Ink, Light, Glass;
	float Clock = 0, Pull = 0;
	FVector PullAt;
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
		Signal = {};
		Warning = Charge = Pull = 0.f;
		bSliding = false;
	}
	bool IsVisible() const
	{
		return Signal.Type != EGhostThreatType::Normal || Warning > 0 || Charge > 0 || Pull > 0 || Heat.Strength > 0 || !Fields.IsEmpty() || !Cuts.IsEmpty() || !Path.IsEmpty() ||
			!Bursts.IsEmpty() || !Rounds.IsEmpty() || !Skids.IsEmpty() || !Crowns.IsEmpty();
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
		Advance(Crowns, Dt);
		Advance(Rounds, Dt);
		Advance(Skids, Dt);
	}
};

void Reap(UWorld& World, FState& State, const FGhostResolvedHit& Hit);

// World-space batches are reused across attacks and weapon switches.
struct FView
{
	FBatch& Ink;
	FBatch& Light;
	FBatch& Glass;
	FVector ToEye, Right, Up;
	float Scale;

	int32 Count(float N) const { return FMath::RoundToInt(N * Scale); }
	void Ribbon(const TArray<FEdge>& Path) const;
	void AxeHead(const FTransform& Grip, float Clock, float Charge) const;
	void Crown(const FAxeCrown& Event, const FVector* Axe) const;
	void Slash(const FCut& Cut) const;
	void Windup(const FState& State) const;
	void Threat(const FThreatSignal& Signal) const;
	void Field(const FElementField& Event) const;
	void Flame(FVector P, FVector Flow, float Width, float Phase, float Alpha) const;
	void Lightning(FVector A, FVector B, float Width, float Alpha, int32 Seed) const;
	void Cloud(FVector Floor, float Size, float Time, float Strength, bool bCharging) const;
	void Runes(FVector Center, FVector Axis, float Radius, float Time, float Alpha, int32 Segments) const;
	void Impact(const FBurst& Hit) const;
	void Shock(const FBurst& Hit) const;
	void Tracer(const FRound& Shot) const;
	void Skid(const FSkid& Dust) const;
	void Smoke(FVector P, float Size, float Alpha) const;
	void Fragment(FVector At, FVector Ray, float Width, FLinearColor Tint, float Fade, bool bHot) const;
};
}
