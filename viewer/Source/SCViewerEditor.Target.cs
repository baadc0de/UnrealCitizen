using UnrealBuildTool;
public class SCViewerEditorTarget : TargetRules
{
    public SCViewerEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        // Latest: the installed engine's own settings and include order (V9 / Unreal6_0 on UE 6.0).
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("SCViewer");
    }
}
