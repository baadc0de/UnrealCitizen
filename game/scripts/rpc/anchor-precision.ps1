# Run under the reserved GPU window. The interior camera is in ship-local metres and pitch/yaw/roll degrees.
param(
    [Parameter(Mandatory)][string]$Ship,
    [Parameter(Mandatory)][double[]]$InteriorAt,
    [Parameter(Mandatory)][double[]]$InteriorRot,
    [string]$OutDir,
    [int]$Port = 9140,
    [switch]$Control
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
$ffmpeg = Find-SCFfmpeg
if (-not $ffmpeg) { throw 'The still comparison needs ffmpeg.' }
if ($InteriorAt.Count -ne 3 -or $InteriorRot.Count -ne 3) { throw 'Supply three position and three rotation values.' }
if (-not $OutDir) { $OutDir = "$root\out\planet\anchor\$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
if (Test-Path -LiteralPath $OutDir) { throw "Use a fresh output directory for this measurement: $OutDir" }
[void](New-Item -ItemType Directory -Path $OutDir)

$diagonal = 1000000 / [math]::Sqrt(2)
$sites = [ordered]@{
    origin = @{ at = @(0, 0, 0); rot = @(0, 0, 0) }
    pole = @{ at = @(0, 0, 1000000); rot = @(0, 0, 0) }
    equator = @{ at = @(0, 1000000, 0); rot = @(0, 0, 90) }
    south45 = @{ at = @(0, $diagonal, -$diagonal); rot = @(0, 0, 135) }
}
$flags = '-ForceRes -SCShowcase -SCEnvironment=none -SCAnchorMeasure'

function Call([string]$Route, [hashtable]$Body, [int]$Timeout = 30) {
    $result = Invoke-SC $Route $Body -TimeoutSec $Timeout
    if (-not $result.ok) { throw "$Route failed. $($result.error)" }
    $result
}

function Console([string[]]$Commands) {
    foreach ($cmd in $Commands) { [void](Call /console @{ cmd = $cmd }) }
}

function Assert-Pose($Actual, [hashtable]$Expected, [string]$Label) {
    if ($Actual.at.Count -ne 3 -or $Actual.rot.Count -ne 3) { throw "$Label did not return a pose." }
    foreach ($axis in 0..2) {
        if ([math]::Abs($Actual.at[$axis] - $Expected.at[$axis]) -gt 1e-5 -or
            [math]::Abs($Actual.rot[$axis] - $Expected.rot[$axis]) -gt 1e-5) {
            throw "$Label did not reach the requested pose."
        }
    }
}

function Render([hashtable]$Request, [string]$Kind) {
    $result = Invoke-SCRender $Request
    if (-not $result.ok -or $result.frames -ne $Request.frames) { throw "Render failed in $($Request.path). $($result.error)" }
    $record = Get-Content -LiteralPath $result.sidecar -Raw | ConvertFrom-Json
    if ($record.cvars.'r.HDR.EnableHDROutput' -ne '0' -or
        ($Kind -eq 'interior' -and ($record.cvars.'r.Lumen.DiffuseIndirect.Allow' -ne '1' -or
            $record.cvars.'r.DynamicGlobalIlluminationMethod' -ne '1'))) {
        throw "Unexpected HDR or Lumen settings in $($Request.path)."
    }
}

function Render-Interior([hashtable]$Pose, [string]$Path, [int]$Warmup = 256) {
    $camera = @{ at = $InteriorAt; rot = $InteriorRot; fov = 60; relative_to_ship = $true }
    $placed = Call /pose @{ ship = $Pose; camera = $camera }
    Assert-Pose $placed.ship $Pose $Path
    Render @{ path = Join-Path $OutDir $Path; frames = 1; fps = 30; width = 1920; height = 1080
        warmup_frames = $Warmup; outputs = @('png16') } 'interior'
}

function Capture-Control([string[]]$Names, [int]$Warmup, [string]$Folder) {
    $near = [ordered]@{
        'near-1' = @(19.37, -31.91, 13.43)
        'near-2' = @(-113.27, 149.83, -96.61)
        'near-3' = @(613.71, -743.29, -279.37)
    }
    foreach ($name in $Names) {
        $far = $sites[$name]
        foreach ($label in $near.Keys) {
            Render-Interior @{ at = $near[$label]; rot = $far.rot } "$Folder/$name/$label" $Warmup
        }
        Render-Interior $far "$Folder/$name/far" $Warmup
    }
}

function Read-Control {
    & uv run python "$PSScriptRoot\anchor-stills.py" --ffmpeg $ffmpeg control $OutDir | Write-Host
    if ($LASTEXITCODE -ne 0) { throw "Cannot compare the M1 control captures in $OutDir." }
    Get-Content -LiteralPath (Join-Path $OutDir 'control-summary.json') -Raw | ConvertFrom-Json
}

function Capture-Checker {
    $p = Start-SCViewer -Extra "$flags -SCNoArchive" -Port $Port -Log 'AnchorCard.log'
    try {
        Console @('r.HDR.EnableHDROutput 0', 'r.EyeAdaptationQuality 0', 'r.AntiAliasingMethod 0',
            'r.MotionBlurQuality 0', 'r.DynamicRes.OperationMode 0', 'r.ScreenPercentage 100')
        foreach ($name in $sites.Keys) {
            $pose = $sites[$name]
            [void](Call /measure/card @{ at = @(2, $pose.at[1], $pose.at[2]); rot = $pose.rot })
            $camera = Call /pose @{ camera = $pose + @{ fov = 20 } }
            Assert-Pose $camera.camera $pose "$name camera"
            $request = @{
                path = Join-Path $OutDir "card/$name/still"; frames = 100; fps = 30
                width = 1920; height = 1080; warmup_frames = 16; outputs = @('png8')
            }
            Render $request 'card'
            [void](Call /pose @{ camera = $pose + @{ fov = 20 } })
            $request.path = Join-Path $OutDir "card/$name/creep"
            $seconds = $request.frames / $request.fps
            $end = @{ at = @((0.01 * $seconds), $pose.at[1], $pose.at[2]); rot = $pose.rot }
            $request.steps = @(@{ at = 0; move = @{ from = $pose; to = $end; seconds = $seconds; ease = 'linear' } })
            Render $request 'card'
        }
    } finally {
        "card viewer $(Stop-SCViewer $p)"
    }
}

if (-not $Control) { Capture-Checker }
$p = Start-SCViewer -Extra $flags -Port $Port -Log 'AnchorInterior.log'
try {
    Console @('r.HDR.EnableHDROutput 0', 'r.EyeAdaptationQuality 0', 'r.MotionBlurQuality 0',
        'r.DynamicRes.OperationMode 0', 'r.ScreenPercentage 100')
    [void](Call /wait @{ until = 'settled'; timeout_s = 600 } 630)
    [void](Call /load @{ entity = $Ship })
    [void](Call /wait @{ until = 'settled'; timeout_s = 1800 } 1830)
    Console @('sc.Lights.StyleProbe Default')
    if ($Control) {
        Capture-Control @('pole', 'equator', 'south45') 256 'control'
        $summary = Read-Control
        $failed = @($summary.sites.PSObject.Properties | Where-Object { -not $_.Value.pass } | ForEach-Object Name)
        if ($failed) {
            Capture-Control $failed 512 'control-512'
            [void](Read-Control)
        }
        return
    }
    foreach ($name in $sites.Keys) {
        $labels = if ($name -eq 'origin') { @('origin-0', 'origin-1', 'origin-2', 'origin-3') } else { @($name) }
        foreach ($label in $labels) {
            Render-Interior $sites[$name] "interior/$label"
        }
    }
} finally {
    "interior viewer $(Stop-SCViewer $p)"
}

& uv run python "$PSScriptRoot\anchor-stills.py" --ffmpeg $ffmpeg m1 $OutDir
if ($LASTEXITCODE -ne 0) { throw "M1 did not pass. Captures are in $OutDir." }
