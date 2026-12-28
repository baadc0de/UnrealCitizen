# The cargo target directory every script of this repository builds into (docs/development/building.md), and the way a
# script sets environment variables for its own cargo calls.
#
#   . "$PSScriptRoot\lib\target.ps1"
#   $target = Get-CargoTargetDir -Root $root                       # the directory, nothing changed
#   $saved = Enter-ScriptEnvironment @{ CARGO_TARGET_DIR = $target }
#   try { ... cargo ... } finally { Exit-ScriptEnvironment $saved }
#
# The rule: each checkout (the main one, every worktree) builds into its own <root>\target, unless the caller already
# set CARGO_TARGET_DIR, which every script then honours. Sharing one directory between checkouts saves only the
# registry dependencies (a workspace crate's fingerprint carries its path) and leaves one set of stale variants per
# checkout behind (scripts/prune_target.ps1). Scripts read artifacts from the returned path, never from a literal
# `target/`.
#
# A script leaves the environment as it found it. Called in-process (`& scripts/test.ps1`), a variable a script set and
# left behind is the next script's "caller override": after a run in checkout A, a run in checkout B would build into
# A's target or measure A's packs. So what a script sets, it sets for the time of its cargo calls and restores in
# `finally` (which also runs on `exit` and `return`): the caller's own value, relative or not, comes back as it was.
#
# One exception to the directory rule, stated where it is made: the editor's prep tests open
# <root>\target\debug\scviewer.exe, so scripts/ue_tests.ps1 builds the pack writer exactly there.

# The absolute target directory for a checkout: the caller's CARGO_TARGET_DIR when set (a relative one against the
# current location, as cargo would read it at this moment), else <Root>\target. Changes nothing.
function Get-CargoTargetDir([Parameter(Mandatory)][string]$Root) {
    if (-not $env:CARGO_TARGET_DIR) { return (Join-Path $Root 'target') }
    if ([IO.Path]::IsPathRooted($env:CARGO_TARGET_DIR)) { return $env:CARGO_TARGET_DIR }
    return [IO.Path]::GetFullPath((Join-Path (Get-Location).Path $env:CARGO_TARGET_DIR))
}

# Sets each named environment variable and returns what they held before, for Exit-ScriptEnvironment.
function Enter-ScriptEnvironment([Parameter(Mandatory)][hashtable]$Values) {
    $saved = @{}
    foreach ($name in $Values.Keys) {
        $saved[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
        [Environment]::SetEnvironmentVariable($name, [string]$Values[$name], 'Process')
    }
    return $saved
}

# Puts back what Enter-ScriptEnvironment returned (a variable that was unset is removed again).
function Exit-ScriptEnvironment([hashtable]$Saved) {
    if (-not $Saved) { return }
    foreach ($name in $Saved.Keys) { [Environment]::SetEnvironmentVariable($name, $Saved[$name], 'Process') }
}
