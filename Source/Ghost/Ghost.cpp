// Copyright Epic Games, Inc. All Rights Reserved.

#include "Ghost.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

class FGhostModule final : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		FDefaultGameModuleImpl::StartupModule();
#if WITH_EDITOR
		// UnrealEditor -game mounts MCP scripts without the editor types they import.
		// Leave the editor, PIE, commandlets and explicit Python overrides alone.
		if (IsRunningGame() && !GIsEditor && !IsRunningCommandlet())
		{
			if (IConsoleVariable* Python = IConsoleManager::Get().FindConsoleVariable(TEXT("Engine.Python.IsEnabledByDefault")))
			{
				Python->Set(0, ECVF_SetByProjectSetting);
			}
		}
#endif
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FGhostModule, Ghost, "Ghost");

DEFINE_LOG_CATEGORY(LogGhost)
