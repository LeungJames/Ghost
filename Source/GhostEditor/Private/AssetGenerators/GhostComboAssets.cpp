#include "GhostSkillBuilder.h"
#include "Feedback/GhostCombatPresentationProfile.h"

namespace GhostAxe
{
	UAnimSequence* Clip(const TCHAR* Key);
	bool Upgrade(UGhostMoveSetDataAsset& Set, bool& bDirty);
}

namespace GhostComboAssets
{
using namespace GhostSkillAssets;

enum class EGrip { Katana, Fist, Axe };

struct FRoute
{
	EGrip Grip;
	FName Lights[6];
	FName Pauses[4]; // after lights 3, 4, 5 and 6
	FName Power4;
	FName Power6;
	FName Landing;
	FName Rush;
	FName AirRush;
	FName AirLast;
};

static const FRoute Routes[] = {
	{ EGrip::Katana,
		{TEXT("Katana.Ground.Light01"), TEXT("Katana.Ground.Light02"), TEXT("Katana.Ground.Light03"),
		 TEXT("Katana.Ground.Light04"), TEXT("Katana.Ground.Light05"), TEXT("Katana.Ground.Light06")},
		{TEXT("Katana.Ground.ShortCut"), TEXT("Katana.Ground.Sweep"), TEXT("Katana.Ground.Pursuit"), TEXT("Katana.Ground.CloseCut")},
		TEXT("Katana.Ground.StrongCut"), TEXT("Katana.Ground.Cleave"), TEXT("Katana.Landing"),
		TEXT("Katana.Ground.Rush"), TEXT("Katana.Air.Thrust"), TEXT("Katana.Air.Light03") },
	{ EGrip::Fist,
		{TEXT("Fist.JabL"), TEXT("Fist.JabR"), TEXT("Fist.Hook"), TEXT("Fist.Spin"), TEXT("Fist.Light5"), TEXT("Fist.Light6")},
		{TEXT("Fist.LowSweep"), TEXT("Fist.Double"), TEXT("Fist.SideKick"), TEXT("Fist.Body")},
		TEXT("Fist.Power"), TEXT("Fist.Heavy"), TEXT("Fist.Landing"),
		TEXT("Fist.Rush"), TEXT("Fist.Air.Knee"), TEXT("Fist.Air3") },
	{ EGrip::Axe,
		{TEXT("Axe.Light1"), TEXT("Axe.Light2"), TEXT("Axe.Light3"), TEXT("Axe.Light4"), TEXT("Axe.Light5"), TEXT("Axe.Light6")},
		{TEXT("Axe.Reverse"), TEXT("Axe.Wheel"), TEXT("Axe.Haft"), TEXT("Axe.Press")},
		TEXT("Axe.Crush"), TEXT("Axe.Heavy"), TEXT("Axe.Landing"),
		TEXT("Axe.Rush"), NAME_None, NAME_None }
};

// All markers are absolute keys in the source clip. The runtime uses the same
// clock for the montage, the limb sweeps, the input windows and ignition.
struct FSlice
{
	int32 Start, End, Link;
	float Rate;
};

struct FContact
{
	int32 Start, End;
	float Damage, Poise;
	const TCHAR* Bone = TEXT("hand_r");
};

struct FGraph
{
	UGhostMoveSetDataAsset& Set;
	const FRoute& Route;
	bool& bDirty;

	FMove* Find(FName ID)
	{
		return Set.Moves.FindByPredicate([ID](const FMove& M) { return M.ID == ID; });
	}

	UAnimSequence* Animation(const TCHAR* Clip) const
	{
		if (Route.Grip == EGrip::Axe) return GhostAxe::Clip(Clip);
		if (Route.Grip == EGrip::Fist)
			return GhostCombatAssets::Locked(FString(TEXT("/Game/AnimationPacks/MartialArtsFightGame/Animations/")) + Clip);
		return GhostCombatAssets::Locked(FString(TEXT("/Game/Katana/Animations/02_Attack/")) + Clip + TEXT("_Seq"));
	}

