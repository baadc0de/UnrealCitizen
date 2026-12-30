using UnrealBuildTool;
public class SCBridge : ModuleRules
{
    public SCBridge(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        // Each .cpp keeps its own file-local helpers (Arr, Str, SafeName, ...) in an anonymous namespace; unity
        // batching would merge them into one translation unit, and the batches differ by platform (MSVC on Win64
        // hit Arr/SafeName redefinitions that the Linux grouping did not).
        bUseUnity = false;
        // No archive library (WP-O1-4c): the importer and scbridge are the SCBridgeImport plugin's.
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "MeshDescription" });
        // Extracted Star Engine render constants (FSCStarEngine); staged with the plugin.
        RuntimeDependencies.Add("$(PluginDir)/Resources/StarEngineRender.json");
        // -SCPlayerDemo's built-in route (SCViewerAutomation), in both apps.
        RuntimeDependencies.Add("$(PluginDir)/Resources/Routes/player-demo.txt");
        PrivateDependencyModuleNames.AddRange(new[] { "Json", "StaticMeshDescription", "RenderCore", "RHI", "PhysicsCore", "Chaos", "ChaosCore", "GeometryCore", "ImageWrapper", "Projects", "Slate", "SlateCore", "InputCore", "ApplicationCore", "Niagara", "NiagaraShader", "XmlParser", "AudioMixer", "AudioExtensions", "SignalProcessing", "Synthesis", "AssetRegistry", "Renderer" });
        if (Target.bBuildEditor)
            PrivateDependencyModuleNames.AddRange(new[] { "TargetPlatform", "NaniteBuilder", "MeshBuilder", "MeshUtilities", "DerivedDataCache", "MeshBuild" });
        // Native p4k picker (WP-V1 startup screen): DesktopPlatform is a Developer module, absent from Shipping.
        bool bDesktopPlatform = Target.bBuildDeveloperTools;
        if (bDesktopPlatform) PrivateDependencyModuleNames.Add("DesktopPlatform");
        PrivateDefinitions.Add("SC_WITH_DESKTOP_PLATFORM=" + (bDesktopPlatform ? "1" : "0"));
        // Nanite, Lumen cards and distance fields built in a running game (WP-U7). In Shipping only the viewer has them.
        bool bMeshBuilder = Target.Type == TargetType.Game && Target.Platform == UnrealTargetPlatform.Win64 &&
                            (Target.Configuration == UnrealTargetConfiguration.Development || Target.Configuration == UnrealTargetConfiguration.DebugGame ||
                             (Target.Configuration == UnrealTargetConfiguration.Shipping && Target.Name == "SCViewer"));
        if (bMeshBuilder) PublicDependencyModuleNames.Add("SCMeshBuilder");
        PublicDefinitions.Add("SC_WITH_MESH_BUILDER=" + (bMeshBuilder ? "1" : "0"));
        // RPC harness and state log (WP-H1): a localhost HTTP server for scripted testing; desktop, not Shipping.
        bool bRpc = Target.Configuration != UnrealTargetConfiguration.Shipping &&
                    (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Linux || Target.Platform == UnrealTargetPlatform.Mac);
        if (bRpc) PrivateDependencyModuleNames.AddRange(new[] { "HTTPServer", "Sockets" });
        PrivateDefinitions.Add("SC_WITH_RPC=" + (bRpc ? "1" : "0"));
    }
}
