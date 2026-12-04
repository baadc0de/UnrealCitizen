using System.IO;
using UnrealBuildTool;

// WP-N1b: the simulation session library (crates/ucsim, ucsim.dll; docs/04-persistent-universe.md section 3), staged by
// game/scripts/build_ucsim.ps1. The game owns it: the UnrealCitizen runtime module links it in every target, and it ships
// with the packaged game (unlike scbridge.dll). The viewer does not load it. Win64 only (Windows clients, D20).
public class UcSimLib : ModuleRules
{
    public UcSimLib(ReadOnlyTargetRules Target) : base(Target)
    {
        Type = ModuleType.External;
        PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, "include"));
        if (Target.Platform != UnrealTargetPlatform.Win64)
        {
            throw new BuildException("UcSimLib: no ucsim library for {0} (game/scripts/build_ucsim.ps1 builds Win64)", Target.Platform);
        }
        // Rust's MSVC cdylib: ucsim.dll plus its import library ucsim.dll.lib. Implicitly linked, so the DLL lives as long
        // as the process (a session lives as long as its game instance); copied beside the game module.
        string LibDir = Path.Combine(ModuleDirectory, "lib", "Win64");
        PublicAdditionalLibraries.Add(Path.Combine(LibDir, "ucsim.dll.lib"));
        RuntimeDependencies.Add("$(BinaryOutputDir)/ucsim.dll", Path.Combine(LibDir, "ucsim.dll"));
        RuntimeDependencies.Add("$(BinaryOutputDir)/ucsim.build.txt", Path.Combine(LibDir, "ucsim.build.txt"), StagedFileType.NonUFS);
        if (File.Exists(Path.Combine(LibDir, "ucsim.pdb")))
        {
            RuntimeDependencies.Add("$(BinaryOutputDir)/ucsim.pdb", Path.Combine(LibDir, "ucsim.pdb"), StagedFileType.DebugNonUFS);
        }
        // The replay corpus of WP-N2/N5 (crates/uc-conformance/corpus), read by the DLL corpus runner (/sim/corpus):
        // copied beside the binaries from its single source, so the editor and a packaged game run the same logs.
        string Corpus = Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "..", "..", "crates", "uc-conformance", "corpus"));
        foreach (string Name in new[] { "log.json", "expected.json", "perturbed.json", "arbitration.json", "arbitration-expected.json", "case-parsing.json" })
        {
            RuntimeDependencies.Add("$(BinaryOutputDir)/ucsim-corpus/" + Name, Path.Combine(Corpus, Name), StagedFileType.NonUFS);
        }
    }
}
