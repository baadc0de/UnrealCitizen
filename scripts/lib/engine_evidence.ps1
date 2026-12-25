# What was checked with which engine commit, for scripts/engine_sync.ps1 -Promote: -Build and scripts/ue_tests.ps1 -Full
# each leave a record when they succeed, and a commit is promoted only on both. The records are this checkout's
# (out/engine-sync/<step>.json), like the binaries and the run they speak of, and speak of the last attempt: a step
# withdraws its record when it begins (a build the tests' too, which ran on what it replaces).
# Dot-source this file.

function Get-EngineEvidencePath([string]$Root, [string]$Step) { Join-Path $Root "out\engine-sync\$Step.json" }

# The engine checkout's commit, and why its sources are not that commit's ('' when they are): a changed tracked file, or a
# source file git does not know, which the build compiles all the same. $null when it is not a git checkout.
function Get-EngineState([string]$Engine) {
    $ErrorActionPreference = 'Continue'
    if (-not (Test-Path -LiteralPath (Join-Path $Engine '.git'))) { return $null }
    $commit = [string](& git -C $Engine rev-parse --verify --quiet HEAD)
    if ($LASTEXITCODE -ne 0 -or -not $commit) { return $null }
    $changed = @(& git -C $Engine status --porcelain --untracked-files=no)
    if ($LASTEXITCODE -ne 0) { return $null }
    $new = @(& git -C $Engine ls-files --others --exclude-standard -- Engine/Source Engine/Plugins Engine/Shaders |
        Where-Object { $_ -match '\.(h|hpp|inl|c|cc|cpp|cs|usf|ush|ispc|uplugin)"?$' })
    if ($LASTEXITCODE -ne 0) { return $null }
    $differs = if ($changed.Count) { "$($changed.Count) tracked engine files are changed (first: $($changed[0].Trim()))" }
               elseif ($new.Count) { "$($new.Count) engine source files are not in git (first: $($new[0]))" }
               else { '' }
    return [pscustomobject]@{ Commit = $commit; Differs = $differs }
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
    if (-not $Before -or -not $now) { return 'the engine is not a git checkout' }
    foreach ($state in $Before, $now) { if ($state.Differs) { return "$($state.Differs): what was checked is no commit" } }
    if ($Before.Commit -ne $now.Commit) { return "the engine checkout moved from $($Before.Commit) to $($now.Commit) meanwhile" }
    $path = Get-EngineEvidencePath $Root $Step
    $record = [ordered]@{ step = $Step; commit = $now.Commit; at = [DateTime]::UtcNow.ToString('o'); log = $Log }
    try {
        $null = New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) -ErrorAction Stop
        [IO.File]::WriteAllText($path, ($record | ConvertTo-Json), (New-Object Text.UTF8Encoding $false))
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
