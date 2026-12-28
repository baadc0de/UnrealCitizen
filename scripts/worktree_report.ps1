# Reports what each git worktree of this repository holds on disk (docs/development/building.md). Report only: it removes
# nothing; the owner decides what goes.
#
#   powershell -ExecutionPolicy Bypass -File scripts/worktree_report.ps1             # a table, largest first
#   ... -Markdown                                    # the same as a Markdown table (for a PR body)
#   ... -NoFetchState                                # do not ask GitHub (gh) about branches git cannot place
#
# Columns, in GB: target (cargo), cache (the archive cache), out (exports, logs), SC (game/Content/SC, prepared
# content), Interm. (every Unreal Intermediate directory: game, viewer, plugins), Staged (*/Saved/StagedBuilds).
# Merged: `yes` when the branch head is an ancestor of origin/main; `squash` (the way work packages are merged) when
# GitHub reports a merged pull request of the branch whose head commit is this worktree's head and whose merge commit
# is on origin/main (a commit added to the branch after its merge makes it `no`); `no` otherwise, `no?` when GitHub
# was not asked or did not answer (-NoFetchState, no gh, an error) and only ancestry could be checked; `+dirty` is
# added when the worktree has uncommitted or untracked files (`+?` when git could not say), which no merge covers; `-` for a detached head. All of it is regenerable except an unmerged branch's commits and
# whatever `out/` holds that was never copied elsewhere. A directory that is a junction to another checkout's (older
# worktrees link `target` and `cache` to the main checkout's) counts as nothing here; `yes` is also what a new branch
# with no commit of its own shows.
param(
    [switch]$Markdown,
    [switch]$NoFetchState
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path

function Get-DirBytes([string]$Path) {
    # robocopy's list mode: fast, follows no junctions, has no path-length limit.
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { return [long]0 }
    # A junction or symbolic link to another checkout's directory is that checkout's, counted there.
    if ((Get-Item -LiteralPath $Path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { $script:links++; return [long]0 }
    $out = & robocopy $Path 'NUL' /L /E /XJ /BYTES /NFL /NDL /NJH /NC /R:0 /W:0 2>$null
    $line = $out | Where-Object { $_ -match '^\s*Bytes\s*:\s*(\d+)' } | Select-Object -Last 1
    if ($line -and $line -match ':\s*(\d+)') { return [long]$Matches[1] }
    return [long]0
}
function Get-Sum([string[]]$Paths) { $s = [long]0; foreach ($p in $Paths) { $s += Get-DirBytes $p }; $s }
function Format-GB([long]$Bytes) { if ($Bytes -lt 5MB) { '-' } else { '{0:N1}' -f ($Bytes / 1GB) } }
# Probes (git, gh) run under a Continue of their own scope and are judged by their exit code: a diagnostic on stderr
# (a worktree git cannot inspect, gh without a connection) would otherwise be a terminating error under Stop in
# Windows PowerShell, and end the whole report instead of marking one row.
function Invoke-Probe([scriptblock]$Call) { $ErrorActionPreference = 'Continue'; & $Call 2>$null }
function Invoke-Git { $a = $args; $o = Invoke-Probe { git -C $root @a }; if ($LASTEXITCODE -ne 0) { return $null }; $o }

$script:links = 0
$haveGh = -not $NoFetchState -and (Get-Command gh -ErrorAction SilentlyContinue)
$worktrees = @()
$cur = $null
foreach ($l in (Invoke-Git worktree list --porcelain)) {
    if ($l -match '^worktree (.+)$') { $cur = [pscustomobject]@{ Path = $Matches[1] -replace '/', '\'; Head = ''; Branch = '' }; $worktrees += $cur }
    elseif ($l -match '^HEAD (.+)$') { $cur.Head = $Matches[1] }
    elseif ($l -match '^branch refs/heads/(.+)$') { $cur.Branch = $Matches[1] }
}

$rows = foreach ($w in $worktrees) {
    $merged = '-'
    if (-not (Test-Path -LiteralPath $w.Path)) { $merged = 'missing' }
    elseif ($w.Branch -eq 'main') { $merged = 'main' }
    elseif ($w.Branch) {
        $null = Invoke-Probe { git -C $root merge-base --is-ancestor $w.Head origin/main }
        if ($LASTEXITCODE -eq 0) { $merged = 'yes' }
        else {
            # A squash merge is taken from GitHub's record only. (A local patch-id comparison, `git cherry`, ignores
            # whitespace, also inside string literals: a worktree whose content differs could pass for merged.)
            $merged = 'no?'   # until GitHub has answered
            if ($haveGh) {
                # GitHub's word counts only for THIS head: a merged pull request of the branch whose head commit is
                # the worktree's, and whose merge commit is on origin/main. A commit made on the branch after the
                # merge is unmerged work, whatever the branch's name once merged.
                Push-Location $root
                try { $json = Invoke-Probe { gh pr list --state merged --head $w.Branch --json number,headRefOid,mergeCommit }; $ghExit = $LASTEXITCODE } finally { Pop-Location }
                if ($ghExit -eq 0) { $merged = 'no' }
                if ($ghExit -eq 0 -and $json) {
                    $prs = ($json -join "`n") | ConvertFrom-Json   # assigned first: 5.1 emits the array as one object
                    foreach ($pr in $prs) {
                        if ($pr.headRefOid -ne $w.Head -or -not $pr.mergeCommit.oid) { continue }
                        $null = Invoke-Probe { git -C $root merge-base --is-ancestor $pr.mergeCommit.oid origin/main }
                        if ($LASTEXITCODE -eq 0) { $merged = 'squash'; break }
                    }
                }
            }
        }
    }
    # Work that is in no commit is in no branch either: a merged branch with a dirty worktree is not disposable.
    if ($merged -ne 'missing') {
        $dirty = Invoke-Probe { git -C $w.Path status --porcelain }
        if ($LASTEXITCODE -ne 0) { $merged += '+?' } elseif ($dirty) { $merged += '+dirty' }
    }
    $p = $w.Path
    $interm = @("$p\game\Intermediate", "$p\viewer\Intermediate")
    if (Test-Path -LiteralPath "$p\plugins") {
        $interm += @(Get-ChildItem -LiteralPath "$p\plugins" -Directory -ErrorAction SilentlyContinue | ForEach-Object { "$($_.FullName)\Intermediate" })
    }
    $r = [pscustomobject]@{
        Worktree = if ($p -eq $root -or $p.Length -le 60) { $p } else { '...' + $p.Substring($p.Length - 57) }
        Branch   = if ($w.Branch) { $w.Branch } else { "(detached $($w.Head.Substring(0, 7)))" }
        Merged   = $merged
        Target   = Get-DirBytes "$p\target"
        Cache    = Get-DirBytes "$p\cache"
        Out      = Get-DirBytes "$p\out"
        SC       = Get-DirBytes "$p\game\Content\SC"
        Interm   = Get-Sum $interm
        Staged   = Get-Sum @("$p\game\Saved\StagedBuilds", "$p\viewer\Saved\StagedBuilds")
    }
    $r | Add-Member Total ($r.Target + $r.Cache + $r.Out + $r.SC + $r.Interm + $r.Staged)
    $r
}
$rows = @($rows | Sort-Object Total -Descending)
$cols = 'Target', 'Cache', 'Out', 'SC', 'Interm', 'Staged', 'Total'
$sum = @{}; foreach ($c in $cols) { $sum[$c] = ($rows | Measure-Object $c -Sum).Sum }
if ($Markdown) {
    '| Worktree | Branch | Merged | target | cache | out | Content/SC | Intermediate | StagedBuilds | Total GB |'
    '|---|---|---|---:|---:|---:|---:|---:|---:|---:|'
    foreach ($r in $rows) {
        "| ``$($r.Worktree)`` | ``$($r.Branch)`` | $($r.Merged) | " + (($cols | ForEach-Object { Format-GB $r.$_ }) -join ' | ') + ' |'
    }
    "| **Sum ($($rows.Count) worktrees)** | | | " + (($cols | ForEach-Object { Format-GB $sum[$_] }) -join ' | ') + ' |'
} else {
    $fmt = '{0,-60} {1,-34} {2,-13} {3,7} {4,7} {5,7} {6,7} {7,7} {8,7} {9,7}'
    $fmt -f 'Worktree', 'Branch', 'Merged', 'target', 'cache', 'out', 'SC', 'Interm.', 'Staged', 'Total'
    foreach ($r in $rows) {
        $b = if ($r.Branch.Length -gt 34) { $r.Branch.Substring(0, 33) + '~' } else { $r.Branch }
        $fmt -f $r.Worktree, $b, $r.Merged, (Format-GB $r.Target), (Format-GB $r.Cache), (Format-GB $r.Out), (Format-GB $r.SC), (Format-GB $r.Interm), (Format-GB $r.Staged), (Format-GB $r.Total)
    }
    $fmt -f "Sum ($($rows.Count) worktrees)", '', '', (Format-GB $sum.Target), (Format-GB $sum.Cache), (Format-GB $sum.Out), (Format-GB $sum.SC), (Format-GB $sum.Interm), (Format-GB $sum.Staged), (Format-GB $sum.Total)
}
$drive = Get-PSDrive ($root.Substring(0, 1))
Write-Host ("WORKTREE_REPORT worktrees={0} total_gb={1} drive_free_gb={2:N0} (GB; '-' is under 5 MB or a link to another checkout's directory, links={3}; nothing was removed)" -f $rows.Count, (Format-GB $sum.Total), ($drive.Free / 1GB), $script:links)