	// Keep the grip's calibrated profiles, shake and material response without
	// inheriting the source move's root warp, attack branches or charge state.
	bool Add(FName ID, const TCHAR* Clip, FSlice Slice, std::initializer_list<FContact> Contacts,
		float Advance, float Push, float Tilt = 0.f, bool bReverse = false, bool bPower = false)
	{
		const bool bFist = Route.Grip == EGrip::Fist;
		const bool bAxe = Route.Grip == EGrip::Axe;
		// A matching name is not enough when recovering a partially upgraded set.
		// Keep authored timings, but never attach a ground exit to a different action.
		if (const auto* Old = Set.Find(ID))
		{
			const auto Shape = bFist ? EGhostHitShape::Fist : EGhostHitShape::Blade;
			if (!Old->bAir && Old->Action == E::Strike && Old->Animation && Old->Animation->bForceRootLock &&
				!Old->Animation->bEnableRootMotion && !Old->Hits.IsEmpty() &&
				!Old->Hits.ContainsByPredicate([Shape](const FHit& H) { return H.Shape != Shape; })) return true;
			UE_LOG(LogTemp, Error, TEXT("Cannot reuse incompatible combo move %s"), *ID.ToString());
			return false;
		}
		const auto* Source = Set.Find(bPower ? Route.Power6 : Route.Lights[1]);
		auto* Anim = Animation(Clip);
		if (!Source || Source->Hits.IsEmpty() || !Anim || !Anim->bForceRootLock || Anim->bEnableRootMotion ||
			Slice.End >= Anim->GetNumberOfSampledKeys())
		{
			UE_LOG(LogTemp, Error, TEXT("Cannot seed %s from %s (last requested frame %d)"), *ID.ToString(), Clip, Slice.End);
			return false;
		}
		FMove M;
		M.ID = ID;
		M.Animation = Anim;
		M.StartFrame = Slice.Start;
		M.EndFrame = Slice.End;
		M.DodgeFrom = M.LinkFrom = Slice.Link;
		M.Rate = Slice.Rate;
		M.DrawFrame = bFist ? -1 : Slice.Start;
		M.BufferSeconds = Source->BufferSeconds;
		M.ApproachGap = Source->ApproachGap;
		M.Distance = Advance;
		M.TravelSeconds = FMath::Clamp((Contacts.begin()->Start-Slice.Start)/(M.FPS()*M.Rate), .06f, .2f);
		M.BlendIn = FMath::Min(bAxe ? .065f : .05f, M.TravelSeconds*.55f);
		M.BlendOut = bAxe ? .13f : .1f;
		for (const FContact& K : Contacts)
		{
			const bool bFirst = M.Hits.IsEmpty();
			const bool bLast = M.Hits.Num()+1 == int32(Contacts.size());
			auto& H = M.Hits.Add_GetRef(Source->Hits[0]);
			H.Start = K.Start;
			H.End = K.End;
			H.Bone = K.Bone;
			H.Damage = K.Damage;
			H.PoiseDamage = K.Poise;
			H.Radius = bFist ? (bPower ? 33.f : 29.f) : bAxe ? (bPower ? 34.f : 30.f) : 20.f;
			H.bCanClash = bFirst;
			const bool bLeft = bFist ? H.Bone.ToString().EndsWith(TEXT("_l")) : (bFirst ? bReverse : !bReverse);
			H.SwingSide = bLeft ? -1.f : 1.f;
			H.Knockback = H.LaunchSpeed = 0.f;
			H.Reaction = { bPower ? R::Heavy : R::Medium, bLast ? Push : 3.f, bPower ? .15f : .1f };
			H.Wound = bAxe && bPower ? EGhostWoundAction::Apply : EGhostWoundAction::None;
			H.Modifier = nullptr;
			if (!bLast)
			{
				H.Presentation = Load<UGhostCombatPresentationProfile>(bFist
					? TEXT("/Game/Combat/Feedback/DA_GauntletRapid") : TEXT("/Game/Combat/Feedback/DA_AxeSpin"));
				if (!H.Presentation) return false;
			}
			if (H.Presentation) H.HitStop = H.Presentation->Cue.Stop;
		}
		auto& FX = M.Effects;
		if (!bFist)
		{
			FX.Start = FMath::Max(Slice.Start, M.Hits[0].Start-2);
			FX.End = FMath::Min(Slice.End, M.Hits.Last().End+2);
			FX.ArcTilt = Tilt;
			FX.bReverse = bReverse;
			FX.ReachScale = bAxe ? 1.14f : 1.16f;
			FX.TrailSeconds = bPower ? .16f : .105f;
			FX.Width = bPower ? 56.f : 41.f;
		}
		FX.Sound = Load<USoundBase>(bFist ? TEXT("/Game/Combat/Audio/S_Punch") :
			bAxe || bPower ? TEXT("/Game/Combat/Audio/S_SwingHeavy") : TEXT("/Game/Combat/Audio/S_SwingLight"));
		if (!FX.Sound) return false;
		FX.SoundFrame = FMath::Max(Slice.Start, M.Hits[0].Start-2);
		FX.Pitch = bPower ? .9f : 1.07f;
		if (Route.Grip == EGrip::Katana)
		{
			M.CommitFrame = FMath::Max(Slice.Start, M.Hits[0].Start-2);
			M.BeatFrame = FMath::Clamp(M.Hits.Last().End+FMath::RoundToInt(.106f*M.Rate*M.FPS()),
				M.Hits.Last().End, Slice.Link-1);
			M.bSpendAll = bPower;
		}
		Set.Moves.Add(MoveTemp(M));
		bDirty = true;
		return true;
	}

