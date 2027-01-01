using UnrealBuildTool;

public class SCBridgeShaders : ModuleRules
{
    public SCBridgeShaders(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Projects", "RenderCore", "RHI" });
    }
}
