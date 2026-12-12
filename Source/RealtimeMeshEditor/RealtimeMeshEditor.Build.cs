// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class RealtimeMeshEditor : ModuleRules
{
    public RealtimeMeshEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "RealtimeMeshComponent",
                // Included by the public headers (widgets, commands, the details customization, the settings class).
                "Slate",
                "SlateCore",
                "PropertyEditor",
                "DeveloperSettings",
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "Engine",
                "AssetTools",
                "UnrealEd",
                "ToolMenus",
                "Projects",
                "RenderCore",
                "RHI",
                "ContentBrowser",
            }
        );

    }
}