	bool Katana()
	{
		const auto& L = Route.Lights;
		const auto& P = Route.Pauses;
		// Keys 60..70 of All match 03_03_Start exactly. Include the first five
		// recovery keys for a real pause window, stopping before the loop cuts.
		return Add(L[4], TEXT("03_Combo_Attack_03/AS_Combo_Attack_03_All"), {60,75,70,.54f},
				{{66,69,17,7}}, 48, 12, -43) &&
			Add(L[5], TEXT("03_Combo_Attack_03/AS_Combo_Attack_03_03_End"), {0,31,16,.92f},
				{{6,10,21,9}}, 50, 16, 9, true) &&
			Add(P[0], TEXT("02_Combo_Attack_02/AS_Combo_Attack_02_01"), {2,28,17,.86f},
				{{10,14,21,10}}, 57, 16, 27, true) &&
			Add(P[1], TEXT("04_Combo_Attack_04/AS_Combo_Attack_04_02"), {54,82,72,.96f},
				{{61,68,24,12}}, 58, 18, -12) &&
			Add(P[2], TEXT("01_Combo_Attack_01/AS_Combo_Attack_02"), {11,36,26,.86f},
				{{17,22,22,10}}, 93, 14, 13, true) &&
			Add(P[3], TEXT("03_Combo_Attack_03/AS_Combo_Attack_03_02"), {14,34,24,.65f},
				{{16,20,20,9}}, 49, 12, 7, true) &&
			Add(Route.Power4, TEXT("01_Combo_Attack_01/AS_Combo_Attack_03"), {0,12,9,.38f},
				{{2,5,37,19}}, 62, 52, -66, false, true) &&
			Add(Route.Landing, TEXT("02_Combo_Attack_02/AS_Combo_Attack_02_03"), {0,9,8,.49f},
				{{4,7,19,8}}, 42, 12, 35, true);
	}

	bool Gauntlets()
	{
		const auto& L = Route.Lights;
		const auto& P = Route.Pauses;
		return Add(L[4], TEXT("Volume1/Volume1_combo"), {41,57,51,1.16f},
				{{46,50,14,8}}, 48, 10) &&
			Add(L[5], TEXT("Volume1/Volume1_MT_kick01"), {2,28,18,1.3f},
				{{10,16,20,10,TEXT("foot_l")}}, 50, 14) &&
			Add(P[0], TEXT("Volume1/Volume1_MT_Lowkick_R"), {3,25,17,1.25f},
				{{8,14,18,11,TEXT("foot_r")}}, 49, 12) &&
			Add(P[1], TEXT("Volume1/Volume1_jab_cross"), {1,24,17,1.25f},
				{{4,8,9,5,TEXT("hand_l")},{11,16,14,8}}, 61, 14) &&
			Add(P[2], TEXT("Volume1/Volume1_MT_Lowkick_L"), {4,23,17,1.16f},
				{{9,15,22,12,TEXT("foot_l")}}, 69, 14) &&
			Add(P[3], TEXT("Volume1/Volume1_combo"), {0,11,10,.98f},
				{{5,8,17,8}}, 50, 11) &&
			Add(Route.Power4, TEXT("Volume2/attacks_combo6"), {35,53,49,.83f},
				{{38,46,33,19}}, 70, 42, 0, false, true) &&
			Add(Route.Landing, TEXT("Volume2/attacks_Lower_punch1"), {0,13,10,1.12f},
				{{3,8,16,8,TEXT("hand_l")}}, 46, 10);
	}

