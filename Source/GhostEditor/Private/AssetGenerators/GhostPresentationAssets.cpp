#include "Combat/Data/GhostMoveSetDataAsset.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

bool GhostBuildImpactLayers(UGhostCombatPresentationProfile& Profile);

namespace GhostPresentationAssets
{
	using W = EGhostWeaponFeel;

	// Names are only used for seeding. Gameplay reads the profile on the actual hit window.
	static FString Seed(W Weapon, const FGhostMoveDefinition& Move, int32 Index, FGhostPresentationCue& Cue, float& Side)
	{
		const auto& H = Move.Hits[Index];
		const FString ID = Move.ID.ToString();
		const bool bFist = Weapon == W::Fist;
		Cue.Weapon = Weapon;
		auto Tune = [&](float Stop, float Zoom, float Shake, float Force, float Rumble)
		{
			Cue.Stop = Stop;
			Cue.FOV = Zoom;
			Cue.Shake = Shake;
			Cue.Strength = Force;
			Cue.Rumble = Rumble;
			Cue.FlashSeconds = FMath::Clamp(Stop, .04f, .105f);
		};
		Side = H.Bone.ToString().EndsWith(TEXT("_l")) || Move.Effects.bReverse ||
			ID.EndsWith(TEXT("Light02")) || ID.EndsWith(TEXT("CounterL")) ? -1.f : 1.f;
		if (Weapon == W::Gun)
		{
			Tune(0.f, -.48f, .26f, .55f, .21f);
			return TEXT("Shot");
		}
		if (Weapon == W::Boss || Weapon == W::Enemy)
		{
			Cue.bSlam = H.Shape == EGhostHitShape::Impact;
			Cue.bLaunch = H.LaunchSpeed > 0;
			Cue.bHeavy = Weapon == W::Boss;
			Cue.Tint = FLinearColor(1,.034f,.009f);
			Tune(Cue.bSlam ? .108f : Cue.bHeavy ? .078f : .05f, Cue.bHeavy ? 4.f : 2.f,
				Cue.bHeavy ? 1.16f : .54f, Cue.bHeavy ? 1.3f : .8f, Cue.bHeavy ? .78f : .32f);
			return Cue.bSlam ? TEXT("Quake") : Cue.bLaunch ? TEXT("Lift") : TEXT("Hit");
		}
		if (bFist) Cue.Tint = FLinearColor(1,.012f,.003f);
		Cue.bSlam = Move.Action == EGhostAction::DiveLand;
		Cue.bLaunch = Move.Action == EGhostAction::Launcher;
		Cue.bCounter = ID.Contains(TEXT(".Counter"));
		Cue.bCharged = ID == TEXT("Fist.Breaker");
		Cue.bHeavy = Cue.bCounter || Cue.bCharged || Cue.bSlam || ID.EndsWith(TEXT(".Heavy")) ||
			ID.EndsWith(TEXT(".Finisher")) || ID == TEXT("Katana.Ground.Cleave") ||
			ID == TEXT("Katana.Ground.Draw") || ID == TEXT("Fist.Knee") || ID == TEXT("Fist.Finish");
		if (Cue.bHeavy)
		{
			Cue.SlowRate = Cue.bCharged ? .40f : Cue.bSlam || Cue.bCounter ? .55f : .65f;
			Cue.SlowSeconds = Cue.bCharged ? .16f : Cue.bSlam ? .14f : Cue.bCounter ? .13f : .1f;
			if (Cue.bCharged) Tune(.145f,-10,1.65f,1.9f,.98f);
			else if (Cue.bSlam) Tune(.13f,-8,1.45f,1.7f,.9f);
			else if (bFist) Tune(.108f,-7,1.25f,1.55f,.8f);
			else Tune(.10f,-6,1.05f,1.45f,.69f);
			return Cue.bCharged ? TEXT("Breaker") : Cue.bSlam ? TEXT("Slam") : Cue.bCounter ? TEXT("Counter") : TEXT("Heavy");
		}
		if (Cue.bLaunch)
		{
			Tune(.075f,-3, .84f, 1.2f, .55f);
			return TEXT("Launch");
		}
		if (Move.Hits.Num() > 1)
		{
			Side = Index % 2 ? -1.f : 1.f;
			Cue.bRapid = Index + 1 < Move.Hits.Num();
			if (Cue.bRapid)
			{
				Tune(.016f,-1,.32f,.65f,.2f);
				return TEXT("Rapid");
			}
		}
		if (Move.Hits.Num() > 1 || ID.EndsWith(TEXT("Light04")) || ID == TEXT("Fist.Spin"))
		{
			Tune(.078f, -4, .85f, 1.35f, .61f);
			return TEXT("Last");
		}
		if (bFist) Tune(.062f,-3,.72f,1,.5f);
		else Tune(.05f,-2,.52f,1,.32f);
		return TEXT("Light");
	}

	static bool Install(const FString& Label, W Weapon)
	{
		const FString Name = TEXT("DA_") + Label + TEXT("MoveSet");
		const FString Path = TEXT("/Game/Combat/Data/") + Name + TEXT(".") + Name;
		auto* Set = LoadObject<UGhostMoveSetDataAsset>(nullptr,*Path);
		if (!Set) return false;
		bool bModified = false;
		TMap<FString, UGhostCombatPresentationProfile*> Profiles;
		for (auto& Move : Set->Moves)
		{
			for (int32 I=0; I<Move.Hits.Num(); ++I)
			{
				auto& Hit = Move.Hits[I];
				if (Hit.Presentation)
				{
					if (!GhostBuildImpactLayers(*Hit.Presentation)) return false;
					continue;
				}
				FGhostPresentationCue Cue;
				float Side;
				const FString Tag = Seed(Weapon,Move,I,Cue,Side);
				auto*& Profile = Profiles.FindOrAdd(Tag);
				if (!Profile)
				{
					const FString AssetName = TEXT("DA_") + Label + Tag;
					const FString Package = TEXT("/Game/Combat/Feedback/") + AssetName;
					if (FPackageName::DoesPackageExist(Package))
						Profile = LoadObject<UGhostCombatPresentationProfile>(nullptr,*(Package + TEXT(".") + AssetName));
					else
					{
						Profile = NewObject<UGhostCombatPresentationProfile>(CreatePackage(*Package), FName(*AssetName),
							RF_Public | RF_Standalone | RF_Transactional);
						Profile->Cue = Cue;
						if (!GhostCombatAssets::Save(Profile)) return false;
					}
					if (!Profile || !GhostBuildImpactLayers(*Profile)) return false;
				}
				Hit.Presentation = Profile;
				if (Hit.SwingSide == 0.f) Hit.SwingSide = Side;
				bModified = true;
			}
		}
		return !bModified || GhostCombatAssets::Save(Set);
	}
}

bool GhostBuildScreenFX();
bool GhostBuildReactions();

bool BuildGhostPresentation()
{
	using namespace GhostPresentationAssets;
	return Install(TEXT("Katana"),W::Katana) && Install(TEXT("Gauntlet"),W::Fist)
		&& Install(TEXT("DualGun"),W::Gun) && Install(TEXT("Boss"),W::Boss)
		&& Install(TEXT("UnarmedEnemy"),W::Enemy) && GhostBuildScreenFX() && GhostBuildReactions();
}
