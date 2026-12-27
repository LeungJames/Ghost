#include "AI/GhostBossMoveSet.h"
#include "Animation/GhostBossAnimInstance.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimationGraphSchema.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_Slot.h"
#include "Core/CameraShakeAsset.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/DataValidation.h"
#include "Misc/PackageName.h"
#include "Sound/SoundBase.h"
#include "UObject/Package.h"

namespace GhostCombatAssets { bool Save(UObject* Asset); }

namespace GhostBossAssets
{
template<class T>
static T* Load(const FString& Path)
{
	return LoadObject<T>(nullptr, *(Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path)));
}

static bool ConnectPose(UEdGraphNode* Source, UEdGraphNode* Target)
{
	auto Pose = [](UEdGraphNode* Node, EEdGraphPinDirection Direction) -> UEdGraphPin*
	{
		for (auto* Pin : Node->Pins)
			if (Pin->Direction == Direction && UAnimationGraphSchema::IsLocalSpacePosePin(Pin->PinType)) return Pin;
		return nullptr;
	};
	auto* Out = Pose(Source, EGPD_Output);
	auto* In = Pose(Target, EGPD_Input);
	return Out && In && Source->GetGraph()->GetSchema()->TryCreateConnection(Out, In);
}

static UClass* BuildAnimClass(UAnimSequence* Idle)
{
	const FString Path(TEXT("/Game/Combat/Animation/ABP_GhostBoss"));
	if (FPackageName::DoesPackageExist(Path))
	{
		auto* Existing = Load<UAnimBlueprint>(Path);
		if (!Existing || Existing->ParentClass != UGhostBossAnimInstance::StaticClass()
			|| Existing->TargetSkeleton != Idle->GetSkeleton()) return nullptr;
		return Existing->GeneratedClass;
	}
	auto* Factory = NewObject<UAnimBlueprintFactory>();
	Factory->ParentClass = UGhostBossAnimInstance::StaticClass();
	Factory->TargetSkeleton = Idle->GetSkeleton();
	Factory->PreviewSkeletalMesh = Load<USkeletalMesh>(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
	auto* BP = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(UAnimBlueprint::StaticClass(), CreatePackage(*Path),
		TEXT("ABP_GhostBoss"), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	if (!BP) return nullptr;
	for (UEdGraph* Graph : BP->FunctionGraphs)
	{
		if (Graph->GetFName() != TEXT("AnimGraph")) continue;
		TArray<UAnimGraphNode_Root*> Roots;
		Graph->GetNodesOfClass(Roots);
		if (Roots.Num() != 1) return nullptr;
		FGraphNodeCreator<UAnimGraphNode_SequencePlayer> PlayerNode(*Graph);
		auto* Player = PlayerNode.CreateNode(false);
		Player->Node.SetSequence(Idle);
		Player->Node.SetLoopAnimation(true);
		Player->NodePosX = Roots[0]->NodePosX - 660;
		PlayerNode.Finalize();
		FGraphNodeCreator<UAnimGraphNode_Slot> SlotNode(*Graph);
		auto* Slot = SlotNode.CreateNode(false);
		Slot->Node.SlotName = TEXT("DefaultSlot");
		Slot->Node.bAlwaysUpdateSourcePose = true;
		Slot->NodePosX = Roots[0]->NodePosX - 290;
		SlotNode.Finalize();
		if (!ConnectPose(Player, Slot) || !ConnectPose(Slot, Roots[0])) return nullptr;
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(BP);
		FKismetEditorUtilities::CompileBlueprint(BP);
		if (BP->Status == BS_Error || !BP->GeneratedClass || !GhostCombatAssets::Save(BP)) return nullptr;
		return BP->GeneratedClass;
	}
	return nullptr;
}

static bool Validate(UGhostBossMoveSet* Set)
{
	if (!Set) return false;
	FDataValidationContext Context;
	if (Set->IsDataValid(Context) == EDataValidationResult::Valid) return true;
	for (const auto& Issue : Context.GetIssues()) UE_LOG(LogTemp, Error, TEXT("%s"), *Issue.Message.ToString());
	return false;
}

static bool Configure(UGhostBossMoveSet& Set)
{
	const FString Root(TEXT("/Game/AnimationPacks/BossyEnemy/Animations/"));
	Set.DisplayName = TEXT("WARDEN");
	Set.Idle = Load<UAnimSequence>(Root + TEXT("Boss_Idle"));
	if (!Set.Idle) return false;
	Set.AnimClass = BuildAnimClass(Set.Idle);
	if (!Set.AnimClass) return false;
	auto Movement = [&](const TCHAR* Name) { return Load<UAnimSequence>(Root + TEXT("InPlace/Movement/Boss_") + Name + TEXT("_InP")); };
	auto* Forward = Movement(TEXT("Walk_F"));
	auto* Back = Movement(TEXT("Walk_B"));
	auto* Left = Movement(TEXT("Walk_L"));
	auto* Right = Movement(TEXT("Walk_R"));
	auto* Run = Movement(TEXT("Run_F"));
	Set.Walk = {Forward, Forward, Right, Back, Back, Back, Left, Forward};
	Set.Run = {Run, Run, Right, Back, Back, Back, Left, Run};
	auto Part = [&](const TCHAR* Path, FName Bone)
	{
		auto& Visual = Set.Parts.AddDefaulted_GetRef();
		Visual.Mesh = Load<UStaticMesh>(Path);
		Visual.Bone = Bone;
		Visual.Offset = FTransform::Identity;
	};
	Part(TEXT("/Game/AnimationPacks/BossyEnemy/Weapon/SM_BossGreatsword"), TEXT("hand_r"));
	Part(TEXT("/Game/Combat/Guards/SM_WardenHelm"), TEXT("head"));
	Part(TEXT("/Game/Combat/Guards/SM_WardenShoulder_L"), TEXT("clavicle_l"));
	Part(TEXT("/Game/Combat/Guards/SM_WardenShoulder_R"), TEXT("clavicle_r"));
	// The sword mesh is already rebased to hand_r. Its blade runs obliquely in that space.
	Set.Grip = FTransform::Identity;
	Set.BladeBase = FVector(-9.f, 3.f, 4.f);
	Set.BladeTip = FVector(-47.f, -21.f, 127.f);

	const auto* Base = Load<UGhostMoveSetDataAsset>(TEXT("/Game/Combat/Data/DA_UnarmedEnemyMoveSet"));
	auto* Shake = Load<UCameraShakeAsset>(TEXT("/Game/Combat/Camera/CS_GhostImpact"));
	auto* SwingSound = Load<USoundBase>(TEXT("/Game/Combat/Audio/S_SwingHeavy"));
	auto* Heavy = Load<UGhostImpactProfile>(TEXT("/Game/Combat/Data/DA_ImpactHeavy"));
	auto* Slam = Load<UGhostImpactProfile>(TEXT("/Game/Combat/Data/DA_ImpactSlam"));
	auto* Launch = Load<UGhostImpactProfile>(TEXT("/Game/Combat/Data/DA_ImpactLaunch"));
	auto* Punch = Load<UGhostImpactProfile>(TEXT("/Game/Combat/Data/DA_ImpactPunch"));
	if (!Base || !Base->Style.Slash || !Shake || !SwingSound || !Heavy || !Slam || !Launch || !Punch) return false;
	Set.Style = Base->Style;
	Set.Style.Tint = FLinearColor(1.f, .095f, .012f);
	Set.Style.EchoThreshold = 600.f;

	auto Attack = [&](FName ID, const TCHAR* Clip, int32 Start, int32 End, float Rate) -> FGhostMoveDefinition&
	{
		auto& Move = Set.Moves.AddDefaulted_GetRef();
		Move.ID = ID;
		Move.Animation = Load<UAnimSequence>(Root + TEXT("InPlace/Attacks/Boss_Attack_") + Clip + TEXT("_InP"));
		Move.DrawFrame = Move.StartFrame = Start;
		Move.EndFrame = End;
		Move.Rate = Rate;
		Move.BlendIn = .17f;
		Move.BlendOut = .21f;
		Move.Effects.Sound = SwingSound;
		Move.Effects.Pitch = .76f;
		Move.Effects.Width = 75.f;
		Move.Effects.ReachScale = 1.05f;
		Move.Effects.TrailSeconds = .15f;
		return Move;
	};
	// All timing is authored in absolute frames of the in-place take, including the dash.
	auto Step = [](FGhostMoveDefinition& Move, float Distance, int32 From, int32 To)
	{
		const float FPS = Move.Rate * Move.FPS();
		if (FPS <= 0.f) return;
		Move.Distance = Distance;
		Move.TravelDelay = (From - Move.StartFrame) / FPS;
		Move.TravelSeconds = (To - From) / FPS;
	};
	auto Hit = [&](FGhostMoveDefinition& Move, int32 From, int32 To, float Damage, float Push = 0.f) -> FGhostHitWindow&
	{
		auto& Window = Move.Hits.AddDefaulted_GetRef();
		Window.Start = From;
		Window.End = To;
		Window.Damage = Damage;
		Window.Radius = 31.f;
		Window.Stun = Push > 0.f ? .48f : .22f;
		Window.Knockback = Push;
		Window.HitStop = Push > 0.f ? .065f : .035f;
		Window.Reaction.Type = Push > 0.f ? EGhostReactionType::Heavy : EGhostReactionType::Medium;
		Window.Impact = Heavy;
		Window.Shake = Shake;
		Window.ShakeScale = Push > 0.f ? .5f : .24f;
		if (Move.Effects.Start < 0)
		{
			Move.Effects.Start = From - 2;
			Move.Effects.SoundFrame = From - 5;
		}
		Move.Effects.End = To + 2;
		return Window;
	};
	auto GroundHit = [&](FGhostMoveDefinition& Move, int32 From, int32 To, float Damage, float Radius)
	{
		// The blade and its landing shockwave form a single damage window.
		auto& Window = Hit(Move, From, To, Damage, 510.f);
		Window.Shape = EGhostHitShape::Impact;
		Window.OriginOffset = FVector(190.f, -35.f, 12.f);
		Window.Radius = Radius;
		Window.Reaction.Type = EGhostReactionType::Slam;
		Window.Impact = Slam;
	};

	Set.GroundLight = TEXT("Boss.Swing");
	auto& Swing = Attack(Set.GroundLight, TEXT("Swing"), 34, 93, 1.15f);
	Step(Swing, 65, 41, 58);
	Hit(Swing, 61, 69, 18, 365).Radius = 40.f;
	auto& Upper = Attack(TEXT("Boss.Uppercut"), TEXT("Uppercut"), 56, 117, 1.12f);
	Step(Upper, 90, 68, 85);
	Upper.Effects.ArcTilt = 85.f;
	auto& Lift = Hit(Upper, 88, 95, 20);
	Lift.LaunchSpeed = 480.f;
	Lift.Stun = .5f;
	Lift.Impact = Launch;
	Lift.Reaction.Type = EGhostReactionType::Launch;

	auto& Rush = Attack(TEXT("Boss.RunningSimple"), TEXT("Running_Simple"), 3, 83, 1.18f);
	Step(Rush, 475, 6, 43);
	Rush.Effects.ArcTilt = -85.f;
	Hit(Rush, 50, 56, 22, 430);
	auto& Combo = Attack(TEXT("Boss.HandAndSwordSwing"), TEXT("HandAndSwordSwing"), 46, 141, 1.14f);
	Step(Combo, 64, 53, 68);
	auto& Backhand = Hit(Combo, 73, 78, 6);
	Backhand.Shape = EGhostHitShape::Fist;
	Backhand.Bone = TEXT("hand_l");
	Backhand.Impact = Punch;
	Hit(Combo, 82, 88, 6);
	Hit(Combo, 114, 121, 12, 330);
	Combo.Effects.Start = 80;
	Combo.Effects.SoundFrame = 78;

	auto& Double = Attack(TEXT("Boss.SwingAndSlam"), TEXT("SwingAndSlam"), 20, 142, 1.32f);
	Step(Double, 90, 26, 44);
	Hit(Double, 50, 57, 10);
	GroundHit(Double, 119, 124, 15, 170);
	auto& Quake = Attack(TEXT("Boss.RunningAOE"), TEXT("Running_WithAOEBlow"), 2, 88, 1.21f);
	Step(Quake, 490, 8, 45);
	Quake.Effects.ArcTilt = -80.f;
	GroundHit(Quake, 56, 61, 22, 205);
	auto& Charged = Attack(TEXT("Boss.ChargedCombo"), TEXT("ChargedCombo"), 181, 379, 1.36f);
	Step(Charged, 88, 194, 216);
	Hit(Charged, 222, 228, 7);
	Hit(Charged, 254, 261, 7);
	Hit(Charged, 295, 301, 8);
	GroundHit(Charged, 351, 356, 14, 165);

	auto& Break = Set.Moves.AddDefaulted_GetRef();
	Break.ID = TEXT("Boss.Stagger");
	Break.Action = EGhostAction::Reaction;
	Break.Animation = Load<UAnimSequence>(Root + TEXT("InPlace/Boss_Staggered_InP"));
	Break.EndFrame = 77;
	Break.Rate = .86f;
	auto& Death = Set.Moves.AddDefaulted_GetRef();
	Death.ID = TEXT("Boss.Death");
	Death.Action = EGhostAction::Reaction;
	Death.Animation = Load<UAnimSequence>(TEXT("/Game/Combat/Animations/AS_Hit_Large_Death_Seq_Locked"));
	if (!Death.Animation) return false;
	Death.EndFrame = Death.Animation->GetNumberOfSampledKeys() - 1;
	Set.Reactions.Moves.Add(EGhostReactionType::Death, Death.ID);

	// Newly unlocked moves win ties at half health. Recovery follows the montage.
	Set.Attacks = {
		{TEXT("Boss.SwingAndSlam"), 0, 400, 7.f, 1.35f, true},
		{TEXT("Boss.RunningAOE"), 380, 805, 8.f, 1.45f, true},
		{TEXT("Boss.ChargedCombo"), 0, 385, 13.f, 1.7f, true},
		{TEXT("Boss.Swing"), 0, 265, 2.2f, .95f},
		{TEXT("Boss.Uppercut"), 0, 405, 3.2f, 1.15f},
		{TEXT("Boss.RunningSimple"), 395, 755, 6.8f, 1.1f},
		{TEXT("Boss.HandAndSwordSwing"), 0, 245, 5.4f, 1.05f}
	};
	return true;
}
}

bool BuildGhostBoss()
{
	using namespace GhostBossAssets;
	const FString Path(TEXT("/Game/Combat/Data/DA_BossMoveSet"));
	if (FPackageName::DoesPackageExist(Path)) return Validate(Load<UGhostBossMoveSet>(Path));
	auto* Set = NewObject<UGhostBossMoveSet>(CreatePackage(*Path), TEXT("DA_BossMoveSet"),
		RF_Public | RF_Standalone | RF_Transactional);
	return Configure(*Set) && Validate(Set) && GhostCombatAssets::Save(Set);
}
