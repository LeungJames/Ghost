#include "GhostSkillBuilder.h"
#include "AI/GhostRivalProfile.h"
#include "Feedback/GhostCombatPresentationProfile.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/Skeleton.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "HAL/IConsoleManager.h"

bool BuildGhostRivalGym();

namespace GhostRivalAssets
{
using namespace GhostSkillAssets;

// All contacts are authored on the derived sequence's 60 Hz clock. Cross-fades
// between fragments finish before their active windows. Original clips stay intact.
struct FPiece
{
	UAnimSequence* Clip;
	int32 First, Last;
	int32 In, Out;
	int32 Blend = 0;
};

static UAnimSequence* Compose(FName ID, int32 Last, TConstArrayView<FPiece> Parts)
{
	const FString Name = TEXT("AS_Rival_")+ID.ToString().RightChop(6);
	const FString Path = TEXT("/Game/Combat/Animations/Rival/")+Name;
	const bool bGuard = ID == TEXT("Rival.Guard");
	auto* Existing = FPackageName::DoesPackageExist(Path) ? Load<UAnimSequence>(Path) : nullptr;
	const TCHAR* Stamp = TEXT("GhostGuardNaturalPace");
	if (Existing && (!bGuard || Existing->GetOutermost()->GetMetaData().HasValue(Existing,Stamp))) return Existing;
	if (Parts.IsEmpty()) return nullptr;
	for (const auto& Part : Parts)
	{
		if (!Part.Clip || !Part.Clip->GetDataModel() || Part.First >= Part.Last ||
			Part.In < 0 || Part.Out >= Part.Clip->GetNumberOfSampledKeys())
		{
			UE_LOG(LogTemp, Error, TEXT("Bad source for %s: %s [%d,%d]"), *Name, *GetNameSafe(Part.Clip), Part.In, Part.Out);
			return nullptr;
		}
	}
	auto* Source = Parts[0].Clip;
	auto* Copy = Existing ? Existing : DuplicateObject<UAnimSequence>(Source,CreatePackage(*Path),*Name);
	if (!Copy || !Copy->GetDataModel() || Copy->GetDataModel() == Source->GetDataModel())
	{
		UE_LOG(LogTemp,Error,TEXT("Could not duplicate animation model for %s"),*Name);
		return nullptr;
	}
	Copy->SetFlags(RF_Public|RF_Standalone|RF_Transactional);
	Copy->bEnableRootMotion = false;
	Copy->bForceRootLock = true;
	Copy->RootMotionRootLock = ERootMotionRootLock::RefPose;
	const bool bLeap = ID == TEXT("Rival.Fall");
	TArray<FName> Bones;
	Source->GetDataModel()->GetBoneTrackNames(Bones);
	auto& Controller = Copy->GetController();
	Controller.OpenBracket(FText::FromString(TEXT("Compose duel poses")),false);
	Controller.SetFrameRate(FFrameRate(60,1),false);
	Controller.SetNumberOfFrames(FFrameNumber(Last),false);
	bool bValid = !Bones.IsEmpty();
	for (FName Bone : Bones)
	{
		TArray<FVector3f> Location, Scale;
		TArray<FQuat4f> Rotation;
		Location.Reserve(Last+1);
		Scale.Reserve(Last+1);
		Rotation.Reserve(Last+1);
		FTransform T = FTransform::Identity;
		for (int32 I=0; I<=Last; ++I)
		{
			for (const auto& P : Parts)
			{
				if (I < P.First || I > P.Last) continue;
				const auto* Model = P.Clip->GetDataModel();
				if (!Model->IsValidBoneTrackName(Bone)) continue;
				const float Frame = FMath::Lerp(float(P.In),float(P.Out),float(I-P.First)/(P.Last-P.First));
				const int32 Index = FMath::FloorToInt(Frame);
				auto Key = Model->GetBoneTrackTransform(Bone,FFrameNumber(Index));
				const int32 Next = FMath::Min(Index+1,Model->GetNumberOfKeys()-1);
				Key.BlendWith(Model->GetBoneTrackTransform(Bone,FFrameNumber(Next)),Frame-Index);
				if (P.Blend > 0 && I < P.First+P.Blend)
					T.BlendWith(Key,FMath::SmoothStep(0.f,float(P.Blend),float(I-P.First)));
				else T = Key;
			}
			if (Bone == TEXT("root")) T = FTransform::Identity;
			if (T.ContainsNaN()) { bValid = false; break; }
			FVector Loc = T.GetLocation();
			if (bLeap && Bone == TEXT("pelvis"))
			{
				// The ground target and attack capsule remain fixed to the projected floor.
				const float Arc = FMath::Clamp(float(I-12)/46.f,0.f,1.f);
				Loc.Z += 4.f*Arc*(1.f-Arc)*107.f;
			}
			Location.Add(FVector3f(Loc));
			Rotation.Add(FQuat4f(T.GetRotation().GetNormalized()));
			Scale.Add(FVector3f(T.GetScale3D()));
		}
		if (!bValid || !Controller.SetBoneTrackKeys(Bone,Location,Rotation,Scale,false))
		{
			UE_LOG(LogTemp,Error,TEXT("Cannot set %d keys on %s / %s"),Location.Num(),*Name,*Bone.ToString());
			bValid = false;
			break;
		}
	}
	Controller.CloseBracket(false);
	if (!bValid || Copy->GetDataModel()->GetNumberOfKeys()!=Last+1)
	{
		UE_LOG(LogTemp,Error,TEXT("Invalid %s with %d tracks and %d keys (expected %d)"),
			*Name,Bones.Num(),Copy->GetDataModel()->GetNumberOfKeys(),Last+1);
		return nullptr;
	}
	Copy->PostEditChange();
	if (bGuard) Copy->GetOutermost()->GetMetaData().SetValue(Copy,Stamp,TEXT("1"));
	return GhostCombatAssets::Save(Copy) ? Copy : nullptr;
}

// Compare both hands and shoulder lines in mesh space. The sword magnifies a
// small change in wrist orientation, so include a virtual tip in the cost.
static UAnimSequence* NaturalGuard()
{
	auto Block = [](const TCHAR* Name)
	{
		return Load<UAnimSequence>(FString(TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_"))+Name+TEXT("_Seq"));
	};
	auto* Start = Block(TEXT("Start"));
	auto* Loop = Block(TEXT("Loop"));
	auto* End = Block(TEXT("End"));
	constexpr int32 Span = 64;
	if (!Start || !End || !Loop || Loop->GetNumberOfSampledKeys() <= Span) return nullptr;
	struct FPose
	{
		FVector P[5];
		double Cost(const FPose& Other) const
		{
			double Sum = 0.;
			for (int32 I=0; I<5; ++I) Sum += FVector::DistSquared(P[I],Other.P[I]);
			return Sum;
		}
	};
	auto At = [](const UAnimSequence& Clip,int32 Frame)
	{
		const auto& Skeleton = Clip.GetSkeleton()->GetReferenceSkeleton();
		auto Sample = [&](FName Bone)
		{
			FTransform T = FTransform::Identity;
			const auto* M = Clip.GetDataModel();
			for (int32 I=Skeleton.FindBoneIndex(Bone); I>0; I=Skeleton.GetParentIndex(I))
			{
				FName Key = Skeleton.GetBoneName(I);
				T *= M->IsValidBoneTrackName(Key) ? M->GetBoneTrackTransform(Key,FFrameNumber(Frame))
					: Skeleton.GetRefBonePose()[I];
			}
			return T;
		};
		auto Hand = Sample(TEXT("hand_r"));
		return FPose{{Hand.GetLocation(),Sample(TEXT("hand_l")).GetLocation(),Sample(TEXT("upperarm_l")).GetLocation(),
			Sample(TEXT("upperarm_r")).GetLocation(),Hand.TransformPosition(FVector(0,0,95))}};
	};
	const int32 FirstEnd = Start->GetNumberOfSampledKeys()-1;
	const FPose Enter = At(*Start,FirstEnd), Leave = At(*End,0);
	TArray<FPose> Poses;
	TArray<double> Motion;
	int32 Best = 0;
	double Score = BIG_NUMBER;
	for (int32 I=0; I<Loop->GetNumberOfSampledKeys(); ++I)
	{
		Poses.Add(At(*Loop,I));
		Motion.Add(I ? Motion[I-1]+Poses[I].Cost(Poses[I-1]) : 0.);
		if (I < Span) continue;
		const double Cost = Enter.Cost(Poses[I-Span])+Leave.Cost(Poses[I])+Motion[I]-Motion[I-Span];
		if (Cost < Score) { Score = Cost; Best = I-Span; }
	}
	UE_LOG(LogTemp,Display,TEXT("Rival guard natural loop [%d,%d]"),Best,Best+Span);
	const FPiece Pieces[] = {{Start,0,12,0,FirstEnd},{Loop,8,72,Best,Best+Span,4},
		{End,68,84,0,End->GetNumberOfSampledKeys()-1,4}};
	return Compose(TEXT("Rival.Guard"),84,Pieces);
}

static bool FinishPresentation(UGhostRivalProfile& Set)
{
	// Install only missing hit feedback. Shared player and enemy cues are never edited.
	auto* Template = Load<UGhostCombatPresentationProfile>(TEXT("/Game/Combat/Feedback/DA_UnarmedEnemyHit"));
	if (!Template) return false;
	bool bChanged = false;
	for (auto& Move : Set.Moves)
	{
		for (auto& H : Move.Hits)
		{
			if (H.Presentation) continue;
			const bool bHeavy = H.Reaction.Type == R::Heavy || H.Reaction.Type == R::Slam;
			const FName Name = H.Shape == EGhostHitShape::Impact ? TEXT("MoonFall") : H.LaunchSpeed > 0.f ?
				TEXT("MoonLift") : bHeavy ? TEXT("MoonHeavy") : TEXT("MoonSlash");
			auto* Profile = FindObjectFast<UGhostCombatPresentationProfile>(&Set,Name);
			if (!Profile)
			{
				Profile = NewObject<UGhostCombatPresentationProfile>(&Set,Name,RF_Transactional,Template);
				auto& Cue = Profile->Cue;
				Cue.Tint = FLinearColor(.71f,.84f,1.f);
				Cue.bSlam = H.Shape == EGhostHitShape::Impact;
				Cue.bLaunch = H.LaunchSpeed > 0.f;
				Cue.bHeavy = bHeavy;
				Cue.Stop = H.HitStop;
				Cue.FOV = bHeavy ? 3.4f : 1.65f;
				Cue.Shake = bHeavy ? 1.03f : .46f;
				Cue.Strength = bHeavy ? 1.21f : .82f;
				Cue.Rumble = bHeavy ? .62f : .27f;
			}
			H.Presentation = Profile;
			H.SwingSide = &H == &Move.Hits[0] ? 1.f : -1.f;
			bChanged = true;
		}
	}
	return !bChanged || GhostCombatAssets::Save(&Set);
}

static bool Build()
{
	const FString Path(TEXT("/Game/Combat/Data/DA_RivalMoveSet"));
	if (FPackageName::DoesPackageExist(Path))
	{
		auto* Existing = Load<UGhostRivalProfile>(Path);
		TArray<FText> Errors;
		if (!Existing || !Existing->CheckMoves(Errors)) return false;
		for (const auto& Choice : Existing->Attacks) if (!Existing->Find(Choice.ID)) return false;
		return FinishPresentation(*Existing);
	}
	const auto* Sword = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_KatanaMoveSet"));
	const auto* Human = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_HordeMeleeMoveSet"));
	if (!Sword || !Human) return false;
	auto* Set = NewObject<UGhostRivalProfile>(CreatePackage(*Path),TEXT("DA_RivalMoveSet"),
		RF_Public|RF_Standalone|RF_Transactional);
	Set->DisplayName = TEXT("WANING MOON");
	Set->Grip = Sword->Grip;
	Set->BladeBase = Sword->BladeBase;
	Set->BladeTip = Sword->BladeTip;
	Set->Style = Sword->Style;
	Set->Style.Tint = FLinearColor(.004f,.006f,.011f);
	Set->Style.EchoThreshold = 40.f;
	Set->GroundLight = TEXT("Rival.Probe");
	Set->GroundHit = Human->GroundHit;
	Set->AirHit = Human->AirHit;
	Set->Reactions = Human->Reactions;
	for (const auto& Move : Human->Moves)
		if (Move.Action == E::Reaction) Set->Moves.Add(Move);

	auto Blade = [&](FName Key) -> UAnimSequence*
	{
		const auto* Move = Sword->Find(Key);
		if (!Move || !Move->Animation)
		{
			UE_LOG(LogTemp,Error,TEXT("Required blade animation unavailable for %s"), *Key.ToString());
			return nullptr;
		}
		return Move->Animation.Get();
	};
	auto Block = [](const TCHAR* Key)
	{
		return Load<UAnimSequence>(FString(TEXT("/Game/Katana/Animations/08_Hit/08_Block/AS_Block_"))+Key+TEXT("_Seq"));
	};
	auto Span = [](UAnimSequence* Clip) { return Clip ? Clip->GetNumberOfSampledKeys()-1 : 0; };
	auto* Ready = Block(TEXT("Loop"));
	auto* Start = Block(TEXT("Start"));
	auto* End = Block(TEXT("End"));
	auto* Break = Block(TEXT("Hit_Break"));
	auto* Run = Load<UAnimSequence>(TEXT("/Game/Katana/Animations/04_Run/01_Run_F_0/AS_Run_Loop_F_0_Seq"));
	auto* Idle = Load<UAnimSequence>(TEXT("/Game/Katana/Animations/01_Idle/AS_Idle_Seq"));
	if (!Ready || !Run || !Start || !End || !Break || !Idle)
	{
		UE_LOG(LogTemp,Error,TEXT("Rival needs the idle, run, and all guard sources"));
		return false;
	}
	Set->Idle = Idle;
	Set->Run.Init(Run,8);
	auto* A = Blade(TEXT("Katana.Ground.Light01"));
	auto* B = Blade(TEXT("Katana.Ground.Light02"));
	auto* C3 = Blade(TEXT("Katana.Ground.Light03"));
	auto* Draw = Blade(TEXT("Katana.Ground.Draw"));
	auto* Dash = Blade(TEXT("Katana.Ground.Rush"));
	auto* Up = Blade(TEXT("Katana.Ground.Launcher"));
	auto* Impact = Blade(TEXT("Katana.Air.DiveLand"));
	auto* L = Blade(TEXT("Katana.Ground.Dodge.L_90"));
	auto* RStep = Blade(TEXT("Katana.Ground.Dodge.R_90"));
	auto* Back = Blade(TEXT("Katana.Ground.Dodge.B_180"));
	auto* Dive = Blade(TEXT("Katana.Air.DiveStart"));
	auto* DiveLoop = Blade(TEXT("Katana.Air.DiveLoop"));
	if (!A || !B || !C3 || !Draw || !Dash || !Up || !Impact || !L || !RStep || !Back || !Dive || !DiveLoop) return false;

	FBuilder Builder(*Set);
	auto Add = [&](FName ID, int32 Last, std::initializer_list<FPiece> Parts, int32 Distance=0,
		int32 From=0, int32 To=0) -> FMove&
	{
		auto& Move = *Builder.Add(ID,E::Strike,false,0,Last,-1);
		Move.Animation = ID == TEXT("Rival.Guard") ? NaturalGuard() : Compose(ID,Last,MakeArrayView(Parts.begin(),int32(Parts.size())));
		Move.Distance = Distance;
		Move.TravelDelay = From/60.f;
		Move.TravelSeconds = (To-From)/60.f;
		Move.DrawFrame = 0;
		Move.BlendIn = .08f;
		Move.BlendOut = .14f;
		return Move;
	};
	auto Cut = [&](FMove& Move,int32 Begin,int32 Finish,float Damage,bool bHeavy = false) -> FHit&
	{
		auto& Hit = Builder.Hit(Move,Begin,Finish,Damage,0.f,bHeavy ? .06f : .036f,
			bHeavy ? TEXT("Heavy") : TEXT("Light"));
		Hit.Stun = bHeavy ? .38f : .23f;
		Hit.bCanClash = false;
		Hit.Radius = 22.f;
		Hit.Reaction.Type = bHeavy ? R::Heavy : R::Medium;
		if (Move.Hits.Num() == 1)
			Builder.Sound(Move,bHeavy ? TEXT("SwingHeavy") : TEXT("SwingLight"),Begin-5,bHeavy ? .93f : 1.08f);
		return Hit;
	};
	auto& Brace = Add(TEXT("Rival.Guard"),84,{{Start,0,12,0,Span(Start)},
		{Ready,8,72,0,Span(Ready),4},{End,68,84,0,Span(End),4}});
	Builder.Sound(Brace,TEXT("Sheathe"),6,1.17f);
	auto& Broken = Add(TEXT("Rival.Break"),99,{{Break,0,99,0,Span(Break)}});
	Broken.Action = E::Reaction;
	Broken.DrawFrame = -1;
	auto& Probe = Add(TEXT("Rival.Probe"),45,{{A,0,17,0,9},{A,17,45,9,37}},42,3,16);
	Cut(Probe,17,23,9);
	auto& Double = Add(TEXT("Rival.Double"),76,{{A,0,19,0,9},{A,19,41,9,31},{B,33,76,0,43,5}},65,3,18);
	Cut(Double,19,25,8);
	Cut(Double,38,45,11);
	auto& Rush = Add(TEXT("Rival.Rush"),65,{{Dash,0,33,0,20},{Dash,33,65,20,48}},344,12,32);
	Cut(Rush,33,40,14);
	auto& Rise = Add(TEXT("Rival.Rise"),52,{{Up,0,18,0,7},{Up,18,52,7,41}},80,1,17);
	auto& Lift = Cut(Rise,18,26,11);
	Lift.LaunchSpeed = 398.f;
	Lift.Stun = .42f;
	Lift.Reaction.Type = R::Launch;

	// Identical through frame 13. The delayed take settles deeper onto the back
	// foot before it releases. The hand leaves the scabbard four frames before contact.
	auto& Quick = Add(TEXT("Rival.Quick"),56,{{Draw,0,13,0,5},{Draw,13,25,5,14},{Draw,25,56,14,45}},134,10,24);
	Cut(Quick,25,31,13);
	Quick.DrawFrame = 21;
	Builder.Sound(Quick,TEXT("Draw"),16,1.12f);
	auto& Delay = Add(TEXT("Rival.Delay"),82,{{Draw,0,13,0,5},{Draw,13,39,5,8},{Draw,39,51,8,14},
		{Draw,51,82,14,45}},134,36,50);
	Cut(Delay,51,57,18,true);
	Delay.DrawFrame = 47;
	Builder.Sound(Delay,TEXT("Draw"),39,.74f);
	auto& Feint = Add(TEXT("Rival.Feint"),83,{{Draw,0,13,0,5},{RStep,13,33,0,19,5},{Draw,27,52,0,14,6},
		{Draw,52,83,14,45}},132,36,51);
	Cut(Feint,52,58,15,true);
	Feint.DrawFrame = 48;
	Builder.Sound(Feint,TEXT("Draw"),18,.81f);
	for (const bool bLeft : {false,true})
	{
		auto* Clip = Blade(bLeft ? TEXT("Katana.Ground.CounterL") : TEXT("Katana.Ground.CounterR"));
		auto& Move = Add(bLeft ? TEXT("Rival.ReturnL") : TEXT("Rival.ReturnR"),53,
			{{Clip,0,23,0,14},{Clip,23,53,14,40}},72,6,22);
		Cut(Move,23,30,13);
	}
	auto& Triple = Add(TEXT("Rival.Triple"),110,{{A,0,18,0,9},{A,18,39,9,30},
		{B,32,60,0,28,4},{C3,53,76,0,6,6},{C3,76,110,6,40}},58,2,17);
	Cut(Triple,18,24,7);
	Cut(Triple,37,44,8);
	Cut(Triple,76,89,15,true);
	auto& Mirror = Add(TEXT("Rival.Mirror"),70,{{Dash,0,41,0,20},{Dash,41,70,20,48}},290,28,40);
	auto& Blue = Cut(Mirror,41,48,19,true);
	Blue.Threat = EGhostThreatType::Blue;
	auto& Fall = Add(TEXT("Rival.Fall"),91,{{Dive,0,26,0,9},{DiveLoop,20,57,0,19,6},
		{Impact,51,58,0,3,5},{Impact,58,91,3,36}},220,12,56);
	auto& Red = Cut(Fall,58,61,22,true);
	Red.Shape = EGhostHitShape::Impact;
	Red.Threat = EGhostThreatType::Red;
	Red.OriginOffset = FVector(80,0,20);
	Red.bCanBeClashed = false;
	Red.Radius = 153.f;
	Red.Reaction.Type = R::Slam;
	Red.Knockback = 420.f;
	Builder.Sound(Fall,TEXT("Slam"),58,.84f);
	auto& Chase = Add(TEXT("Rival.Chase"),46,{{A,0,18,0,9},{A,18,46,9,37}},72,4,17);
	Cut(Chase,18,24,9).Knockback = 260.f;
	auto& Follow = Add(TEXT("Rival.Follow"),48,{{B,0,14,0,5},{B,14,48,5,39}},80,1,13);
	Cut(Follow,14,21,11,true);
	for (bool bLeft : {true,false})
	{
		auto& Move = Add(bLeft ? TEXT("Rival.StepL") : TEXT("Rival.StepR"),24,{{bLeft ? L : RStep,0,24,0,19}});
		Move.InvulnerableSeconds = .1f;
		Move.Effects.bEcho = true;
		Builder.Sound(Move,TEXT("Dodge"),1);
	}
	auto& Retreat = Add(TEXT("Rival.Retreat"),24,{{Back,0,24,0,19}},-130,2,18);
	Retreat.InvulnerableSeconds = .1f;
	Retreat.Effects.bEcho = true;
	Builder.Sound(Retreat,TEXT("Dodge"),1);

	Set->Attacks = {
		{TEXT("Rival.Guard"),0,180,2.f,.33f,false,.83f},
		{TEXT("Rival.Double"),0,174,3.f,.34f},
		{TEXT("Rival.Probe"),0,166,1.4f,.29f},
		{TEXT("Rival.Rise"),0,200,3.f,.46f,false,.42f},
		{TEXT("Rival.Triple"),0,167,5.f,.53f,true},
		{TEXT("Rival.Chase"),0,182,4.f,.4f,true},
		{TEXT("Rival.Mirror"),168,432,7.f,.72f,true},
		{TEXT("Rival.Fall"),158,420,7.f,.8f,true},
		{TEXT("Rival.Feint"),120,264,4.5f,.42f,true},
		{TEXT("Rival.Quick"),115,267,2.1f,.35f},
		{TEXT("Rival.Delay"),115,267,2.6f,.48f},
		{TEXT("Rival.Rush"),263,505,3.f,.48f},
		{TEXT("Rival.StepL"),0,400,2.5f,.08f,false,.24f},
		{TEXT("Rival.StepR"),0,400,2.5f,.08f,false,.24f},
		{TEXT("Rival.Retreat"),0,220,2.5f,.1f,false,.2f}
	};
	return Builder.Finish() && FinishPresentation(*Set);
}
}

static FAutoConsoleCommand GhostUpgradeRivalCommand(TEXT("Ghost.UpgradeRivalCombat"),
	TEXT("Upgrade duel combat without rebuilding the arena."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool bOK = GhostRivalAssets::NaturalGuard() != nullptr;
		UE_LOG(LogTemp,Display,TEXT("Ghost.UpgradeRivalCombat %s"),bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));

static FAutoConsoleCommand GhostBuildRivalCommand(TEXT("Ghost.BuildRival"),
	TEXT("Create the rival sword moves and duel arena while preserving existing authored packages."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const bool bOK = GhostRivalAssets::Build() && BuildGhostRivalGym();
		UE_LOG(LogTemp, Display, TEXT("Ghost.BuildRival %s"), bOK ? TEXT("PASS") : TEXT("FAIL"));
	}));
