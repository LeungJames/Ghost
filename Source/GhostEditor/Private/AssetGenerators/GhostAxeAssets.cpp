#include "GhostSkillBuilder.h"
#include "Combat/GhostEquipmentComponent.h"
#include "Combat/GhostPartyProfile.h"
#include "Engine/StaticMesh.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "HAL/IConsoleManager.h"
#include "NiagaraSystem.h"

bool BuildGhostAxeArt();
namespace GhostWarpAssets { UAnimSequence* CreateClip(const FGhostMoveDefinition&, int32); }

namespace GhostAxe
{
using namespace GhostSkillAssets;
using W = EGhostWoundAction;
using FProfile = UGhostCombatPresentationProfile;
constexpr EObjectFlags Flags = RF_Public|RF_Standalone|RF_Transactional;
FTransform Grip();
UAnimSequence* Clip(const TCHAR* Key);

enum class EBeat { Cut, Spin, Heavy, Launch, Charged, Land, Counter };

static FProfile* Feel(EBeat Beat, const TCHAR* Suffix, float Stop, float Zoom, float Shake, float Strength)
{
	const FString Name = FString(TEXT("DA_Axe"))+Suffix;
	const FString Path = TEXT("/Game/Combat/Feedback/")+Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<FProfile>(Path);
	auto* P = NewObject<FProfile>(CreatePackage(*Path),*Name,Flags);
	auto& Cue = P->Cue;
	Cue.Weapon = EGhostWeaponFeel::Axe;
	Cue.Stop = Stop;
	Cue.FOV = Zoom;
	Cue.Shake = Shake;
	Cue.Strength = Strength;
	Cue.bHeavy = Beat == EBeat::Heavy || Beat == EBeat::Land || Beat == EBeat::Charged || Beat == EBeat::Counter;
	Cue.bRapid = Beat == EBeat::Spin;
	Cue.bCharged = Beat == EBeat::Charged;
	Cue.bSlam = Beat == EBeat::Land;
	Cue.bLaunch = Beat == EBeat::Launch;
	Cue.bCounter = Beat == EBeat::Counter;
	Cue.Rumble = FMath::Clamp(Stop*7.5f,.15f,.92f);
	Cue.FlashSeconds = FMath::Clamp(Stop,.038f,.104f);
	Cue.Tint = FLinearColor(1.f,.033f,.014f);
	if (Cue.bCounter || Cue.bCharged || Cue.bSlam)
	{
		Cue.SlowRate = .58f;
		Cue.SlowSeconds = .125f;
	}
	P->TransientLayer = Load<USoundBase>(Cue.bHeavy ? TEXT("/Game/Combat/Audio/S_ClashThump") : TEXT("/Game/Combat/Audio/S_Edge"));
	P->TailLayer = Load<USoundBase>(Cue.bHeavy ? TEXT("/Game/Combat/Audio/S_SubImpact") : TEXT("/Game/Combat/Audio/S_Wound"));
	P->ArmorLayer = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_Plate"));
	P->BreakLayer = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_ClashShatter"));
	if (!P->TransientLayer || !P->TailLayer || !P->ArmorLayer || !P->BreakLayer) return nullptr;
	return GhostCombatAssets::Save(P) ? P : nullptr;
}

static UGhostImpactProfile* Impact(bool bHeavy)
{
	const FString Name = bHeavy ? TEXT("DA_ImpactAxeHeavy") : TEXT("DA_ImpactAxe");
	const FString Path = TEXT("/Game/Combat/Data/")+Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UGhostImpactProfile>(Path);
	const auto* Base = Load<UGhostImpactProfile>(bHeavy ? TEXT("/Game/Combat/Data/DA_ImpactHeavy") : TEXT("/Game/Combat/Data/DA_ImpactLight"));
	if (!Base) return nullptr;
	auto* P = DuplicateObject<UGhostImpactProfile>(Base,CreatePackage(*Path),*Name);
	if (!P) return nullptr;
	P->SetFlags(Flags);
	P->Sparks = Load<UNiagaraSystem>(bHeavy ? TEXT("/Game/Combat/FX/Niagara/NS_AxeBurst") : TEXT("/Game/Combat/FX/Niagara/NS_AxeHit"));
	P->Color = FLinearColor(1.f,.029f,.011f);
	P->Size = bHeavy ? 1.27f : 1.03f;
	P->BoneImpactOverrides.Reset();
	P->BoneImpact.RecoilDegrees = bHeavy ? 2.35f : 1.36f;
	return P->Sparks && GhostCombatAssets::Save(P) ? P : nullptr;
}

struct FTree
{
	FBuilder B;
	FProfile* Cut = Feel(EBeat::Cut,TEXT("Cut"),.052f,-2.f,.49f,1.f);
	FProfile* Spin = Feel(EBeat::Spin,TEXT("Spin"),.021f,-.78f,.29f,.66f);
	FProfile* Heavy = Feel(EBeat::Heavy,TEXT("Heavy"),.088f,-4.7f,.87f,1.21f);
	FProfile* Lift = Feel(EBeat::Launch,TEXT("Launch"),.065f,-3.8f,.69f,1.08f);
	FProfile* Charged = Feel(EBeat::Charged,TEXT("Charged"),.127f,-7.8f,1.21f,1.47f);
	FProfile* Land = Feel(EBeat::Land,TEXT("Land"),.11f,-6.8f,1.13f,1.4f);
	FProfile* Counter = Feel(EBeat::Counter,TEXT("Counter"),.116f,-7.f,1.25f,1.46f);
	UGhostImpactProfile* LightHit = Impact(false);
	UGhostImpactProfile* HeavyHit = Impact(true);
	bool bValid = true;

