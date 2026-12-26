# SCRpc: PowerShell client of the viewer's RPC harness (WP-H1; docs/work-packages/WP-H1-rpc-harness.md).
#   Import-Module ./viewer/scripts/rpc/SCRpc.psm1
#   $p = Start-SCViewer -Game -Extra '-SCCargoScenario=c2_hangar'  # UnrealCitizen (cargo is the game's) with -SCRpc, waits for /health
#   Invoke-SC /wait @{ until = 'settled'; timeout_s = 600 }
#   Invoke-SC /cargo/transfer @{ from = 'elevator'; to = 'ship'; commodity = 'organic'; scu = 32 }
#   Stop-SCViewer $p
# Every call returns the parsed JSON answer; an HTTP error answer (ok=false) is returned too, not thrown.
# Invoke-SC calls the viewer that Start-SCViewer started. For one that runs already: Set-SCRpcPort 8770 (its port).

$script:Base = $null # nobody, until one of the two: whoever has the default port may be somebody else's
$script:Viewer = $null # the process that had the port then, or when a call first found one there: nobody else who gets the port later is called
$script:Denied = 0     # the id of one that had it and could not be held: nobody is called then, until a port is chosen again

function Set-SCRpcPort([int]$Port) {
    $script:Base = "http://127.0.0.1:$Port"
    Select-SCPortOwner
}

function Select-SCPortOwner {
    $owner = [int](Get-SCPortOwner ([uri]$script:Base).Port | Select-Object -First 1)
    $script:Viewer = Get-SCHeldProcess $owner
    $script:Denied = if ($script:Viewer) { 0 } else { $owner }
}

# The process, its handle held: its id is nobody else's until that is let go. Nothing when there is none, or Windows does not let us (the handle
# is empty then; PowerShell throws nothing).
function Get-SCHeldProcess([int]$Id) {
    if ($Id) { try { $process = Get-Process -Id $Id -ErrorAction Stop; if ($process.Handle) { $process } } catch { } }
}

function Invoke-SC {
    param([Parameter(Mandatory)][string]$Path, [hashtable]$Body = @{}, [int]$TimeoutSec = 900)
    if ($script:Base -and -not $script:Viewer -and -not $script:Denied) { Select-SCPortOwner }
    $nobody = if (-not $script:Base) { 'no viewer is chosen: Start-SCViewer starts one, Set-SCRpcPort <port> takes one that runs' }
              elseif ($script:Denied) { "process $script:Denied had port $(([uri]$script:Base).Port), but Windows did not let this session hold it (another user's, or one with more rights, or it has just ended), so it could not be told from a later one: nothing was sent. Choose the port again, from a session like its own" }
              elseif (-not $script:Viewer) { "nobody listens on port $(([uri]$script:Base).Port) yet: nothing was sent" }
              elseif ($script:Viewer.HasExited) { "the viewer called until now (process $($script:Viewer.Id)) has ended: nothing was sent, another one can have its port" }
              elseif ($script:Viewer.Id -notin @(Get-SCPortOwner ([uri]$script:Base).Port)) { "the viewer called until now (process $($script:Viewer.Id)) has not got port $(([uri]$script:Base).Port) any more: nothing was sent" }
    if ($nobody) { return [pscustomobject]@{ ok = $false; error = $nobody } }
    $json = $Body | ConvertTo-Json -Depth 8 -Compress
    # The harness does nothing for a request that names another process: the port can change hands between the look and the request.
    try {
        Invoke-RestMethod -Method Post -Uri "$script:Base$Path" -Headers @{ 'X-SC-Process' = [string]$script:Viewer.Id } -Body $json -ContentType 'application/json' -TimeoutSec $TimeoutSec
    } catch {
        $r = $_.Exception.Response
        if ($r -and $_.ErrorDetails.Message) { return $_.ErrorDetails.Message | ConvertFrom-Json }
        [pscustomobject]@{ ok = $false; error = "transport: $($_.Exception.Message)" }
    }
}

function Find-SCFfmpeg {
    # ffmpeg for /record: on PATH, else a winget install (its PATH change does not reach shells started before it).
    $c = Get-Command ffmpeg -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    $w = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\*FFmpeg*\*\bin\ffmpeg.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($w) { return $w.FullName }
    $null
}

# The process that listens on the port at 127.0.0.1. (Asked of Windows, not of /health: a viewer that is loading answers late.) The harness
# listens there and nowhere else, so who listens on every address, which Windows allows beside it, is no viewer.
function Get-SCPortOwner([int]$Port, [string[]]$At = '127.0.0.1') {
    Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue | Where-Object { $_.LocalAddress -in $At } |
        ForEach-Object { [int]$_.OwningProcess } | Select-Object -Unique
}

