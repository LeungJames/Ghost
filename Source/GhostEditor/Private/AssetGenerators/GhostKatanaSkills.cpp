#include "GhostSkillBuilder.h"

namespace GhostWarpAssets
{
	UAnimSequence* CreateClip(const FGhostMoveDefinition& Move, int32 EndFrame);
}

namespace GhostSkillAssets
{
static bool Katana(UGhostMoveSetDataAsset& Set)
{
	FBuilder B(Set);
	auto Move = [&](FName ID, const TCHAR* Clip, E Action, int32 First, int32 Last, int32 Cancel,
		float Distance = 0.f, float Rate = 1.f) -> FMove*
	{
		const bool bAir = Action == E::AirStrike || Action == E::DiveStart || Action == E::DiveLoop;
		auto* M = B.Add(ID, Action, bAir, First, Last, Cancel, Rate);
		if (!M) return nullptr;
		M->Animation = GhostCombatAssets::Locked(FString(TEXT("/Game/Katana/Animations/02_Attack/")) + Clip + TEXT("_Seq"));
		M->DrawFrame = First;
		M->Distance = Distance;
		return M;
	};
	auto Trail = [&](FMove& M, float Tilt, bool bHeavy = false)
	{
		auto& FX = M.Effects;
		FX.Start = FMath::Max(M.StartFrame, M.Hits[0].Start - 2);
		FX.End = FMath::Min(M.EndFrame, M.Hits.Last().End + 2);
		FX.ArcTilt = Tilt;
		FX.TrailSeconds = bHeavy ? .17f : .105f;
		FX.Width = bHeavy ? 60.f : 42.f;
		FX.ReachScale = bHeavy ? 1.3f : 1.16f;
		FX.bEcho = bHeavy;
		B.Sound(M, bHeavy ? TEXT("SwingHeavy") : TEXT("SwingLight"), FX.Start - 3, bHeavy ? .94f : 1.08f);
	};

	const FName Return(TEXT("Katana.Ground.Return")), Flurry(TEXT("Katana.Ground.Flurry")), Cleave(TEXT("Katana.Ground.Cleave"));
	const FName Second(TEXT("Katana.Ground.Light02")), Third(TEXT("Katana.Ground.Light03"));
	if (auto* M = Move(Return, TEXT("04_Combo_Attack_04/AS_Combo_Attack_04_04"), E::Strike, 6, 42, 25, 55))
	{
		B.Hit(*M, 13, 24, 23, 11, .05f, TEXT("Light"));
		Trail(*M, -8);
		M->Effects.bReverse = true;
	}
	B.Branch(Set.GroundLight, C::Light, Return, 31, 38, T::Pause);
	B.Branch(Return, C::Light, Third, 25, 40);
	B.Branch(Return, C::Heavy, TEXT("Katana.Ground.Launcher"), 25, 40);

	// The first five blade crossings are on frames 12, 16, 22, 26 and 32.
	// Hold position throughout. Only the first swing can initiate a clash.
	if (auto* M = Move(Flurry, TEXT("07_Attack_Speed_Katana/01_Attack_Speed_Katana/AS_Attack_Speed_Katana_All"),
		E::Strike, 5, 40, 35, 0, .9f))
	{
		for (int32 Frame : {12, 16, 22, 26})
			B.Hit(*M, Frame - 1, Frame + 1, 7, 3, .018f, TEXT("Light"));
		B.Hit(*M, 30, 33, 14, 6, .042f, TEXT("Light"));
		Trail(*M, 12);
		M->Effects.TrailSeconds = .075f;
	}
	B.Branch(Second, C::Light, Flurry, 32, 38, T::Pause);

	if (auto* M = Move(Cleave, TEXT("13_Run_Attack/AS_Run_Attack_02"), E::Strike, 9, 58, 43, 99))
	{
		M->TravelSeconds = .29f;
		B.Hit(*M, 26, 33, 49, 25, .097f, TEXT("Heavy"), TEXT("Finish")).Knockback = 685.f;
		Trail(*M, -82, true);
	}
	B.Branch(Third, C::Heavy, Cleave, 29, 42);

	const FName Rush(TEXT("Katana.Ground.Rush")), Draw(TEXT("Katana.Ground.Draw"));
	if (auto* M = Move(Rush, TEXT("13_Run_Attack/AS_Run_Attack_01"), E::Strike, 0, 48, 28, 400, 1.15f))
	{
		M->TravelSeconds = .31f;
		B.Hit(*M, 20, 26, 26, 12, .05f, TEXT("Light"));
		Trail(*M, 9);
		if (!M->Animation) return false;
		auto& Warp = M->Warp;
		Warp.bEnabled = true;
		Warp.Source = M->Animation.Get();
		Warp.EndFrame = 22;
		Warp.MaxDistance = Warp.MissDistance = M->Distance;
		Warp.Animation = GhostWarpAssets::CreateClip(*M, Warp.EndFrame);
		if (!Warp.IsValidFor(*M)) return false;
	}
	B.Entry(T::ForwardForward, C::Light, false, Rush);
	B.Branch(Rush, C::Light, Second, 28, 46, T::Normal, true);
	B.Branch(Rush, C::Heavy, TEXT("Katana.Ground.Finisher"), 28, 46, T::Normal, true);

	if (auto* M = Move(Draw, TEXT("03_Combo_Attack_03/AS_Combo_Attack_03_01"), E::Strike, 0, 46, 30, 255))
	{
		M->RetreatDistance = 100.f;
		M->TravelDelay = .145f;
		M->TravelSeconds = .11f;
		M->DrawFrame = 6;
		B.Hit(*M, 14, 20, 41, 20, .08f, TEXT("Heavy"), TEXT("Heavy")).Knockback = 360.f;
		Trail(*M, -49, true);
	}
	B.Entry(T::BackForward, C::Heavy, false, Draw);

	const FName Twin(TEXT("Katana.Air.Twin")), Thrust(TEXT("Katana.Air.Thrust"));
	if (auto* M = Move(Twin, TEXT("08_Combo_Attack_Air/AS_Combo_Attack_Air_04"), E::AirStrike, 4, 42, 30, 46, 1.15f))
	{
		B.Hit(*M, 10, 15, 13, 5, .025f, TEXT("Light"));
		B.Hit(*M, 24, 28, 16, 7, .04f, TEXT("Light"));
		Trail(*M, -55);
	}
	B.Branch(Set.AirLight, C::Light, Twin, 27, 34, T::Pause);
	B.Branch(Twin, C::Light, TEXT("Katana.Air.Light03"), 30, 40);
	B.Branch(Twin, C::Heavy, Set.AirHeavy, 30, 40);
	if (auto* M = Move(Thrust, TEXT("15_Dash_Air_Attack/AS_Dash_Air_Attack"), E::AirStrike, 0, 35, 23, 300, 1.22f))
	{
		M->TravelSeconds = .22f;
		B.Hit(*M, 15, 21, 23, 10, .04f, TEXT("Light"));
		Trail(*M, 27);
	}
	B.Entry(T::ForwardForward, C::Light, true, Thrust);
	B.Branch(Thrust, C::Light, TEXT("Katana.Air.Light02"), 23, 34);
	B.Branch(Thrust, C::Heavy, Set.AirHeavy, 23, 34);

	const FName Dive(TEXT("Katana.Air.Diagonal")), Loop(TEXT("Katana.Air.DiagonalLoop")), Land(TEXT("Katana.Ground.DiagonalLand"));
	if (auto* M = Move(Dive, TEXT("11_Attack_Air_to_Floor_03/AS_Attack_Air_to_Floor_03_Start"), E::DiveStart, 0, 10, -1, 235))
	{
		M->FollowUp = Loop;
		M->VerticalSpeed = -1050.f;
		M->TravelSeconds = .16f;
		B.Sound(*M, TEXT("Dive"), 0);
	}
	if (auto* M = Move(Loop, TEXT("11_Attack_Air_to_Floor_03/AS_Attack_Air_to_Floor_03_Loop"), E::DiveLoop, 0, 9, -1))
	{
		M->FollowUp = Land;
		M->Effects.Start = 0;
		M->Effects.End = 9;
		M->Effects.ArcTilt = 90;
		M->Effects.Width = 55;
	}
	if (auto* M = Move(Land, TEXT("11_Attack_Air_to_Floor_03/AS_Attack_Air_to_Floor_03_End"), E::DiveLand, 0, 36, 21))
		B.Slam(*M, 1, 5, 46, 22, 172);
	B.Entry(T::BackForward, C::Heavy, true, Dive);
	B.Entry(T::Counter, C::Heavy, true, Dive);

	const FName Left(TEXT("Katana.Ground.CounterL")), Right(TEXT("Katana.Ground.CounterR"));
	for (bool bLeft : {true, false})
	{
		const TCHAR* Clip = bLeft ? TEXT("14_Parry_Counter_Attack/AS_Parry_Counter_Attack_L")
			: TEXT("14_Parry_Counter_Attack/AS_Parry_Counter_Attack_R");
		if (auto* M = Move(bLeft ? Left : Right, Clip, E::Strike, 7, 40, 24, 170, 1.18f))
		{
			M->TravelSeconds = .12f;
			auto& H = B.Hit(*M, 14, 20, 48, 29, .088f, TEXT("Heavy"), TEXT("Finish"));
			H.bCanClash = H.bCanBeClashed = false;
			H.Knockback = 405.f;
			Trail(*M, bLeft ? -45.f : 12.f, true);
			M->Effects.bReverse = !bLeft;
		}
	}
	B.Entry(T::Counter, C::Heavy, false, Left, Right);
	return B.Finish();
}
}

bool BuildGhostKatanaSkills()
{
	auto* Set = GhostSkillAssets::Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
	return Set && GhostSkillAssets::Katana(*Set);
}
