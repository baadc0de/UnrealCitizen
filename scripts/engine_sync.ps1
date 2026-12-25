# Keeping the engine fork level with Epic's ue6-main (plan D24; docs/work-packages/WP-U6-ue6-port.md "Sync").
# From the repository root. One step per call, in this order:
#
#   powershell -ExecutionPolicy Bypass -File scripts/engine_sync.ps1            # REPORT: nothing is changed
#   ... -Merge                       # merge upstream into the candidate branch (stops on conflicts, exit 2)
#   ... -Merge -Upstream <commit>    # ... up to a named upstream commit (when upstream's head does not build)
#   ... -Build                       # binary dependencies, the engine's editor, the Rust libraries, both projects' editor
#                                    # targets, the fork's own tests
#   scripts/ue_tests.ps1 -Full       # the gates are this repository's own (AGENTS.md "Testing"), run on the candidate
#   ... -Promote [-Push]             # the candidate becomes the branch; a bundle and the pin are written; -Push sends it to the fork
#                                    # (only a commit that -Build and ue_tests.ps1 -Full passed for, in this checkout)
#
# The branches, in the engine checkout (-Engine, else $env:UE_ENGINE_ROOT, else %USERPROFILE%\UnrealEngine-6-src):
#   <UpstreamRemote>/<UpstreamBranch>   Epic's branch (origin/ue6-main), never committed to;
#   <Branch>                            ours (scviewer/6.x): the last state that built and passed the gates. It only
#                                       moves forward, by -Promote, and is what the pin names;
#   <Candidate>                         the merge under test (scviewer/6.x-next). A merge that conflicts, does not
#                                       build or fails a gate is repaired here, by further commits, and promoted
#                                       when it is green. Upstream publishes no known-good marker and says of the
#                                       branch that it "may not even compile": the candidate is where that is found out.
# Upstream comes in by MERGE, never by rebase: the branch is published and pinned, and a rebase would rewrite both.
# GitHub's "Sync fork" button and `gh repo sync` are for branches without commits of ours; on ours they write an
# unbuilt merge commit, or with --force discard our commits.
#
# The pin, scripts/engine_pin.json: the engine commit this repository's head was built and tested against (branch,
# commit, the upstream commit it contains, dates). -Promote writes it; commit it with whatever the new engine needed
# changed here, in one pull request. The report says when the engine checkout is not at the pin.
#
# Nothing here publishes: -Push sends <Branch> to <ForkRemote> and is given by hand. Whether that remote is a private
# or a public fork is the owner's decision (the Unreal Engine EULA's conditions for distributing a fork are in the
# work package's "Licence" section).
param(
    [switch]$Merge,
    [switch]$Build,
    [switch]$Promote,
    [switch]$Push,
    [string]$Upstream = '',
    [string]$Branch = 'scviewer/6.x',
    [string]$Candidate = 'scviewer/6.x-next',
    [string]$UpstreamRemote = 'origin',
    [string]$UpstreamBranch = 'ue6-main',
    [string]$ForkRemote = 'fork',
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
# One name for both branches would merge upstream straight into the one the pin names, past -Build, the gates and -Promote.
if ($Branch -eq $Candidate) { throw "-Branch and -Candidate are both ${Branch}: upstream is merged into the candidate, and only -Promote moves the branch" }
if ($ForkRemote -eq $UpstreamRemote) { throw "-ForkRemote and -UpstreamRemote are both ${ForkRemote}: nothing is ever pushed to upstream" }
foreach ($name in $Branch, $Candidate) {
    $null = & git check-ref-format "refs/heads/$name"
    if ($LASTEXITCODE -ne 0 -or $name -match '^(refs|heads)/') { throw "'$name' is not a branch's short name" }
}

# git in the engine checkout: its lines as an array; throws on a non-zero exit unless -AllowFail (then see $LASTEXITCODE).
function Invoke-EngineGit {
    param([Parameter(Mandatory)][string[]]$GitArgs, [switch]$AllowFail)
    $ErrorActionPreference = 'Continue'
    $out = @(& git -C $Engine @GitArgs)
    if ($LASTEXITCODE -ne 0 -and -not $AllowFail) { throw "git $($GitArgs -join ' ') failed ($LASTEXITCODE) in $Engine" }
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
function Get-Commit([string]$Ref) {
    if ($Ref -eq $Branch -or $Ref -eq $Candidate) { $Ref = "refs/heads/$Ref" } # never a tag or a remote of that name
    $sha = Get-EngineGitLine @('rev-parse', '--verify', '--quiet', "$Ref^{commit}") -AllowFail
    if ($LASTEXITCODE -ne 0 -or -not $sha) { return $null }
    return $sha
}
function Test-Ancestor([string]$Older, [string]$Newer) {
    $null = Invoke-EngineGit @('merge-base', '--is-ancestor', $Older, $Newer) -AllowFail
    return ($LASTEXITCODE -eq 0)
}
function Get-CurrentBranch { $name = Get-EngineGitLine @('branch', '--show-current'); if ($name) { $name } else { 'no branch (detached)' } }
# Tracked files only: the tree is full of build products, all ignored or untracked.
function Assert-Clean([string]$What) {
    $dirty = @(Invoke-EngineGit @('status', '--porcelain', '--untracked-files=no'))
    if ($dirty.Count) { throw "$What needs a clean engine checkout; $($dirty.Count) tracked files are changed or unmerged (first: $($dirty[0]))" }
}
function Get-Pin { if (Test-Path -LiteralPath $pinPath) { Get-Content -LiteralPath $pinPath -Raw | ConvertFrom-Json } }
function Get-ShortDate([string]$Commit) { (Get-EngineGitLine @('show', '-s', '--format=%cs', $Commit)) }

$upstreamRef = "$UpstreamRemote/$UpstreamBranch"
# Before the first promotion there is only a candidate; -Promote then makes the branch.
if (-not (Get-Commit $Branch) -and -not (Get-Commit $Candidate)) { throw "the engine checkout has neither $Branch nor $Candidate" }

if ($Build) {
    # What is checked out is what is built: the candidate after -Merge, or the branch itself (a fresh machine).
    $head = Get-Commit 'HEAD'
    $null = Start-EngineEvidence $root $Engine 'build'
    $partial = $PSBoundParameters.ContainsKey('EngineTargets') -or $PSBoundParameters.ContainsKey('EngineTests')
    Write-Host "ENGINE_SYNC build branch=$(Get-CurrentBranch) commit=$($head.Substring(0, 12))"
    $logDir = Join-Path $root ("out\engine-sync\{0}-{1}" -f (Get-Date -Format 'yyyyMMdd-HHmmss'), $head.Substring(0, 12))
    $null = New-Item -ItemType Directory -Force -Path $logDir
    # The binaries git does not hold (Setup.bat's download). A merge that completed by itself has run it already
    # through the post-merge hook when Setup.bat registered one; a merge finished by hand has not.
    $deps = Join-Path $Engine 'Engine\Binaries\DotNET\GitDependencies\win-x64\GitDependencies.exe'
    if (-not (Test-Path -LiteralPath $deps)) { throw "no GitDependencies.exe under $Engine (run Setup.bat there once)" }
    Push-Location $Engine
    try { & $deps --force *> (Join-Path $logDir 'gitdependencies.log'); $code = $LASTEXITCODE } finally { Pop-Location }
    if ($code -ne 0) { throw "GitDependencies failed ($code): $logDir\gitdependencies.log" }
    # Only now: the download also removes and restores files, and until then those of the commit merged from are there.
    $before = Get-EngineState $Engine
    if ($before.Differs) { Write-Host "ENGINE_SYNC NOTE: $($before.Differs). This build is for repairing; -Promote needs one of the committed tree" }
    # The libraries the projects' editor targets link, not in git: a fresh checkout has none. First, because they fail in
    # a minute and the engine takes an hour.
    foreach ($script in 'game\scripts\build_ucsim.ps1', 'scripts\build_ffi.ps1') {
        $log = Join-Path $logDir "$([IO.Path]::GetFileNameWithoutExtension($script)).log"
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root $script) -NoHeaderWrite *> $log
        $code = $LASTEXITCODE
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
        & $bat $s[0] Win64 Development @rest -WaitMutex *> $log
        $code = $LASTEXITCODE
        Write-Host ("ENGINE_SYNC build {0} exit={1} minutes={2:N1} log={3}" -f $s[0], $code, ((Get-Date) - $started).TotalMinutes, $log)
        if ($code -ne 0) {
            Select-String -LiteralPath $log -Pattern ' error [A-Z]+[0-9]+|: error |: fatal error ' | Select-Object -First 30 | ForEach-Object { Write-Host "  $($_.Line.Trim())" }
            Write-Host 'ENGINE_SYNC verdict=BUILD_FAILED (repair on this branch, commit, run -Build again; or merge up to an older upstream commit)'
            exit 1
        }
    }
    # The fork's own tests live beside the engine code they check; scripts/ue_tests.ps1 knows this repository's only.
    . (Join-Path $PSScriptRoot 'lib\editor.ps1')
    $log = Join-Path $logDir 'engine-tests.log'
    $run = Invoke-Editor -Editor (Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe') -Log $log -TimeoutMin 30 -Arguments @(
        "`"$root\game\UnrealCitizen.uproject`"", "-ExecCmds=`"Automation RunTests $EngineTests`"", '-TestExit="Automation Test Queue Empty"',
        '-nullrhi', '-unattended', '-nosplash', '-nopause', '-nosound', "-abslog=`"$log`"")
    $results = @(Get-AutomationResults $run.Text)
    $failed = @($results | Where-Object { $_.Result -ne 'Success' })
    Write-Host "ENGINE_SYNC engine tests '$EngineTests': $($results.Count) ran, $($failed.Count) failed, exit=$($run.ExitCode) log=$log"
    if (-not $results.Count -or $failed.Count -or $run.ExitCode -ne 0) {
        $failed | ForEach-Object { Write-Host "  $($_.Result) $($_.Test)" }
        Write-Host 'ENGINE_SYNC verdict=TESTS_FAILED'
        exit 1
    }
    $why = if ($partial) { '-EngineTargets or -EngineTests narrowed the step' } else { Write-EngineEvidence $root $Engine 'build' $before $logDir }
    if ($why) { Write-Host "ENGINE_SYNC verdict=BUILT, not recorded for -Promote: $why" }
    else { Write-Host 'ENGINE_SYNC verdict=BUILT next: scripts/ue_tests.ps1 -Full (and the gates the change needs), then -Promote' }
    exit 0
}

if ($Promote) {
    Assert-Clean '-Promote'
    $current = Get-CurrentBranch
    if ($current -ne $Candidate -and $current -ne $Branch) { throw "-Promote runs on $Candidate (or on $Branch, to write the pin of what is checked out); the checkout is on $current" }
    $head = Get-Commit 'HEAD'
    $old = Get-Commit $Branch
    if ($old -and -not (Test-Ancestor $old $head)) { throw "$Branch ($($old.Substring(0, 12))) is not an ancestor of the checked-out commit: the branch only moves forward" }
    $ahead = Get-Commit $Candidate
    if ($current -eq $Branch -and $ahead -and -not (Test-Ancestor $ahead $head)) { throw "$Candidate holds commits $Branch does not have: switch the engine checkout to it to promote it" }
    if (-not (Get-Commit $upstreamRef)) { throw "no $upstreamRef in the engine checkout (git fetch $UpstreamRemote $UpstreamBranch)" }
    $contained = (Get-EngineGitLine @('merge-base', $head, $upstreamRef))
    $why = Get-EngineEvidenceProblem $root $head
    if ($why) { throw "-Promote: $why" }
    # Not by moving a branch another worktree has checked out: its files would silently be another commit's.
    if ($current -ne $Branch -and @(Invoke-EngineGit @('worktree', 'list', '--porcelain')) -contains "branch refs/heads/$Branch") { throw "$Branch is checked out in another worktree of the engine (git worktree list)" }
    # The order, for a run that ends anywhere (killed, or refused): first the backup, of exactly the commit that was
    # checked, then the branch, then the pin, then the push. Each is done whole or not at all, a later one never stands
    # without the earlier ones, and running -Promote again completes what is missing.
    # The backup is a bundle of what the commit has and upstream does not, beside the engine checkout: the copy of our
    # commits that depends on no hosted fork. Restore into any clone that has upstream: git fetch <bundle> HEAD:<Branch>.
    $bundleDir = "$($Engine.TrimEnd('\', '/')).bundles"
    $bundle = Join-Path $bundleDir (($Branch -replace '[\\/]', '-') + '.bundle')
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
        Write-Host "ENGINE_SYNC nothing was promoted: $Branch, the pin and the previous bundle are as they were, nothing was pushed. Make $bundleDir writable, then -Promote again"
        exit 1
    }
    Write-Host "ENGINE_SYNC bundle: $bundle ($upstreamRef..$($head.Substring(0, 12)))"
    # The branch goes to the checked commit only from where it was when it was compared with it (update-ref refuses
    # otherwise; zeros: it must not exist). Then the checkout is on it, at the same commit: no file is written, where
    # switching to the old branch and forward again would leave every changed source newer than what was just built from it.
    try {
        if ($old -ne $head) { $null = Invoke-EngineGit @('update-ref', '-m', 'engine_sync.ps1 -Promote', "refs/heads/$Branch", $head, $(if ($old) { $old } else { '0' * 40 })) }
        if ($current -ne $Branch) { $null = Invoke-EngineGit @('switch', '--quiet', $Branch) }
    }
    catch {
        $at = Get-Commit $Branch
        Write-Host "ENGINE_SYNC verdict=NOT_MOVED: $($_.Exception.Message)"
        Write-Host "ENGINE_SYNC $Branch is at $(if ($at) { $at.Substring(0, 12) } else { 'no commit' }), the checkout on $(Get-CurrentBranch); the pin is unchanged and nothing was pushed. -Promote again when the cause above is gone"
        exit 1
    }
    $pin = [ordered]@{
        branch        = $Branch
        commit        = $head
        upstream      = "$UpstreamBranch"
        upstream_commit = $contained
        upstream_date = Get-ShortDate $contained
        promoted      = (Get-Date -Format 'yyyy-MM-dd')
    }
    try { Set-FileText $pinPath (($pin | ConvertTo-Json) + "`n") }
    catch {
        Write-Host "ENGINE_SYNC verdict=NO_PIN: $($_.Exception.Message)"
        Write-Host "ENGINE_SYNC $Branch is at $($head.Substring(0, 12)) in the engine checkout, but the pin is unchanged and nothing was pushed. Make scripts/engine_pin.json writable, then -Promote again"
        exit 1
    }
    Write-Host "ENGINE_SYNC promoted $Branch $(if ($old) { $old.Substring(0, 12) } else { '(new)' }) -> $($head.Substring(0, 12)) (upstream $($contained.Substring(0, 12)) of $($pin.upstream_date)); pin written: scripts/engine_pin.json"
    if ($Push) {
        $null = Invoke-EngineGit @('push', $ForkRemote, "${head}:refs/heads/$Branch")
        Write-Host "ENGINE_SYNC pushed $Branch to $ForkRemote"
    }
    else { Write-Host "ENGINE_SYNC not pushed (give -Push, or: git -C `"$Engine`" push $ForkRemote $Branch)" }
    exit 0
}

if (-not $NoFetch) { $null = Invoke-EngineGit @('fetch', '--quiet', $UpstreamRemote, $UpstreamBranch) }
$target = if ($Upstream) { Get-Commit $Upstream } else { Get-Commit $upstreamRef }
if (-not $target) { throw "no upstream commit to merge: $(if ($Upstream) { $Upstream } else { $upstreamRef })" }
if ($Upstream -and -not (Test-Ancestor $target $upstreamRef)) { throw "-Upstream $Upstream is not on $upstreamRef" }

# The side under test: a candidate that holds work the branch does not have yet, else the branch.
$candidateCommit = Get-Commit $Candidate
$branchCommit = Get-Commit $Branch
$ours = if ($candidateCommit -and (-not $branchCommit -or -not (Test-Ancestor $candidateCommit $branchCommit))) { $Candidate } else { $Branch }
$oursCommit = Get-Commit $ours
$base = (Get-EngineGitLine @('merge-base', $oursCommit, $target))
$behind = [int](Get-EngineGitLine @('rev-list', '--count', "$oursCommit..$target"))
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
Write-Host ("ENGINE_SYNC {0} contains upstream through {1} ({2}); {3} is at {4} ({5}): {6} commits to take" -f $ours, $base.Substring(0, 12), (Get-ShortDate $base), $(if ($Upstream) { $Upstream } else { $upstreamRef }), $target.Substring(0, 12), (Get-ShortDate $target), $behind)
Write-Host "ENGINE_SYNC our files: $($oursFiles.Count); changed upstream since then: $($both.Count)"

# Upstream text that decisions of this repository rest on (docs/work-packages/WP-U6-ue6-port.md, sections 1 and 5.3),
# read at the upstream commit under consideration. A SIGNAL line is a reason to read the file, never a verdict.
function Get-UpstreamText([string]$Path) {
    $lines = @(Invoke-EngineGit @('show', "${target}:$Path") -AllowFail)
    if ($LASTEXITCODE -ne 0) { return $null }
    return ($lines -join "`n")
}
$version = Get-UpstreamText 'Engine/Build/Build.version'
if ($version -and $version -match '"MajorVersion":\s*(\d+)[\s\S]*?"MinorVersion":\s*(\d+)[\s\S]*?"PatchVersion":\s*(\d+)') {
    Write-Host "ENGINE_SYNC upstream reports version $($Matches[1]).$($Matches[2]).$($Matches[3])"
}
foreach ($f in 'LICENSE.md', 'LICENSE.txt') {
    if ($theirFiles.ContainsKey($f)) { Write-Host "ENGINE_SYNC SIGNAL licence: $f changed upstream since $($base.Substring(0, 12)). Read it before merging: a version is governed by the agreement provided with it" }
}
$entity = 'Engine/Plugins/EntityFramework'
$signals = @(
    @{ Path = "$entity/EntityFramework.uplugin"; Pattern = '"IsBetaVersion":\s*true'; Present = $true; Means = 'Scene Graph (EntityFramework) is no longer marked Beta' }
    @{ Path = "$entity/Source/EntityLevel/Public/LevelEntity.h"; Pattern = 'Temporary class'; Present = $true; Means = 'the per-level entity container no longer calls itself temporary (prep could write entities)' }
    @{ Path = "$entity/Source/Entity/Public/EntityPrefab.h"; Pattern = 'UEntityPrefab\s*:\s*public\s+UBlueprint'; Present = $true; Means = 'an entity prefab is no longer a Blueprint' }
    @{ Path = 'Engine/Source/Runtime/Mass/MassEngine/README.md'; Pattern = 'status:\s*experimental'; Present = $true; Means = 'MassEngine is no longer marked experimental (the remote-player design)' }
    @{ Path = 'Engine/Source/Runtime/Engine/Classes/GameFramework/Actor.h'; Pattern = 'class\s+UE_DEPRECATED\([^)]*\)\s*(\w+_API\s+)?AActor\b'; Present = $false; Means = 'AActor carries a class-level deprecation (the container move)' }
    @{ Path = 'Engine/Source/Runtime/Engine/Classes/Engine/LevelStreaming.h'; Pattern = 'class\s+UE_DEPRECATED\([^)]*\)\s*(\w+_API\s+)?ULevelStreaming\b'; Present = $false; Means = 'ULevelStreaming carries a class-level deprecation (the container move)' }
    @{ Path = 'Engine/Source/Runtime/Engine/Classes/GameFramework/Character.h'; Pattern = 'class\s+UE_DEPRECATED\([^)]*\)\s*(\w+_API\s+)?ACharacter\b'; Present = $false; Means = 'ACharacter carries a class-level deprecation' }
)
foreach ($s in $signals) {
    $text = Get-UpstreamText $s.Path
    if ($null -eq $text) { Write-Host "ENGINE_SYNC SIGNAL $($s.Path) is not in upstream any more; it was watched because: $($s.Means)" }
    elseif (($text -match $s.Pattern) -ne $s.Present) { Write-Host "ENGINE_SYNC SIGNAL $($s.Path): $($s.Means)" }
}
$verseTemplates = @(Invoke-EngineGit @('ls-tree', '-r', '--name-only', $target, '--', 'Templates') | Where-Object { $_ -match '\.verse$' })
if ($verseTemplates.Count) { Write-Host "ENGINE_SYNC SIGNAL Templates: $($verseTemplates.Count) Verse source files (first: $($verseTemplates[0])): a project template with Verse exists (a Verse pilot)" }

if (-not $Merge) {
    if ($behind -eq 0) { Write-Host 'ENGINE_SYNC verdict=UP_TO_DATE'; exit 0 }
    # A trial merge in git's object store: no file in the checkout is touched. Files both sides changed are read
    # from the remote when the clone is a partial one.
    $trial = @(Invoke-EngineGit @('merge-tree', '--write-tree', '--name-only', '--no-messages', $oursCommit, $target) -AllowFail)
    $code = $LASTEXITCODE
    if ($code -eq 0) { Write-Host "ENGINE_SYNC verdict=MERGES_CLEANLY ($($both.Count) of our files change underneath us: a clean merge is not a build)" }
    elseif ($code -eq 1) {
        $conflicts = @($trial | Select-Object -Skip 1 | Where-Object { $_ })
        Write-Host "ENGINE_SYNC verdict=CONFLICTS files=$($conflicts.Count)"
        $conflicts | ForEach-Object { Write-Host "  $_" }
    }
    else { throw "git merge-tree failed ($code)" }
    Write-Host 'ENGINE_SYNC next: -Merge'
    exit 0
}

Assert-Clean '-Merge'
if ($behind -eq 0) { Write-Host 'ENGINE_SYNC verdict=UP_TO_DATE (nothing to merge)'; exit 0 }
$current = Get-CurrentBranch
if ($current -ne $Branch -and $current -ne $Candidate) { throw "-Merge starts from $Branch or $Candidate; the checkout is on $current" }
if ($ours -eq $Branch) { $null = Invoke-EngineGit @('switch', '--quiet', '-C', $Candidate, $branchCommit) }
elseif ($current -ne $Candidate) { $null = Invoke-EngineGit @('switch', '--quiet', $Candidate) }
$message = "Merge Epic Unreal Engine $UpstreamBranch through $($target.Substring(0, 12))"
$null = Invoke-EngineGit @('merge', '--no-ff', '--no-edit', '-m', $message, $target) -AllowFail
$mergeCode = $LASTEXITCODE
if ($mergeCode -ne 0) {
    $unmerged = @(Invoke-EngineGit @('diff', '--name-only', '--diff-filter=U'))
    if (-not $unmerged.Count) { throw "git merge failed without conflicts ($mergeCode): read its output above" }
    Write-Host "ENGINE_SYNC verdict=CONFLICTS files=$($unmerged.Count) on $Candidate"
    $unmerged | ForEach-Object { Write-Host "  $_" }
    Write-Host "ENGINE_SYNC next: resolve them keeping every upstream change, git commit (the message is prepared), then -Build. To give up: git -C `"$Engine`" merge --abort"
    exit 2
}
Write-Host "ENGINE_SYNC verdict=MERGED $behind upstream commits into $Candidate; next: -Build"
exit 0