	explicit FTree(UGhostMoveSetDataAsset& Set) : B(Set) {}
	bool Ready() const { return Cut && Spin && Heavy && Lift && Charged && Land && Counter && LightHit && HeavyHit; }

	FMove* Move(FName ID, const TCHAR* Key, int32 Start, int32 End, int32 Link,
		float Rate, E Action = E::Strike, bool bAir = false)
	{
		auto* M = B.Add(ID,Action,bAir,Start,End,Link,Rate);
		if (!M) return nullptr;
		M->Animation = Clip(Key);
		if (!M->Animation)
		{
			UE_LOG(LogTemp,Error,TEXT("Axe clip creation failed for %s"),Key);
			bValid = false;
			return nullptr;
		}
		M->BufferSeconds = .24f;
		M->ApproachGap = 72.f;
		M->BlendIn = .063f;
		M->BlendOut = .12f;
		return M;
	}

	FHit& Chop(FMove& M,int32 Start,int32 End,int32 Damage,int32 Poise,FProfile* P,
		float Angle,W Wound = W::None,bool bReverse = false)
	{
		const auto& Cue = P->Cue;
		const bool bFirst = M.Hits.IsEmpty();
		const bool bClash = bFirst && !M.bUninterruptible && !Cue.bCounter;
		auto& H = B.Hit(M,Start,End,Damage,Poise,Cue.Stop,Cue.bHeavy ? TEXT("Heavy") : TEXT("Light"));
		H.Shape = EGhostHitShape::Blade;
		H.Bone = TEXT("hand_r");
		H.Radius = Cue.bHeavy ? 34.f : 29.f;
		H.Presentation = P;
		H.Impact = Cue.bHeavy ? HeavyHit : LightHit;
		H.Wound = Wound;
		H.Stun = Cue.bRapid ? .26f : Cue.bHeavy ? .64f : .49f;
		H.bCanClash = bClash;
		H.bCanBeClashed = false;
		H.SwingSide = bReverse ? -1.f : 1.f;
		if (bFirst)
		{
			M.DrawFrame = M.StartFrame;
			M.Effects.Start = FMath::Max(M.StartFrame,Start-2);
			M.Effects.ArcTilt = Angle;
			M.Effects.bReverse = bReverse;
			M.Effects.ReachScale = 1.14f;
			M.Effects.TrailSeconds = Cue.bRapid ? .09f : .155f;
			M.Effects.Width = Cue.bHeavy ? 55.f : 43.f;
			B.Sound(M,Cue.bRapid ? TEXT("SwingLight") : TEXT("SwingHeavy"),Start-3,Cue.bHeavy ? .84f : 1.03f);
		}
		M.Effects.End = FMath::Min(M.EndFrame,End+3);
		return H;
	}