	bool Axe()
	{
		const auto& L = Route.Lights;
		const auto& P = Route.Pauses;
		return Add(L[4], TEXT("Combo04_1"), {8,49,37,1.35f},
				{{28,33,20,9}}, 38, 16, 58) &&
			Add(L[5], TEXT("Combo03_1"), {5,64,45,1.45f},
				{{31,36,25,11}}, 48, 20, -38) &&
			Add(P[0], TEXT("Combo04_2"), {3,40,25,1.14f},
				{{12,19,23,11}}, 46, 18, 3, true) &&
			Add(P[1], TEXT("Skill01_WhirlWind"), {51,94,82,1.31f},
				{{62,67,11,5},{72,78,16,8}}, 59, 20, 7, true) &&
			Add(P[2], TEXT("Combo02_2"), {98,127,119,1.19f},
				{{107,114,19,13}}, 47, 15, 73) &&
			Add(P[3], TEXT("Combo03_2"), {7,36,25,1.04f},
				{{14,21,22,10}}, 55, 16, -13) &&
			Add(Route.Power4, TEXT("Combo05_2"), {29,57,51,.94f},
				{{40,45,39,21}}, 53, 61, -78, false, true) &&
			Add(Route.Landing, TEXT("Combo03_3"), {13,23,20,.48f},
				{{15,19,22,10}}, 38, 16, -29);
	}

	// Preserve the original linkage and authored timing on existing moves.
	// A pause occupies the tail of the light window, leaving the first part
	// accessible for a regular chain even on the short fifth cut.
	bool Link(FName From, C Command, FName Next, T Technique = T::Normal)
	{
		auto* M = Find(From);
		if (!M || !Set.Find(Next) || M->LinkFrom < M->StartFrame)
		{
			UE_LOG(LogTemp, Error, TEXT("Invalid combo link %s -> %s"), *From.ToString(), *Next.ToString());
			return false;
		}
		int32 Start = M->LinkFrom;
		int32 End = M->EndFrame;
		const FGhostBranch* Present = nullptr;
		for (const auto& Existing : M->Branches)
		{
			if (Existing.Command != Command) continue;
			if (Existing.Technique == Technique)
			{
				if (Present || Existing.Next != Next)
				{
					UE_LOG(LogTemp, Error, TEXT("Conflicting combo link on %s, expected %s"), *From.ToString(), *Next.ToString());
					return false;
				}
				Present = &Existing;
			}
			if (Existing.Technique == T::Normal)
			{
				Start = Existing.Start;
				End = Existing.End;
			}
		}
		if (Present)
		{
			if (Technique != T::Pause || (Start < Present->Start && Present->End <= End)) return true;
			UE_LOG(LogTemp, Error, TEXT("Incompatible pause window on %s"), *From.ToString());
			return false;
		}
		if (Technique == T::Pause)
		{
			const int32 Width = FMath::Max(3, FMath::RoundToInt(.12f*M->FPS()*M->Rate));
			Start = FMath::Max(Start+2, End-Width+1);
			if (Start >= End) return false;
		}
		auto& B = M->Branches.AddDefaulted_GetRef();
		B.Command = Command;
		B.Technique = Technique;
		B.Priority = Technique == T::Pause ? 10 : 0;
		B.Next = Next;
		B.Start = Start;
		B.End = End;
		bDirty = true;
		return true;
	}

	// The original fourth blow had both a large ground slide and a legacy
	// airborne knockback. Retire both, without changing four-hit poise totals.
	void Light(FMove& M, uint8 Beat)
	{
		// Retire the old ender's long recovery. Keep its heavy weight and late pause window.
		if (Route.Grip == EGrip::Axe && Beat == 4 && M.LinkFrom == 65)
		{
			M.LinkFrom = 52;
			for (auto& B : M.Branches)
				if (B.Technique == T::Normal && B.Start == 65) B.Start = M.LinkFrom;
			bDirty = true;
		}
		if (M.GroundBeat == Beat) return;
		if (!M.GroundBeat && Beat <= 4)
		{
			const auto& Reference = Set.Find(Route.Lights[1])->Hits[0];
			for (auto& H : M.Hits)
			{
				H.Knockback = 0.f;
				H.Reaction.PushDistance = FMath::Min(H.Reaction.PushDistance, 10.f + Beat*2.f);
				H.Reaction.PushSeconds = .1f;
				if (Beat != 4) continue;
				H.Reaction.Type = R::Medium;
				H.Presentation = Reference.Presentation;
				H.Impact = Reference.Impact;
				H.Modifier = nullptr;
				H.HitStop = H.Presentation ? H.Presentation->Cue.Stop : Reference.HitStop;
				H.ShakeScale = Reference.ShakeScale;
			}
		}
		M.GroundBeat = Beat;
		bDirty = true;
	}

