# Keeping the engine fork level with Epic's ue6-main (plan D24; docs/work-packages/WP-U6-ue6-port.md, section 6).
# From the repository root. One step per call, in this order:
#
#   powershell -ExecutionPolicy Bypass -File scripts/engine_sync.ps1            # REPORT: fetches Epic's branch, changes nothing else
#   ... -Merge                       # merge upstream into the candidate branch (stops on conflicts, exit 2)
#   ... -Merge -Upstream <commit>    # ... up to a named upstream commit (when upstream's head does not build)
#   ... -Build                       # the Rust libraries, the engine's editor, both projects' editor targets, the fork's own tests
#   <engine>\Engine\Binaries\DotNET\GitDependencies\win-x64\GitDependencies.exe
#                                    # only when -Build stops and says so, then -Build again: what git does not hold, as Setup.bat downloads it. Epic's
#                                    # tool, and it is run by hand, because it deletes and replaces files
#   scripts/ue_tests.ps1 -Full       # the gates are this repository's own (AGENTS.md "Testing"), run on the candidate
#   ... -Promote [-Push]             # the candidate becomes the branch; a bundle and the pin are written; -Push sends it to the fork
#                                    # (only a commit that -Build and ue_tests.ps1 -Full passed for, in this checkout; or the one
#                                    # that the committed pin names already, to complete the branch, the bundle and the push)
#   -NoFetch                         # with the report, -Merge and -Promote: Epic's branch as last fetched, and the fork is asked for a -Push alone
#
# The branches, in the engine checkout (-Engine, else $env:UE_ENGINE_ROOT, else %USERPROFILE%\UnrealEngine-6-src):
#   origin/ue6-main       Epic's branch, never committed to;
#   scviewer/6.x          ours: the last state that built and passed the gates. It only moves forward, by -Promote, and is
#                         what the pin names;
#   scviewer/6.x-next     the candidate, the merge under test. A merge that conflicts, does not build or fails a gate is
#                         repaired here, by further commits, and promoted when it is green. Upstream publishes no known-good
#                         marker and says of the branch that it "may not even compile": the candidate is where that is found out.
# These names and the two remotes are fixed below, not parameters: another line of the engine is a change of this file, reviewed
# with the pin that names it. What a remote leads to is checked before it is used.
# Upstream comes in by MERGE, never by rebase: the branch is published and pinned, and a rebase would rewrite both.
# GitHub's "Sync fork" button and `gh repo sync` are for branches without commits of ours; on ours they write an
# unbuilt merge commit, or with --force discard our commits.
#
# The pin, scripts/engine_pin.json: the engine commit this repository's head was built and tested against (branch,
# commit, the upstream commit it contains, dates). -Promote writes it; commit it with whatever the new engine needed
# changed here, in one pull request. The report says when the engine checkout is not at the pin.
#
# -Push sends our branch to the fork and is given only on the owner's word. Whether that is a private or a public fork is the
# owner's decision; the Unreal Engine EULA's conditions for distributing one are in the work package's "Licence" section.
[CmdletBinding(PositionalBinding = $false)] # an argument that is none of these stops the call, where a plain script would ignore it
param(
    [switch]$Merge,
    [switch]$Build,
    [switch]$Promote,
    [switch]$Push,
    [string]$Upstream = '',
    # -Build: the engine targets, then each project's editor target. A build given either of these is for repairing: it is
    # not recorded for -Promote.
    [string[]]$EngineTargets = @('ShaderCompileWorker', 'UnrealEditor'),
    # -Build: the fork's own automation tests (an Automation RunTests prefix).
    [string]$EngineTests = 'System.Renderer.SCViewer',
    [switch]$NoFetch,
    [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' })
)
# git and the build tools report through exit codes and write progress to stderr, which Windows PowerShell 5.1 turns into
# terminating errors under ErrorActionPreference=Stop. So this script runs under Continue, also when its caller's is Stop,
# and cmdlets stop on errors through this script's own table of defaults (not the session's). That table reaches
# Invoke-EngineGit too, which sets Continue for itself.
$ErrorActionPreference = 'Continue'
$PSDefaultParameterValues = @{ '*:ErrorAction' = 'Stop' }
$root = (Resolve-Path "$PSScriptRoot\..").Path
. (Join-Path $PSScriptRoot 'lib\engine_evidence.ps1')
$pinPath = Join-Path $PSScriptRoot 'engine_pin.json'
if (@($Merge, $Build, $Promote | Where-Object { $_ }).Count -gt 1) { throw 'one step per call: -Merge, -Build or -Promote' }
if ($Push -and -not $Promote) { throw '-Push goes with -Promote' }
if ($Upstream -and -not $Merge) { throw '-Upstream goes with -Merge' }
if (-not (Test-Path -LiteralPath (Join-Path $Engine '.git'))) { throw "no engine checkout at $Engine (pass -Engine or set UE_ENGINE_ROOT)" }
$Engine = (Resolve-Path -LiteralPath $Engine).ProviderPath.TrimEnd('\', '/') # the backup is named after it, beside it
$partial = if ($PSBoundParameters.ContainsKey('EngineTargets') -or $PSBoundParameters.ContainsKey('EngineTests')) { '-EngineTargets or -EngineTests narrowed the step' }
           elseif ($switches = @(Get-EnvironmentSwitches) -join ' ') { "further switches ($switches) make it another build than the gate" }

$branch = 'scviewer/6.x'
$candidate = 'scviewer/6.x-next'
$upstreamRemote = 'origin'
$upstreamBranch = 'ue6-main'
$upstreamRepository = 'https://github.com/EpicGames/UnrealEngine'
$forkRemote = 'fork'
$forkRepository = 'https://github.com/baadc0de/UnrealEngine'
# In full, so that git takes no tag or remote of the same name for one of them.
$branchRef = "refs/heads/$branch"
$candidateRef = "refs/heads/$candidate"
$upstreamRef = "refs/engine-sync/$upstreamBranch" # what is upstream's, here: only Update-Upstream writes it (origin/ue6-main stays what it was when the remote's address changes)
$noCommit = '0' * 40 # for update-ref: the ref must not exist

# git in the engine checkout: its lines as an array; throws on a non-zero exit unless -AllowFail (then see $global:LASTEXITCODE).
function Invoke-EngineGit {
    param([Parameter(Mandatory)][string[]]$GitArgs, [switch]$AllowFail)
    $ErrorActionPreference = 'Continue'
    Reset-ExitCode
    $out = @(& git -C $Engine @GitArgs)
    if ($global:LASTEXITCODE -ne 0 -and -not $AllowFail) { throw "git $($GitArgs -join ' ') failed ($global:LASTEXITCODE) in $Engine" }
    return $out
}
# The first line of a git command's output ('' when it printed nothing). A function's one-line output arrives as a
# string, not as an array of one: indexing it would take a character.
function Get-EngineGitLine {
    param([Parameter(Mandatory)][string[]]$GitArgs, [switch]$AllowFail)
    $lines = @(Invoke-EngineGit $GitArgs -AllowFail:$AllowFail)
    if ($lines.Count) { return [string]$lines[0] }
    return ''
}
# $null when it is not here. (A partial clone would fetch a commit it lacks from its remote, with that commit's whole history.)
function Get-Commit([string]$Ref) {
    $sha = Get-EngineGitLine @('--no-lazy-fetch', 'rev-parse', '--verify', '--quiet', "$Ref^{commit}") -AllowFail
    if ($global:LASTEXITCODE -ne 0 -or -not $sha) { return $null }
    return $sha
}
function Test-Ancestor([string]$Older, [string]$Newer) {
    $null = Invoke-EngineGit @('merge-base', '--is-ancestor', $Older, $Newer) -AllowFail
    return ($global:LASTEXITCODE -eq 0)
}
function Get-CurrentBranch { $name = Get-EngineGitLine @('branch', '--show-current'); if ($name) { $name } else { 'no branch (detached)' } }
# What a message says about git by hand. (post-checkout runs for a single file too.)
$byHand = "with git -c core.hooksPath=none, because Setup.bat's hook runs the download"
# In the middle of one of these git switches no branch, and its status can look clean all the same.
function Assert-NothingBegun([string]$What) {
    $gitDir = Get-EngineGitLine @('rev-parse', '--absolute-git-dir')
    foreach ($name in 'MERGE_HEAD', 'CHERRY_PICK_HEAD', 'REVERT_HEAD', 'sequencer', 'rebase-merge', 'rebase-apply', 'BISECT_LOG') {
        if (Test-Path -LiteralPath "$gitDir/$name") { throw "${What}: the engine checkout is in the middle of a merge, cherry-pick, revert, rebase or bisection ($name): finish it (resolve, git commit) or give it up first. git status says how; $byHand" }
    }
}
# Tracked files only: the tree is full of build products, all ignored or untracked. (A merge that git gives up, because upstream has changed a file that it was told to take
# for unchanged, puts every one of these back as committed.)
function Assert-Clean([string]$What) {
    Assert-NothingBegun $What
    $unlisted = Get-Unlisted $Engine
    if ($unlisted) { throw "${What}: $unlisted. What is changed in such a file, commit or put back ($byHand)" }
    $dirty = @(Invoke-EngineGit @('status', '--porcelain', '--untracked-files=no'))
    if ($dirty.Count) { throw "$What needs a clean engine checkout; $($dirty.Count) tracked files are changed or unmerged (first: $($dirty[0]))$(if ($What -eq '-Merge') { ". When a -Merge was cut off here (its window closed, say), that is what git had written until then: look through them (git status) for a change of your own, then git -c core.hooksPath=none restore --staged --worktree ." })" }
}
# The commit named by the pin that this repository's checked-out commit has; '' when it has none, or one of another branch. It was promoted:
# only -Promote writes a pin. One that is there and cannot be read is an error: nobody knows how far the branch had come.
function Get-CommittedPin {
    if (-not (Read-Git $root 'ls-tree', '--full-tree', 'HEAD', '--', 'scripts/engine_pin.json')) { return '' }
    try { $pin = ((Read-Git $root 'show', 'HEAD:scripts/engine_pin.json') -join "`n") | ConvertFrom-Json; $why = 'it is no pin' } catch { $pin = $null; $why = $_.Exception.Message }
    if (-not $pin -or $pin.commit -notmatch '^[0-9a-f]{40}$' -or -not $pin.branch) { throw "the committed pin (git show HEAD:scripts/engine_pin.json) cannot be read: $why. Repair it, or fetch it, first" }
    if ($pin.branch -eq $branch) { return [string]$pin.commit }
    return ''
}
function Get-Pin {
    if (-not (Test-Path -LiteralPath $pinPath)) { return $null }
    try { $pin = [IO.File]::ReadAllText($pinPath) | ConvertFrom-Json } catch { $pin = $null }
    if (-not $pin -or $pin.commit -notmatch '^[0-9a-f]{40}$' -or -not $pin.branch) { throw "$pinPath cannot be read as a pin. In a merge of this repository take the one of the two whose commit contains the other's (git merge-base --is-ancestor, in the engine checkout). When neither does, or git does not know one of them there, take the one that is not this branch's own (git show HEAD:scripts/engine_pin.json is), and run this again: it says how -Merge brings that commit in, and -Promote then writes a pin for both. Outside a merge put the committed one back" }
    return $pin
}
function Get-Short([string]$Commit) { $Commit.Substring(0, 12) }
function Get-ShortDate([string]$Commit) { (Get-EngineGitLine @('show', '-s', '--format=%cs', $Commit)) }

# One spelling for the addresses of a repository on GitHub: over https or ssh, with or without credentials and `.git`. Anything else
# stays as it is and so equals none of them: `github.com/owner/name` without a scheme is a folder to git.
function Get-Repository([string]$Url) {
    if ($Url -match '^(?:https://(?:[^@/?#\\]*@)?github\.com/|ssh://(?:[^@/]*@)?github\.com(?::22)?/|(?:[^@/:]+@)?github\.com:(?!//))/*([^/]+/[^/]+?)(?:\.git)?/*$') { return "https://github.com/$($Matches[1])".ToLowerInvariant() }
    return $Url
}
# A remote is a name for whatever this checkout's configuration says, for pushing possibly for several places: it must be the one
# repository it stands for. (git prints the addresses with its insteadOf rules applied, as it uses them.)
function Assert-Remote([string]$Name, [string]$Repository, [switch]$ToPush) {
    if (Get-EngineGitLine @('config', '--get-all', "remote.$Name.vcs") -AllowFail) { throw "the engine checkout's remote '$Name' goes through a helper program of its own (remote.$Name.vcs): put that right first" }
    foreach ($direction in @(), @('--push')) {
        if ($direction.Count -and -not $ToPush) { continue }
        $leadsTo = @(Invoke-EngineGit (@('remote', 'get-url') + $direction + @('--all', $Name)) | ForEach-Object { Get-Repository $_ })
        if ($leadsTo.Count -ne 1 -or $leadsTo[0] -ne (Get-Repository $Repository)) {
            # (Not where it leads instead: an address can hold a password or a token.)
            throw "the engine checkout's remote '$Name' $(if ($direction.Count) { 'pushes' } else { 'leads' }) elsewhere than to $Repository alone: put that right first (git remote -v)"
        }
    }
}
# Moving a branch that another worktree has checked out would leave its files another commit's.
function Assert-NotElsewhere([string]$Name) {
    if (@(Invoke-EngineGit @('worktree', 'list', '--porcelain')) -contains "branch refs/heads/$Name") { throw "$Name is checked out in another worktree of the engine (git worktree list)" }
}

# These refs are written, whatever the remote's own refspecs say. The second is for whoever looks at the checkout by hand.
function Update-Upstream {
    if ($NoFetch) {
        if (-not (Get-Commit $upstreamRef)) { throw "-NoFetch goes by what this script has fetched from $upstreamRepository last, and here it has fetched nothing yet: run this without -NoFetch first" }
        return
    }
    Assert-Remote $upstreamRemote $upstreamRepository
    $null = Invoke-EngineGit @('fetch', '--quiet', '--no-tags', '--refmap=', $upstreamRemote, "+refs/heads/${upstreamBranch}:$upstreamRef", "+refs/heads/${upstreamBranch}:refs/remotes/$upstreamRemote/$upstreamBranch")
}

# For what writes the checkout: without its hooks. Setup.bat registers some that run GitDependencies after a merge or a switch, with the
# switches Setup.bat was given, and --force among them deletes what was changed in a downloaded file.
$noHooks = '-c', "core.hooksPath=$root/out/engine-sync/no-hooks" # (there is no such folder)
$noOptions = '-c', "branch.$candidate.mergeOptions=" # what the checkout's settings would add to a merge on that branch
# Before the first promotion there is only a candidate; -Promote then makes the branch.
if (-not (Get-Commit $branchRef) -and -not (Get-Commit $candidateRef)) { throw "the engine checkout has neither $branch nor $candidate" }

# What brings the engine's downloads to what a commit's manifest says. It is Epic's, it is what Setup.bat runs, and nothing here runs it: it deletes and replaces files.
$downloadTool = Join-Path $Engine 'Engine\Binaries\DotNET\GitDependencies\win-x64\GitDependencies.exe'

function Invoke-Build {
    # What is checked out is what is built: the candidate after -Merge, or the branch itself (a fresh machine).
    $head = Get-Commit 'HEAD'
    Clear-EngineEvidence $root 'build'
    if (-not $partial) {
        Assert-NothingBegun '-Build'
        $current = Get-CurrentBranch
        if ($current -ne $candidate -and $current -ne $branch) { throw "-Build: the checkout is on $current, and -Promote takes $candidate or $branch alone. -Merge checks $candidate out. To make what is checked out here the candidate instead: commit what is changed in it, then git branch -m $candidate <another name>, which keeps what only that one has, git branch $candidate, then -Merge. (With -EngineTargets it builds any commit, without a record)" }
        Assert-NoneGoesBack '-Build (with -EngineTargets it builds any commit, without a record)' $head
    }
    Write-Host "ENGINE_SYNC build branch=$(Get-CurrentBranch) commit=$($head.Substring(0, 12))"
    $logDir = Join-Path $root ("out\engine-sync\{0}-{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $head.Substring(0, 12))
    $null = New-Item -ItemType Directory -Force -Path $logDir
    $before = Get-EngineState $Engine
    if ($before -and -not $before.Downloads) {
        Write-Host 'ENGINE_SYNC reading every file of the engine, to compare it with the commit (some minutes)'
        $before = Get-EngineState $Engine -Read
    }
    if (-not $before) { throw '-Build: the engine cannot be compared with its commit (above). Put that right, or close what has the file open, then -Build again. Nothing was built' }
    if ($before.Downloads -and -not $before.Recorded) { # (the tool would begin a new record, and what only the old one had is there for good, unnamed)
        throw "-Build: $($before.Downloads). Only that record names the files of former downloads that this commit no longer has. Put it back, or make the engine checkout anew. In one that never had the download: run Setup.bat"
    }
    if ($before.Twice) { throw "-Build: git has $($before.Twice), and so has the manifest, with other content: GitDependencies and git would each put their own there. For git's to stay, take the file's line out of $engineManifest and commit that; for the download, git rm --cached it, commit, and move the file out of the engine. Then -Build again" }
    if ($before.Changed) {
        $before.Changed | ForEach-Object { Write-Host "  $_" }
        throw "-Build: $($before.Changed.Count) files (above) lie in the place of a download, or of a former one, and are not what was downloaded: somebody has changed them, or put them there. GitDependencies would replace them without a word, or leave them and forget them: move them out of the engine, then -Build again"
    }
    if ($before.Blocked) { throw "-Build: $($before.Blocked) is in the way of a download, a folder where a file goes or a file where a folder goes: move it out of the engine, then -Build again" }
    if ($before.Downloads) {
        throw "-Build: $($before.Downloads). Run $downloadTool with nothing else at work on the engine, then -Build again. It deletes and replaces files, one that is in git now too: git -c core.hooksPath=none restore <file>"
    }
    if ($before.Differs) { Write-Host "ENGINE_SYNC NOTE: $($before.Differs). This build is for repairing; -Promote needs one of the committed tree" }
    # The libraries the projects' editor targets link, not in git: a fresh checkout has none. First, because they fail in
    # a minute and the engine takes an hour.
    foreach ($script in 'game\scripts\build_ucsim.ps1', 'scripts\build_ffi.ps1') {
        $log = Join-Path $logDir "$([IO.Path]::GetFileNameWithoutExtension($script)).log"
        Reset-ExitCode
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root $script) -NoHeaderWrite *> $log
        $code = $global:LASTEXITCODE
        Write-Host "ENGINE_SYNC $script exit=$code log=$log"
        if ($code -ne 0) { Write-Host 'ENGINE_SYNC verdict=BUILD_FAILED (a library of this repository, not the engine)'; exit 1 }
    }
    $bat = Join-Path $Engine 'Engine\Build\BatchFiles\Build.bat'
    $steps = @($EngineTargets | ForEach-Object { , @($_) })
    $steps += , @('UnrealCitizenEditor', "-Project=$root\game\UnrealCitizen.uproject")
    $steps += , @('SCViewerEditor', "-Project=$root\viewer\SCViewer.uproject")
    foreach ($s in $steps) {
        $log = Join-Path $logDir "build-$($s[0]).log"
        $started = Get-Date
        $rest = @(if ($s.Count -gt 1) { $s[1..($s.Count - 1)] })
        Reset-ExitCode
        & $bat $s[0] Win64 Development @rest -WaitMutex *> $log
        $code = $global:LASTEXITCODE
        Write-Host ("ENGINE_SYNC build {0} exit={1} minutes={2:N1} log={3}" -f $s[0], $code, ((Get-Date) - $started).TotalMinutes, $log)
        if ($code -ne 0) {
            Select-String -LiteralPath $log -Pattern ' error [A-Z]+[0-9]+|: error |: fatal error ' | Select-Object -First 30 | ForEach-Object { Write-Host "  $($_.Line.Trim())" }
            Write-Host "ENGINE_SYNC verdict=BUILD_FAILED. Repair it on $candidate (-Merge checks that out), commit, -Build again; or take an older upstream commit (-Merge -Upstream <commit> says how)"
            exit 1
        }
    }
    # The fork's own tests live beside the engine code they check; scripts/ue_tests.ps1 knows this repository's only.
    . (Join-Path $PSScriptRoot 'lib\editor.ps1')
    $log = Join-Path $logDir 'engine-tests.log'
    $editor = Invoke-Editor -Editor (Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe') -Log $log -TimeoutMin 30 -Arguments @(
        "`"$root\game\UnrealCitizen.uproject`"", "-ExecCmds=`"Automation RunTests $EngineTests`"", '-TestExit="Automation Test Queue Empty"',
        '-nullrhi', '-unattended', '-nosplash', '-nopause', '-nosound', "-abslog=`"$log`"")
    $results = @(Get-AutomationResults $editor.Text)
    $failed = @($results | Where-Object { $_.Result -ne 'Success' })
    Write-Host "ENGINE_SYNC engine tests '$EngineTests': $($results.Count) ran, $($failed.Count) failed, exit=$($editor.ExitCode) log=$log"
    if (-not $results.Count -or $failed.Count -or $editor.ExitCode -ne 0) {
        $failed | ForEach-Object { Write-Host "  $($_.Result) $($_.Test)" }
        Write-Host 'ENGINE_SYNC verdict=TESTS_FAILED'
        exit 1
    }
    $why = if ($partial) { $partial } else { Write-EngineEvidence $root $Engine 'build' $before $logDir }
    if ($why) { Write-Host "ENGINE_SYNC verdict=BUILT, not recorded for -Promote: $why" }
    else { Write-Host 'ENGINE_SYNC verdict=BUILT next: scripts/ue_tests.ps1 -Full (and the gates the change needs), then -Promote' }
    exit 0
}

# A merge worked out in git's object store: no file of the checkout is touched. (What both sides changed is read from the remote when the clone is a partial one.)
function Get-MergeResult([string]$Ours, [string]$Target) {
    $said = @(Invoke-EngineGit @('merge-tree', '--write-tree', '--name-only', '--no-messages', $Ours, $Target) -AllowFail)
    $code = $global:LASTEXITCODE
    if ($code -notin 0, 1 -or [string]$said[0] -notmatch '^[0-9a-f]{40}$') { throw "git merge-tree failed ($code)" }
    return [pscustomobject]@{ Tree = [string]$said[0]; Clean = ($code -eq 0); Conflicts = @($said | Select-Object -Skip 1 | Where-Object { $_ }) }
}

# Takes the checkout to Target, a commit or a branch. git refuses that when it would lose a file which it does not track, with --no-overwrite-ignore one that .gitignore names too
# (upstream's names nearly everything that it does not track). Before it writes anything it has looked at all of them. (git merge heeds that switch for a fast-forward alone.)
# Files with the very content that is to come are not in the way: what a -Merge that was cut off has left, a download that upstream has in git now. Once git's index has them, git leaves them as they are.
function Move-Checkout([string]$Target, [string[]]$GitArgs) {
    $ErrorActionPreference = 'Continue'
    $OutputEncoding = [Text.Encoding]::ASCII # (what git is given below are paths as it prints them)
    $from = Get-Commit 'HEAD'
    $to = Get-Commit $Target
    $present = @() # what is there already of the files that come
    $others = @()
    while ($true) {
        Reset-ExitCode
        $said = @(& git -C $Engine -c advice.commitBeforeMerge=false @noHooks @GitArgs 2>&1 | ForEach-Object { "$_" })
        $code = $global:LASTEXITCODE
        # (git switch ends with 0 when it could not write a file.)
        if ($code -eq 0 -and -not ($said -match '^error:')) { return }
        $refused = @($said | Where-Object { $_ -match '^\t' } | ForEach-Object { $_.Trim() })
        if (-not $refused -or $said -match '^error: Your local changes' -or $present) { break }
        $gone = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase) # (one that comes under another spelling)
        $coming = foreach ($line in (Read-Git $Engine 'diff', '--raw', '--no-abbrev', '--no-renames', '--diff-filter=AD', $from, $to)) {
            $entry, $name = $line -split "`t", 2
            $null, $mode, $null, $blob, $kind = $entry -split ' '
            $path = ConvertFrom-GitPath $name
            if ($kind -eq 'D') { $null = $gone.Add($path) } elseif ($mode -like '100*' -and [IO.File]::Exists("$Engine\$path")) { [pscustomobject]@{ Path = $path; Name = $name; Mode = $mode; Blob = $blob } }
        }
        $coming = @($coming | Where-Object { -not $gone.Contains($_.Path) })
        if (-not $coming) { break }
        Reset-ExitCode
        $here = @($coming.Name | & git -C $Engine hash-object --stdin-paths)
        if ($global:LASTEXITCODE -ne 0) { throw 'git cannot read the files that are in the way of the merge (above): close what has one open, then this again' }
        for ($i = 0; $i -lt $coming.Count; $i++) { if ($here[$i] -eq $coming[$i].Blob) { $present += $coming[$i] } else { $others += $coming[$i].Path } }
        if (-not $present) { break }
        for ($i = 0; $i -lt $present.Count; $i += 100) { # (as many as a command line holds)
            $null = Invoke-EngineGit (@('update-index', '--add') + @($present[$i..([Math]::Min($i + 99, $present.Count - 1))] | ForEach-Object { '--cacheinfo'; "$($_.Mode),$($_.Blob),$($_.Path)" }))
        }
    }
    if ($present) { $null = Invoke-EngineGit ($noHooks + @('reset', '--quiet')) } # out of the index again
    if ($refused -and -not ($said -match '^error: Your local changes')) {
        # (git's own list ends after 4,096 bytes, but it has the folders too.)
        $all = @($others) + @($refused | Where-Object { $_ -notin $others -and (Test-Path -LiteralPath "$Engine\$_") })
        if (-not $all) { $all = $refused }
        $all | ForEach-Object { Write-Host "  $_" }
        throw "-Merge would overwrite $($all.Count) files of this checkout that git does not track, or folders with such files in them (above). Move them out of the engine, one that Setup.bat downloaded too (somebody can have changed it), then this again"
    }
    # Not every file could be written. None was changed before (Assert-Clean), so what is changed now is git's writing, unless it is a file that git had nothing to do with.
    $written = New-Object 'Collections.Generic.HashSet[string]' ([string[]](Read-GitPath $Engine 'diff', '--name-only', '--no-renames', $from, $to)), ([StringComparer]::Ordinal)
    if (-not ((Read-GitPath $Engine 'diff', '--name-only', '--no-renames', 'HEAD') | Where-Object { -not $written.Contains($_) })) { $null = & git -C $Engine @noHooks restore --staged --worktree . 2>&1 }
    throw "git could not write every file of the engine checkout ($code): $($said -join ' '). Close what has the file open, or make room on the disk, then this again"
}

# Where the backup is: a bundle beside the engine checkout.
$bundleDir = "$($Engine.TrimEnd('\', '/')).bundles"
$bundle = Join-Path $bundleDir (($branch -replace '[\\/]', '-') + '.bundle')

# The commit of the fork's branch, brought here, or '' when it has none. The fork is asked each time: what was fetched from a remote of that name before can be
# another repository's. Not with -NoFetch, but for a push; and for that alone it has to answer.
function Get-ForkCommit {
    if (($NoFetch -and -not $Push) -or $forkRemote -notin @(Invoke-EngineGit @('remote'))) { return '' }
    Assert-Remote $forkRemote $forkRepository
    $said = @(Invoke-EngineGit @('ls-remote', $forkRemote, $branchRef) -AllowFail)
    if ($global:LASTEXITCODE -ne 0) {
        if ($Push) { throw "the fork does not say where its $branch is" }
        Write-Host "ENGINE_SYNC NOTE: the fork cannot be asked now; if another engine checkout has promoted something and pushed it there, this one does not know (-Promote -Push will ask)"
        return ''
    }
    foreach ($line in $said) {
        $sha, $name = $line -split '\s+', 2
        if ($name -ne $branchRef) { continue }
        if (-not (Get-Commit $sha)) { $null = Invoke-EngineGit @('fetch', '--quiet', '--no-tags', '--refmap=', $forkRemote, "+${branchRef}:refs/remotes/$forkRemote/$branch") }
        return $sha
    }
    return ''
}

# All that was promoted before and is no part of Commit: by the branch, the pin, the backup and the fork. The branch here can be behind (another checkout of the engine, or none of that name yet) and still pass for its own past. None of them goes back: a
# commit that lacks one of these is not promoted, and so -Merge brings that in first and -Build does not begin.
function Get-Missing([string]$Commit) {
    $reached = @()
    foreach ($at in @{ What = $branch; Commit = (Get-Commit $branchRef) }, @{ What = "the fork's $branch"; Commit = (Get-ForkCommit) }) { if ($at.Commit) { $reached += $at } }
    $was = Get-Pin
    if ($was -and $was.branch -eq $branch) { $reached += @{ What = "the pin ($pinPath)"; Commit = $was.commit } }
    $committed = Get-CommittedPin # (the file can be gone, or an older one)
    if ($committed) { $reached += @{ What = "the committed pin (git show HEAD:scripts/engine_pin.json)"; Commit = $committed } }
    if (Test-Path -LiteralPath $bundle) {
        $holds = @(Invoke-EngineGit @('bundle', 'list-heads', $bundle) -AllowFail)
        if ($global:LASTEXITCODE -ne 0 -or -not $holds.Count) { throw "the existing backup cannot be read, so what it holds cannot be compared: $bundle. Close what has it open, or move it away if it is no bundle" }
        foreach ($line in $holds) { $sha, $name = $line -split ' ', 2; $reached += @{ What = "the backup ($bundle)"; Commit = $sha; From = "`"$bundle`" $name" } } # ours has one, HEAD
    }
    foreach ($at in $reached) {
        $here = Get-Commit $at.Commit
        if ($at.Commit -eq $Commit -or ($here -and (Test-Ancestor $at.Commit $Commit))) { continue }
        if (-not $here) { throw "$($at.What) is at $(Get-Short $at.Commit), which this engine checkout does not have. When it was pushed, this again without -NoFetch brings it from the fork$(if ($forkRemote -notin @(Invoke-EngineGit @('remote'))) { ", for which this checkout needs a remote first: git remote add $forkRemote $forkRepository" }). Else: git fetch $upstreamRemote $upstreamBranch, then git fetch $(if ($at.From) { $at.From } else { '<the backup bundle of the engine checkout that promoted it> HEAD' }), then this again" }
        $at
    }
}
function Assert-NoneGoesBack([string]$What, [string]$Commit) {
    $missing = Get-Missing $Commit | Select-Object -First 1
    if ($missing) { throw "${What}: $($missing.What) is at $(Get-Short $missing.Commit), which is no part of $(Get-Short $Commit): $branch only moves forward. Next: -Merge, which brings it into $candidate" }
}

function Invoke-Promote {
    Assert-Clean '-Promote'
    $current = Get-CurrentBranch
    if ($current -ne $candidate -and $current -ne $branch) { throw "-Promote runs on $candidate (or on $branch, to write the pin of what is checked out); the checkout is on $current" }
    $head = Get-Commit 'HEAD'
    $old = Get-Commit $branchRef
    # A shallow clone's bundle would lack what lies below its cut, and `git bundle verify` does not say so.
    if ((Get-EngineGitLine @('rev-parse', '--is-shallow-repository')) -ne 'false') { throw '-Promote writes a backup of our whole line of commits, and this engine checkout is a shallow clone: git fetch --unshallow first' }
    if ($Push) { Assert-Remote $forkRemote $forkRepository -ToPush }
    Assert-NoneGoesBack '-Promote' $head # before the minutes that follow
    # What the committed pin names was promoted, here or in another engine checkout. This one can still lack the branch, the backup and the
    # push (they are not in this repository), and completing them says nothing new about the commit.
    if ((Get-CommittedPin) -eq $head) { Write-Host "ENGINE_SYNC $(Get-Short $head) is what the committed pin names: promoted before; completing what is missing" }
    else {
        Write-Host 'ENGINE_SYNC comparing what -Build and ue_tests.ps1 -Full recorded, and every file of the engine with the commit (some minutes)'
        $why = Get-EngineEvidenceProblem $root $head $Engine
        if ($why) { throw "-Promote: $why" }
    }
    Update-Upstream # the pin names the newest upstream commit ours contains, which another checkout may have merged
    $contained = (Get-EngineGitLine @('merge-base', $head, $upstreamRef))
    $was = Get-Pin
    if ($current -ne $branch) { Assert-NotElsewhere $branch }
    # The order, for a run that ends anywhere (killed, or refused): first the backup, of exactly the commit that was
    # checked, then the branch, then the pin, then the push. Each is done whole or not at all, a later one never stands
    # without the earlier ones, and running -Promote again completes what is missing.
    # The backup is a bundle of what the commit has and upstream does not, beside the engine checkout: the copy of our
    # commits that depends on no hosted fork. Restore into any clone that has upstream: git fetch <bundle> HEAD:<our branch>.
    try {
        $null = New-Item -ItemType Directory -Force -Path $bundleDir
        # What a run that was killed here left: git does not write where its lock file is. (A live one holds it: this fails then.)
        foreach ($left in "$bundle.new.lock", "$bundle.new") { if (Test-Path -LiteralPath $left) { Remove-Item -LiteralPath $left -Force } }
        $null = Invoke-EngineGit @('bundle', 'create', '--quiet', "$bundle.new", "$upstreamRef..HEAD")
        $null = Invoke-EngineGit @('bundle', 'verify', '--quiet', "$bundle.new")
        $holds = Get-EngineGitLine @('bundle', 'list-heads', "$bundle.new")
        if ($holds -ne "$head HEAD") { throw "the bundle holds '$holds', not ${head}: the checkout moved" }
        Move-FileInto "$bundle.new" $bundle
    }
    catch {
        Write-Host "ENGINE_SYNC verdict=NO_BACKUP: $($_.Exception.Message)"
        Write-Host "ENGINE_SYNC nothing was promoted: $branch, the pin and the previous bundle are as they were, nothing was pushed. Make $bundleDir writable, then -Promote again"
        exit 1
    }
    Write-Host "ENGINE_SYNC bundle: $bundle ($upstreamRemote/$upstreamBranch..$(Get-Short $head))"
    # The branch goes to the checked commit only from where it was when it was compared with it (update-ref refuses
    # otherwise; zeros: it must not exist). Then the checkout is on it, at the same commit: no file is written, where
    # switching to the old branch and forward again would leave every changed source newer than what was just built from it.
    try {
        if ($old -ne $head) { $null = Invoke-EngineGit @('update-ref', '-m', 'engine_sync.ps1 -Promote', $branchRef, $head, $(if ($old) { $old } else { $noCommit })) }
        if ($current -ne $branch) { $null = Invoke-EngineGit ($noHooks + @('switch', '--quiet', $branch)) }
    }
    catch {
        $at = Get-Commit $branchRef
        Write-Host "ENGINE_SYNC verdict=NOT_MOVED: $($_.Exception.Message)"
        Write-Host "ENGINE_SYNC $branch is at $(if ($at) { $at.Substring(0, 12) } else { 'no commit' }), the checkout on $(Get-CurrentBranch); the pin is unchanged and nothing was pushed. -Promote again when the cause above is gone"
        exit 1
    }
    $pin = [ordered]@{
        branch        = $branch
        commit        = $head
        upstream      = $upstreamBranch
        upstream_commit = $contained
        upstream_date = Get-ShortDate $contained
        promoted      = (Get-Date -Format 'yyyy-MM-dd')
    }
    # A pin that says this already stays as it is, with the day it was promoted.
    $same = $was -and -not @($pin.Keys | Where-Object { $_ -ne 'promoted' -and [string]$was.$_ -ne [string]$pin[$_] })
    try { if (-not $same) { Set-FileText $pinPath (($pin | ConvertTo-Json) + "`n") } }
    catch {
        Write-Host "ENGINE_SYNC verdict=NO_PIN: $($_.Exception.Message)"
        Write-Host "ENGINE_SYNC $branch is at $($head.Substring(0, 12)) in the engine checkout, but the pin is unchanged and nothing was pushed. Make scripts/engine_pin.json writable, then -Promote again"
        exit 1
    }
    Write-Host "ENGINE_SYNC promoted $branch $(if ($old) { $old.Substring(0, 12) } else { '(new)' }) -> $($head.Substring(0, 12)) (upstream $($contained.Substring(0, 12)) of $($pin.upstream_date)); $(if ($same) { 'the pin says so already' } else { 'pin written' }): scripts/engine_pin.json"
    if ($Push) {
        $null = Invoke-EngineGit @('push', '--no-follow-tags', $forkRemote, "${head}:$branchRef")
        Write-Host "ENGINE_SYNC pushed $branch to $forkRemote"
    }
    else { Write-Host "ENGINE_SYNC not pushed (-Promote -Push does that, on the owner's word)" }
    exit 0
}

# What was built from a plugin or C# project that a merge has taken away: git ignores it, so it stays, and when no other of its kind is in the
# folder nothing tells any more whose it is (Get-EngineState).
function Show-Leftovers([string]$Before) {
    $products = @{ '.uplugin' = 'Intermediate', 'Binaries'; '.csproj' = 'obj', 'uatobj', 'bin', 'uatbin' }
    $place = '[^/]*(\.[^./]*)$', '$1' # the folder and the kind
    $tracked = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($file in (Read-Git $Engine 'ls-files', '--', '*.uplugin', '*.csproj')) { $null = $tracked.Add(((ConvertFrom-GitPath $file) -replace $place)) }
    foreach ($file in (Read-Git $Engine 'diff', '--cached', '--name-only', '--no-renames', '--diff-filter=D', $Before, '--', '*.uplugin', '*.csproj')) {
        $file = ConvertFrom-GitPath $file
        if (-not $tracked.Add(($file -replace $place))) { continue }
        $folder = $file -replace '/?[^/]*$'
        $left = @($products[[IO.Path]::GetExtension($file)] | Where-Object { Test-Path -LiteralPath "$Engine\$folder\$_" })
        if ($left) { Write-Host "ENGINE_SYNC NOTE: upstream has removed $file, and what was built from it is still in $folder ($($left -join ', ')): move that out of the engine first, a -Build with it is not recorded for -Promote" }
    }
}

# What Commit has of upstream that Target does not contain: newer than it, or beside it, on another side of one of upstream's own merges. Or nothing.
function Get-Beyond([string]$Commit, [string]$Target) {
    Invoke-EngineGit @('merge-base', '--all', $Commit, $upstreamRef) | Where-Object { -not (Test-Ancestor $_ $Target) } | Select-Object -First 1
}

function Invoke-ReportOrMerge {
    Update-Upstream
    $upstreamName = if ($Upstream) { $Upstream } else { "$upstreamRemote/$upstreamBranch" }
    $target = if ($Upstream) { Get-Commit $Upstream } else { Get-Commit $upstreamRef }
    if (-not $target) { throw "no upstream commit to merge: $upstreamName" }
    if ($Upstream -and -not (Test-Ancestor $target $upstreamRef)) { throw "-Upstream $Upstream is not on $upstreamRemote/$upstreamBranch" }

    # The side under test: a candidate that holds work the branch does not have yet, else the branch.
    $candidateCommit = Get-Commit $candidateRef
    $branchCommit = Get-Commit $branchRef
    $ours = if ($candidateCommit -and (-not $branchCommit -or -not (Test-Ancestor $candidateCommit $branchCommit))) { $candidate } else { $branch }
    $oursCommit = if ($ours -eq $candidate) { $candidateCommit } else { $branchCommit }
    $base = (Get-EngineGitLine @('merge-base', $oursCommit, $target))
    $behind = [int](Get-EngineGitLine @('rev-list', '--count', "$oursCommit..$target"))
    if ($Upstream -and ($has = Get-Beyond $oursCommit $target)) {
        throw "$ours contains upstream through $(Get-Short $has) already, which is newer than $(Get-Short $target) or beside it, and a merge takes nothing out$(if ($ours -eq $candidate) { ". To begin again without what it took: git branch -m $candidate <another name>, then this again" })"
    }
    $oursFiles = @(Invoke-EngineGit @('diff', '--no-renames', '--name-only', $base, $oursCommit))
    $theirFiles = @{}
    foreach ($f in @(Invoke-EngineGit @('diff', '--no-renames', '--name-only', $base, $target))) { $theirFiles[$f] = $true }
    $both = @($oursFiles | Where-Object { $theirFiles.ContainsKey($_) })

    $head = Get-Commit 'HEAD'
    $pin = Get-Pin
    Write-Host "ENGINE_SYNC engine=$Engine checkout=$(Get-CurrentBranch)@$($head.Substring(0, 12))"
    if ($pin) {
        $state = if ($pin.commit -eq $head) { 'at the pin' } else { "NOT at the pin ($($pin.commit.Substring(0, 12)), promoted $($pin.promoted))" }
        Write-Host "ENGINE_SYNC pin: $state"
    }
    else { Write-Host 'ENGINE_SYNC pin: none yet (scripts/engine_pin.json is written by -Promote)' }
    Write-Host ("ENGINE_SYNC {0} contains upstream through {1} ({2}); {3} is at {4} ({5}): {6} commits to take" -f $ours, $base.Substring(0, 12), (Get-ShortDate $base), $upstreamName, $target.Substring(0, 12), (Get-ShortDate $target), $behind)
    Write-Host "ENGINE_SYNC our files: $($oursFiles.Count); changed upstream since then: $($both.Count)"

    # Upstream text that decisions of this repository rest on (docs/work-packages/WP-U6-ue6-port.md, sections 1 and 5.3),
    # read at the upstream commit under consideration. A SIGNAL line is a reason to read the file, never a verdict.
    # $null: upstream has no such file. (The tree says so. In a partial clone a file's text may have to be fetched, and one that
    # cannot be is an error, not a file that is gone.)
    function Get-UpstreamText([string]$Path) {
        if (-not (Get-EngineGitLine @('ls-tree', '--name-only', $target, '--', $Path))) { return $null }
        return (@(Invoke-EngineGit @('show', "${target}:$Path")) -join "`n")
    }
    $version = Get-UpstreamText 'Engine/Build/Build.version'
    if ($version -and $version -match '"MajorVersion":\s*(\d+)[\s\S]*?"MinorVersion":\s*(\d+)[\s\S]*?"PatchVersion":\s*(\d+)') {
        Write-Host "ENGINE_SYNC upstream reports version $($Matches[1]).$($Matches[2]).$($Matches[3])"
    }
    foreach ($f in 'LICENSE.md', 'LICENSE.txt') {
        if ($theirFiles.ContainsKey($f)) { Write-Host "ENGINE_SYNC SIGNAL licence: $f changed upstream since $($base.Substring(0, 12)). Read it before merging: a version is governed by the agreement provided with it" }
    }
    $entity = 'Engine/Plugins/EntityFramework'
    # (A class is deprecated with a message between quotation marks, which can have brackets in it.)
    $deprecated = 'class\s+UE_DEPRECATED\w*\([^,"]+,\s*(?:"(?:[^"\\]|\\.)*"\s*)+\)\s*(\w+_API\s+)?'
    $signals = @(
        @{ Path = "$entity/EntityFramework.uplugin"; Pattern = '"IsBetaVersion":\s*true'; Present = $true; Means = 'Scene Graph (EntityFramework) is no longer marked Beta' }
        @{ Path = "$entity/Source/EntityLevel/Public/LevelEntity.h"; Pattern = 'Temporary class'; Present = $true; Means = 'the per-level entity container no longer calls itself temporary (prep could write entities)' }
        @{ Path = "$entity/Source/Entity/Public/EntityPrefab.h"; Pattern = 'UEntityPrefab\s*:\s*public\s+UBlueprint'; Present = $true; Means = 'an entity prefab is no longer a Blueprint' }
        @{ Path = 'Engine/Source/Runtime/Mass/MassEngine/README.md'; Pattern = 'status:\s*experimental'; Present = $true; Means = 'MassEngine is no longer marked experimental (the remote-player design)' }
        @{ Path = 'Engine/Source/Runtime/Engine/Classes/GameFramework/Actor.h'; Pattern = "${deprecated}AActor\b"; Class = 'AActor'; Present = $false; Means = 'AActor carries a class-level deprecation (the container move)' }
        @{ Path = 'Engine/Source/Runtime/Engine/Classes/Engine/LevelStreaming.h'; Pattern = "${deprecated}ULevelStreaming\b"; Class = 'ULevelStreaming'; Present = $false; Means = 'ULevelStreaming carries a class-level deprecation (the container move)' }
        @{ Path = 'Engine/Source/Runtime/Engine/Classes/GameFramework/Character.h'; Pattern = "${deprecated}ACharacter\b"; Class = 'ACharacter'; Present = $false; Means = 'ACharacter carries a class-level deprecation' }
    )
    foreach ($s in $signals) {
        $text = Get-UpstreamText $s.Path
        if ($null -eq $text) { Write-Host "ENGINE_SYNC SIGNAL $($s.Path) is not in upstream any more; it was watched because: $($s.Means)" }
        elseif (($text -match $s.Pattern) -ne $s.Present) { Write-Host "ENGINE_SYNC SIGNAL $($s.Path): $($s.Means)" }
        elseif ($s.Class -and $text -notmatch "\b$($s.Class)\s*(final\s*)?:\s*public\b") { Write-Host "ENGINE_SYNC SIGNAL $($s.Path) does not define $($s.Class) any more; it was watched because: $($s.Means)" }
    }
    $verseTemplates = @(Invoke-EngineGit @('ls-tree', '-r', '--name-only', $target, '--', 'Templates') | Where-Object { $_ -match '\.verse$' })
    if ($verseTemplates.Count) { Write-Host "ENGINE_SYNC SIGNAL Templates: $($verseTemplates.Count) Verse source files (first: $($verseTemplates[0])): a project template with Verse exists (a Verse pilot)" }

    $missing = @(Get-Missing $oursCommit)
    if ($Upstream) {
        foreach ($at in $missing) {
            $has = Get-Beyond $at.Commit $target
            if ($has) { throw "$($at.What) is at $(Get-Short $at.Commit), which contains upstream through $(Get-Short $has): newer than $(Get-Short $target), or beside it. $branch only moves forward, so nothing that is promoted can stop at $(Get-Short $target)" }
        }
    }
    $missing = $missing | Select-Object -First 1 # (one at a time)
    if ($missing) { Write-Host "ENGINE_SYNC $($missing.What) is at $(Get-Short $missing.Commit), which is no part of $ours ($(Get-Short $oursCommit)): $branch only moves forward" }
    if (-not $Merge) {
        if ($missing) {
            Write-Host "ENGINE_SYNC verdict=PARTED; next: -Merge, which brings that into $candidate first$(if ($ours -eq $candidate) { ". Or give up what only $candidate has: git branch -m $candidate <another name>, then -Merge" })"
            exit 0
        }
        if ($behind -eq 0) { Write-Host "ENGINE_SYNC verdict=UP_TO_DATE$(if ($head -ne $oursCommit) { " ($ours, which is not what is checked out); next: -Merge, which checks it out" })"; exit 0 }
        $result = Get-MergeResult $oursCommit $target
        if ($result.Clean) { Write-Host "ENGINE_SYNC verdict=MERGES_CLEANLY ($($both.Count) of our files change underneath us: a clean merge is not a build)" }
        else {
            Write-Host "ENGINE_SYNC verdict=CONFLICTS files=$($result.Conflicts.Count)"
            $result.Conflicts | ForEach-Object { Write-Host "  $_" }
        }
        Write-Host 'ENGINE_SYNC next: -Merge'
        exit 0
    }

    Assert-Clean '-Merge'
    $current = Get-CurrentBranch
    $trial = '(engine_sync.ps1 -Merge tries out where the files go, conflicts and all: nothing to keep)'
    if (-not (Get-EngineGitLine @('show', '-s', '--format=%s', 'HEAD')).StartsWith($trial) -and -not (Get-EngineGitLine @('for-each-ref', '--count=1', '--contains', 'HEAD', 'refs/heads', 'refs/remotes', $upstreamRef))) { throw '-Merge leaves the commit that is checked out, and no branch has it: git branch <a name> first, to keep it' }
    # (With nothing to merge the checkout can still be on the other of the two: -Build builds what is checked out, and a commit of our own goes on the candidate.)
    if (-not $missing -and $behind -eq 0 -and $current -eq $candidate -and $head -eq $oursCommit) { Write-Host 'ENGINE_SYNC verdict=UP_TO_DATE (nothing to merge)'; exit 0 }
    # Git overwrites a changed file whose time and size are the old ones (a repair that was put there by a copy which keeps the time), as its status does not see it.
    Write-Host 'ENGINE_SYNC reading every tracked file of the engine, to compare it with the commit (a minute or two)'
    $unseen = Get-UnseenChange $Engine
    if ($unseen) { throw "-Merge: $unseen is changed, which git status does not see (its time and size are the old ones). Save it anew, then commit it or put it back ($byHand)" }
    if ($ours -eq $branch) {
        # The candidate has nothing the branch lacks and starts again from the branch. Only from where it was found above: a
        # commit somebody has made on it since then is a repair, and must not be left without a name.
        if ($current -eq $candidate) { Move-Checkout $branchCommit ($noOptions + @('merge', '--quiet', '--ff-only', '--no-overwrite-ignore', $branchCommit)) }
        else {
            Assert-NotElsewhere $candidate
            $null = Invoke-EngineGit @('update-ref', '-m', 'engine_sync.ps1 -Merge', $candidateRef, $branchCommit, $(if ($candidateCommit) { $candidateCommit } else { $noCommit }))
            Move-Checkout $candidateRef @('switch', '--quiet', '--no-overwrite-ignore', $candidate)
        }
    }
    elseif ($current -ne $candidate) { Move-Checkout $candidateRef @('switch', '--quiet', '--no-overwrite-ignore', $candidate) }
    if (-not $missing -and $behind -eq 0) { Write-Host "ENGINE_SYNC verdict=UP_TO_DATE (nothing to merge); $candidate is checked out now, next: -Build"; exit 0 }
    $again = if ($Upstream) { "-Merge -Upstream $(Get-Short $target) again" } else { '-Merge again' }
    $message = "Merge Epic Unreal Engine $upstreamBranch through $($target.Substring(0, 12))"
    $done = "$behind upstream commits into $candidate; next: -Build, which looks at the new manifest and says when the engine's download has to run first"
    if ($missing) {
        $target = $missing.Commit
        $message = "Merge $branch at $(Get-Short $target)"
        $done = "$($missing.What) into $candidate; next: $again, for what is new upstream"
    }
    $from = Get-Commit 'HEAD'
    $result = Get-MergeResult $from $target
    # (A promoted commit is taken as it is when nothing else is on the candidate.)
    $commit = if ($missing -and (Test-Ancestor $from $target)) { $target } else { Get-EngineGitLine @('commit-tree', $result.Tree, '-p', $from, '-p', $target, '-m', $(if ($result.Clean) { $message } else { "$trial $message" })) }
    if ($result.Clean) {
        Move-Checkout $commit ($noOptions + @('merge', '--quiet', '--ff-only', '--no-overwrite-ignore', $commit))
        if ((Get-Commit 'HEAD') -ne $commit) { throw 'git merge ended without the commit: look at the engine checkout (git status)' }
        Show-Leftovers $from
    }
    else {
        # There and back, for git to say what is in the way of any file that the merge writes. Then the merge itself, which leaves the conflicts as git does.
        Move-Checkout $commit @('switch', '--quiet', '--detach', '--no-overwrite-ignore', $commit)
        Move-Checkout $candidateRef @('switch', '--quiet', '--no-overwrite-ignore', $candidate)
        $null = Invoke-EngineGit ($noHooks + $noOptions + @('merge', '-s', 'ort', '--no-ff', '--commit', '--no-edit', '-m', $message, $target)) -AllowFail
        $mergeCode = $global:LASTEXITCODE
        Show-Leftovers $from # before the conflicts: no later step looks for them
        if (-not (Test-Path -LiteralPath "$(Get-EngineGitLine @('rev-parse', '--absolute-git-dir'))/MERGE_HEAD")) { throw "git merge failed ($mergeCode): read its output above" }
        $unmerged = @(Invoke-EngineGit @('diff', '--name-only', '--diff-filter=U'))
        Write-Host "ENGINE_SYNC verdict=CONFLICTS files=$($result.Conflicts.Count) on $candidate"
        $result.Conflicts | ForEach-Object { Write-Host "  $_$(if ($_ -notin $unmerged) { ' (staged already, resolved as it was before: git rerere. Look at it)' })" }
        Write-Host "ENGINE_SYNC next: resolve them keeping every upstream change (git checkout and git restore $byHand), git commit (the message is prepared), then $(if ($missing) { $again } else { '-Build' }). To give up: git -C `"$Engine`" merge --abort"
        exit 2
    }
    Write-Host "ENGINE_SYNC verdict=MERGED $done"
    exit 0
}

$locks = @()
try {
    if ($Merge -or $Build -or $Promote) { $locks = @(Enter-EngineLocks $root $Engine) } # the report writes nothing they guard
    if ($Build) { Invoke-Build } elseif ($Promote) { Invoke-Promote } else { Invoke-ReportOrMerge }
}
catch { throw } # else a program that is not there, or a .NET error, ends the script here with exit code 0
finally { foreach ($lock in $locks) { $lock.Dispose() } }
