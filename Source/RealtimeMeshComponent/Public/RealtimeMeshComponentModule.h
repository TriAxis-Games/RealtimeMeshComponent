// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class IRealtimeMeshComponentPlugin : public IModuleInterface
{
public:
	/** Returns the module, loading it on demand. Avoid during shutdown: it may already be unloaded. */
	static inline IRealtimeMeshComponentPlugin& Get()
	{
		return FModuleManager::LoadModuleChecked<IRealtimeMeshComponentPlugin>("RealtimeMeshComponent");
	}

	/** True if the module is loaded; only call Get() when this is true. */
	static inline bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("RealtimeMeshComponent");
	}
};

REALTIMEMESHCOMPONENT_API DECLARE_LOG_CATEGORY_EXTERN(LogRealtimeMesh, Log, All);
