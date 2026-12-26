# Launching UnrealEditor-Cmd from a script and reading its log (dot-sourced by scripts/ue_tests.ps1,
# game/scripts/sim-tests.ps1, game/scripts/package_showcase.ps1).
#
#   . "$PSScriptRoot\lib\editor.ps1"                      # (game/scripts: "$PSScriptRoot\..\..\scripts\lib\editor.ps1")
#   $r = Invoke-Editor -Editor $exe -Arguments $argv -Log $log -TimeoutMin 60
#   $r.ExitCode  $r.TimedOut  $r.Seconds  $r.Log  $r.Text
#
# Two rules every launch follows:
#   - Wait for the editor alone. `Start-Process -Wait` also waits for the editor's descendants, and the editor leaves
#     zenserver.exe (the shared derived-data server) running after it exits: on a machine where this editor started
#     zenserver, -Wait never returns.
#   - A time limit. An editor still running after -TimeoutMin is killed (the editor only: zenserver is shared) and the
#     launch reports TimedOut with exit code -1; nothing waits for ever on a stuck test or a modal dialog.
#     $env:UE_EDITOR_TIMEOUT_MIN overrides every script's limit (a cold derived-data cache, a debugger attached).

# One editor argument per element: Start-Process joins its argument list with spaces and quotes nothing.
function Format-EditorArg([string]$Arg) {
    if ($Arg -match '"') { throw "an editor argument with a double quote cannot be passed whole: $($Arg -replace '=.*', '=...')" }
    if ($Arg -notmatch '\s') { return $Arg }
    if ($Arg -match '^(-[^=\s]+=)(.*)$') { return "$($Matches[1])`"$($Matches[2])`"" }
    return "`"$Arg`""
}

# -Arguments: the argument list as Start-Process takes it (elements already quoted where they hold spaces, or one
# command-line string). The working directory is the caller's location.
function Invoke-Editor {
    param(
        [Parameter(Mandatory)][string]$Editor,
        [Parameter(Mandatory)]$Arguments,
        [string]$Log = '',
        [double]$TimeoutMin = 60
    )
    if ($env:UE_EDITOR_TIMEOUT_MIN) { $TimeoutMin = [double]$env:UE_EDITOR_TIMEOUT_MIN }
    if (-not ($TimeoutMin -gt 0)) { throw "the editor's time limit must be positive (-TimeoutMin / UE_EDITOR_TIMEOUT_MIN: $TimeoutMin)" }
    if (-not (Test-Path -LiteralPath $Editor -PathType Leaf)) { throw "no editor at $Editor (build the engine, or give -Engine / UE_ENGINE_ROOT)" }
    # The log is this launch's or nothing: an earlier run's file at the same path would be read as this run's result
    # if the editor wrote none.
    if ($Log -and (Test-Path -LiteralPath $Log)) { Remove-Item -LiteralPath $Log -Force }
    $start = Get-Date
    $p = Start-Process -FilePath $Editor -PassThru -NoNewWindow -ArgumentList $Arguments
    $null = $p.Handle   # keeps the exit code readable after the process is gone
    $timedOut = -not $p.WaitForExit([int]([Math]::Min($TimeoutMin * 60000, [int]::MaxValue)))
    if ($timedOut) {
        try { $p.Kill() } catch {}
        $null = $p.WaitForExit(30000)
        Write-Host "EDITOR_TIMEOUT after $TimeoutMin min (killed): $Editor $(if ($Log) { "log=$Log" })"
        Write-Host "EDITOR_TIMEOUT: if UnrealCitizen.Prepare.DeepRefusals or LevelManifest was running, it may have left a prepared pack, map, asset or audio.json, or a game/Config scenario or route file, changed: read git diff -- game/Config and revert only that change, then prepare the scenario again with -Force (AGENTS.md, Testing)."
    }
    $text = ''
    if ($Log -and (Test-Path -LiteralPath $Log)) { $text = Get-Content -LiteralPath $Log -Raw; if ($null -eq $text) { $text = '' } }
    [pscustomobject]@{
        ExitCode = if ($timedOut) { -1 } else { $p.ExitCode }
        TimedOut = $timedOut
        Seconds  = [int]((Get-Date) - $start).TotalSeconds
        Log      = $Log
        Text     = $text
    }
}

# The automation results an editor log holds: one object per completed test (Result, Test = its full path).
function Get-AutomationResults([string]$Text) {
    @([regex]::Matches($Text, 'Test Completed\. Result=\{(\w+)\} Name=\{([^}]+)\} Path=\{([^}]+)\}') | ForEach-Object {
        [pscustomobject]@{ Result = $_.Groups[1].Value; Test = $_.Groups[3].Value } })
}

# The prerequisite exits an editor log holds, judged against the checked-in table (scripts/lib/prerequisite_exits.psd1).
# Returns Gates (entries of kind 'gate': Message, Test, Gate, Run) and Unknown (messages no entry matches).
# What is recognised as such a message, one entry per message (the log repeats each with " [log]" and a source path):
#   - a tag, then within the same clause "skipped" ("UCGRANT_GATE scenario skipped: ...", "UCDEEP the vehicle-change
#     input-identity case skipped: ..."; no '=' or ':' between, so importer lines like "nanite=skipped:translucent"
#     are not caught);
#   - "Supply -<switch>";
#   - the untagged lines listed in $untagged below, each added with the test that prints it.
# This is a convention, not a proof: a test that returns early with a message of another form is not seen. A new
# early exit says "<TAG> ... skipped" or is added to $untagged, and gets its entry in the table.
# -Engine: the engine fork's root, for the {editor} a gate command names ({project} is this repository's game project).
function Get-PrerequisiteExits([string]$Text,
        [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' })) {
    $table = (Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'prerequisite_exits.psd1')).Entries
    foreach ($e in $table) {
        if (-not $e.Match -or $e.Match -notmatch '^\^.*\$$' -or $e.Kind -notin 'gate', 'log' -or ($e.Kind -eq 'gate' -and -not ($e.Test -and $e.Gate -and $e.Run))) {
            throw "prerequisite_exits.psd1: a malformed entry (Match anchored with ^ and `$, Kind gate|log, a gate with Test, Gate and Run): $($e.Match)"
        }
    }
    # SCRpcServerTests.cpp (SCBridge.Rpc.Server): the bind restriction probed from no address.
    $untagged = 'no IPv4 adapter address besides loopback\b'
    $editorExe = Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
    $project = Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path 'game\UnrealCitizen.uproject'
    $messages = @([regex]::Matches($Text, "(\b[A-Z][A-Z0-9_]{3,}\b[^\r\n=:\[\]]{0,60}?\bskipped\b|\bSupply -[A-Za-z]|\b$untagged)[^\r\n]*") |
        ForEach-Object { ($_.Value -replace '\s*\[log\]\s*$', '') -replace '\s*\[[A-Z]:\\[^\]]*\]\s*$', '' } | Sort-Object -Unique)
    $gates = @(); $unknown = @()
    foreach ($m in $messages) {
        $entry = $table | Where-Object { $m -cmatch $_.Match } | Select-Object -First 1
        if (-not $entry) { $unknown += $m }
        elseif ($entry.Kind -eq 'gate') {
            $gates += [pscustomobject]@{ Message = $m; Test = $entry.Test; Gate = $entry.Gate
                                         Run = $entry.Run.Replace('{editor}', $editorExe).Replace('{project}', $project) }
        }
    }
    [pscustomobject]@{ Gates = $gates; Unknown = $unknown }
}

# Why the engine checkout is not the commit that scripts/engine_pin.json names, or ''. A changed tracked file counts, and a source file that git does not know:
# UnrealBuildTool compiles what lies in a module's folder. (Of other untracked files an engine checkout always has some: its downloads, what an editor writes.)
function Get-EngineProblem([string]$Engine, [string]$Pin) {
    $ErrorActionPreference = 'Continue' # (git says on stderr what a folder has not got)
    $global:LASTEXITCODE = 9009
    $head = [string](& git -C $Engine rev-parse HEAD 2>$null)
    if ($global:LASTEXITCODE -ne 0) { return "the engine $Engine is no git checkout that could be read" }
    if ($head -ne $Pin) { return "engine $head is not this checkout's pin $Pin" }
    $global:LASTEXITCODE = 9009
    $said = @(& git -C $Engine status --porcelain --untracked-files=all 2>$null)
    if ($global:LASTEXITCODE -ne 0) { return "git does not say whether files of the engine $Engine are changed" }
    $changed = @($said | Where-Object { $_ -notmatch '^\?\? ' -or $_ -match '\.(c|cc|cpp|h|hpp|inl|ispc|cs|usf|ush|uplugin)"?$' })
    if ($changed) { return "$($changed.Count) engine files are changed or not git's (first: $($changed[0].Trim()))" }
    return ''
}
