# Launching UnrealEditor-Cmd from a script and reading its log (dot-sourced by scripts/ue_tests.ps1,
# game/scripts/sim-tests.ps1, f10_record_checks.ps1, f10_terrain_checks.ps1, package_showcase.ps1).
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
    if ($Arg -match '"') { throw "an editor argument with a double quote cannot be passed whole: $Arg" }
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
    if (-not (Test-Path -LiteralPath $Editor)) { throw "no editor at $Editor (build the engine, or give -Engine / UE_ENGINE_ROOT)" }
    $start = Get-Date
    $p = Start-Process -FilePath $Editor -PassThru -NoNewWindow -ArgumentList $Arguments
    $null = $p.Handle   # keeps the exit code readable after the process is gone
    $timedOut = -not $p.WaitForExit([int]([Math]::Min($TimeoutMin * 60000, [int]::MaxValue)))
    if ($timedOut) {
        try { $p.Kill() } catch {}
        $null = $p.WaitForExit(30000)
        Write-Host "EDITOR_TIMEOUT after $TimeoutMin min (killed): $Editor $(if ($Log) { "log=$Log" })"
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
# Returns Gates (entries of kind 'gate': Message, Test, Gate) and Unknown (messages no entry matches).
# A tag, then within the same clause "skipped" ("UCGRANT_GATE scenario skipped: ...", "UCDEEP the vehicle-change
# input-identity case skipped: ..."; no '=' or ':' between, so importer lines like "nanite=skipped:translucent" are not
# caught), or "Supply -<switch>"; one entry per message (the log repeats each with " [log]" and a source path).
# -Engine: the engine fork's root, for the {editor} a gate command names ({project} is this repository's game project).
function Get-PrerequisiteExits([string]$Text,
        [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-5.9-src' })) {
    $table = (Import-PowerShellDataFile -LiteralPath (Join-Path $PSScriptRoot 'prerequisite_exits.psd1')).Entries
    $editorExe = Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
    $project = Join-Path (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path 'game\UnrealCitizen.uproject'
    $messages = @([regex]::Matches($Text, '(\b[A-Z][A-Z0-9_]{3,}\b[^\r\n=:\[\]]{0,60}?\bskipped\b|\bSupply -[A-Za-z])[^\r\n]*') |
        ForEach-Object { ($_.Value -replace '\s*\[log\]\s*$', '') -replace '\s*\[[A-Z]:\\[^\]]*\]\s*$', '' } | Sort-Object -Unique)
    $gates = @(); $unknown = @()
    foreach ($m in $messages) {
        $entry = $table | Where-Object { $m -cmatch $_.Match } | Select-Object -First 1
        if (-not $entry) { $unknown += $m }
        elseif ($entry.Kind -eq 'gate') { $gates += [pscustomobject]@{ Message = $m; Test = $entry.Test; Gate = $entry.Gate.Replace('{editor}', $editorExe).Replace('{project}', $project) } }
    }
    [pscustomobject]@{ Gates = $gates; Unknown = $unknown }
}