# A process started here, and the game that it started when it is a package's bootstrap executable (of the same name). Not what else it
# started: an editor may have brought up the zenserver that others use.
function Get-SCOwnProcess([System.Diagnostics.Process]$Process) {
    $Process.Id
    try { $name = $Process.ProcessName; $since = $Process.StartTime.AddSeconds(-1) } catch { return } # it has exited
    Get-CimInstance Win32_Process -Filter "ParentProcessId=$($Process.Id)" |
        Where-Object { $_.Name -like "$name*" -and $_.CreationDate -ge $since } | ForEach-Object { [int]$_.ProcessId }
}

function Stop-SCProcess([System.Diagnostics.Process]$Process) {
    $own = @(Get-SCOwnProcess $Process)
    [array]::Reverse($own)
    Stop-Process -Id $own -Force -Confirm:$false -ErrorAction SilentlyContinue
}

function Start-SCProcess {
    # Starts a program that has the RPC (its arguments hold -SCRpc=<Port>) and returns the process once it answers /health on that port, or
    # throws. The port must be free, and must become this process's: otherwise the calls that follow, /quit among them, would go to somebody
    # else's viewer. One that does not get it, or does not come up, is ended, and Invoke-SC calls whom it called before.
    param([Parameter(Mandatory)][string]$FilePath, [Parameter(Mandatory)][string[]]$ArgumentList, [Parameter(Mandatory)][int]$Port,
          [string]$WindowStyle = 'Minimized', [string]$WorkingDirectory = (Get-Location -PSProvider FileSystem).ProviderPath, [int]$StartTimeoutSec = 300)
    $taken = @(Get-SCPortOwner $Port '127.0.0.1', '0.0.0.0') # (the second can keep the harness from listening)
    if ($taken) { throw "port $Port is taken by process $($taken -join ', '): nothing was started. Stop that one, or pass another -Port" }
    # (A caller's $ErrorActionPreference does not reach into a module: without the catch this would go on after an error.)
    try { $p = Start-Process -FilePath $FilePath -ArgumentList $ArgumentList -PassThru -WindowStyle $WindowStyle -WorkingDirectory $WorkingDirectory -ErrorAction Stop } catch { throw }
    $null = $p.Handle # held: its exit code can be read later, and its id is nobody else's until then
    Add-Member -InputObject $p -NotePropertyName SCRpcPort -NotePropertyValue $Port # for Stop-SCViewer, whatever port this module calls by then
    $deadline = (Get-Date).AddSeconds($StartTimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ($p.HasExited) { throw "viewer exited during start (code $($p.ExitCode))" }
        $owners = @(Get-SCPortOwner $Port)
        $own = @(if ($owners) { Get-SCOwnProcess $p })
        if ($owners | Where-Object { $_ -notin $own }) {
            Stop-SCProcess $p
            throw "port $Port went to process $($owners -join ', ') while the viewer started here ($($p.Id)) came up: that one is left alone, this one is ended. Pass another -Port"
        }
        $viewer = $null
        if ($owners) { try { $h = Invoke-RestMethod -Uri "http://127.0.0.1:$Port/health" -TimeoutSec 15; if ($h.ok -and $h.pid -in $own) { $viewer = Get-SCHeldProcess $h.pid } } catch { } }
        if ($viewer) {
            Add-Member -InputObject $p -NotePropertyName SCRpcViewer -NotePropertyValue $viewer # a package's game, $p its bootstrap executable
            $script:Base = "http://127.0.0.1:$Port"; $script:Viewer = $viewer; $script:Denied = 0
            return $p
        }
        Start-Sleep -Milliseconds 500
    }
    $has = @(Get-SCPortOwner $Port) # (nobody but the viewer: that was looked at above)
    Stop-SCProcess $p
    throw "viewer did not answer /health within $StartTimeoutSec s, and is ended$(if ($has) { ". It had opened port ${Port}: when [HTTPServer.Listeners] of the engine ini names TLS files for that port, pass another -Port, because these scripts speak plain HTTP" })"
}

