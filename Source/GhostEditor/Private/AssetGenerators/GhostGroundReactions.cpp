#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Animation/AnimSequence.h"

namespace GhostCombatAssets
{
	UAnimSequence* Locked(const FString& Source);
	bool Save(UObject* Asset);
}

namespace GhostGroundReactions
{
using R = EGhostReactionType;

struct FSlide
{
	FName Move;
	float Distance;
	float Seconds;
	float Earlier = 0.f;
	float Legacy = 0.f;
};

static bool Directions(UGhostMoveSetDataAsset& Hero)
{
	struct FResponse
	{
		R Type;
		FName ID;
		const TCHAR* Clip;
		float Seconds;
	};
	const FResponse Responses[] = {
		{R::LightLeft, TEXT("Katana.Hit.Left"), TEXT("01_Hit/AS_Hit_L_Seq"), .22f},
		{R::LightRight, TEXT("Katana.Hit.Right"), TEXT("01_Hit/AS_Hit_R_Seq"), .22f},
		{R::Heavy, TEXT("Katana.Hit.Heavy"), TEXT("03_Hit_Large/AS_Hit_Large_F_Seq"), .42f},
		{R::Launch, TEXT("Katana.Hit.Launch"), TEXT("04_Hit_Large_To_Air/AS_Hit_Air_Large_To_Air_Seq"), .46f},
		{R::Slam, TEXT("Katana.Hit.Slam"), TEXT("07_Knock_Down/AS_Knock_Down_Start_Seq"), .45f}
	};
	for (const auto& Row : Responses)
	{
		if (Hero.Reactions.Moves.Contains(Row.Type)) continue;
		if (!Hero.Find(Row.ID))
		{
			auto* Clip = GhostCombatAssets::Locked(FString(TEXT("/Game/Katana/Animations/08_Hit/")) + Row.Clip);
			if (!Clip || Clip->GetNumberOfSampledKeys() < 3) return false;
			auto& M = Hero.Moves.AddDefaulted_GetRef();
			M.ID = Row.ID;
			M.Action = EGhostAction::Reaction;
			M.Animation = Clip;
			M.bAir = Row.Type == R::Launch;
			M.BlendIn = .016f;
			M.BlendOut = .08f;
			// Keep the forceful first beat, without extending the gameplay stun for the recovery tail.
			M.EndFrame = FMath::Min(Clip->GetNumberOfSampledKeys() - 1, FMath::RoundToInt(M.FPS() * Row.Seconds * 1.24f));
			M.Rate = M.EndFrame / (M.FPS() * Row.Seconds);
		}
		Hero.Reactions.Moves.Add(Row.Type, Row.ID);
	}
	Hero.Reactions.Moves.FindOrAdd(R::Air, Hero.AirHit);
	return true;
}

static bool Build(const TCHAR* Name, float Pursuit, std::initializer_list<FSlide> Slides, bool bHero = false)
{
	const FString Path = FString::Printf(TEXT("/Game/Combat/Data/DA_%sMoveSet.DA_%sMoveSet"), Name, Name);
	auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr, *Path);
	if (!Set) return false;
	const int32 Before = Set->Reactions.Moves.Num();
	if (bHero && !Directions(*Set)) return false;
	bool bChanged = Before != Set->Reactions.Moves.Num();
	if (Pursuit > 0.f && Set->PursuitLimit == 0.f)
	{
		Set->PursuitLimit = Pursuit;
		bChanged = true;
	}
	for (const FSlide& Row : Slides)
	{
		auto* Move = Set->Moves.FindByPredicate([&](const auto& M){ return M.ID == Row.Move; });
		if (!Move || Move->Hits.IsEmpty())
		{
			UE_LOG(LogTemp, Error, TEXT("Missing slide source %s"), *Row.Move.ToString());
			return false;
		}
		for (auto& H : Move->Hits)
		{
			if (H.LaunchSpeed > 0.f || H.Shape == EGhostHitShape::Shot) return false;
			auto& Response = H.Reaction;
			// Seed only untouched entries, including the three short V2 katana pushes.
			if (Response.PushDistance != Row.Legacy) continue;
			const bool bEarly = &H != &Move->Hits.Last();
			if (bEarly && Row.Earlier <= 0.f) continue;
			Response.PushDistance = bEarly ? Row.Earlier : Row.Distance;
			Response.PushSeconds = bEarly ? .1f : Row.Seconds;
			bChanged = true;
		}
	}
	TArray<FText> Errors;
	if (!Set->CheckMoves(Errors) || Set->PursuitLimit < 0.f)
	{
		for (const auto& Error : Errors) UE_LOG(LogTemp, Error, TEXT("%s"), *Error.ToString());
		return false;
	}
	return !bChanged || GhostCombatAssets::Save(Set);
}
}

bool GhostBuildReactions()
{
	using GhostGroundReactions::Build;
	return Build(TEXT("Katana"), 85.f, {
		{TEXT("Katana.Ground.Light01"), 28, .11f, 0, 12},
		{TEXT("Katana.Ground.Light02"), 38, .12f, 0, 16},
		{TEXT("Katana.Ground.Light03"), 48, .14f, 0, 22},
		{TEXT("Katana.Ground.Light04"), 185, .23f},
		{TEXT("Katana.Ground.Heavy"), 220, .26f},
		{TEXT("Katana.Ground.Finisher"), 170, .22f},
		{TEXT("Katana.Ground.Return"), 48, .14f},
		{TEXT("Katana.Ground.Rush"), 36, .12f},
		{TEXT("Katana.Ground.Draw"), 195, .23f},
		{TEXT("Katana.Ground.Cleave"), 300, .29f},
		{TEXT("Katana.Ground.CounterL"), 190, .23f},
		{TEXT("Katana.Ground.CounterR"), 190, .23f},
		{TEXT("Katana.Ground.Flurry"), 38, .12f, 3},
		{TEXT("Katana.Ground.DiagonalLand"), 190, .24f},
		{TEXT("Katana.Air.DiveLand"), 175, .22f}
	}, true) && Build(TEXT("Gauntlet"), 65.f, {
		{TEXT("Fist.JabL"), 22, .10f},
		{TEXT("Fist.JabR"), 30, .11f},
		{TEXT("Fist.Hook"), 40, .13f},
		{TEXT("Fist.Elbow"), 45, .14f},
		{TEXT("Fist.Barrage"), 38, .12f, 3},
		{TEXT("Fist.Rush"), 40, .13f, 4},
		{TEXT("Fist.Finish"), 155, .20f},
		{TEXT("Fist.Spin"), 175, .22f},
		{TEXT("Fist.Heavy"), 165, .21f},
		{TEXT("Fist.Knee"), 190, .23f},
		{TEXT("Fist.Breaker"), 320, .30f},
		{TEXT("Fist.Counter"), 205, .24f},
		{TEXT("Fist.Land"), 170, .23f},
		{TEXT("Fist.MeteorLand"), 210, .24f}
	}) && Build(TEXT("UnarmedEnemy"), 0.f, {
		{TEXT("Enemy.Punch"), 28, .12f}
	}) && Build(TEXT("Boss"), 0.f, {
		{TEXT("Boss.Swing"), 165, .21f},
		{TEXT("Boss.RunningSimple"), 195, .24f},
		{TEXT("Boss.HandAndSwordSwing"), 155, .21f, 3},
		{TEXT("Boss.SwingAndSlam"), 220, .26f, 4},
		{TEXT("Boss.RunningAOE"), 225, .26f},
		{TEXT("Boss.ChargedCombo"), 225, .26f, 4}
	});
}
