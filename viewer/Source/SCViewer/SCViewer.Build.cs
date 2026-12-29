using System.IO;
using UnrealBuildTool;
public class SCViewer : ModuleRules
{
    public SCViewer(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "SCBridge" });
        PrivateDependencyModuleNames.AddRange(new[] { "Slate", "SlateCore", "InputCore", "AppFramework", "Json" }); // AppFramework: the colour picker
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[] { "SCBridgeImport", "DynamicWind", "DynamicWindEditor", "AnimationCore",
                "SkeletalMeshDescription", "MeshDescription", "StaticMeshDescription", "RHI", "RenderCore" });
            // DynamicWind's public headers refer to its internal log declaration and shared shader types.
            string WindModule = GetModuleDirectory("DynamicWind");
            PrivateIncludePaths.Add(Path.Combine(WindModule, "Internal"));
            PrivateIncludePaths.Add(Path.GetFullPath(Path.Combine(WindModule, "..", "..", "Shaders")));
        }
        // Read at run time from Config (the game's effects, SCFxRules): staged with a packaged build.
        RuntimeDependencies.Add("$(ProjectDir)/Config/FX/effects.json", StagedFileType.UFS);
    }
}
