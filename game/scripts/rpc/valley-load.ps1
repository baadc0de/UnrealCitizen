# Run under the editor session lock. For -Witness, first run UnrealCitizen.Prepare.ValleyLevel with
# scripts/ue_tests.ps1 -Project game -NoRebuild and -Extra '-UCValleyKeepFixture'.
param(
    [string]$Map,
    [string]$ValleyDir,
    [string]$OutDir,
    [int]$Plants = 300000,
    [ValidateSet('forest','edge','walk','flight','far')][string[]]$Leg = @('forest','edge','walk','flight','far'),
    [ValidateSet('base','plants-100k','plants-1m','sun-rest','foliage-off','plants-no-rt','masked','wpo-50','wpo-200','no-wind','rt-mode-2','rt-radius-600','pool-512','pool-2048','shadows-high','tsr','plants-2km','plants-1km','plants-500m','sun-steps')]
    [string]$Variant = 'base',
    [ValidateSet(1080,2160)][int[]]$Height = @(1080,2160),
    [int]$Port = 8770,
    # The engine's defaults, 2097152 and 2048, overflow in this forest: missing geometry on the edge leg, missing shadows at 2160p
    # (there 4096 pages are too few as well, when the sun turns in steps).
    [int]$MaxNodes = 4194304,
    [int]$ShadowPages = 8192,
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
    $variants = @('base','sun-rest','plants-no-rt','masked','wpo-50','wpo-200','no-wind','rt-mode-2','rt-radius-600','pool-512','pool-2048','shadows-high','tsr','plants-2km','plants-1km','plants-500m','sun-steps')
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

function Assert-ValleyResult($Result, [int]$Width, [int]$Height, [string]$Setting = '') {
    foreach ($warning in $Result.warnings) { Write-Warning $warning }
    if ($Result.warnings -match '\boverflow(?:ed|s)?\b') { throw 'Renderer overflow in the valley load test.' }
    if ($Result.frames -lt 2 -or $Result.resolution.x -ne $Width -or $Result.resolution.y -ne $Height) {
        throw "Expected $Width x $Height and at least two frames. Drew $($Result.resolution.x) x $($Result.resolution.y) with $($Result.frames) frames."
    }
    if (-not $Setting) { return }
    # What the setting is about has to be in the scene, not only in the request.
    $have = $Result.settings
    $tenths = 10 * [math]::Abs($have.sun_degrees)
    if (($Setting -eq 'sun-rest') -ne ($tenths -lt 1e-5) -or
        ($Setting -eq 'sun-steps' -and [math]::Abs($tenths - [math]::Round($tenths)) -gt 1e-3)) {
        throw "$Setting turned the sun by $($have.sun_degrees) degrees."
    }
    $end = @{ 'plants-2km' = 200000; 'plants-1km' = 100000; 'plants-500m' = 50000 }[$Setting]
    if ($have.plants_end_cm -ne [int]$end) { throw "$Setting ends the plants at $($have.plants_end_cm) cm." }
    if ($have.'r.Lumen.WorldCache.Allowed' -ne 1) { throw "$Setting ran without the World Cache." }
    if ($have.'r.Nanite.MaxNodes' -ne $MaxNodes -or $have.'r.Shadow.Virtual.MaxPhysicalPages' -ne $ShadowPages) {
        throw "The renderer has room for $($have.'r.Nanite.MaxNodes') nodes and $($have.'r.Shadow.Virtual.MaxPhysicalPages') shadow pages."
    }
}

if ($Witness) {
    try {
        Assert-ValleyResult @{ warnings = @('GPU Scene instance buffer overflow'); frames = 2; resolution = @{ x = 1920; y = 1080 } } 1920 1080 3>$null
        throw 'The driver accepted an overflow.'
    } catch {
        if ($_.Exception.Message -ne 'Renderer overflow in the valley load test.') { throw }
    }
}

$enableFoliage = [int]($Witness -or $Variant -ne 'foliage-off')
foreach ($y in $Height) {
    $x = [int]($y * 16 / 9)
    # Foliage is read-only. The comparison map must have the corresponding prepared meshes.
    $p = Start-SCViewer -Game -Extra "$Map -ForceRes -SCShowcase -SCEnvironment=none -SCNoArchive -ini:Engine:[SystemSettings]:r.Nanite.Foliage=$enableFoliage,[SystemSettings]:r.Nanite.MaxNodes=$MaxNodes,[SystemSettings]:r.Shadow.Virtual.MaxPhysicalPages=$ShadowPages" `
        -Port $Port -Log "ValleyLoad-$y-$enableFoliage.log" -ResX $x -ResY $y
    try {
        $disabled = Invoke-SC /valley/status
        if ($disabled.ok -or $disabled.error -notmatch 'uc\.Valley\.Enable') { throw 'The valley gate did not refuse the request.' }
        [void](Call /console @{ cmd = 'uc.Valley.Enable 1' })
        if ($Witness) {
            $overLimit = Invoke-SC /valley/load @{ plants = 10000000; dir = $ValleyDir }
            if ($overLimit.ok -or $overLimit.error -notmatch 'GPU Scene instances.*engine limit is 16777216') {
                throw "The valley did not refuse the instance overflow. $($overLimit.error)"
            }
        }
        $load = @{ plants = $Plants; dir = $ValleyDir }
        if (-not $Witness) { $load.variant = $Variant }
        $loaded = Call /valley/load $load
        if ($loaded.blocking -lt $Plants) { throw "Only $($loaded.blocking) blocking plants were placed." }
        foreach ($setting in $variants) {
            $legs = if ($Witness -and $setting -ne 'base') { @('forest') } else { $Leg }
            foreach ($name in $legs) {
                $folder = Join-Path $OutDir "${x}x$y\$setting\$name"
                $seconds = if ($Witness) { if ($name -eq 'flight') { 4 } else { 1 } } else { 0 }
                Run-Leg $name $setting $folder $seconds $true
                $result = Run-Leg $name $setting $folder $seconds
                Assert-ValleyResult $result $x $y $setting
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
                }
                "$x x $y $setting $name blocking=$($result.blocking) p95=$($result.p95) late=$($result.late_tiles) $folder"
            }
        }
        [void](Call /valley/stop)
    } finally {
        "viewer $(Stop-SCViewer $p)"
    }
}
