// Copyright (c) 2015-2026 TriAxis Games, L.L.C. All Rights Reserved.

using System;
using System.IO;
using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildBase;
using UnrealBuildTool;

public class RealtimeMeshComponent : ModuleRules
{
    static int CachedProviderApiVersion = -1;

    // Detects the runtime-Nanite provider engine fork by scanning NaniteResources.h for the
    // UE_NANITE_PROVIDER_API_VERSION marker (the header exists on stock and fork engines alike, so
    // __has_include can't tell them apart). Returns the provider API version, or 0 without the fork.
    // Static so RealtimeMeshNanite.Build.cs can reuse it.
    public static int GetNaniteProviderApiVersion()
    {
        if (CachedProviderApiVersion < 0)
        {
            // Test override: RMC_FORCE_STOCK_NANITE=1 forces 0 so a fork checkout can exercise the stock
            // tier-B/C path (validation only).
            string ForceStock = Environment.GetEnvironmentVariable("RMC_FORCE_STOCK_NANITE");
            if (!string.IsNullOrEmpty(ForceStock) && ForceStock != "0")
            {
                Log.TraceInformation("RealtimeMesh: RMC_FORCE_STOCK_NANITE set - forcing stock Nanite path (tier B/C), ignoring any provider fork.");
                CachedProviderApiVersion = 0;
                return CachedProviderApiVersion;
            }

            CachedProviderApiVersion = 0;
            string Header = Path.Combine(Unreal.EngineDirectory.FullName,
                "Source", "Runtime", "Engine", "Public", "Rendering", "NaniteResources.h");
            if (File.Exists(Header))
            {
                string Text = File.ReadAllText(Header);
                Match M = Regex.Match(Text, @"#define\s+UE_NANITE_PROVIDER_API_VERSION\s+(\d+)");
                if (M.Success)
                {
                    CachedProviderApiVersion = int.Parse(M.Groups[1].Value);
                }
                // TODO: remove once every fork checkout has the marker macro. Fallback for stale forks.
                else if (Regex.IsMatch(Text, @"struct\s+FResourcesProvider\b"))
                {
                    CachedProviderApiVersion = 1;
                    Log.TraceInformation("RealtimeMesh: detected the Nanite provider fork via the struct-name heuristic (UE_NANITE_PROVIDER_API_VERSION macro not found - stale fork checkout).");
                }
            }
        }
        return CachedProviderApiVersion;
    }

    public RealtimeMeshComponent(ReadOnlyTargetRules rules) : base(rules)
    {
        bLegacyPublicIncludePaths = false;
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        bUseUnity = false;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

        PublicDefinitions.Add("WITH_REALTIME_MESH=1");

        // Runtime-Nanite tier, defined on the core module so every dependent module agrees on it.
        int ProviderApi = GetNaniteProviderApiVersion();
        PublicDefinitions.Add("RMC_NANITE_ENGINE_PROVIDER_VERSION=" + ProviderApi);
        PublicDefinitions.Add("RMC_NANITE_ENGINE_PROVIDER=" + (ProviderApi >= 1 ? "1" : "0"));

        // For RayTracing definitions.
        PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Shaders", "Shared"));

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "GeometryCore",
                "RenderCore",
                "RHI",
                // The public headers derive from engine components and expose collision and Chaos types.
                "Engine",
                "PhysicsCore",
                "Chaos",
            }
            );

        // The scene proxy reads its primitive scene info's static mesh list before switching versions.
        PrivateIncludePathModuleNames.Add("Renderer");

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "NavigationSystem",
				"DeveloperSettings",
                "Projects",
                "ChaosCore",
                // RealtimeMeshStaticMeshConverter: MeshDescription (editor) and render-data import paths.
                "MeshDescription",
                "StaticMeshDescription",
                "MeshConversion",
            }
            );
    }
}
