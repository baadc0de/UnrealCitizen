# Run under the editor session lock. For -Witness, first run UnrealCitizen.Prepare.ValleyLevel with
# scripts/ue_tests.ps1 -Project game -NoRebuild and -Extra '-UCValleyKeepFixture'.
param(
    [string]$Map,
    [string]$ValleyDir,
    [string]$OutDir,
    [int]$Plants = 300000,
    [ValidateSet('forest','edge','walk','flight','far')][string[]]$Leg = @('forest','edge','walk','flight','far'),
    [ValidateSet('base','plants-100k','plants-1m','sun-rest','foliage-off','plants-no-rt','masked','wpo-50','wpo-200','no-wind','rt-mode-2','rt-radius-600','pool-512','pool-2048','shadows-high','tsr')]
    [string]$Variant = 'base',
    [ValidateSet(1080,2160)][int[]]$Height = @(1080,2160),
    [int]$Port = 8770,
    [switch]$Witness
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force

if ($Witness) {
    $Map = '/Game/SC/Tests/W6Valley/Maps/W6ValleyFixture'
    $ValleyDir = "$root\crates\uc-valley\tests\fixtures\valley_min"
    $Plants = 3
    $Height = @(1080)
    $Leg = @('forest','edge','walk','flight','far')
    $variants = @('base','sun-rest','plants-no-rt','masked','wpo-50','wpo-200','no-wind','rt-mode-2','rt-radius-600','pool-512','pool-2048','shadows-high','tsr')
} else {
    $variants = @($Variant)
    if ($Variant -eq 'plants-100k') { $Plants = 100000 }
    if ($Variant -eq 'plants-1m') { $Plants = 1000000 }
}
if ($Map -notmatch '^/Game/[A-Za-z0-9_/]+$' -or -not $ValleyDir) { throw 'Supply -Map and -ValleyDir for the prepared valley.' }
$mapFile = "$root\game\Content\$($Map.Substring(6)).umap"
if (-not (Test-Path -LiteralPath $mapFile -PathType Leaf)) { throw "Prepared map missing at $mapFile" }
$ValleyDir = (Resolve-Path -LiteralPath $ValleyDir).Path
if (-not $OutDir) { $OutDir = "$root\out\valley-load\$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)

function Call([string]$Route, [hashtable]$Body = @{}) {
    $answer = Invoke-SC $Route $Body
    if (-not $answer.ok) { throw "$Route failed. $($answer.error)" }
    $answer
}

function Run-Leg([string]$Name, [string]$Setting, [string]$Folder, [double]$Seconds = 0, [bool]$Warmup = $false) {
    $body = @{ leg = $Name; variant = $Setting; out = $Folder }
    if ($Seconds -gt 0) { $body.seconds = $Seconds }
    if ($Warmup) { $body.warmup = $true }
    [void](Call /valley/run $body)
    $deadline = (Get-Date).AddSeconds(180)
    do {
        Start-Sleep -Milliseconds 250
        $status = Call /valley/status
    } while ($status.running -and (Get-Date) -lt $deadline)
    if ($status.running -or $status.end -ne 'done') { throw "$Name $Setting did not finish. $($status.end)" }
    if ($Warmup) { return }
    if ((-not (Test-Path -LiteralPath "$Folder\frames.csv")) -or (-not (Test-Path -LiteralPath "$Folder\result.json"))) {
        throw "$Name $Setting did not write both result files."
    }
    Get-Content -LiteralPath "$Folder\result.json" -Raw | ConvertFrom-Json
}

$enableFoliage = [int]($Witness -or $Variant -ne 'foliage-off')
foreach ($y in $Height) {
    $x = [int]($y * 16 / 9)
    # Foliage is read-only. The comparison map must have the corresponding prepared meshes.
    $p = Start-SCViewer -Game -Extra "$Map -ForceRes -ini:Engine:[SystemSettings]:r.Nanite.Foliage=$enableFoliage" `
        -Port $Port -Log "ValleyLoad-$y-$enableFoliage.log" -ResX $x -ResY $y
    try {
        $disabled = Invoke-SC /valley/status
        if ($disabled.ok -or $disabled.error -notmatch 'uc\.Valley\.Enable') { throw 'The valley gate did not refuse the request.' }
        [void](Call /console @{ cmd = 'uc.Valley.Enable 1' })
        $loaded = Call /valley/load @{ plants = $Plants; dir = $ValleyDir }
        if ($loaded.blocking -lt $Plants) { throw "Only $($loaded.blocking) blocking plants were placed." }
        foreach ($setting in $variants) {
            $legs = if ($Witness -and $setting -ne 'base') { @('forest') } else { $Leg }
            foreach ($name in $legs) {
                $folder = Join-Path $OutDir "${x}x$y\$setting\$name"
                $seconds = if ($Witness) { if ($name -eq 'flight') { 2 } else { 0.5 } } else { 0 }
                if (-not $Witness) { Run-Leg $name $setting $folder 0 $true }
                $result = Run-Leg $name $setting $folder $seconds
                if ($result.frames -lt 2 -or $result.resolution.x -ne $x -or $result.resolution.y -ne $y) {
                    throw "$name $setting has incomplete frame capture or the wrong resolution."
                }
                if ($Witness) {
                    $frames = @(Import-Csv -LiteralPath "$folder\frames.csv")
                    if ($frames.Count -lt 2 -or $result.blocking -ne 4 -or $result.cover -ne 6 -or
                        $result.rocks -ne 4 -or $result.other_plants -ne 0 -or $result.area -ne 32768 -or
                        $result.primitives -lt 22 -or $result.variant -ne $setting) {
                        throw "$name $setting has incorrect frame or scene records."
                    }
                    if ($name -eq 'flight' -and (@($result.tiles).Count -lt 5 -or
                        $result.tiles[0].build_ms -le 0 -or -not ($result.tiles | Where-Object { $null -ne $_.draw_ms }))) {
                        throw 'Flight did not record both terrain builds and renderer visibility.'
                    }
                    if (($setting -eq 'sun-rest') -ne ($result.settings.sun_degrees -eq 0) -or
                        $result.settings.'r.Lumen.WorldCache.Allowed' -ne 1) {
                        throw "$name $setting has incorrect sun or World Cache settings."
                    }
                }
                "$x x $y $setting $name blocking=$($result.blocking) p95=$($result.p95) late=$($result.late_tiles) $folder"
            }
        }
        [void](Call /valley/stop)
    } finally {
        "viewer $(Stop-SCViewer $p)"
    }
}