	void Chain(FName ID,int32 Start,int32 End,FName Light,FName Power)
	{
		if (!Light.IsNone()) B.Branch(ID,C::Light,Light,Start,End);
		if (!Power.IsNone()) B.Branch(ID,C::Heavy,Power,Start,End);
	}
};

static bool Equip(UGhostMoveSetDataAsset& Set, FTree& Tree)
{
	if (Set.Find(TEXT("Axe.Light1"))) return true;
	const auto* Sword = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
	auto* Mesh = Load<UStaticMesh>(TEXT("/Game/Combat/Axe/SM_Axe"));
	if (!Sword || !Mesh) return false;
	Set.DisplayName = TEXT("AXE");
	Set.GroundLight = TEXT("Axe.Light1");
	Set.GroundHeavy = TEXT("Axe.Charge");
	Set.Launcher = TEXT("Axe.Launcher");
	Set.AirLight = TEXT("Axe.Air1");
	Set.AirHeavy = TEXT("Axe.Dive");
	Set.PursuitLimit = 130.f;
	Set.ChaseGap = 72.f;
	Set.PerfectClash = Sword->PerfectClash;
	Set.PerfectDodge = Sword->PerfectDodge;
	Set.CommandTiming = Sword->CommandTiming;
	Set.Style = Sword->Style;
	Set.Style.Draw = Set.Style.Sheathe = nullptr;
	Set.Style.Tint = FLinearColor(1.f,.025f,.012f);
	Set.GroundHit = Sword->GroundHit;
	Set.AirHit = Sword->AirHit;
	Set.Reactions = Sword->Reactions;
	for (const auto& Move : Sword->Moves)
		if (Move.Action == E::Reaction && !Set.Find(Move.ID)) Set.Moves.Add(Move);
	Set.Grip = Grip();
	Set.Parts.SetNum(1);
	Set.Parts[0].Mesh = Mesh;
	Set.Parts[0].Offset = Set.Grip;
	Set.Parts[0].Bone = TEXT("hand_r");
	Set.BladeBase = FVector(12.,0.,59.);
	Set.BladeTip = FVector(38.,0.,113.);
	Set.Idle = Clip(TEXT("Idle"));
	if (!Set.Idle) return false;
	Set.Walk.Reset();
	Set.Run.Reset();
	const TCHAR* Walk[] = {TEXT("Forward"),TEXT("Right"),TEXT("Right"),TEXT("Right"),
		TEXT("Backward"),TEXT("Left"),TEXT("Left"),TEXT("Left")};
	auto* Run = Clip(TEXT("Run"));
	for (int32 I=0; I<8; ++I)
	{
		auto* Loop = Clip(*(FString(TEXT("Walk_"))+Walk[I]));
		Set.Walk.Add(Loop);
		Set.Run.Add(I==0 || I==1 || I==7 ? Run : Loop);
	}
	for (bool bAir : {false,true})
	{
		auto& Entries = bAir ? Set.AirDodges : Set.GroundDodges;
		Entries.Reset();
		for (const TCHAR* Dir : {TEXT("F"),TEXT("R"),TEXT("R"),TEXT("R"),TEXT("B"),TEXT("L"),TEXT("L"),TEXT("L")})
		{
			const FName ID(*(FString(bAir ? TEXT("Axe.AirDodge.") : TEXT("Axe.Dodge."))+Dir));
			if (auto* M = Tree.Move(ID,*(FString(TEXT("Evade_"))+Dir),0,39,31,1.42f,E::Dodge,bAir))
			{
				M->Distance = bAir ? 221.f : 264.f;
				M->TravelSeconds = .27f;
				M->InvulnerableSeconds = .18f;
				M->Effects.bEcho = true;
				Tree.B.Sound(*M,TEXT("Dodge"),1,.85f);
			}
			Entries.Add(ID);
		}
	}
	return true;
}

static void Ground(FTree& Tree)
{
	const FName One(TEXT("Axe.Light1")), Two(TEXT("Axe.Light2")), Three(TEXT("Axe.Light3")), Four(TEXT("Axe.Light4"));
	const FName Tear(TEXT("Axe.Tear")), Launcher(TEXT("Axe.Launcher")), Double(TEXT("Axe.Double"));
	const FName Spin(TEXT("Axe.Spin")), Whirl(TEXT("Axe.Whirl")), Heavy(TEXT("Axe.Charge"));
	if (auto* M = Tree.Move(One,TEXT("Combo01_1"),11,60,38,1.34f))
		Tree.Chop(*M,28,33,15,6,Tree.Cut,16).Reaction = {R::Medium,22.f,.09f};
	if (auto* M = Tree.Move(Two,TEXT("Combo01_2"),18,69,44,1.26f))
		Tree.Chop(*M,33,39,17,7,Tree.Cut,-14,W::None,true).Reaction = {R::Medium,26.f,.10f};
	if (auto* M = Tree.Move(Three,TEXT("Combo01_3"),24,77,51,1.23f))
		Tree.Chop(*M,39,45,19,8,Tree.Cut,68).Reaction = {R::Medium,29.f,.11f};
	if (auto* M = Tree.Move(Four,TEXT("Combo01_4"),16,84,65,1.23f))
		Tree.Chop(*M,37,43,33,16,Tree.Heavy,-83).Reaction = {R::Heavy,127.f,.21f};
	Tree.Chain(One,38,57,Two,Tear);
	Tree.Chain(Two,44,66,Three,Launcher);
	Tree.Chain(Three,51,74,Four,Double);
	Tree.B.Branch(One,C::Light,Spin,47,57,T::Pause);
	Tree.B.Branch(Two,C::Light,Whirl,54,66,T::Pause);
	if (auto* M = Tree.Move(Tear,TEXT("Combo04_2"),1,49,31,1.05f))
		Tree.Chop(*M,13,19,26,12,Tree.Heavy,-9,W::Apply,true).Reaction = {R::Heavy,82.f,.16f};
	if (auto* M = Tree.Move(Launcher,TEXT("Combo02_1"),29,74,60,1.33f,E::Launcher))
	{
		M->FollowUp = TEXT("Axe.Rise");
		auto& H = Tree.Chop(*M,46,54,22,9,Tree.Lift,67,W::Apply,true);
		H.Reaction.Type = R::Launch;
		H.LaunchSpeed = 860.f;
	}
	if (auto* M = Tree.Move(Double,TEXT("Combo02_2"),6,99,78,1.36f))
	{
		Tree.Chop(*M,19,25,14,6,Tree.Cut,72).Reaction = {R::Medium,12.f,.09f};
		Tree.Chop(*M,56,62,31,16,Tree.Heavy,-85,W::Apply).Reaction = {R::Heavy,145.f,.23f};
	}
	if (auto* M = Tree.Move(Spin,TEXT("Combo04_3"),4,53,34,1.16f))
		Tree.Chop(*M,18,25,23,9,Tree.Cut,6,W::None,true).Reaction = {R::Medium,27.f,.10f};
	Tree.Chain(Spin,34,50,Three,Heavy);
	if (auto* M = Tree.Move(Whirl,TEXT("Skill01_WhirlWind"),37,126,108,1.32f))
	{
		for (int32 Frame : {55,65,75,86})
			Tree.Chop(*M,Frame-3,Frame+2,6,2,Tree.Spin,4,W::None,true);
		Tree.Chop(*M,93,100,13,6,Tree.Cut,5,W::None,true).Reaction = {R::Medium,51.f,.14f};
		M->Effects.bEcho = true;
	}
	Tree.Chain(Whirl,108,122,Four,Heavy);
}

static void Techniques(FTree& Tree)
{
	if (auto* M = Tree.Move(TEXT("Axe.Charge"),TEXT("Combo01_4"),4,32,-1,28.f/(.85f*60.f),E::Charge))
	{
		M->DodgeFrom = 4;
		M->TapMove = TEXT("Axe.Heavy");
		M->FollowUp = TEXT("Axe.Breaker");
		Tree.B.Sound(*M,TEXT("Rise"),4,.68f);
	}
	if (auto* M = Tree.Move(TEXT("Axe.Heavy"),TEXT("Combo01_4"),20,81,64,1.18f))
		Tree.Chop(*M,37,43,29,14,Tree.Heavy,-82,W::Apply).Reaction = {R::Heavy,96.f,.17f};
	if (auto* M = Tree.Move(TEXT("Axe.Breaker"),TEXT("Combo02_2"),45,106,88,1.12f))
		Tree.Chop(*M,55,63,58,32,Tree.Charged,-87,W::Detonate).Reaction = {R::Heavy,184.f,.26f};
	if (auto* M = Tree.Move(TEXT("Axe.Rush"),TEXT("Combo03_2"),0,56,29,1.07f))
	{
		M->Distance = 372.f;
		M->TravelSeconds = .23f;
		M->Effects.bEcho = true;
		Tree.Chop(*M,14,21,20,8,Tree.Cut,8);
		M->Warp.bEnabled = true;
		M->Warp.Source = M->Animation.Get();
		M->Warp.EndFrame = 16;
		M->Warp.Animation = GhostWarpAssets::CreateClip(*M,M->Warp.EndFrame);
		M->Warp.MaxDistance = M->Distance;
		M->Warp.MissDistance = 315.f;
		M->Warp.StandOff = 144.f;
	}
	Tree.Chain(TEXT("Axe.Rush"),29,53,TEXT("Axe.Light2"),TEXT("Axe.Heavy"));
	Tree.B.Entry(T::ForwardForward,C::Light,false,TEXT("Axe.Rush"));
	if (auto* M = Tree.Move(TEXT("Axe.Roll"),TEXT("Roll"),67,133,114,1.26f))
	{
		M->RetreatDistance = 76.f;
		M->TravelDelay = .105f;
		M->Distance = 315.f;
		M->TravelSeconds = .19f;
		M->Effects.bEcho = true;
		Tree.Chop(*M,89,95,34,17,Tree.Heavy,-82,W::Apply).Reaction = {R::Heavy,113.f,.2f};
	}
	Tree.B.Entry(T::BackForward,C::Heavy,false,TEXT("Axe.Roll"));
	if (auto* M = Tree.Move(TEXT("Axe.Counter"),TEXT("Counter"),26,92,-1,1.56f))
	{
		M->bUninterruptible = true;
		Tree.Chop(*M,55,63,49,24,Tree.Counter,-85).Reaction = {R::Heavy,131.f,.2f};
	}
	Tree.B.Entry(T::Counter,C::Heavy,false,TEXT("Axe.Counter"));
}

static void Air(FTree& Tree)
{
	const FName Rise(TEXT("Axe.Rise")), One(TEXT("Axe.Air1")), Two(TEXT("Axe.Air2")), Three(TEXT("Axe.Air3"));
	const FName Whirl(TEXT("Axe.AirWhirl")), Leap(TEXT("Axe.Leap")), Dive(TEXT("Axe.Dive"));
	if (auto* M = Tree.Move(Rise,TEXT("Jump"),10,39,18,1.36f,E::Rise,true))
	{
		M->Distance = 130.f;
		M->TravelSeconds = .145f;
		M->Effects.bEcho = true;
		Tree.B.Sound(*M,TEXT("Jump"),10,.85f);
	}
	if (auto* M = Tree.Move(One,TEXT("Combo04_2"),4,39,24,1.29f,E::AirStrike,true))
		Tree.Chop(*M,12,19,14,5,Tree.Cut,-6,W::None,true);
	if (auto* M = Tree.Move(Two,TEXT("Combo04_3"),10,47,29,1.26f,E::AirStrike,true))
		Tree.Chop(*M,18,25,16,6,Tree.Cut,8,W::None,true);
	if (auto* M = Tree.Move(Three,TEXT("Combo04_4"),22,64,46,1.3f,E::AirStrike,true))
		Tree.Chop(*M,32,39,22,10,Tree.Heavy,-32);
	if (auto* M = Tree.Move(Whirl,TEXT("Skill01_WhirlWind"),52,92,82,1.43f,E::AirStrike,true))
	{
		Tree.Chop(*M,62,67,8,3,Tree.Spin,5);
		Tree.Chop(*M,72,78,11,4,Tree.Cut,5);
	}
	if (auto* M = Tree.Move(Leap,TEXT("Combo05_1"),26,61,49,1.26f,E::AirStrike,true))
	{
		M->Distance = 295.f;
		M->TravelSeconds = .16f;
		M->Effects.bEcho = true;
		Tree.Chop(*M,38,43,21,8,Tree.Cut,-71);
	}
	Tree.Chain(Rise,18,36,One,Dive);
	Tree.Chain(One,24,37,Two,Dive);
	Tree.Chain(Two,29,45,Three,Dive);
	Tree.Chain(Three,46,61,NAME_None,Dive);
	Tree.Chain(Whirl,82,91,Three,Dive);
	Tree.Chain(Leap,49,58,Two,Dive);
	Tree.B.Branch(One,C::Light,Whirl,30,37,T::Pause);
	Tree.B.Entry(T::ForwardForward,C::Light,true,Leap);
}

static void Dives(FTree& Tree)
{
	auto Install = [&](FName Start, FName Loop, FName Land, bool bFlip, bool bCounter)
	{
		const TCHAR* Key = bFlip ? TEXT("Skill02_Rolling") : TEXT("Combo05_1");
		const int32 Strike = bFlip ? 92 : 86;
		const int32 First = bFlip ? 69 : 68;
		const int32 Middle = bFlip ? 79 : 76;
		if (auto* M = Tree.Move(Start,Key,First,Middle,-1,1.54f,E::DiveStart,true))
		{
			M->FollowUp = Loop;
			M->VerticalSpeed = bFlip ? -1590.f : -1430.f;
			M->Distance = bFlip ? 239.f : 0.f;
			M->TravelSeconds = .135f;
			M->Effects.bEcho = bFlip;
			Tree.B.Sound(*M,TEXT("Dive"),First,.79f);
		}
		if (auto* M = Tree.Move(Loop,Key,Middle,Strike-3,-1,.48f,E::DiveLoop,true))
		{
			M->FollowUp = Land;
			M->VerticalSpeed = bFlip ? -1590.f : -1430.f;
		}
		if (auto* M = Tree.Move(Land,Key,Strike-3,Strike+42,Strike+27,1.24f,E::DiveLand))
		{
			Tree.B.Slam(*M,Strike,Strike+3,bCounter ? 48 : bFlip ? 43 : 35,bFlip ? 21 : 16,bFlip ? 256.f : 202.f);
			auto& H = M->Hits.Last();
			H.Presentation = bCounter ? Tree.Counter : Tree.Land;
			H.HitStop = H.Presentation->Cue.Stop;
			H.Wound = bCounter ? W::None : W::Detonate;
			H.OriginOffset = FVector(88.,0.,14.);
			H.Knockback = 0;
			H.Reaction.PushDistance = bFlip ? 146.f : 107.f;
			H.Reaction.PushSeconds = .18f;
			M->DrawFrame = M->StartFrame;
			M->Effects.Start = M->StartFrame;
			M->Effects.End = Strike+3;
			M->Effects.ArcTilt = -86.f;
			Tree.B.Sound(*M,TEXT("Slam"),Strike,.78f);
		}
	};
	Install(TEXT("Axe.Dive"),TEXT("Axe.Loop"),TEXT("Axe.Land"),false,false);
	Install(TEXT("Axe.Meteor"),TEXT("Axe.MeteorLoop"),TEXT("Axe.MeteorLand"),true,false);
	Install(TEXT("Axe.CounterDive"),TEXT("Axe.CounterLoop"),TEXT("Axe.CounterLand"),true,true);
	Tree.B.Entry(T::BackForward,C::Heavy,true,TEXT("Axe.Meteor"));
	Tree.B.Entry(T::Counter,C::Heavy,true,TEXT("Axe.CounterDive"));
}

static void Assists(FTree& Tree)
{
	for (bool bAir : {false,true})
	{
		const FName Close(bAir ? TEXT("Axe.Assist.Air") : TEXT("Axe.Assist"));
		const FName Ranged(bAir ? TEXT("Axe.Wave.Air") : TEXT("Axe.Wave"));
		if (auto* M = Tree.Move(Close,TEXT("Assist"),31,84,-1,1.53f,E::Strike,bAir))
		{
			M->bUninterruptible = true;
			M->Effects.bEcho = true;
			Tree.Chop(*M,52,57,15,6,Tree.Spin,8);
			Tree.Chop(*M,62,68,30,13,Tree.Counter,8,W::Apply).Reaction = {bAir ? R::Air : R::Heavy,97.f,.17f};
		}
		if (auto* M = Tree.Move(Ranged,TEXT("Assist"),31,79,-1,1.48f,E::Strike,bAir))
		{
			M->bUninterruptible = true;
			auto& H = Tree.Chop(*M,55,55,42,18,Tree.Counter,8,W::Apply);
			H.Shape = EGhostHitShape::Spell;
			H.Spell = EGhostSpell::Blast;
			H.OriginOffset = Grip().TransformPosition(FVector(36,0,94));
			H.BlastRadius = 174.f;
			H.Reaction = {bAir ? R::Air : R::Heavy,77.f,.16f};
		}
	}
}

static bool Attach(UGhostMoveSetDataAsset* Set)
{
	auto* Loadout = Load<UGhostLoadoutDataAsset>(TEXT("/Game/Combat/Data/DA_PlayerLoadout"));
	auto* Party = Load<UGhostPartyProfile>(TEXT("/Game/Combat/Data/DA_Party"));
	if (!Loadout || !Party) return false;
	if (!Loadout->AdditionalMelee.Contains(Set))
	{
		Loadout->AdditionalMelee.Add(Set);
		if (!GhostCombatAssets::Save(Loadout)) return false;
	}
	if (Party->Assists.ContainsByPredicate([Set](const auto& R){ return R.Set==Set; })) return true;
	auto& Row = Party->Assists.AddDefaulted_GetRef();
	Row.Set = Set;
	Row.Ground = TEXT("Axe.Assist");
	Row.Air = TEXT("Axe.Assist.Air");
	Row.Ranged = TEXT("Axe.Wave");
	Row.AirRanged = TEXT("Axe.Wave.Air");
	Row.Approach = 174.f;
	return GhostCombatAssets::Save(Party);
}
}

