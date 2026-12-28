using UnrealBuildTool;

public class GhostEditor : ModuleRules
{
	public GhostEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] {
			"Core", "CoreUObject", "Engine", "Ghost", "InputCore", "EnhancedInput",
			"AssetRegistry", "AssetTools", "UnrealEd", "NavigationSystem", "AIModule",
			"Niagara", "NiagaraCore", "NiagaraEditor", "AudioEditor", "MotionWarping",
			"AnimGraph", "BlueprintGraph", "KismetCompiler",
			"StateTreeModule", "GameplayStateTreeModule", "StateTreeEditorModule",
			"StateTreeDeveloper", "GameplayCameras", "PropertyBindingUtils"
		});
	}
}
