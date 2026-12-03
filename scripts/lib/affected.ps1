# Which workspace crates a change can affect (dot-sourced by scripts/test.ps1 and scripts/ue_tests.ps1; AGENTS.md
# "Testing"). Conservative by construction: anything it cannot attribute selects every crate.
#
#   . "$PSScriptRoot\lib\affected.ps1"
#   $a = Get-AffectedCrates -Root $root -Base origin/main
#   $a.All        every crate (a workspace-wide file changed)
#   $a.Changed    the crates a changed file belongs to or is read by
#   $a.Packages   those and every workspace crate depending on them, transitively (package names)
#   $a.Files      the changed files (committed since the merge base, staged, unstaged, untracked)
#   $a.Reasons    why each crate was selected

function Get-WorkspacePackages([string]$Root) {
    $meta = (& cargo metadata --format-version 1 --no-deps --manifest-path (Join-Path $Root 'Cargo.toml')) | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0) { throw 'cargo metadata failed (is the StarBreaker submodule checked out?)' }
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
    $mergeBase = (git -C $Root merge-base $Base HEAD).Trim()
    $files = @(git -C $Root diff --name-only $mergeBase) + @(git -C $Root ls-files --others --exclude-standard)
    $files = @($files | Where-Object { $_ } | Sort-Object -Unique)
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
        # Any other file: the crates whose sources name its directory or the file itself (`uc-pack/fixtures`,
        # `game/Config`, `corpus/expected.json`), and its own crate when it lies under crates/<name>/.
        $own = if ($f -match '^crates/([^/]+)/(.*)$') { $Matches[1] } else { $null }
        $inner = if ($own) { $Matches[2] } else { $f }
        $segments = $inner.Split('/')
        $needles = @()
        if ($own) { $needles += "$own/$($segments[0])"; $needles += $inner }
        if ($segments.Count -ge 2) { $needles += ($segments[0..1] -join '/') }
        $needles += (Split-Path $f -Leaf)
        if ($own) { $changed[$own] = $true; $result.Reasons += "$f -> $own (its crate)" }
        foreach ($t in $texts.Values) {
            foreach ($n in $needles) {
                # Inside a string literal on one line (a path the code reads), not a comment citing a document.
                if ($n.Length -ge 6 -and $t.Text.Contains($n) -and $t.Text -match ('"[^"\r\n]*' + [regex]::Escape($n))) {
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