function Start-SCViewer {
    # Launches the viewer (or with -Game the UnrealCitizen project, WP-O1) as a game with the RPC on; returns the process
    # once /health answers, or throws (also when another process has the port: Start-SCProcess).
    # Without -Visible the viewer is rendered off screen (no window to take focus), unattended, no pause on exit;
    # screenshots and /record still capture the viewport. These are the switches UE 5.9's -AgentMode implied: that
    # switch is 5.9-only (Misc/AgentMode.h is not on ue6-main), so they are passed one by one.
    # -Engine: the SCViewer fork of UE 6 (ue6-main) built from source (plan D24); default $env:UE_ENGINE_ROOT, else
    # %USERPROFILE%\UnrealEngine-6-src.
    param([string]$Extra = '', [int]$Port = 8770, [switch]$Game, [string]$Log = 'SCRpc.log', [string]$ShotDir = '', [switch]$Visible,
          [int]$ResX = 1920, [int]$ResY = 1080,
          [string]$Engine = $(if ($env:UE_ENGINE_ROOT) { $env:UE_ENGINE_ROOT } else { Join-Path $env:USERPROFILE 'UnrealEngine-6-src' }),
          [int]$StartTimeoutSec = 300)
    $editor = "$Engine\Engine\Binaries\Win64\UnrealEditor.exe"
    if (-not (Test-Path $editor)) { throw "no UnrealEditor.exe under $Engine (pass -Engine or set UE_ENGINE_ROOT)" }
    $root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
    $proj = if ($Game) { "$root\game\UnrealCitizen.uproject" } else { "$root\viewer\SCViewer.uproject" }
    $argv = @("`"$proj`"", '-game', '-windowed', "-resx=$ResX", "-resy=$ResY", '-nosplash', "-SCRpc=$Port", "-log=$Log")
    if (-not $Visible) { $argv += '-RenderOffScreen', '-unattended', '-nopause' }
    $ffmpeg = Find-SCFfmpeg
    if ($ffmpeg) { $argv += "-SCFfmpeg=`"$ffmpeg`"" }
    if ($ShotDir) { $argv += "-SCShotDir=$ShotDir" }
    if ($Extra) { $argv += ($Extra -split ' ' | Where-Object { $_ }) }
    $style = if ($Visible) { 'Normal' } else { 'Minimized' }
    # From the repository root: the archive's processed cache goes to ./cache of the working directory (gitignored there).
    Start-SCProcess -FilePath $editor -ArgumentList $argv -Port $Port -WindowStyle $style -WorkingDirectory $root -StartTimeoutSec $StartTimeoutSec
}

function Stop-SCViewer {
    # Asks the viewer to quit; ends that process (and the game a package's bootstrap executable started) if it has not answered within the
    # grace period, or not exited within another one. It is asked only when Windows says that the port is its own: another viewer that has got
    # the port meanwhile goes on.
    param([Parameter(Mandatory)][System.Diagnostics.Process]$Process, [int]$GraceSec = 60)
    $selected = $script:Base, $script:Viewer, $script:Denied
    $viewer = if ($Process.PSObject.Properties['SCRpcViewer']) { $Process.SCRpcViewer } else { $Process } # it can outlive its bootstrap
    try {
        if ($Process.PSObject.Properties['SCRpcPort']) { $script:Base = "http://127.0.0.1:$($Process.SCRpcPort)" }
        if ($script:Base -and -not $viewer.HasExited) {
            $own = @($viewer.Id) + @(Get-SCOwnProcess $Process)
            $owners = @(Get-SCPortOwner ([uri]$script:Base).Port)
            $script:Denied = 0
            $script:Viewer = if ($owners -and -not ($owners | Where-Object { $_ -notin $own })) { Get-SCHeldProcess $owners[0] }
            if ($script:Viewer) { $null = Invoke-SC /quit -TimeoutSec ([math]::Max(1, $GraceSec)) }
        }
    } finally { $script:Base, $script:Viewer, $script:Denied = $selected } # another viewer's, when its caller has chosen that one since
    if (-not $viewer.WaitForExit($GraceSec * 1000) -or -not $Process.WaitForExit($GraceSec * 1000)) {
        Stop-SCProcess $Process
        if (-not $viewer.HasExited) { Stop-Process -Id $viewer.Id -Force -Confirm:$false -ErrorAction SilentlyContinue }
        return 'killed'
    }
    "exit=$($Process.ExitCode)"
}

function Invoke-SCRender {
    param([Parameter(Mandatory)][hashtable]$Request)
    $deadline = if ($Request.ContainsKey('timeout_s')) { [int][math]::Ceiling($Request.timeout_s) } else { 3600 }
    Invoke-SC /render $Request -TimeoutSec ($deadline + 30)
}

Export-ModuleMember -Function Invoke-SCRender, Invoke-SC, Set-SCRpcPort, Start-SCProcess, Start-SCViewer, Stop-SCViewer, Find-SCFfmpeg
