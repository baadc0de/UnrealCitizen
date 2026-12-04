# The cargo target directory every script of this repository builds into (AGENTS.md "Building").
#
#   . "$PSScriptRoot\lib\target.ps1"
#   $target = Set-CargoTargetDir -Root $root
#
# The rule: each checkout (the main one, every worktree) builds into its own <root>\target, unless the caller already
# set CARGO_TARGET_DIR, which every script then honours. Sharing one directory between checkouts saves only the
# registry dependencies (a workspace crate's fingerprint carries its path) and leaves one set of stale variants per
# checkout behind (scripts/prune_target.ps1). The function sets the variable for the process and returns the
# absolute directory; scripts read artifacts from the returned path, never from a literal `target/`.
#
# One exception, stated where it is made: the editor's prep tests open <root>\target\debug\scviewer.exe, so
# scripts/ue_tests.ps1 builds the pack writer exactly there.
function Set-CargoTargetDir([Parameter(Mandatory)][string]$Root) {
    if (-not $env:CARGO_TARGET_DIR) { $env:CARGO_TARGET_DIR = Join-Path $Root 'target' }
    elseif (-not [IO.Path]::IsPathRooted($env:CARGO_TARGET_DIR)) {
        # cargo reads a relative value against its working directory; pin it so every step agrees.
        $env:CARGO_TARGET_DIR = [IO.Path]::GetFullPath((Join-Path (Get-Location).Path $env:CARGO_TARGET_DIR))
    }
    return $env:CARGO_TARGET_DIR
}
