# Which workspace crates a change can affect (dot-sourced by scripts/test.ps1 and scripts/ue_tests.ps1;
# docs/development/testing.md). Conservative by construction: anything it cannot attribute selects every crate.
#
#   . "$PSScriptRoot\lib\affected.ps1"
#   $a = Get-AffectedCrates -Root $root -Base origin/main
#   $a.All        every crate (a workspace-wide file changed)
#   $a.Changed    the crates a changed file belongs to or is read by
#   $a.Packages   those and every workspace crate depending on them, transitively (package names)
#   $a.Files      the changed files (committed since the merge base, staged, unstaged, untracked)
#   $a.Reasons    why each crate was selected

function Get-WorkspacePackages([string]$Root) {
    # (Native calls here run under Continue, in a scope of their own, and are judged by their exit code: git and cargo
    # write warnings to stderr, and when a caller runs the script in-process with its error stream redirected, Windows
    # PowerShell turns such a line into a terminating error under Stop.)
    $global:LASTEXITCODE = 9009 # a cargo that is not there would leave the last program's
    $meta = (& { $ErrorActionPreference = 'Continue'; & cargo metadata --format-version 1 --no-deps --manifest-path (Join-Path $Root 'Cargo.toml') }) | ConvertFrom-Json
    if ($global:LASTEXITCODE -ne 0) { throw 'cargo metadata failed (is cargo on the PATH, and the StarBreaker submodule checked out?)' }
    $byDir = @{}; $users = @{}; $names = @()
    foreach ($p in $meta.packages) {
        $names += $p.name
        $byDir[(Split-Path (Split-Path $p.manifest_path -Parent) -Leaf)] = $p.name
        # Normal, build and dev dependencies alike: a dev-dependency's change can break the user's tests.
        foreach ($d in $p.dependencies) { if ($d.path) { if (-not $users[$d.name]) { $users[$d.name] = @() }; $users[$d.name] += $p.name } }
    }
    return @{ ByDir = $byDir; Users = $users; Names = @($names | Sort-Object) }
}

function Get-AffectedCrates([string]$Root, [string]$Base = 'origin/main') {
    # Paths exactly as written: unquoted (core.quotepath=off keeps non-ASCII names literal) and read as UTF-8.
    $previous = [Console]::OutputEncoding
    [Console]::OutputEncoding = [System.Text.Encoding]::UTF8
    try {
        $mergeBase = (& { $ErrorActionPreference = 'Continue'; git -C $Root merge-base $Base HEAD })
        if ($global:LASTEXITCODE -ne 0 -or -not $mergeBase) { throw "git merge-base $Base HEAD failed" }
        $mergeBase = $mergeBase.Trim()
        # --no-renames: a moved file lists both its old path (whose readers break) and its new one.
        $diff = @(& { $ErrorActionPreference = 'Continue'; git -C $Root -c core.quotepath=off diff --no-renames --name-only $mergeBase })
        if ($global:LASTEXITCODE -ne 0) { throw "git diff --name-only $mergeBase failed" }
        $untracked = @(& { $ErrorActionPreference = 'Continue'; git -C $Root -c core.quotepath=off ls-files --others --exclude-standard })
        if ($global:LASTEXITCODE -ne 0) { throw 'git ls-files --others failed' }
    } finally { [Console]::OutputEncoding = $previous }
    # The owner's local input bindings: untracked and never committed (AGENTS.md), so no change a PR can carry.
    $local = @('game/Config/DefaultInput.ini', 'viewer/Config/DefaultInput.ini')
    $untracked = @($untracked | Where-Object { $local -notcontains $_ })
    $files = @(($diff + $untracked) | Where-Object { $_ } | Sort-Object -Unique)
    $ws = Get-WorkspacePackages $Root
    $result = @{ All = $false; Changed = @(); Packages = @(); Files = $files; MergeBase = $mergeBase; Reasons = @() }

    # Rust sources and manifests, for the paths they read outside their own src/ (include_str!, include_bytes!,
    # fixtures, corpus files, game configuration, other crates' test data).
    $rust = @(Get-ChildItem -Path (Join-Path $Root 'crates') -Recurse -File -Include *.rs, Cargo.toml, build.rs |
        Where-Object { $_.FullName -notmatch '\\target\\' })
    $texts = @{}
    foreach ($r in $rust) {
        $crate = $r.FullName.Substring((Join-Path $Root 'crates').Length + 1).Split('\')[0]
        $texts[$r.FullName] = @{ Crate = $crate; Text = (Get-Content $r.FullName -Raw) }
    }
    $changed = @{}
    foreach ($f in $files) {
        if ($f -match '^(Cargo\.toml|Cargo\.lock|\.cargo/|\.config/nextest\.toml|rust-toolchain|vendor/StarBreaker|scripts/lib/affected\.ps1$)') {
            $result.All = $true; $result.Reasons += "$f -> every crate"; continue
        }
        if ($f -match '^crates/([^/]+)/(src/|Cargo\.toml$|build\.rs$)') { $changed[$Matches[1]] = $true; continue }
        # Any other file: its own crate when it lies under crates/<name>/, and every crate whose sources hold a string
        # literal naming the file or its directory (`"../uc-pack/fixtures"`, `"game/Config/Scenarios/{name}.json"`,
        # `"corpus/expected.json"`): a path the code reads, not a comment citing a document.
        $own = if ($f -match '^crates/([^/]+)/(.*)$') { $Matches[1] } else { $null }
        $inner = if ($own) { $Matches[2] } else { $f }
        $dir = (Split-Path $inner -Parent) -replace '\\', '/'
        $leaf = Split-Path $f -Leaf
        $patterns = @()
        # The file itself, or a file of its directory (the string ends there, or one name below it).
        foreach ($d in @($(if ($own) { "$own/$dir"; $dir } else { $dir }) | Where-Object { $_ -and $_.Length -ge 6 } | Sort-Object -Unique)) {
            $patterns += @{ Needle = $d; Regex = '"[^"\r\n]*' + [regex]::Escape($d) + '(/[^/"\r\n]*)?"' }
        }
        if ($leaf.Length -ge 6) { $patterns += @{ Needle = $leaf; Regex = '["/]' + [regex]::Escape($leaf) + '"' } }
        if ($own) { $changed[$own] = $true; $result.Reasons += "$f -> $own (its crate)" }
        foreach ($t in $texts.Values) {
            foreach ($p in $patterns) {
                if ($t.Text.Contains($p.Needle) -and $t.Text -match $p.Regex) {
                    $n = $p.Needle
                    if (-not $changed[$t.Crate]) { $result.Reasons += "$f -> $($t.Crate) (names '$n')" }
                    $changed[$t.Crate] = $true
                    break
                }
            }
        }
    }
    if ($result.All) {
        $result.Changed = @($ws.Names); $result.Packages = @($ws.Names); return $result
    }
    $result.Changed = @($changed.Keys | Sort-Object)
    $selected = @{}
    $queue = New-Object System.Collections.Queue
    foreach ($c in $result.Changed) { if ($ws.ByDir[$c]) { $queue.Enqueue($ws.ByDir[$c]) } }
    while ($queue.Count) {
        $n = $queue.Dequeue()
        if ($selected[$n]) { continue }
        $selected[$n] = $true
        foreach ($u in @($ws.Users[$n])) { if ($u -and -not $selected[$u]) { $queue.Enqueue($u) } }
    }
    $result.Packages = @($selected.Keys | Sort-Object)
    return $result
}
