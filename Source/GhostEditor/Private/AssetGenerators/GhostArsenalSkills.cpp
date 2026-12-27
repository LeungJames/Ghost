#include "GhostSkillBuilder.h"
#include "Materials/MaterialInterface.h"

namespace GhostGunAssets
{
	UAnimSequence* Locked(const FString& Clip, bool bAir, float Height);
}

namespace GhostSkillAssets
{
static bool Gauntlets(UGhostMoveSetDataAsset& Set)
{
	FBuilder B(Set);
	auto Move = [&](FName ID, const TCHAR* Clip, E Action, int32 First, int32 Last, int32 Cancel,
		float Distance = 0.f, float Rate = 1.f) -> FMove*
	{
		const bool bAir = Action == E::AirStrike || Action == E::DiveStart || Action == E::DiveLoop;
		auto* M = B.Add(ID, Action, bAir, First, Last, Cancel, Rate);
		if (!M) return nullptr;
		M->Animation = GhostCombatAssets::Locked(FString(TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/")) + Clip);
		M->Distance = Distance;
		M->TravelSeconds = .14f;
		M->ApproachGap = 9.f;
		return M;
	};
	auto Strike = [&](FMove& M, FName Bone, int32 First, int32 Last, float Damage, float Poise,
		float Stop, const TCHAR* Camera = nullptr) -> FHit&
	{
		if (M.Hits.IsEmpty()) B.Sound(M, TEXT("Punch"), First - 2, Damage >= 25.f ? .82f : 1.1f);
		auto& H = B.Hit(M, First, Last, Damage, Poise, Stop, TEXT("Gauntlet"), Camera);
		H.Shape = EGhostHitShape::Fist;
		H.Bone = Bone;
		H.Radius = Damage >= 25.f ? 31.f : 25.f;
		return H;
	};

	const FName Elbow(TEXT("Fist.Elbow")), Barrage(TEXT("Fist.Barrage")), Knee(TEXT("Fist.Knee"));
	const FName Second(TEXT("Fist.JabR")), Third(TEXT("Fist.Hook"));
	if (auto* M = Move(Elbow, TEXT("Volume1/Volume1_MT_Elbow_L"), E::Strike, 1, 20, 12, 81, 1.12f))
		Strike(*M, TEXT("lowerarm_l"), 6, 10, 19, 19, .053f).Radius = 29.f;
	B.Branch(Set.GroundLight, C::Light, Elbow, 17, 22, T::Pause);
	B.Branch(Elbow, C::Light, Third, 12, 19);
	B.Branch(Elbow, C::Heavy, TEXT("Fist.Launcher"), 12, 19);
	if (auto* M = Move(Barrage, TEXT("Volume2/attacks_punch4"), E::Strike, 7, 42, 35, 63, 1.32f))
	{
		Strike(*M, TEXT("hand_r"), 12, 15, 8, 6, .023f);
		Strike(*M, TEXT("hand_l"), 17, 21, 8, 6, .023f);
		Strike(*M, TEXT("hand_r"), 23, 27, 8, 6, .023f);
		Strike(*M, TEXT("hand_l"), 29, 33, 13, 10, .045f);
	}
	B.Branch(Second, C::Light, Barrage, 15, 19, T::Pause);
	if (auto* M = Move(Knee, TEXT("Volume1/Volume1_MT_kneekick01"), E::Strike, 0, 36, 24, 102, 1.32f))
	{
		M->TravelSeconds = .19f;
		Strike(*M, TEXT("calf_r"), 6, 14, 38, 39, .082f, TEXT("Heavy")).Knockback = 435.f;
	}
	B.Branch(Third, C::Heavy, Knee, 34, 42);

	const FName Rush(TEXT("Fist.Rush")), Uppercut(TEXT("Fist.Uppercut"));
	if (auto* M = Move(Rush, TEXT("Volume2/attacks_Jump_kick02"), E::Strike, 0, 24, 18, 300))
	{
		M->TravelSeconds = .205f;
		Strike(*M, TEXT("foot_r"), 3, 8, 14, 9, .033f);
		Strike(*M, TEXT("foot_l"), 11, 17, 17, 13, .045f);
	}
	B.Entry(T::ForwardForward, C::Light, false, Rush);
	B.Branch(Rush, C::Light, Second, 18, 24, T::Normal, true);
	B.Branch(Rush, C::Heavy, TEXT("Fist.Finish"), 18, 24, T::Normal, true);
	if (auto* M = Move(Uppercut, TEXT("Volume2/attacks_Jump_UpperCut01"), E::Launcher, 0, 33, 25, 106, 1.13f))
	{
		// The held hit transfers to the in-place rise before this clip's authored jump.
		M->TravelSeconds = .11f;
		M->FollowUp = TEXT("Fist.Rise");
		auto& H = Strike(*M, TEXT("hand_r"), 3, 6, 33, 24, .072f, TEXT("Launch"));
		H.Radius = 33.f;
		H.LaunchSpeed = 865.f;
		H.Reaction.Type = R::Launch;
	}
	B.Entry(T::BackForward, C::Heavy, false, Uppercut);

	const FName Spin(TEXT("Fist.Air.Spin")), FlyingKnee(TEXT("Fist.Air.Knee"));
	if (auto* M = Move(Spin, TEXT("Volume1/Volume1_MT_airspinkick"), E::AirStrike, 21, 40, 34, 64, 1.23f))
		Strike(*M, TEXT("foot_r"), 26, 33, 24, 15, .05f).Radius = 31.f;
	B.Branch(Set.AirLight, C::Light, Spin, 10, 12, T::Pause);
	B.Branch(Spin, C::Light, TEXT("Fist.Air3"), 34, 40);
	B.Branch(Spin, C::Heavy, Set.AirHeavy, 34, 40);
	if (auto* M = Move(FlyingKnee, TEXT("Volume2/Zaxis_Anim_Jump_atk2"), E::AirStrike, 2, 19, 14, 245, 1.1f))
	{
		M->TravelSeconds = .21f;
		Strike(*M, TEXT("calf_l"), 7, 13, 22, 18, .047f).Radius = 32.f;
	}
	B.Entry(T::ForwardForward, C::Light, true, FlyingKnee);
	B.Branch(FlyingKnee, C::Light, TEXT("Fist.Air2"), 14, 19);
	B.Branch(FlyingKnee, C::Heavy, Set.AirHeavy, 14, 19);

	const FName Dive(TEXT("Fist.Air.Meteor")), Loop(TEXT("Fist.Air.MeteorLoop")), Land(TEXT("Fist.MeteorLand"));
	const TCHAR* Fall = TEXT("Volume2/Inplace_Jump_atk1_Zaxis");
	if (auto* M = Move(Dive, Fall, E::DiveStart, 0, 4, -1, 188))
	{
		M->VerticalSpeed = -1260.f;
		M->TravelSeconds = .13f;
		M->FollowUp = Loop;
		B.Sound(*M, TEXT("Dive"), 0, .85f);
	}
	if (auto* M = Move(Loop, Fall, E::DiveLoop, 4, 8, -1, 0, .27f)) M->FollowUp = Land;
	if (auto* M = Move(Land, TEXT("Volume2/Jump_atk1"), E::DiveLand, 18, 25, 24, 0, .62f))
	{
		B.Slam(*M, 20, 23, 48, 35, 163);
		M->Hits[0].Bone = TEXT("foot_l");
	}
	B.Entry(T::BackForward, C::Heavy, true, Dive);
	B.Entry(T::Counter, C::Heavy, true, Dive);

	const FName Counter(TEXT("Fist.Counter"));
	if (auto* M = Move(Counter, TEXT("Volume2/attacks_combo7"), E::Strike, 11, 29, 24, 153, 1.18f))
	{
		auto& H = Strike(*M, TEXT("hand_r"), 15, 22, 48, 44, .091f, TEXT("Heavy"));
		H.bCanClash = H.bCanBeClashed = false;
		H.Knockback = 470.f;
		M->Effects.bEcho = true;
	}
	B.Entry(T::Counter, C::Heavy, false, Counter);
	return B.Finish();
}

static bool DualGuns(UGhostMoveSetDataAsset& Set)
{
	FBuilder B(Set);
	// Copy the calibrated muzzle, tracer and report before adding moves can grow the array.
	auto Template = [&](FName Bone, FHit& Out)
	{
		const auto* Dual = Set.Find(TEXT("Gun.Ground.Dual"));
		const auto* Base = Dual ? Dual->Hits.FindByPredicate([Bone](const FHit& H)
			{ return H.Shape == EGhostHitShape::Shot && H.Bone == Bone; }) : nullptr;
		if (!Base || !Base->ShotSound || !Base->TracerMaterial || !Base->Impact) return false;
		Out = *Base;
		Out.bCanClash = Out.bCanBeClashed = false;
		return true;
	};
	FHit Left, Right;
	if (!Template(TEXT("hand_l"), Left) || !Template(TEXT("hand_r"), Right)) return false;
	auto Fire = [](FMove& M, const FHit& Barrel, int32 Frame, float Damage = 4.f, float Poise = 1.f)
	{
		auto& H = M.Hits.Add_GetRef(Barrel);
		H.Start = H.End = Frame;
		H.Damage = Damage;
		H.PoiseDamage = Poise;
	};
	auto Move = [&](FName ID, const TCHAR* Clip, bool bAir, int32 First, int32 Last, int32 Link,
		int32 Repeat, float Rate, float Height = 0.f) -> FMove*
	{
		auto* M = B.Add(ID, E::Shoot, bAir, First, Last, Link, Rate);
		if (M) M->Animation = GhostGunAssets::Locked(Clip, bAir, Height);
		B.Branch(ID, C::Shoot, bAir ? Set.AirLight : Set.GroundLight, Repeat, Last);
		return M;
	};

	const FName Precision(TEXT("Gun.Ground.Precision")), Rush(TEXT("Gun.Ground.Rush")), Spin(TEXT("Gun.Ground.Spin"));
	if (auto* M = Move(Precision, TEXT("TwoGun_AroundAttack_Combo_2"), false, 2, 24, 15, 19, 1.26f))
	{
		Fire(*M, Left, 11, 10, 3);
		Fire(*M, Right, 11, 10, 3);
	}
	B.Branch(Set.GroundLight, C::Shoot, Precision, 14, 17, T::Pause);
	if (auto* M = Move(Rush, TEXT("TwoGun_RunAttack_Inplace"), false, 0, 17, 14, 15, 1.04f))
	{
		M->Distance = 255.f;
		M->TravelSeconds = .42f;
		Fire(*M, Right, 4);
		Fire(*M, Left, 7);
		Fire(*M, Right, 9);
		Fire(*M, Left, 13);
	}
	B.Entry(T::ForwardForward, C::Shoot, false, Rush);
	if (auto* M = Move(Spin, TEXT("TwoGun_attack05"), false, 2, 40, 34, 36, 1.38f))
	{
		M->RetreatDistance = 85.f;
		M->TravelDelay = .19f;
		M->Distance = 165.f;
		M->TravelSeconds = .48f;
		// Alternate barrels as each one sweeps through the forward axis.
		Fire(*M, Right, 13);
		Fire(*M, Left, 19);
		Fire(*M, Right, 23);
		Fire(*M, Left, 29);
		Fire(*M, Right, 32);
	}
	B.Entry(T::BackForward, C::Shoot, false, Spin);

	const FName Burst(TEXT("Gun.Air.Burst")), Leap(TEXT("Gun.Air.Leap")), Dive(TEXT("Gun.Air.Dive"));
	if (auto* M = Move(Burst, TEXT("TwoGun_Jump_back_attack"), true, 16, 31, 27, 29, 1.3f, 91))
	{
		Fire(*M, Right, 18);
		Fire(*M, Left, 21);
		Fire(*M, Right, 23);
		Fire(*M, Left, 26);
	}
	B.Branch(Set.AirLight, C::Shoot, Burst, 20, 24, T::Pause);
	// Both halves share one airborne clip. Its authored pelvis is 52 cm above idle.
	if (auto* M = Move(Leap, TEXT("TwoGun_attack06"), true, 11, 28, 20, 24, 1.25f, 52))
	{
		M->Distance = 195.f;
		M->TravelSeconds = .235f;
		Fire(*M, Left, 14);
		Fire(*M, Right, 17);
		Fire(*M, Left, 19);
	}
	B.Entry(T::ForwardForward, C::Shoot, true, Leap);
	if (auto* M = Move(Dive, TEXT("TwoGun_attack06"), true, 23, 34, 31, 33, 1.32f, 52))
	{
		M->VerticalSpeed = -900.f;
		M->Distance = 116.f;
		M->TravelSeconds = .19f;
		Fire(*M, Left, 25);
		Fire(*M, Right, 26);
		Fire(*M, Left, 29);
		Fire(*M, Right, 30);
	}
	B.Entry(T::BackForward, C::Shoot, true, Dive);
	return B.Finish();
}
}

bool BuildGhostArsenalSkills()
{
	using namespace GhostSkillAssets;
	auto* Fists = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_GauntletMoveSet"));
	auto* Guns = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_DualGunMoveSet"));
	return Fists && Guns && Gauntlets(*Fists) && DualGuns(*Guns);
}
