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
	Set.AirLight = TEXT("Axe.Drop");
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
	Tree.B.Branch(TEXT("Axe.Rush"),C::Light,TEXT("Axe.Light2"),29,53,T::Normal,true);
	Tree.B.Branch(TEXT("Axe.Rush"),C::Heavy,TEXT("Axe.Heavy"),29,53,T::Normal,true);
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
	const FName Rise(TEXT("Axe.Rise"));
	if (auto* M = Tree.Move(Rise,TEXT("Jump"),10,39,18,1.36f,E::Rise,true))
	{
		M->Distance = 130.f;
		M->TravelSeconds = .145f;
		M->Effects.bEcho = true;
		Tree.B.Sound(*M,TEXT("Jump"),10,.85f);
	}
	Tree.Chain(Rise,18,36,TEXT("Axe.Drop"),TEXT("Axe.Dive"));
	// One continuous overhand cut. The blade sweeps before the descent, the
	// short middle segment loops until the capsule actually reaches the floor.
	if (auto* M = Tree.Move(TEXT("Axe.Drop"),TEXT("Combo01_4"),28,44,-1,1.65f,E::DiveStart,true))
	{
		M->FollowUp = TEXT("Axe.DropLoop");
		M->VerticalSpeed = -1280.f;
		auto& Hit = Tree.Chop(*M,37,43,12,6,Tree.Cut,-83.f);
		Hit.bCanClash = false;
		Hit.Reaction.Type = R::Slam;
	}
	if (auto* M = Tree.Move(TEXT("Axe.DropLoop"),TEXT("Combo01_4"),44,48,-1,.55f,E::DiveLoop,true))
	{
		M->FollowUp = TEXT("Axe.DropLand");
		M->VerticalSpeed = -1280.f;
	}
	if (auto* M = Tree.Move(TEXT("Axe.DropLand"),TEXT("Combo01_4"),48,76,58,1.38f,E::DiveLand))
	{
		// Full budget on a low-altitude slam. A successful aerial contact
		// deducts its share only from that particular target at impact.
		Tree.B.Slam(*M,49,52,30,15,141.f);
		auto& Hit = M->Hits.Last();
		Hit.Presentation = Tree.Heavy;
		Hit.HitStop = Tree.Heavy->Cue.Stop;
		Hit.Wound = W::Detonate;
		Hit.OriginOffset = FVector(84.,0.,14.);
		Hit.Knockback = 0.f;
		M->DrawFrame = M->StartFrame;
		M->Effects.Start = 48;
		M->Effects.End = 52;
		M->Effects.ArcTilt = -86.f;
		Tree.B.Sound(*M,TEXT("Slam"),49,.94f);
	}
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
			H.Rebound = FGhostReboundSettings::DefaultFor(Land);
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

static bool UpgradeRun(UGhostMoveSetDataAsset& Set, bool& bDirty)
{
	if (Set.Run.Num() != 8 || !Set.Run[0]) return false;
	if (!Set.RunStrides.IsEmpty()) return Set.RunStrides.Num() == 8;
	const auto* Fists = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_GauntletMoveSet"));
	if (!Fists || Fists->Run.Num() != 8) return false;
	for (int32 I = 1; I < 8; ++I)
	{
		// Only migrate the original Frank placeholders, retaining custom loops.
		if (Set.Run[I] != Set.Run[0] && (!Set.Walk.IsValidIndex(I) || Set.Run[I] != Set.Walk[I])) continue;
		auto* Clip = Fists->Run[I].Get();
		if (!Clip || Clip->GetSkeleton() != Set.Run[0]->GetSkeleton()) return false;
		if (!Clip->bForceRootLock && !Clip->bEnableRootMotion)
			Clip = GhostCombatAssets::Locked(Clip->GetOutermost()->GetName());
		if (!Clip) return false;
		Set.Run[I] = Clip;
	}
	// Frank is in place (measure planted foot travel). The strafe sources
	// cover 289-291 cm per 20-frame cycle, with opposite leading feet.
	Set.RunStrides = {
		{590.f,.975f}, {436.f,.425f}, {436.f,.915f}, {433.f,.965f},
		{436.f,.455f}, {433.f,.455f}, {436.f,.425f}, {436.f,.965f}
	};
	bDirty = true;
	return true;
}

