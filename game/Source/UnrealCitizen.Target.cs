using UnrealBuildTool;
public class UnrealCitizenTarget : TargetRules
{
    public UnrealCitizenTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        // Latest: the engine's own settings and include order (V8 / Unreal5_9 on UE 5.9).
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("UnrealCitizen");
        // A Shipping build keeps its log (Saved/Logs, or -abslog=): Shipping has no RPC harness, so the log is the only
        // evidence of the simulation session's lifetime there (UCSIM_SESSION / UCGRANT_SESSION; WP-N1 Lifetime gate) and of
        // a crash on the owner's machine. Logging in Shipping needs its own build environment (engine modules built for this
        // target alone); Development keeps the shared one.
        if (Target.Configuration == UnrealTargetConfiguration.Shipping)
        {
            BuildEnvironment = TargetBuildEnvironment.Unique;
            bUseLoggingInShipping = true;
        }
    }
}
