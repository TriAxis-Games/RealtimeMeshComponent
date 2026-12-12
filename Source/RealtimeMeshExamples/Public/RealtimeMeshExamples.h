// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Logging/LogMacros.h"

/** Log category for the example actors in RealtimeMeshExamples and RealtimeMeshProExamples. */
REALTIMEMESHEXAMPLES_API DECLARE_LOG_CATEGORY_EXTERN(LogRealtimeMeshExamples, Log, All);

class FRealtimeMeshExamplesModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;
};
