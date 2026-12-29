#include "GhostSkillBuilder.h"
#include "Engine/StaticMesh.h"
#include "Feedback/GhostCombatPresentationProfile.h"

namespace GhostOrbitMoves
{
using namespace GhostSkillAssets;
using Path = EGhostOrbitPath;
using Profile = UGhostCombatPresentationProfile;

enum class EBeat { Send, Rapid, Recall, Lift, Crush, Counter, Slam, Bolt };

static Profile* Feedback(EBeat Beat, const TCHAR* Label, float Stop, float Zoom, float Shake, float Strength)
{
	const FString Name = FString(TEXT("DA_Orbit")) + Label;
	const FString Package = TEXT("/Game/Combat/Feedback/") + Name;
	if (FPackageName::DoesPackageExist(Package)) return Load<Profile>(Package);
	auto* P = NewObject<Profile>(CreatePackage(*Package), FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
	auto& Cue = P->Cue;
	Cue.Weapon = EGhostWeaponFeel::Orbit;
	Cue.Stop = Stop;
	Cue.FOV = Zoom;
	Cue.Shake = Shake;
	Cue.Strength = Strength;
	Cue.FlashSeconds = FMath::Clamp(Stop, .038f, .096f);
	Cue.Rumble = FMath::Clamp(.14f + 5.8f * Stop, .14f, .82f);
	Cue.bRapid = Beat == EBeat::Rapid || Beat == EBeat::Bolt;
	Cue.bLaunch = Beat == EBeat::Lift;
	Cue.bSlam = Beat == EBeat::Slam;
	Cue.bCounter = Beat == EBeat::Counter;
	Cue.bHeavy = Stop >= .10f;
	Cue.Tint = Beat == EBeat::Send || Cue.bRapid ? FLinearColor(.57f,.27f,1.f) : FLinearColor(.86f,.76f,1.f);
	if (Cue.bHeavy)
	{
		Cue.SlowRate = .57f;
		Cue.SlowSeconds = .115f;
	}
	P->TransientLayer = Load<USoundBase>(Beat == EBeat::Bolt ? TEXT("/Game/Combat/Audio/S_ArcaneHit") :
		Cue.bHeavy ? TEXT("/Game/Combat/Audio/S_ClashShatter") : TEXT("/Game/Combat/Audio/S_Edge"));
	P->TailLayer = Load<USoundBase>(Cue.bHeavy ? TEXT("/Game/Combat/Audio/S_SubImpact") : TEXT("/Game/Combat/Audio/S_Crystal"));
	P->ArmorLayer = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_Plate"));
	P->BreakLayer = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_ClashShatter"));
	if (!P->TransientLayer || !P->TailLayer || !P->ArmorLayer || !P->BreakLayer) return nullptr;
	return GhostCombatAssets::Save(P) ? P : nullptr;
}

struct FFeedback
{
	Profile* Send = Feedback(EBeat::Send, TEXT("Send"), .04f, -1.8f, .45f, .89f);
	Profile* Rapid = Feedback(EBeat::Rapid, TEXT("Rapid"), .017f, -.85f, .26f, .61f);
	Profile* Recall = Feedback(EBeat::Recall, TEXT("Recall"), .07f, -3.6f, .69f, 1.08f);
	Profile* Lift = Feedback(EBeat::Lift, TEXT("Lift"), .07f, -3.8f, .74f, 1.14f);
	Profile* Crush = Feedback(EBeat::Crush, TEXT("Crush"), .11f, -6.6f, 1.08f, 1.39f);
	Profile* Counter = Feedback(EBeat::Counter, TEXT("Counter"), .11f, -7.f, 1.13f, 1.45f);
	Profile* Slam = Feedback(EBeat::Slam, TEXT("Slam"), .11f, -7.4f, 1.19f, 1.48f);
	Profile* Bolt = Feedback(EBeat::Bolt, TEXT("Bolt"), 0.f, -.65f, .16f, .47f);

	bool Ready() const { return Send && Rapid && Recall && Lift && Crush && Counter && Slam && Bolt; }
};

static UAnimSequence* Witch(const TCHAR* Clip)
{
	const FString Existing = FString(TEXT("/Game/Combat/Animations/AS_Arcane_")) + Clip;
	if (FPackageName::DoesPackageExist(Existing)) return Load<UAnimSequence>(Existing);
	return GhostCombatAssets::Locked(FString(TEXT("/Game/AnimationPacks/Witch_Animation_Set/Animations/")) + Clip);
}

struct FTree
{
	FBuilder B;
	FFeedback FX;
	explicit FTree(UGhostMoveSetDataAsset& Set) : B(Set) {}

	FMove* Move(FName ID, const TCHAR* Clip, int32 First, int32 Last, int32 Link, float Rate,
		E Action = E::Strike, bool bAir = false)
	{
		auto* M = B.Add(ID, Action, bAir, First, Last, Link, Rate);
		if (M) M->Animation = Witch(Clip);
		return M;
	}

	FHit& Blade(FMove& M, Path Route, int32 First, int32 Last, int32 Damage, int32 Poise,
		Profile* P, bool bGravityBurst = false)
	{
		const auto& Cue = P->Cue;
		if (M.Hits.IsEmpty())
			B.Sound(M, Cue.bHeavy ? TEXT("Compression") : bGravityBurst ? TEXT("ArcaneCast") : TEXT("SwingLight"),
				First - 2, Cue.bHeavy ? .98f : 1.18f);
		auto& H = B.Hit(M, First, Last, Damage, Poise, Cue.Stop,
			Cue.bLaunch ? TEXT("Launch") : Cue.bHeavy ? TEXT("Heavy") : TEXT("Light"));
		H.Shape = EGhostHitShape::OrbitBlade;
		H.Orbit = Route;
		H.bGravityBurst = bGravityBurst;
		H.bCanClash = M.Hits.Num() == 1 && !M.bUninterruptible && M.Action != E::DiveStart;
		H.bCanBeClashed = false;
		H.Presentation = P;
		H.Radius = Cue.bHeavy ? 35.f : 27.f;
		H.Stun = Cue.bRapid ? .18f : Cue.bHeavy ? .52f : .35f;
		H.SwingSide = Route == Path::Cross || Route == Path::Recall ? -.8f : .72f;
		return H;
	}

	void Bolt(FMove& M, int32 Frame, int32 Damage, bool bWave = false)
	{
		if (M.Hits.IsEmpty()) B.Sound(M, TEXT("ArcaneCast"), Frame - 3, bWave ? .85f : 1.14f);
		auto* P = bWave ? FX.Crush : FX.Bolt;
		auto& H = B.Hit(M, Frame, Frame, Damage, bWave ? 17 : 1, P->Cue.Stop, bWave ? TEXT("Heavy") : TEXT("Light"));
		H.Shape = EGhostHitShape::Spell;
		H.Spell = EGhostSpell::Bolt;
		H.bCanClash = H.bCanBeClashed = false;
		H.bLowStagger = !bWave;
		H.ProjectileSpeed = bWave ? 3150.f : 2800.f;
		H.Radius = bWave ? 22.f : 13.f;
		H.Presentation = P;
		H.Stun = bWave ? .42f : .1f;
	}

	void Chain(FName ID, int32 First, int32 Last, FName Light, FName Heavy)
	{
		B.Branch(ID, C::Light, Light, First, Last);
		B.Branch(ID, C::Heavy, Heavy, First, Last);
	}
};

static bool Equipment(UGhostMoveSetDataAsset& Set, FTree& Tree)
{
	if (Set.Find(TEXT("Orbit.Light1"))) return true;
	const auto* Staff = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_MageMoveSet"));
	auto* Wand = Load<UStaticMesh>(TEXT("/Game/AnimationPacks/Witch_Animation_Set/Weapon/SM_Wand"));
	if (!Staff || !Staff->Idle || !Wand) return false;
	Set.DisplayName = TEXT("ORBIT");
	Set.GroundLight = TEXT("Orbit.Light1");
	Set.GroundHeavy = TEXT("Orbit.Charge");
	Set.AirLight = TEXT("Orbit.Air1");
	Set.AirHeavy = TEXT("Orbit.Dive");
	Set.GroundFire = TEXT("Orbit.Fire");
	Set.AirFire = TEXT("Orbit.AirFire");
	Set.Idle = Staff->Idle;
	Set.Walk = Staff->Walk;
	Set.Run = Staff->Run;
	Set.PerfectDodge = Staff->PerfectDodge;
	Set.PerfectClash = Staff->PerfectClash;
	Set.CommandTiming = Staff->CommandTiming;
	Set.Style = Staff->Style;
	Set.Style.Draw = Set.Style.Sheathe = nullptr;
	Set.Style.Tint = FLinearColor(.75f,.51f,1.f);
	Set.Reactions = Staff->Reactions;
	Set.GroundHit = Staff->GroundHit;
	Set.AirHit = Staff->AirHit;
	for (const auto& M : Staff->Moves)
		if (M.Action == E::Reaction && !Set.Find(M.ID)) Set.Moves.Add(M);
	// SM_Wand is 14.43 cm long along local +Z, with the pivot at the butt.
	Set.Parts.SetNum(1);
	Set.Parts[0].Mesh = Wand;
	Set.Parts[0].Bone = TEXT("hand_r");
	Set.Parts[0].Offset = FTransform(FRotator::ZeroRotator, FVector(-8,4,-9), FVector(4.5f,4.5f,3.8f));
	for (bool bAir : {false, true})
	{
		auto& Directions = bAir ? Set.AirDodges : Set.GroundDodges;
		Directions.Reset();
		for (const TCHAR* Dir : {TEXT("front"),TEXT("right"),TEXT("right"),TEXT("right"),
			TEXT("back"),TEXT("left"),TEXT("left"),TEXT("left")})
		{
			const FName ID(*(FString(bAir ? TEXT("Orbit.AirDodge.") : TEXT("Orbit.Dodge.")) + Dir));
			if (auto* M = Tree.Move(ID, *(FString(TEXT("avoid_"))+Dir), 0, 19, 15, 1.4f, E::Dodge, bAir))
			{
				M->Distance = bAir ? 250.f : 310.f;
				M->TravelSeconds = .26f;
				M->InvulnerableSeconds = .18f;
				M->Effects.bEcho = true;
				Tree.B.Sound(*M, TEXT("Dodge"), 0, 1.16f);
			}
			Directions.Add(ID);
		}
	}
	return true;
}

static void Ground(FTree& Tree)
{
	auto& B = Tree.B;
	const auto& FX = Tree.FX;
	const FName One(TEXT("Orbit.Light1")), Two(TEXT("Orbit.Light2")), Three(TEXT("Orbit.Light3")), Full(TEXT("Orbit.Light4"));
	const FName Quick(TEXT("Orbit.Quick")), Lift(TEXT("Orbit.Lift")), Eclipse(TEXT("Orbit.Eclipse"));
	const FName Guard(TEXT("Orbit.Guard")), Barrage(TEXT("Orbit.Barrage"));
	// The primary motion peaks of Witch 14, 17, 10 and 18 occur near keys 9, 15, 40 and 21.
	if (auto* M = Tree.Move(One, TEXT("skill14"), 3, 29, 15, 1.42f))
		Tree.Blade(*M, Path::Send, 7, 14, 11, 3, FX.Send);
	if (auto* M = Tree.Move(Two, TEXT("skill17"), 6, 32, 19, 1.38f))
		Tree.Blade(*M, Path::Cross, 11, 18, 13, 4, FX.Send);
	if (auto* M = Tree.Move(Three, TEXT("skill10"), 28, 56, 46, 1.48f))
		Tree.Blade(*M, Path::Wheel, 34, 45, 15, 5, FX.Send);
	if (auto* M = Tree.Move(Full, TEXT("skill18"), 10, 40, 30, 1.38f))
		Tree.Blade(*M, Path::Split, 18, 26, 22, 11, FX.Crush).Reaction = {R::Heavy, 85.f, .16f};
	Tree.Chain(One, 15, 26, Two, Quick);
	Tree.Chain(Two, 19, 29, Three, Lift);
	Tree.Chain(Three, 46, 54, Full, Eclipse);
	B.Branch(One, C::Light, Guard, 22, 26, T::Pause);
	B.Branch(Two, C::Light, Barrage, 25, 29, T::Pause);
	if (auto* M = Tree.Move(Guard, TEXT("skill11"), 58, 89, 80, 1.42f))
		Tree.Blade(*M, Path::Guard, 65, 78, 20, 9, FX.Recall).Reaction = {R::Medium, 88.f, .18f};
	if (auto* M = Tree.Move(Barrage, TEXT("skill11"), 80, 116, 109, 1.52f))
	{
		Tree.Blade(*M, Path::Cross, 88, 93, 7, 2, FX.Rapid);
		Tree.Blade(*M, Path::Split, 95, 100, 7, 2, FX.Rapid);
		Tree.Blade(*M, Path::Cross, 102, 107, 14, 5, FX.Send);
	}
	if (auto* M = Tree.Move(Quick, TEXT("skill17"), 10, 29, 21, 1.65f))
		Tree.Blade(*M, Path::Recall, 13, 19, 18, 7, FX.Recall, true);
	if (auto* M = Tree.Move(Lift, TEXT("skill8"), 30, 57, 46, 1.4f, E::Launcher))
	{
		M->FollowUp = TEXT("Orbit.Rise");
		Tree.Blade(*M, Path::Lift, 36, 43, 19, 8, FX.Lift, true).LaunchSpeed = 820.f;
	}
	if (auto* M = Tree.Move(Eclipse, TEXT("skill19"), 14, 47, 36, 1.42f))
	{
		Tree.Blade(*M, Path::Split, 20, 24, 9, 4, FX.Send);
		Tree.Blade(*M, Path::Crush, 26, 33, 25, 14, FX.Crush, true).Reaction = {R::Heavy, 115.f, .19f};
	}
}

static void Techniques(FTree& Tree)
{
	auto& B = Tree.B;
	const auto& FX = Tree.FX;
	const FName Recall(TEXT("Orbit.Recall")), Crush(TEXT("Orbit.Crush"));
	const FName Rush(TEXT("Orbit.Rush")), Reversal(TEXT("Orbit.Reversal")), Counter(TEXT("Orbit.Counter"));
	if (auto* M = Tree.Move(TEXT("Orbit.Charge"), TEXT("skill_casting_start"), 0, 24, -1, 1.f, E::Charge))
	{
		M->DodgeFrom = 0;
		M->TapMove = Recall;
		M->FollowUp = Crush;
		if (M->FPS() > 0.f) M->Rate = float(M->EndFrame - M->StartFrame) / (.65f * M->FPS());
		B.Sound(*M, TEXT("Rise"), 0, 1.21f);
	}
	if (auto* M = Tree.Move(Recall, TEXT("skill10"), 31, 55, 46, 1.46f))
		Tree.Blade(*M, Path::Recall, 36, 44, 22, 9, FX.Recall, true);
	if (auto* M = Tree.Move(Crush, TEXT("skill18"), 43, 76, 63, 1.32f))
		Tree.Blade(*M, Path::Crush, 51, 60, 40, 24, FX.Crush, true).Reaction = {R::Heavy, 155.f, .23f};
	if (auto* M = Tree.Move(Rush, TEXT("skill20"), 0, 32, 17, 1.39f))
	{
		M->Distance = 360.f;
		M->TravelSeconds = .21f;
		M->ApproachGap = 110.f;
		M->Effects.bEcho = true;
		Tree.Blade(*M, Path::Send, 5, 15, 16, 6, FX.Send);
	}
	Tree.Chain(Rush, 17, 30, TEXT("Orbit.Light2"), TEXT("Orbit.Quick"));
	B.Entry(T::ForwardForward, C::Light, false, Rush);
	if (auto* M = Tree.Move(Reversal, TEXT("skill19"), 6, 45, 33, 1.42f))
	{
		M->RetreatDistance = 110.f;
		M->TravelDelay = .19f;
		M->Distance = 255.f;
		M->TravelSeconds = .21f;
		M->ApproachGap = 92.f;
		M->Effects.bEcho = true;
		Tree.Blade(*M, Path::Surge, 12, 20, 9, 3, FX.Send);
		Tree.Blade(*M, Path::Recall, 23, 30, 20, 10, FX.Recall, true);
	}
	B.Entry(T::BackForward, C::Heavy, false, Reversal);
	if (auto* M = Tree.Move(Counter, TEXT("skill11"), 59, 91, -1, 1.52f))
	{
		M->bUninterruptible = true;
		Tree.Blade(*M, Path::Surge, 62, 68, 12, 5, FX.Send);
		Tree.Blade(*M, Path::Crush, 70, 77, 30, 16, FX.Counter);
	}
	B.Entry(T::Counter, C::Heavy, false, Counter);
}

static void Air(FTree& Tree)
{
	auto& B = Tree.B;
	const auto& FX = Tree.FX;
	const FName Rise(TEXT("Orbit.Rise")), One(TEXT("Orbit.Air1")), Two(TEXT("Orbit.Air2")), Three(TEXT("Orbit.Air3"));
	const FName Split(TEXT("Orbit.AirSplit")), Leap(TEXT("Orbit.Leap")), Dive(TEXT("Orbit.Dive"));
	if (auto* M = Tree.Move(Rise, TEXT("skill20"), 1, 25, 9, 1.45f, E::Rise, true))
	{
		M->Distance = 465.f;
		M->TravelSeconds = .22f;
		M->Effects.bEcho = true;
	}
	if (auto* M = Tree.Move(One, TEXT("skill14"), 4, 26, 14, 1.45f, E::AirStrike, true))
		Tree.Blade(*M, Path::Send, 7, 13, 11, 3, FX.Send);
	if (auto* M = Tree.Move(Two, TEXT("skill17"), 8, 29, 19, 1.5f, E::AirStrike, true))
		Tree.Blade(*M, Path::Cross, 12, 18, 13, 4, FX.Send);
	if (auto* M = Tree.Move(Three, TEXT("skill18"), 14, 34, 26, 1.55f, E::AirStrike, true))
		Tree.Blade(*M, Path::Split, 18, 25, 18, 7, FX.Recall);
	if (auto* M = Tree.Move(Split, TEXT("skill19"), 18, 41, 33, 1.55f, E::AirStrike, true))
	{
		Tree.Blade(*M, Path::Cross, 21, 25, 8, 2, FX.Rapid);
		Tree.Blade(*M, Path::Split, 27, 32, 11, 4, FX.Send);
	}
	if (auto* M = Tree.Move(Leap, TEXT("skill2"), 4, 29, 19, 1.5f, E::AirStrike, true))
	{
		M->Distance = 310.f;
		M->TravelSeconds = .21f;
		M->Effects.bEcho = true;
		Tree.Blade(*M, Path::Send, 9, 17, 16, 5, FX.Send);
	}
	Tree.Chain(Rise, 9, 23, One, Dive);
	Tree.Chain(One, 14, 23, Two, Dive);
	Tree.Chain(Two, 19, 28, Three, Dive);
	Tree.Chain(Split, 33, 40, Three, Dive);
	Tree.Chain(Leap, 19, 28, Two, Dive);
	B.Branch(One, C::Light, Split, 19, 23, T::Pause);
	B.Branch(Three, C::Heavy, Dive, 26, 33);
	B.Entry(T::ForwardForward, C::Light, true, Leap);
}

static void Dives(FTree& Tree)
{
	const FName Meteor(TEXT("Orbit.Meteor")), Counter(TEXT("Orbit.CounterDive"));
	auto Dive = [&](FName Start, FName Loop, FName Land, int32 Slash, int32 Impact, float Speed, float Distance)
	{
		const bool bCounter = Start == Counter;
		const bool bMeteor = Start == Meteor;
		constexpr auto Clip = TEXT("skill13");
		// Complete the recall during the short startup, before the looping descent.
		if (auto* M = Tree.Move(Start, Clip, 16, 23, -1, 1.65f, E::DiveStart, true))
		{
			M->FollowUp = Loop;
			M->VerticalSpeed = Speed;
			M->Distance = Distance;
			M->TravelSeconds = .135f;
			M->Effects.bEcho = bMeteor;
			Tree.Blade(*M, bMeteor ? Path::Crush : Path::Recall, 16, 20, Slash, 5, Tree.FX.Recall, !bCounter).bCanClash = !bCounter;
		}
		if (auto* M = Tree.Move(Loop, Clip, 23, 31, -1, .34f, E::DiveLoop, true))
		{
			M->FollowUp = Land;
			M->VerticalSpeed = Speed;
		}
		if (auto* M = Tree.Move(Land, Clip, 31, 55, 46, 1.45f, E::DiveLand))
		{
			Tree.B.Slam(*M, 32, 34, Impact, bMeteor ? 19 : 15, bMeteor ? 305.f : 245.f);
			auto& H = M->Hits.Last();
			H.Presentation = bCounter ? Tree.FX.Counter : Tree.FX.Slam;
			H.HitStop = H.Presentation->Cue.Stop;
			H.Knockback = 0.f;
			H.Reaction.PushDistance = 100.f;
			H.Reaction.PushSeconds = .18f;
			Tree.B.Sound(*M, TEXT("Slam"), 31, bCounter ? .89f : 1.f);
		}
	};
	Dive(TEXT("Orbit.Dive"), TEXT("Orbit.DiveLoop"), TEXT("Orbit.Land"), 9, 27, -1720, 0);
	Dive(Meteor, TEXT("Orbit.MeteorLoop"), TEXT("Orbit.MeteorLand"), 12, 32, -1970, 260);
	Dive(Counter, TEXT("Orbit.CounterLoop"), TEXT("Orbit.CounterLand"), 14, 34, -1920, 115);
	Tree.B.Entry(T::BackForward, C::Heavy, true, Meteor);
	Tree.B.Entry(T::Counter, C::Heavy, true, Counter);
}

static void Missiles(FTree& Tree, const UGhostMoveSetDataAsset& Set)
{
	for (bool bAir : {false, true})
	{
		const FName Fire = bAir ? Set.AirFire : Set.GroundFire;
		const FName Volley(bAir ? TEXT("Orbit.AirVolley") : TEXT("Orbit.Volley"));
		const FName Light = bAir ? Set.AirLight : Set.GroundLight;
		const FName Heavy = bAir ? Set.AirHeavy : Set.GroundHeavy;
		if (auto* M = Tree.Move(Fire, TEXT("skill7"), 4, 21, 11, 1.6f, E::Shoot, bAir))
			Tree.Bolt(*M, 9, 6);
		Tree.B.Branch(Fire, C::Shoot, Fire, 12, 20);
		Tree.B.Branch(Fire, C::Shoot, Volley, 17, 20, T::Pause);
		Tree.Chain(Fire, 11, 20, Light, Heavy);
		if (auto* M = Tree.Move(Volley, TEXT("skill3"), 22, 49, 40, 1.5f, E::Shoot, bAir))
			for (int32 Frame : {30, 33, 36}) Tree.Bolt(*M, Frame, 8);
		Tree.B.Branch(Volley, C::Shoot, Fire, 40, 48);
		Tree.Chain(Volley, 40, 48, Light, Heavy);
	}
	for (const auto& M : Set.Moves)
		if (M.ID != Set.GroundSwap && M.ID != Set.AirSwap &&
			!M.bUninterruptible && M.LinkFrom >= 0 && M.Action != E::Shoot && M.Action != E::Reaction &&
			M.Action != E::Charge && M.Action != E::Dodge)
			Tree.B.Branch(M.ID, C::Shoot, M.bAir ? Set.AirFire : Set.GroundFire, M.LinkFrom, M.EndFrame);
}

static void Assists(FTree& Tree)
{
	for (bool bAir : {false, true})
	{
		const FName Close(bAir ? TEXT("Orbit.Assist.Air") : TEXT("Orbit.Assist"));
		const FName Ranged(bAir ? TEXT("Orbit.Wave.Air") : TEXT("Orbit.Wave"));
		// Airborne assists share the strike action and leave the air combo budget intact.
		if (auto* M = Tree.Move(Close, TEXT("skill19"), 12, 46, -1, 1.5f, E::Strike, bAir))
		{
			M->bUninterruptible = true;
			Tree.Blade(*M, Path::Surge, 16, 23, 15, 5, Tree.FX.Send);
			Tree.Blade(*M, Path::Recall, 26, 34, 30, 14, Tree.FX.Counter);
		}
		if (auto* M = Tree.Move(Ranged, TEXT("skill17"), 6, 30, -1, 1.45f, E::Strike, bAir))
		{
			M->bUninterruptible = true;
			Tree.Bolt(*M, 15, 42, true);
		}
	}
}

static bool Validate(const UGhostMoveSetDataAsset& Set)
{
	if (Set.Parts.IsEmpty() || Set.GroundDodges.Num() != 8 || Set.AirDodges.Num() != 8 ||
		!Set.Find(Set.GroundFire) || !Set.Find(Set.AirFire)) return false;
	for (const auto& M : Set.Moves)
	{
		int32 Last = -1;
		for (const auto& H : M.Hits)
		{
			if (H.Shape != EGhostHitShape::OrbitBlade) continue;
			const bool bReturn = H.Orbit == Path::Recall || H.Orbit == Path::Lift || H.Orbit == Path::Crush;
			if (!H.Presentation || H.Start <= Last || (H.bCanClash && (Last >= 0 || M.bUninterruptible)) ||
				(H.bGravityBurst && (!bReturn || M.bUninterruptible)))
			{
				UE_LOG(LogTemp, Error, TEXT("Invalid orbit window in %s"), *M.ID.ToString());
				return false;
			}
			Last = H.End;
		}
		if (Last < 0) continue;
		if ((M.LinkFrom >= 0 && M.LinkFrom <= Last) || (M.DodgeFrom >= 0 && M.DodgeFrom <= Last) ||
			M.Branches.ContainsByPredicate([Last](const auto& Branch) { return Branch.Start <= Last; }))
		{
			UE_LOG(LogTemp, Error, TEXT("Orbit path can be cut short in %s"), *M.ID.ToString());
			return false;
		}
	}
	return true;
}
}

bool BuildGhostOrbitMoves(UGhostMoveSetDataAsset& Set)
{
	using namespace GhostOrbitMoves;
	FTree Tree(Set);
	if (!Tree.FX.Ready() || !Equipment(Set, Tree)) return false;
	Ground(Tree);
	Techniques(Tree);
	Air(Tree);
	Dives(Tree);
	Assists(Tree);
	Missiles(Tree, Set);
	return Validate(Set) && Tree.B.Finish();
}
