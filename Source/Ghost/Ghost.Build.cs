// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Ghost : ModuleRules
{
	public Ghost(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "AnimationCore" });
		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"MotionWarping", "Niagara", "ProceduralMeshComponent",
			"UMG",
			"Slate", "SlateCore", "GameplayCameras", "CinematicCamera",
			"AIModule", "GameplayTasks", "NavigationSystem", "StateTreeModule", "GameplayStateTreeModule"
		});
	}
}