	bool Install()
	{
		if (!Set.LandingLight.IsNone() && Set.LandingLight != Route.Landing)
		{
			UE_LOG(LogTemp, Error, TEXT("Unexpected landing light %s on %s"), *Set.LandingLight.ToString(), *Set.GetName());
			return false;
		}
		if (Route.Grip == EGrip::Katana ? !Katana() : Route.Grip == EGrip::Fist ? !Gauntlets() : !Axe()) return false;
		if (Route.Grip == EGrip::Axe && !GhostAxe::Upgrade(Set, bDirty)) return false;
		const auto& L = Route.Lights;
		const auto& P = Route.Pauses;
		for (int32 I=0; I<6; ++I)
		{
			const auto* M = Set.Find(L[I]);
			if (!M || M->Hits.IsEmpty()) return false;
		}
		for (int32 I=0; I<6; ++I)
		{
			Light(*Find(L[I]), uint8(I+1));
			if (!Link(L[I], C::Light, L[(I+1)%6])) return false;
			if (I >= 2 && !Link(L[I], C::Light, P[I-2], T::Pause)) return false;
		}
		if (!Link(L[3], C::Heavy, Route.Power4) || !Link(L[4], C::Heavy, Set.Launcher) ||
			!Link(L[5], C::Heavy, Route.Power6)) return false;

		// Delayed techniques replace the next beat, and can either return to
		// the chain or take its corresponding heavy exit. The close follow-up
		// after six returns directly to the fixed opener.
		const FName Resume[] = { L[4], L[5], L[0], L[0] };
		const FName Heavy[] = { Route.Power4, Set.Launcher, Route.Power6, Route.Power6 };
		for (int32 I=0; I<4; ++I)
			if (!Link(P[I], C::Light, Resume[I]) || !Link(P[I], C::Heavy, Heavy[I])) return false;

		if (Route.Grip == EGrip::Katana)
		{
			auto* Finish = Find(TEXT("Katana.Ground.Finisher"));
			if (!Finish || Finish->Hits.IsEmpty()) return false;
			auto& Hit = Finish->Hits.Last();
			if (Hit.Reaction.PushDistance == 170.f || Hit.Knockback == 500.f)
			{
				Hit.Knockback = 0.f;
				Hit.Reaction.PushDistance = 35.f;
				Hit.Reaction.PushSeconds = .13f;
				bDirty = true;
			}
			if (!Link(Finish->ID, C::Light, P[2]) ||
				!Link(TEXT("Katana.Ground.Flurry"), C::Light, P[1]) ||
				!Link(TEXT("Katana.Ground.Flurry"), C::Heavy, Route.Power6)) return false;
		}
		else if (Route.Grip == EGrip::Fist)
		{
			if (!Link(TEXT("Fist.Barrage"), C::Light, P[2])) return false;
		}
		// Axe.Whirl already returns to Axe.Light4, retaining its charge exit.
		if ((!Route.AirLast.IsNone() && !Link(Route.AirLast, C::Light, Set.AirLight)) || !Link(Route.Landing, C::Light, Set.GroundLight))
			return false;
		if (Set.LandingLight.IsNone())
		{
			Set.LandingLight = Route.Landing;
			bDirty = true;
		}

		// Both Rush exits need a connection, including the original Axe.Rush
		// branches already serialized on disk. A manual dive remains available.
		for (auto& M : Set.Moves)
		{
			if (M.Action != E::Strike && M.Action != E::AirStrike) continue;
			for (auto& B : M.Branches)
			{
				if ((B.Command != C::Light && B.Command != C::Heavy) ||
					(B.Technique != T::Normal && B.Technique != T::Pause)) continue;
				const bool bNeedHit = M.ID == Route.Rush || (M.ID == Route.AirRush && B.Command == C::Light);
				if (B.bRequireHit == bNeedHit) continue;
				B.bRequireHit = bNeedHit;
				bDirty = true;
			}
		}
		return true;
	}
};
}

bool ApplyGhostComboMoves(UGhostMoveSetDataAsset& Set, bool& bDirty)
{
	for (const auto& Route : GhostComboAssets::Routes)
	{
		if (Set.GroundLight != Route.Lights[0]) continue;
		GhostComboAssets::FGraph Graph{Set, Route, bDirty};
		return Graph.Install();
	}
	return true;
}
