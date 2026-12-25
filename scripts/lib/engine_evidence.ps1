# What was checked with which engine commit, for scripts/engine_sync.ps1 -Promote: -Build and scripts/ue_tests.ps1 -Full
# each leave a record when they succeed, and a commit is promoted only on both. The records are this checkout's
# (out/engine-sync/<step>.json), like the binaries and the run they speak of, and speak of the last attempt: a step
# withdraws its record when it begins (a build the tests' too, which ran on what it replaces).
# Dot-source this file.

function Get-EngineEvidencePath([string]$Root, [string]$Step) { Join-Path $Root "out\engine-sync\$Step.json" }

# The files the engine is built from, by extension: what UnrealBuildTool compiles or hashes for a module (s_sourceHashExtensions
# and GetSourceHashFiles in Build/UEBuildModuleCPP.cs), rules and tools in C#, shaders, plugin descriptors, Verse.
$engineSourceTypes = 'h isph cpp cxx ixx c cc m mm swift rc ispc proto hpp hh hxx inl inc rc2 cs usf ush hlsl glsl uplugin verse vmodule' -split ' '

# The engine checkout's commit, and why its sources are not that commit's ('' when they are): a changed tracked file, or a
# source file git does not know, which the build compiles all the same. $null when it is not a git checkout.
function Get-EngineState([string]$Engine) {
    $ErrorActionPreference = 'Continue'
    if (-not (Test-Path -LiteralPath (Join-Path $Engine '.git'))) { return $null }
    $commit = [string](& git -C $Engine rev-parse --verify --quiet HEAD)
    if ($LASTEXITCODE -ne 0 -or -not $commit) { return $null }
    $changed = @(& git -C $Engine status --porcelain --untracked-files=no)
    if ($LASTEXITCODE -ne 0) { return $null }
    # Ignored files too: the engine's .gitignore ignores everything but a list of file types, and a build takes types that
    # list lacks (.cxx). Generated code lies in Intermediate, and for the C# programs in obj (uatobj when RunUAT builds them,
    # a plugin's automation scripts included). A directory that is a repository of its own is listed by its name alone:
    # that is what the last pattern of each folder is for.
    $specs = @(foreach ($d in 'Source', 'Plugins', 'Shaders', 'Platforms') { foreach ($e in $engineSourceTypes) { ":(glob,icase)Engine/$d/**/*.$e" }; ":(glob)Engine/$d/**/" })
    $listed = @(& git -C $Engine ls-files --others -- @specs)
    if ($LASTEXITCODE -ne 0) { return $null }
    $new = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($f in $listed) { if ($f -notmatch '/Intermediate/|/uatobj/|^Engine/Source/Programs/.*/obj/') { $null = $new.Add($f) } }
    # What Setup.bat and GitDependencies download is the commit's as well, as long as it is what they downloaded: a tracked
    # manifest has every file's name and SHA-1.
    $manifest = Join-Path $Engine 'Engine\Build\Commit.gitdeps.xml'
    if ($new.Count -and (Test-Path -LiteralPath $manifest)) {
        try {
            foreach ($m in [regex]::Matches([IO.File]::ReadAllText($manifest), '<File Name="([^"]*)" Hash="([^"]*)"')) {
                $f = [Net.WebUtility]::HtmlDecode($m.Groups[1].Value)
                if ($new.Contains($f) -and (Get-FileHash -Algorithm SHA1 -LiteralPath (Join-Path $Engine $f) -ErrorAction Stop).Hash -eq $m.Groups[2].Value) { $null = $new.Remove($f) }
            }
        }
        catch { return $null }
    }
    $differs = if ($changed.Count) { "$($changed.Count) tracked engine files are changed (first: $($changed[0].Trim()))" }
               elseif ($new.Count) { "$($new.Count) engine source files are not the commit's (first: $(@($new)[0]))" }
               else { '' }
    return [pscustomobject]@{ Commit = $commit; Differs = $differs }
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

# A step begins: what it and the steps after it recorded no longer holds. Returns the engine's state, for
# Write-EngineEvidence at the step's end.
function Start-EngineEvidence([string]$Root, [string]$Engine, [string]$Step) {
    foreach ($s in $(if ($Step -eq 'build') { 'build', 'tests' } else { $Step })) {
        $path = Get-EngineEvidencePath $Root $s
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force -ErrorAction Stop }
    }
    return Get-EngineState $Engine
}

# Records that Step passed. Before: Start-EngineEvidence's result; the record is written only when the engine was a
# commit's own, unchanged tree from beginning to end. Returns why nothing was written, or ''.
function Write-EngineEvidence([string]$Root, [string]$Engine, [string]$Step, $Before, [string]$Log) {
    $now = Get-EngineState $Engine
    if (-not $Before -or -not $now) { return "the state of the engine checkout could not be read (is $Engine a git checkout?)" }
    foreach ($state in $Before, $now) { if ($state.Differs) { return "$($state.Differs): what was checked is no commit" } }
    if ($Before.Commit -ne $now.Commit) { return "the engine checkout moved from $($Before.Commit) to $($now.Commit) meanwhile" }
    $path = Get-EngineEvidencePath $Root $Step
    $record = [ordered]@{ step = $Step; commit = $now.Commit; at = [DateTime]::UtcNow.ToString('o'); log = $Log }
    try {
        $null = New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) -ErrorAction Stop
        Set-FileText $path ($record | ConvertTo-Json)
    }
    catch { return $_.Exception.Message }
    return ''
}

# Why Commit may not be promoted, or '': exactly this commit was built, and passed the tests after that.
function Get-EngineEvidenceProblem([string]$Root, [string]$Commit) {
    foreach ($step in 'build', 'tests') {
        $how = if ($step -eq 'build') { 'scripts/engine_sync.ps1 -Build' } else { 'scripts/ue_tests.ps1 -Full' }
        $path = Get-EngineEvidencePath $Root $step
        if (-not (Test-Path -LiteralPath $path)) { return "no record in this checkout that $how passed on its last run" }
        try { $record = [IO.File]::ReadAllText($path) | ConvertFrom-Json -ErrorAction Stop }
        catch { return "the record that $how passed cannot be read ($path): $($_.Exception.Message)" }
        if ($record.commit -ne $Commit) { return "$how last passed for engine commit $($record.commit), not for $Commit" }
    }
    return ''
}
