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
            PrivateDependencyModuleNames.AddRange(new[] { "SCBridgeImport", "AnimationCore", "GeometryCore",
                "SkeletalMeshDescription", "MeshDescription", "StaticMeshDescription", "RHI", "RenderCore" });
        }
        // Read at run time from Config (the game's effects, SCFxRules): staged with a packaged build.
        RuntimeDependencies.Add("$(ProjectDir)/Config/FX/effects.json", StagedFileType.UFS);
    }
}