bool BuildGhostAxe()
{
	using namespace GhostAxe;
	if (!BuildGhostAxeArt()) return false;
	const FString Path(TEXT("/Game/Combat/Data/DA_AxeMoveSet"));
	auto* Set = FPackageName::DoesPackageExist(Path) ? Load<UGhostMoveSetDataAsset>(Path) :
		NewObject<UGhostMoveSetDataAsset>(CreatePackage(*Path),TEXT("DA_AxeMoveSet"),Flags);
	if (!Set) return false;
	FTree Tree(*Set);
	if (!Tree.Ready() || !Equip(*Set,Tree)) return false;
	Ground(Tree);
	Techniques(Tree);
	Air(Tree);
	Dives(Tree);
	Assists(Tree);
	if (!Tree.bValid || !Tree.B.Finish() || !Attach(Set)) return false;
	UE_LOG(LogTemp,Display,TEXT("Ghost axe ready: %d moves, %d techniques"),Set->Moves.Num(),Set->Skills.Num());
	return true;
}

static FAutoConsoleCommand GhostBuildAxeCommand(TEXT("Ghost.BuildAxe"),
	TEXT("Install missing axe clips, weapon, moves and party links."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool bOK = BuildGhostAxe();
		UE_LOG(LogTemp,Display,TEXT("Ghost.BuildAxe %s"),bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));
