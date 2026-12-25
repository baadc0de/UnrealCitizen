# What was checked with which engine commit, for scripts/engine_sync.ps1 -Promote: -Build and scripts/ue_tests.ps1 -Full
# each leave a record when they succeed, and a commit is promoted only on both. The records are this checkout's
# (out/engine-sync/<step>.json), like the binaries and the run they speak of, and speak of the last attempt: a step
# withdraws its record when it begins (a build the tests' too, which ran on what it replaces). A step holds the locks below
# from before that until it has ended, and -Promote while it reads: so there is no other attempt between.
# Dot-source this file.
. "$PSScriptRoot\dlss.ps1"

function Get-EngineEvidencePath([string]$Root, [string]$Step) { Join-Path $Root "out\engine-sync\$Step.json" }

# $LASTEXITCODE is the exit code of the last program that started. One that cannot start (missing, denied) leaves it as it was,
# and under ErrorActionPreference=Continue the script goes on: an earlier program's 0 would be read as its success. So this
# comes before every call whose exit code decides something.
function Reset-ExitCode { $global:LASTEXITCODE = 9009 }

# What git does not track in the engine's folders is the commit's all the same when a tracked manifest names it (what Setup.bat
# and GitDependencies download), and is nothing the build starts from when it is the build's own product, which only its place
# tells: Intermediate and Binaries of a plugin or platform (below a Source folder either name is a folder like others, whose
# files are compiled); obj and bin of the C# programs and of a plugin's or platform's build scripts, which are uatobj and uatbin
# where RunUAT builds them; Python's caches; the solution files that GenerateProjectFiles.bat and the IDEs write into the
# root. Everything else counts as a change, whatever its name: a source file of any type, a .ubtignore, which takes a folder out of the build, a
# text file in Engine/Build that marks a kind of installation. Not looked at: settings (Engine/Config, BuildConfiguration.xml),
# which are the machine's, like its compiler.
$enginePlaces = @('Engine/Source', 'Engine/Plugins', 'Engine/Shaders', 'Engine/Platforms', 'Engine/Restricted', 'Engine/Build'),
                @(':(glob)*', ':(glob)Engine/*') # the files directly in the root and in Engine (MSBuild's Directory.Build.props)
$engineGenerated = '^Engine/(Plugins|Platforms)/(?:(?!Source/)[^/]+/)*(Intermediate|obj|uatobj)/|^Engine/(Platforms/[^/]+/)?Source/Programs/.*/(obj|uatobj)/|/__pycache__/[^/]*\.pyc$|^(\.uedependencies|\.vsconfig|compile_commands\.json|[^/]+\.(sln|slnx|code-workspace|user))$'
$engineBinaries = '^Engine/(Plugins|Platforms)/(?:(?!Source/)[^/]+/)*(Binaries|bin|uatbin)/|^Engine/(Platforms/[^/]+/)?Source/Programs/.*/(bin|uatbin)/'
# Text the build reads, by extension (what UnrealBuildTool compiles or hashes for a module, C#, shaders, descriptors, Verse): never a
# product in $engineBinaries.
$engineSourceFile = '\.(h|isph|cpp|cxx|ixx|c|cc|m|mm|swift|rc|ispc|proto|hpp|hh|hxx|inl|inc|rc2|cs|csproj|props|targets|usf|ush|hlsl|glsl|uplugin|verse|vmodule)$'

