#include "AI/GhostEnemyStateTree.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/StateTreeAIComponentSchema.h"
#include "Misc/PackageName.h"
#include "StateTree.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"
#include "StateTreeFactory.h"
#include "StateTreeState.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

bool BuildGhostEnemyAssets()
{
	const FString PackageName = TEXT("/Game/Combat/AI/ST_CombatEnemy");
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName))
	{
		// Preserve artist edits when the starter-asset command runs again.
		const auto* Existing = LoadObject<UStateTree>(nullptr, *(PackageName + TEXT(".") + AssetName));
		return Existing && Existing->IsReadyToRun();
	}

	UPackage* Package = CreatePackage(*PackageName);
	auto* Factory = NewObject<UStateTreeFactory>();
	Factory->SetSchemaClass(UStateTreeAIComponentSchema::StaticClass());
	auto* Tree = Cast<UStateTree>(Factory->FactoryCreateNew(UStateTree::StaticClass(), Package,
		FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	auto* EditorData = Tree ? Cast<UStateTreeEditorData>(Tree->EditorData) : nullptr;
	if (!EditorData || EditorData->SubTrees.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("Could not create the enemy StateTree with the AI component schema"));
		return false;
	}

	using ETrigger = EStateTreeTransitionTrigger;
	using EAction = EGhostEnemyAction;
	UStateTreeState& Root = *EditorData->SubTrees[0];
	auto AddAction = [&Root](FName Name, EAction Action) -> UStateTreeState&
	{
		UStateTreeState& State = Root.AddChildState(Name);
		if (Action != EAction::Chase && Action != EAction::Cooldown)
		{
			State.AddEnterCondition<FGhostEnemyCondition>().GetInstanceData().Action = Action;
		}
		State.AddTask<FGhostEnemyTask>().GetInstanceData().Action = Action;
		State.AddTransition(Action == EAction::Punch ? ETrigger::OnStateFailed : ETrigger::OnStateCompleted,
			EStateTreeTransitionType::GotoState, &Root);
		return State;
	};

	// Root selects the first eligible child. Cooldown is reached only after a completed punch.
	AddAction(TEXT("Dead"), EAction::Dead);
	AddAction(TEXT("Hit stun or airborne"), EAction::Stunned);
	AddAction(TEXT("Passive or no target"), EAction::Idle);
	UStateTreeState& Punch = AddAction(TEXT("Face and punch"), EAction::Punch);
	AddAction(TEXT("Chase"), EAction::Chase);
	UStateTreeState& Cooldown = AddAction(TEXT("Recover"), EAction::Cooldown);
	Punch.AddTransition(ETrigger::OnStateSucceeded, EStateTreeTransitionType::GotoState, &Cooldown);

	UStateTreeEditingSubsystem::MarkAsModified(Tree);
	FStateTreeCompilerLog Log;
	if (!UStateTreeEditingSubsystem::CompileStateTree(Tree, Log) || !Tree->IsReadyToRun())
	{
		Log.DumpToLog(Tree, LogTemp);
		UE_LOG(LogTemp, Error, TEXT("Failed to compile %s"), *PackageName);
		return false;
	}
	FAssetRegistryModule::AssetCreated(Tree);
	Tree->MarkPackageDirty();
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	return UPackage::SavePackage(Package, Tree, *Filename, Args);
}