// Run from both installers: FBuilder::Add deliberately leaves already saved
// moves alone. A fresh axe has four lights, the combo upgrade adds five/six.
bool Upgrade(UGhostMoveSetDataAsset& Set, bool& bDirty)
{
	if (!UpgradeRun(Set,bDirty)) return false;
	const auto Retired = [](FName ID)
	{
		return ID == TEXT("Axe.Air1") || ID == TEXT("Axe.Air2") || ID == TEXT("Axe.Air3") ||
			ID == TEXT("Axe.AirWhirl") || ID == TEXT("Axe.Leap");
	};
	bDirty |= Set.Moves.RemoveAll([&](const auto& M) { return Retired(M.ID); }) > 0;
	bDirty |= Set.Skills.RemoveAll([&](const auto& S) { return Retired(S.Move) || Retired(S.Alternate); }) > 0;
	auto Assign = [&bDirty](auto& Out, auto Value)
	{
		if (Out != Value) { Out = Value; bDirty = true; }
	};
	Assign(Set.AirLight,FName(TEXT("Axe.Drop")));
	for (auto& M : Set.Moves)
	{
		for (auto& B : M.Branches)
			if (Retired(B.Next)) Assign(B.Next, Set.AirLight);
		if (Retired(M.FollowUp)) Assign(M.FollowUp, Set.AirLight);
	}
	FTree Tree(Set);
	if (!Tree.Ready()) return false;
	Air(Tree);
	Dives(Tree);
	for (auto& M : Set.Moves)
	{
		// Only seed the four smash windows. Preserve explicit zeroes and manual tuning.
		const auto Rebound = FGhostReboundSettings::DefaultFor(M.ID);
		if (Rebound.Height > 0.f && M.Hits.Num() == 1 && M.Hits[0].Rebound.Height < 0.f)
		{
			M.Hits[0].Rebound = Rebound;
			bDirty = true;
		}
		if (M.Action != E::DiveStart && M.Action != E::DiveLoop && M.Action != E::DiveLand) continue;
		using S = EGhostAxeSlam;
		const bool bLight = M.ID == TEXT("Axe.Drop") || M.ID == TEXT("Axe.DropLoop") || M.ID == TEXT("Axe.DropLand");
		const bool bHeavy = M.ID == TEXT("Axe.Dive") || M.ID == TEXT("Axe.Loop") || M.ID == TEXT("Axe.Land");
		Assign(M.AxeSlam,bLight ? S::Light : bHeavy ? S::Heavy : S::Special);
		if (M.Action == E::DiveStart) Assign(M.DrawFrame,M.StartFrame);
		if (M.Action != E::DiveLand) continue;
		if (M.Hits.Num() != 1) return false;
		auto& Hit = M.Hits[0];
		Assign(Hit.bMeleeImpact,true);
		// Rebound handles both axes. Never stack the old grounded slide on top.
		Assign(Hit.Reaction.PushDistance,0.f);
		Assign(Hit.Knockback,0.f);
		const int32 Link = Hit.End + (bLight ? 6 : 9);
		Assign(M.LinkFrom,Link);
		Assign(M.DodgeFrom,Link);
		Assign(M.BufferSeconds,.28f);
		Tree.B.Branch(M.ID,C::Light,Set.GroundLight,Link,M.EndFrame);
	}
	// The slow preparation ends five source keys before the blade becomes
	// active. Preserve every authored hit, pause, dodge and heavy exit.
	// Windup is measured from the move's entry to its first live frame.
	// The charged release, gap closers, assist and counter keep their timing.
	struct FTiming { const TCHAR* Name; float Windup, Swing; };
	constexpr FTiming Timings[] = {
		{TEXT("Axe.Light1"),.28f,1.55f}, {TEXT("Axe.Light2"),.29f,1.52f}, {TEXT("Axe.Light3"),.30f,1.55f},
		{TEXT("Axe.Light4"),.35f,1.51f}, {TEXT("Axe.Light5"),.34f,1.60f}, {TEXT("Axe.Light6"),.39f,1.65f},
		{TEXT("Axe.Tear"),.30f,1.50f}, {TEXT("Axe.Double"),.28f,1.53f}, {TEXT("Axe.Launcher"),.26f,1.51f},
		{TEXT("Axe.Spin"),.27f,1.46f}, {TEXT("Axe.Whirl"),.28f,1.48f},
		{TEXT("Axe.Reverse"),.24f,1.47f}, {TEXT("Axe.Wheel"),.25f,1.49f},
		{TEXT("Axe.Haft"),.23f,1.46f}, {TEXT("Axe.Press"),.24f,1.48f},
		{TEXT("Axe.Crush"),.33f,1.53f}, {TEXT("Axe.Heavy"),.34f,1.49f}
	};
	for (const auto& Timing : Timings)
	{
		const FName ID(Timing.Name);
		auto* M = Set.Moves.FindByPredicate([ID](const auto& Def) { return Def.ID == ID; });
		if (!M) continue; // The combo installer supplies the remaining entries.
		if (M->Hits.IsEmpty() || M->FPS() <= 0.f) return false;
		const int32 Key = M->Hits[0].Start - 5;
		const float Frames = Timing.Windup * M->FPS() - 5.f / Timing.Swing;
		if (Key <= M->StartFrame || Frames <= 0.f) return false;
		Assign(M->Rate,Timing.Swing);
		Assign(M->SwingFrame,Key);
		Assign(M->WindupRate,float(Key-M->StartFrame)/Frames);
	}
	bDirty |= Tree.B.Changed();
	return Tree.bValid && Tree.B.IsValid();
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
	bool bDirty = false;
	if (!Upgrade(*Set,bDirty)) return false;
	Assists(Tree);
	if (!Tree.bValid || !Tree.B.Finish(bDirty) || !Attach(Set)) return false;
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
