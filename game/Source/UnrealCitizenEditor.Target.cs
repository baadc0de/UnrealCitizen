using UnrealBuildTool;
public class UnrealCitizenEditorTarget : TargetRules
{
    public UnrealCitizenEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        // Latest: the engine's own settings and include order (V9 / Unreal6_0 on UE 6.0).
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.AddRange(new[] { "UnrealCitizen", "UnrealCitizenEditor" });
    }
}