# The engine checkout's commit, and why its sources are not that commit's ('' when they are): a changed tracked file, or a
# file the commit does not know. $null when it is not a git checkout or cannot be read.
function Get-EngineState([string]$Engine) {
    $ErrorActionPreference = 'Continue'
    if (-not (Test-Path -LiteralPath (Join-Path $Engine '.git'))) { return $null }
    Reset-ExitCode
    $commit = [string](& git -C $Engine rev-parse --verify --quiet HEAD)
    if ($LASTEXITCODE -ne 0 -or -not $commit) { return $null }
    Reset-ExitCode
    $changed = @(& git -C $Engine status --porcelain --untracked-files=no)
    if ($LASTEXITCODE -ne 0) { return $null }
    # A tracked file that git was told not to look at (assume-unchanged, skip-worktree) is not in that list, changed or not. With
    # skip-worktree it can also be missing (a sparse checkout), and UnrealBuildTool compiles the files it finds.
    Reset-ExitCode
    $hidden = @(& git -C $Engine ls-files -v) -cmatch '^([a-z]|S) '
    if ($LASTEXITCODE -ne 0) { return $null }
    # Ignored files too: the engine's .gitignore ignores everything but a list of file types. A directory that is a repository
    # of its own is listed by its name alone, with a slash at the end (but not in one call with the glob patterns: hence two).
    $listed = @()
    foreach ($places in $enginePlaces) {
        Reset-ExitCode
        $listed += @(& git -C $Engine ls-files --others -- @places)
        if ($LASTEXITCODE -ne 0) { return $null }
    }
    $new = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($f in @($listed -notmatch $engineGenerated)) { if ($f -notmatch $engineBinaries -or $f -match $engineSourceFile) { $null = $new.Add($f) } }
    # The downloads, wherever they lie: each as the tracked manifest has it. GitDependencies keeps a record of what it wrote (content
    # and time of every file), which settles it for a file nobody touched since, as git's index does for the tracked ones; any other
    # is read. One that it wrote and that is gone counts too; one it never wrote was left out by Setup.bat (another platform's).
    $manifest = Join-Path $Engine 'Engine\Build\Commit.gitdeps.xml'
    if (Test-Path -LiteralPath $manifest) {
        try {
            $written = New-Object 'Collections.Generic.Dictionary[string,string]' ([StringComparer]::OrdinalIgnoreCase)
            $record = Join-Path $Engine '.uedependencies'
            if (Test-Path -LiteralPath $record) {
                foreach ($m in [regex]::Matches([IO.File]::ReadAllText($record), '<File Name="([^"]*)" Hash="([^"]*)"(?: ExpectedHash="[^"]*")? Timestamp="(\d+)"')) { $written[$m.Groups[1].Value] = "$($m.Groups[2].Value) $($m.Groups[3].Value)" }
            }
            foreach ($m in [regex]::Matches([IO.File]::ReadAllText($manifest), '<File Name="([^"]*)" Hash="([^"]*)"')) {
                $name = $m.Groups[1].Value
                $f = if ($name.Contains('&')) { [Net.WebUtility]::HtmlDecode($name) } else { $name }
                $path = "$Engine\$f"
                if ($written.ContainsKey($name) -and $written[$name] -eq "$($m.Groups[2].Value) $([IO.File]::GetLastWriteTimeUtc($path).Ticks)") { $null = $new.Remove($f) }
                elseif (-not [IO.File]::Exists($path)) { if ($written.ContainsKey($name)) { $null = $new.Add("$f, which is gone") } }
                elseif ((Get-FileHash -Algorithm SHA1 -LiteralPath $path -ErrorAction Stop).Hash -eq $m.Groups[2].Value) { $null = $new.Remove($f) }
                else { $null = $new.Add($f) }
            }
        }
        catch { return $null }
    }
    $differs = if ($changed.Count) { "$($changed.Count) tracked engine files are changed (first: $($changed[0].Trim()))" }
               elseif ($hidden.Count) { "$($hidden.Count) tracked engine files are hidden from git status or not checked out (git update-index --no-assume-unchanged / --no-skip-worktree, git sparse-checkout disable; first: $($hidden[0].Substring(2)))" }
               elseif ($new.Count) { "$($new.Count) files in the engine's folders are not the commit's (first: $(@($new)[0]))" }
               else { '' }
    return [pscustomobject]@{ Commit = $commit; Differs = $differs }
}

