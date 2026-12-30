using System.IO;
using EpicGames.Core;
using UnrealBuildTool;

/// Builds Nanite data, Lumen cards and distance fields in a running game (WP-U7).
///
/// The engine's NaniteBuilder and MeshUtilities do not link into a game: NaniteBuilder depends on RenderCooker, for the
/// source image of a displacement map, and MeshUtilities on the editor. This module compiles the engine's sources in
/// place, from the engine's own folder:
///  - all of NaniteBuilder, with a stand-in for the one RenderCooker header (EngineShims);
///  - the three files of MeshUtilities that make cards and distance fields (Private/SCEngine*.cpp).
/// Nothing of the engine is copied and the engine is not changed. In the editor the engine's own modules do the work:
/// SCBridge links and loads this module in game targets (in Shipping the viewer's only).
public class SCMeshBuilder : ModuleRules
{
    public SCMeshBuilder(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        bUseUnity = false; // engine sources and ours stay separate translation units

        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "RenderAssets", "Chaos" });
        PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "RHI", "PhysicsCore", "ChaosCore", "GeometryCore",
            "ImageCore", "NaniteUtilities", "QuadricMeshReduction", "MeshUtilitiesCommon", "RawMesh" });

        string Developer = Path.Combine(EngineDirectory, "Source", "Developer");
        string NaniteBuilder = Path.Combine(Developer, "NaniteBuilder");
        ConditionalAddModuleDirectory(new DirectoryReference(NaniteBuilder));
        bForceIncludeTestsFolder = false;

        // Headers only. MeshBuild too: the code of it that the builder calls is the editor's, and the module needs
        // TargetPlatform, which does not compile in a game.
        PrivateIncludePathModuleNames.AddRange(new[] { "MeshBuild", "MeshUtilities", "MeshMergeUtilities" });
        PrivateIncludePaths.AddRange(new[]
        {
            Path.Combine(ModuleDirectory, "EngineShims"),
            Path.Combine(NaniteBuilder, "Public"),
            Path.Combine(NaniteBuilder, "Private"),
            Path.Combine(Developer, "MeshUtilities", "Private"),
            Path.Combine(EngineDirectory, "Source", "Runtime", "RenderAssets", "Internal"), // Nanite/NaniteFixupChunk.h
        });
        AddEngineThirdPartyPrivateStaticDependencies(Target, "metis");
        AddEngineThirdPartyPrivateStaticDependencies(Target, "MikkTSpace");
        AddEngineThirdPartyPrivateStaticDependencies(Target, "Embree");
    }
}
