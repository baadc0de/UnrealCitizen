# WP-N1b, Replay gate (DLL half): the WP-N2 / WP-N5 corpus through ucsim.dll in the running game (/sim/corpus) against
# uc-bot on Windows, line for line: the identities line, every "<case> <tick> <state> <receipts> [<admissions>]" witness and the PASS
# line (uc-bot's contact-pack report has no ABI path and is not compared). uc-bot is built as check_determinism.ps1
# builds it (the canonical flags of docs/04-persistent-universe.md section 3), so its witnesses equal Arch's by WP-N2.
# Starts UnrealCitizen (editor target, -game) unless -NoStart. Writes <OutDir>/corpus.json. Exit 1 on any difference.
#   powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-corpus.ps1 [-OutDir out/n1b/corpus] [-NoStart]
param([int]$Port = 8770, [string]$OutDir = '', [switch]$NoStart, [switch]$KeepRunning)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Import-Module "$root\viewer\scripts\rpc\SCRpc.psm1" -Force
if ($NoStart) { Set-SCRpcPort $Port }
if (-not $OutDir) { $OutDir = "$root\out\n1b\corpus-$(Get-Date -Format yyyyMMdd-HHmmss)" }
$OutDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
New-Item -ItemType Directory -Force $OutDir | Out-Null

# uc-bot, the canonical Windows build (its own target directory: target/x86_64-pc-windows-msvc).
$old = @{ Flags = $env:CARGO_ENCODED_RUSTFLAGS; Dir = $env:CARGO_TARGET_DIR }
try {
    $env:CARGO_TARGET_DIR = "$root\target"
    $env:CARGO_ENCODED_RUSTFLAGS = '-Ctarget-cpu=x86-64'
    Push-Location $root
    $bot = @(& cargo run -q --locked --no-default-features --target x86_64-pc-windows-msvc -p uc-bot)
    $botExit = $global:LASTEXITCODE
} finally {
    Pop-Location
    $env:CARGO_ENCODED_RUSTFLAGS = $old.Flags
    $env:CARGO_TARGET_DIR = $old.Dir
}
if ($botExit -ne 0) { throw "uc-bot failed ($botExit)" }
$witness = '^\S+ \d+ [0-9a-f]{64} [0-9a-f]{64}( [0-9a-f]{64})?$'
# The substitute flight model's witnesses (WP-F4) are compared across targets only: the game runs the reference model.
$expected = @($bot[0]) + @($bot | Where-Object { $_ -cmatch $witness -and $_ -cnotmatch '^substitute/' }) + @($bot | Where-Object { $_ -cmatch '^PASS ' })

$p = $null
if (-not $NoStart) { $p = Start-SCViewer -Game -Port $Port -Log 'UCSimCorpus.log' }
try {
    $r = Invoke-SC /sim/corpus
    $actual = @($r.lines)
    $rows = for ($i = 0; $i -lt [Math]::Max($expected.Count, $actual.Count); $i++) {
        $e = [string]$expected[$i]; $a = [string]$actual[$i]
        [pscustomobject]@{ Index = $i; Equal = [string]::Equals($e, $a, [StringComparison]::Ordinal); Bot = $e; Dll = $a }
    }
    $diff = @($rows | Where-Object { -not $_.Equal })
    $report = [ordered]@{
        pass = ($r.pass -and $diff.Count -eq 0 -and $actual.Count -gt 2)
        dll_pass = $r.pass; compared = $expected.Count; differences = $diff.Count
        dll_build = $r.build; dll_seconds = $r.seconds; perturbed = $r.perturbed; errors = @($r.errors)
        bot = $expected; dll = $actual
    }
    $report | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 "$OutDir\corpus.json"
    $rows | ForEach-Object {
        $label = if ($_.Bot -cmatch '^(\S+) (\d+) ([0-9a-f]{12})[0-9a-f]+ ([0-9a-f]{12})') { "$($Matches[1]) $($Matches[2]) $($Matches[3]) $($Matches[4])" } else { $_.Bot }
        [pscustomobject]@{ Line = $label; Equal = $_.Equal }
    } | Format-Table -AutoSize | Out-Host
    "uc-bot lines compared: $($expected.Count); differences: $($diff.Count); DLL pass: $($r.pass); perturbed: $($r.perturbed)"
    "DLL build: $($r.build)"
    if (-not $report.pass) { $diff | Format-List | Out-Host; exit 1 }
} finally {
    if ($p -and -not $KeepRunning) { Stop-SCViewer $p | Out-Null }
}