# This repository's files, as the tests find them. Content: a name for them, changed and new ones included, committed or not.
# Left out are the documents (docs, every .md file, the records in viewer/verification); the pin, which -Promote writes, and what
# a killed one left of it; the input bindings the editor writes for the game (lib/affected.ps1); and what git ignores: that is built
# and prepared from the others, but for NVIDIA's plugins, which have to be what this checkout's script installs (lib/dlss.ps1).
# Problem: why these files cannot be the ones a record speaks of, or ''. Call it under the locks: its index is one file.
function Get-ProjectState([string]$Root) {
    $ErrorActionPreference = 'Continue'
    $because = { param([string]$Problem) [pscustomobject]@{ Content = ''; Problem = $Problem } }
    $index = Join-Path $Root 'out\engine-sync\project.index' # an index of its own, made anew each time: the checkout's is not touched
    $null = New-Item -ItemType Directory -Force -Path (Split-Path -Parent $index)
    $callers = $env:GIT_INDEX_FILE
    $trees = @()
    try {
        $env:GIT_INDEX_FILE = $index
        foreach ($repository in $Root, "$Root\vendor\StarBreaker") {
            if (-not (Test-Path -LiteralPath "$repository\.git")) { continue } # the submodule is not checked out
            foreach ($left in $index, "$index.lock") { if (Test-Path -LiteralPath $left) { Remove-Item -LiteralPath $left -Force } }
            Reset-ExitCode
            & git -C $repository -c core.safecrlf=false -c advice.addEmbeddedRepo=false add --all -- . ':(exclude)docs' ':(exclude,glob)**/*.md' ':(exclude)viewer/verification' ':(exclude)vendor/StarBreaker' ':(exclude,glob)scripts/engine_pin.json*' ':(exclude)game/Config/DefaultInput.ini'
            if ($LASTEXITCODE -ne 0) { return & $because "git cannot compare the files of $repository" }
            # A repository of its own in here (a plugin somebody cloned) is one entry, its commit, whatever its files are.
            Reset-ExitCode
            $nested = @(& git -C $repository ls-files --stage) -match '^160000 '
            if ($LASTEXITCODE -ne 0) { return & $because "git cannot list the files of $repository" }
            if ($nested) { return & $because "$repository holds a repository of its own, whose files git does not compare: $(($nested[0] -split "`t", 2)[1])" }
            Reset-ExitCode
            $trees += [string](& git -C $repository write-tree)
            if ($LASTEXITCODE -ne 0) { return & $because "git cannot compare the files of $repository" }
        }
    }
    finally {
        $env:GIT_INDEX_FILE = $callers
        if (Test-Path -LiteralPath $index) { Remove-Item -LiteralPath $index -Force }
    }
    [pscustomobject]@{ Content = $trees -join ' '; Problem = Get-DlssProblem $Root }
}

# Text into a file, all of it or none: written beside it, then renamed over it. An interrupted or failed write leaves the
# file as it was.
function Set-FileText([string]$Path, [string]$Text) {
    $ErrorActionPreference = 'Stop'
    [IO.File]::WriteAllText("$Path.new", $Text, (New-Object Text.UTF8Encoding $false))
    Move-FileInto "$Path.new" $Path
}
# One rename that replaces (MoveFileEx, by way of Visual Basic's library: .NET Framework's own File.Move does not replace, and
# its File.Replace is two renames, with no file of that name between them). A reader that has the file open makes it fail.
function Move-FileInto([string]$New, [string]$Path) {
    $ErrorActionPreference = 'Stop'
    Add-Type -AssemblyName Microsoft.VisualBasic
    for ($try = 1; ; $try++) {
        try { [Microsoft.VisualBasic.FileIO.FileSystem]::MoveFile($New, $Path, $true); return }
        catch { if ($try -ge 5) { throw }; Start-Sleep -Milliseconds 200 }
    }
}

# One step at a time: on an engine checkout (with its worktrees: they share the branches) and in a checkout of this repository
# (the binaries, the records, the pin). -Merge, -Build and -Promote hold both alone. ue_tests.ps1 -Full holds its own checkout
# alone and the engine with others like it (Shared): the engine must stay as it is, and other checkouts may test on it. A step
# that does not get them stops at once. A lock is an open file and goes with the process that holds it, however that ends; the
# files stay. It does not hold what that process started: after a step that was killed, let its UnrealBuildTool or editor end
# before the next one. Returns what to Dispose.
function Enter-EngineLocks([string]$Root, [string]$Engine, [switch]$Shared) {
    $ErrorActionPreference = 'Continue'
    $files = @()
    if (Test-Path -LiteralPath (Join-Path $Engine '.git')) {
        Reset-ExitCode
        $git = [string](& git -C $Engine rev-parse --path-format=absolute --git-common-dir)
        if ($LASTEXITCODE -ne 0 -or -not $git) { throw "the engine checkout's git directory cannot be found: $Engine" }
        $files += , @((Join-Path $git 'engine_sync.lock'), [bool]$Shared)
    }
    $files += , @((Join-Path $Root 'out\engine-sync\step.lock'), $false)
    $held = @()
    foreach ($f in $files) {
        try {
            $null = New-Item -ItemType Directory -Force -Path (Split-Path -Parent $f[0]) -ErrorAction Stop
            $held += [IO.File]::Open($f[0], 'OpenOrCreate', $(if ($f[1]) { 'Read' } else { 'ReadWrite' }), $(if ($f[1]) { 'Read' } else { 'None' }))
        }
        catch {
            foreach ($h in $held) { $h.Dispose() }
            throw "another engine_sync.ps1 step or ue_tests.ps1 -Full is at work ($($f[0])): $($_.Exception.Message)"
        }
    }
    return $held
}

# A step begins, under the locks: what it and the steps after it recorded no longer holds.
function Clear-EngineEvidence([string]$Root, [string]$Step) {
    foreach ($s in $(if ($Step -eq 'build') { 'build', 'tests' } else { $Step })) {
        $path = Get-EngineEvidencePath $Root $s
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force -ErrorAction Stop }
    }
}

# Records that Step passed. Before: Get-EngineState's result from before anything was built or started; the record is written
# only when the engine was a commit's own tree then and is the same now. Project, for the tests: Get-ProjectState's from then,
# which has to be the same now. (A build's record is the engine's alone: the tests build this repository's part again.) These are
# two moments: what somebody changes and puts back while the step runs is not seen. Returns why nothing was written, or ''.
function Write-EngineEvidence([string]$Root, [string]$Engine, [string]$Step, $Before, [string]$Log, $Project = $null) {
    $now = Get-EngineState $Engine
    if (-not $Before -or -not $now) { return "the state of the engine checkout could not be read (is $Engine a git checkout?)" }
    foreach ($state in $Before, $now) { if ($state.Differs) { return "$($state.Differs): what was checked is no commit" } }
    if ($Before.Commit -ne $now.Commit) { return "the engine checkout moved from $($Before.Commit) to $($now.Commit) meanwhile" }
    if ($Step -eq 'tests') {
        $projectNow = Get-ProjectState $Root
        foreach ($state in $Project, $projectNow) { if (-not $state) { return 'the state of this repository before the run is not known' } elseif ($state.Problem) { return $state.Problem } }
        if ($Project.Content -ne $projectNow.Content) { return 'files of this repository changed meanwhile' }
    }
    $null = New-Item -ItemType Directory -Force -Path (Join-Path $Root 'out\engine-sync') -ErrorAction Stop
    $path = Get-EngineEvidencePath $Root $Step
    $record = [ordered]@{ step = $Step; commit = $now.Commit; project = $(if ($Project) { $Project.Content }); at = [DateTime]::UtcNow.ToString('o'); log = $Log }
    try {
        Set-FileText $path ($record | ConvertTo-Json)
    }
    catch { return $_.Exception.Message }
    return ''
}

# Why Commit may not be promoted, or '': exactly this commit was built and passed the tests, those after the build, which
# withdraws their record, and with this repository's files as they are now: the pin says that these work on that engine.
function Get-EngineEvidenceProblem([string]$Root, [string]$Commit) {
    foreach ($step in 'build', 'tests') {
        $how = if ($step -eq 'build') { 'scripts/engine_sync.ps1 -Build' } else { 'scripts/ue_tests.ps1 -Full' }
        $path = Get-EngineEvidencePath $Root $step
        if (-not (Test-Path -LiteralPath $path)) { return "no record in this checkout that $how passed on its last run" }
        try { $record = [IO.File]::ReadAllText($path) | ConvertFrom-Json -ErrorAction Stop }
        catch { return "the record that $how passed cannot be read ($path): $($_.Exception.Message)" }
        if ($record.commit -ne $Commit) { return "$how last passed for engine commit $($record.commit), not for $Commit" }
        if ($step -eq 'tests') {
            $project = Get-ProjectState $Root
            if ($project.Problem) { return $project.Problem }
            if ($record.project -ne $project.Content) { return "$how last passed with other files of this repository than are here now (documents and the pin aside): run it again" }
        }
    }
    return ''
}
