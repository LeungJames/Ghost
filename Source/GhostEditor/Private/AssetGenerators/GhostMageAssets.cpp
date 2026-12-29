#include "GhostSkillBuilder.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Engine/StaticMesh.h"

namespace GhostMageAssets
{
using namespace GhostSkillAssets;
using S = EGhostSpell;

static UAnimSequence* Clip(const FString& Name)
{
	const FString ID = TEXT("AS_Arcane_")+Name;
	const FString Path = TEXT("/Game/Combat/Animations/")+ID;
	if (FPackageName::DoesPackageExist(Path)) return Load<UAnimSequence>(Path);
	const auto* Original = Load<UAnimSequence>(TEXT("/Game/AnimationPacks/Witch_Animation_Set/Animations/")+Name);
	if (!Original) return nullptr;
	auto* Copy = DuplicateObject<UAnimSequence>(Original,CreatePackage(*Path),FName(*ID));
	Copy->SetFlags(RF_Public|RF_Standalone|RF_Transactional);
	Copy->bEnableRootMotion = false;
	Copy->bForceRootLock = true;
	Copy->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
	Copy->PostEditChange();
	return GhostCombatAssets::Save(Copy) ? Copy : nullptr;
}

static UGhostCombatPresentationProfile* Profile(FString Label, float Stop, float Zoom, bool bSlam=false)
{
	const FString Name = TEXT("DA_Arcane")+Label;
	const FString Path = TEXT("/Game/Combat/Feedback/")+Name;
	if (FPackageName::DoesPackageExist(Path)) return Load<UGhostCombatPresentationProfile>(Path);
	auto* P = NewObject<UGhostCombatPresentationProfile>(CreatePackage(*Path),FName(*Name),RF_Public|RF_Standalone|RF_Transactional);
	auto& Cue = P->Cue;
	Cue.Weapon = EGhostWeaponFeel::Mage;
	Cue.Tint = FLinearColor(.51f,.12f,1.f);
	Cue.Stop = Stop;
	Cue.FOV = Zoom;
	Cue.Shake = .19f + Stop*7;
	Cue.Rumble = .19f + Stop*5;
	Cue.bSlam = bSlam;
	Cue.bHeavy = Stop > .08f;
	Cue.bRapid = Stop < .02f;
	Cue.Strength = Cue.bHeavy ? 1.4f : Cue.bRapid ? .52f : .92f;
	if (Cue.bHeavy)
	{
		Cue.SlowSeconds = .14f;
		Cue.SlowRate = .55f;
	}
	P->TransientLayer = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_Crystal"));
	P->TailLayer = Load<USoundBase>(Cue.bHeavy ? TEXT("/Game/Combat/Audio/S_SubImpact") : TEXT("/Game/Combat/Audio/S_Edge"));
	P->ArmorLayer = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_Plate"));
	P->BreakLayer = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_ClashShatter"));
	return GhostCombatAssets::Save(P) ? P : nullptr;
}

static bool Install(UGhostMoveSetDataAsset& Set)
{
	auto* Basic = Profile(TEXT("Bolt"),0.f,-.7f);
	auto* Shock = Profile(TEXT("Shock"),.038f,-2.8f);
	auto* Storm = Profile(TEXT("Storm"),.11f,-6.5f);
	auto* Slam = Profile(TEXT("Slam"),.13f,-8.f,true);
	if (!Basic || !Shock || !Storm || !Slam) return false;
	FBuilder B(Set);
	auto Move = [&](FName Name, const TCHAR* Anim, E Kind, int32 Start, int32 End, int32 Cancel, bool Air=false, float Rate=1.25f)
	{
		auto* M = B.Add(Name,Kind,Air,Start,End,Cancel,Rate);
		if (M) M->Animation = Clip(Anim);
		return M;
	};
	auto Cast = [&](FMove& M, int32 Frame, S Spell, int Damage, int Poise, float Radius, UGhostCombatPresentationProfile* Feedback) -> FHit&
	{
		if (M.Hits.IsEmpty()) B.Sound(M, Feedback->Cue.bHeavy ? TEXT("Compression") : TEXT("Crystal"),Frame-3,1.15f);
		auto& H = B.Hit(M,Frame,Frame,Damage,Poise,Feedback->Cue.Stop,Feedback->Cue.bHeavy ? TEXT("Heavy") : TEXT("Light"));
		H.Shape=EGhostHitShape::Spell;
		H.bCanClash = H.bCanBeClashed = false;
		H.Spell = Spell;
		H.BlastRadius = Radius;
		H.ProjectileSpeed = 2800.f;
		H.Radius = 13.f;
		H.Presentation = Feedback;
		H.Stun = .31f;
		return H;
	};
	auto Chain = [&](FName Name, int Start, int End, FName Next, FName Heavy)
	{
		B.Branch(Name,C::Light,Next,Start,End);
		B.Branch(Name,C::Heavy,Heavy,Start,End);
	};
	const FName One(TEXT("Mage.Light1")), Two(TEXT("Mage.Light2")), Three(TEXT("Mage.Light3"));
	const FName Arc(TEXT("Mage.Chain")), Lift(TEXT("Mage.Lift")), Ring(TEXT("Mage.Nova")), Rain(TEXT("Mage.Rain"));
	const FName Charge(TEXT("Mage.Charge")), Thunder(TEXT("Mage.Thunder")), StormID(TEXT("Mage.Storm"));
	const FName Well(TEXT("Mage.Gravity")), Rush(TEXT("Mage.Blink")), Rise(TEXT("Mage.Rise"));
	const FName Air1(TEXT("Mage.Air1")), Air2(TEXT("Mage.Air2")), Air3(TEXT("Mage.Air3"));
	const FName Dive(TEXT("Mage.Dive")), Loop(TEXT("Mage.DiveLoop")), Land(TEXT("Mage.Land")), Leap(TEXT("Mage.Leap"));
	const FName Fire(TEXT("Mage.Fire")), Volley(TEXT("Mage.Volley")), AirFire(TEXT("Mage.AirFire"));
	if (!Set.Find(One))
	{
		auto* Base = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
		if (!Base) return false;
		Set.DisplayName=TEXT("ARCANIST");
		Set.Style = Base->Style;
		Set.Style.Tint = Basic->Cue.Tint;
		Set.PerfectDodge = Base->PerfectDodge;
		Set.Reactions = Base->Reactions;
		for (const auto& M : Base->Moves) if (M.Action == E::Reaction) Set.Moves.Add(M);
		Set.GroundLight=One; Set.GroundHeavy=Charge;
		Set.AirLight=Air1; Set.AirHeavy=Dive;
		Set.GroundFire=Fire; Set.AirFire=AirFire;
		Set.Idle = Clip(TEXT("idle00"));
		auto& Staff = Set.Parts.AddDefaulted_GetRef();
		Staff.Mesh = Load<UStaticMesh>(TEXT("/Game/AnimationPacks/Witch_Animation_Set/Weapon/SM_Staff"));
		Staff.Bone = TEXT("hand_r");
		Staff.Offset = FTransform(FRotator::ZeroRotator,FVector(-8,4,-62),FVector(4.6f,4.6f,5.2f));
		for (const TCHAR* Dir : {TEXT("front"),TEXT("right45"),TEXT("right"),TEXT("right135"),TEXT("back"),TEXT("left135"),TEXT("left"),TEXT("left45")})
		{
			Set.Run.Add(Clip(FString(TEXT("run_strafe_"))+Dir));
			Set.Walk.Add(Clip(FString(TEXT("walk_strafe_"))+Dir));
		}
		for (const TCHAR* Dir : {TEXT("front"),TEXT("right"),TEXT("right"),TEXT("right"),TEXT("back"),TEXT("left"),TEXT("left"),TEXT("left")})
		{
			for (bool Air : {false,true})
			{
				const FName ID(*(FString(Air ? TEXT("Mage.AirDodge.") : TEXT("Mage.Dodge."))+Dir));
				if (auto* M = Move(ID,*(FString(TEXT("avoid_"))+Dir),E::Dodge,0,19,15,Air,1.4f))
				{
					M->Distance = Air ? 250.f : 310.f;
					M->TravelSeconds = .26f;
					M->InvulnerableSeconds = .18f;
					M->Effects.bEcho = true;
					B.Sound(*M,TEXT("Dodge"),0,1.16f);
				}
				(Air ? Set.AirDodges : Set.GroundDodges).Add(ID);
			}
		}
	}
	if (auto* M=Move(One,TEXT("skill7"),E::Strike,0,26,12)) Cast(*M,9,S::Bolt,13,3,0,Basic);
	if (auto* M=Move(Two,TEXT("skill15"),E::Strike,10,36,23)) Cast(*M,20,S::Bolt,15,4,0,Basic).Bone=TEXT("hand_l");
	if (auto* M=Move(Three,TEXT("skill16"),E::Strike,8,33,28)) Cast(*M,22,S::Bolt,22,7,195,Shock);
	Chain(One,12,23,Two,Arc); Chain(Two,23,33,Three,Lift);
	B.Branch(One,C::Light,Ring,19,23,T::Pause);
	B.Branch(Two,C::Light,Rain,29,33,T::Pause);
	if (auto* M=Move(Arc,TEXT("skill3"),E::Strike,21,49,39)) Cast(*M,33,S::Chain,18,5,395,Shock);
	if (auto* M=Move(Ring,TEXT("skill4"),E::Strike,19,49,39))
		Cast(*M,32,S::Nova,23,9,285,Shock);
	// Upgrade only the original airborne launch. Leave designer-authored travel untouched.
	bool bTravelChanged=false;
	for (auto& M : Set.Moves)
		if (M.ID == Ring && M.Hits.Num()==1 && M.Hits[0].Reaction.PushDistance==0.f &&
			(M.Hits[0].Knockback==420.f || M.Hits[0].Knockback==0.f))
		{
			auto& H=M.Hits[0];
			H.Knockback=0.f;
			H.Reaction.PushDistance=120.f;
			H.Reaction.PushSeconds=.23f;
			bTravelChanged=true;
		}
	if (auto* M=Move(Rain,TEXT("skill9"),E::Strike,28,72,65))
		for (int F : {39,45,51,57}) Cast(*M,F,S::Blast,8,2,195,Basic).bLowStagger=true;
	if (auto* M=Move(Lift,TEXT("skill8"),E::Launcher,28,59,47))
	{
		M->FollowUp=Rise;
		Cast(*M,40,S::Blast,18,8,145,Shock).LaunchSpeed=810;
	}
	if (auto* M=Move(Rise,TEXT("skill20"),E::Rise,1,26,10,true))
	{
		M->Distance=465; M->TravelSeconds=.23f;
		M->Effects.bEcho=true;
	}
	if (auto* M=Move(Charge,TEXT("skill_casting_start"),E::Charge,0,24,0,false,1.f))
	{
		M->TapMove=Thunder; M->FollowUp=StormID;
		B.Sound(*M,TEXT("Rise"),0,1.25f);
	}
	if (auto* M=Move(Thunder,TEXT("skill12"),E::Strike,36,64,53)) Cast(*M,47,S::Blast,24,11,150,Shock);
	if (auto* M=Move(StormID,TEXT("skill_casting_fire_end"),E::Strike,0,44,32))
		Cast(*M,14,S::Blast,48,32,345,Storm);
	if (auto* M=Move(Well,TEXT("skill5"),E::Strike,53,84,73)) Cast(*M,67,S::Gravity,12,4,450,Shock);
	if (auto* M=Move(Rush,TEXT("skill20"),E::Strike,0,34,23))
	{
		M->Distance = 420.f; M->TravelSeconds=.27f; M->Effects.bEcho=true;
		Cast(*M,17,S::Nova,17,6,208,Shock);
	}
	Chain(Rush,23,32,Two,Arc);
	B.Entry(T::ForwardForward,C::Light,false,Rush);
	B.Entry(T::BackForward,C::Heavy,false,Well);
	if (auto* M=Move(Air1,TEXT("skill7"),E::AirStrike,2,22,11,true)) Cast(*M,9,S::Bolt,12,3,0,Basic);
	if (auto* M=Move(Air2,TEXT("skill15"),E::AirStrike,12,32,23,true)) Cast(*M,20,S::Bolt,14,4,0,Basic);
	if (auto* M=Move(Air3,TEXT("skill16"),E::AirStrike,13,33,26,true)) Cast(*M,22,S::Blast,19,6,150,Shock);
	if (auto* M=Move(Leap,TEXT("skill2"),E::AirStrike,4,32,19,true))
	{
		M->Distance=340; M->TravelSeconds=.19f;
		Cast(*M,14,S::Blast,17,5,150,Shock);
	}
	Chain(Rise,10,24,Air1,Dive); Chain(Air1,11,21,Air2,Dive); Chain(Air2,23,31,Air3,Dive);
	Chain(Leap,19,31,Air2,Dive);
	B.Branch(Air3,C::Heavy,Dive,26,32);
	B.Entry(T::ForwardForward,C::Light,true,Leap);
	B.Entry(T::BackForward,C::Heavy,true,Dive);
	if (auto* M=Move(Dive,TEXT("skill13"),E::DiveStart,14,24,-1,true))
	{
		M->VerticalSpeed=-1780; M->FollowUp=Loop;
	}
	if (auto* M=Move(Loop,TEXT("skill13"),E::DiveLoop,24,31,-1,true)) M->FollowUp=Land;
	if (auto* M=Move(Land,TEXT("skill13"),E::DiveLand,31,63,55))
		Cast(*M,32,S::Nova,41,23,328,Slam).Reaction.Type=R::Slam;
	for (bool Air : {false,true})
	{
		const FName ID=Air ? AirFire : Fire;
		if (auto* M=Move(ID,TEXT("skill7"),E::Shoot,4,21,11,Air,1.6f))
			Cast(*M,9,S::Bolt,6,1,0,Basic).bLowStagger=true;
		B.Branch(ID,C::Shoot,ID,12,20);
		if (!Air) B.Branch(ID,C::Shoot,Volley,17,20,T::Pause);
		Chain(ID,11,20,Air ? Air1 : One,Air ? Dive : Charge);
	}
	if (auto* M=Move(Volley,TEXT("skill3"),E::Shoot,20,50,44))
		for (int F : {30,33,36}) Cast(*M,F,S::Bolt,9,2,0,Basic).bLowStagger=true;
	B.Branch(Volley,C::Shoot,Fire,44,49);
	// Pausing after an aerial missile opens a gravity bridge into the dive.
	const FName AirWell(TEXT("Mage.AirGravity"));
	if (auto* M = Move(AirWell,TEXT("skill5"),E::AirStrike,58,80,70,true,1.6f))
		Cast(*M,65,S::Gravity,10,3,450,Shock);
	B.Branch(AirFire,C::Light,AirWell,16,20,T::Pause);
	B.Branch(AirWell,C::Heavy,Dive,70,79);
	if (Set.Parts.IsValidIndex(0))
	{
		auto& Staff = Set.Parts[0];
		if (Staff.Offset.Equals(FTransform(FVector(7,-2,0))))
		{
			Staff.Offset = FTransform(FRotator::ZeroRotator,FVector(-8,4,-62),FVector(4.6f,4.6f,5.2f));
			bTravelChanged = true;
		}
	}
	for (const auto& M : Set.Moves)
		if (M.ID != Set.GroundSwap && M.ID != Set.AirSwap && !M.bUninterruptible && M.LinkFrom>=0 &&
			M.Action!=E::Shoot && M.Action!=E::Reaction && M.Action!=E::Charge && M.Action!=E::Dodge)
			B.Branch(M.ID,C::Shoot,M.bAir ? AirFire : Fire,M.LinkFrom,M.EndFrame);
	return Set.Idle && B.Finish() && (!bTravelChanged || GhostCombatAssets::Save(&Set));
}
}

bool BuildGhostMage()
{
	const FString Path = TEXT("/Game/Combat/Data/DA_MageMoveSet");
	auto* Set = FPackageName::DoesPackageExist(Path) ? GhostSkillAssets::Load<UGhostMoveSetDataAsset>(Path)
		: NewObject<UGhostMoveSetDataAsset>(CreatePackage(*Path),TEXT("DA_MageMoveSet"),RF_Public|RF_Standalone|RF_Transactional);
	return Set && GhostMageAssets::Clip(TEXT("skill6")) && GhostMageAssets::Clip(TEXT("skill1")) && GhostMageAssets::Install(*Set);
}
