# WP-P6-4 verification: sit down on a sofa and lie down in a bed from each side, stay, and get up again (RPC driver).
#   Import-Module ./viewer/scripts/rpc/SCRpc.psm1
#   $p = Start-SCViewer -Port 8773 -ShotDir <dir> -Extra '-SCLoad=CRUS_Starlifter_C2 -SCCamera=first'
#   Invoke-SC /wait @{ until = 'idle'; timeout_s = 1800 }
#   viewer/scripts/rpc/usables.ps1 -Port $p.SCRpcPort
# For every place of the active vehicle's usables (sc.Panels.Hover: USABLE_PLACE) and every use of it, the player stands
# before, beside and behind the place, looks at it, starts the use and gets up. One line per try: the clip taken, the state
# at rest, and where the player stands afterwards; or what the crosshair offers there instead (a wall or a table is there).
param([int]$Port = 8773, [string]$Match = '.', [switch]$Shots)
Import-Module "$PSScriptRoot\SCRpc.psm1" -Force
Set-SCRpcPort $Port
function C([string]$Cmd) { (Invoke-SC /console @{ cmd = $Cmd }).lines }
function State { "$(C 'sc.Usable.State' | Select-String 'USABLE_STATE' | Select-Object -Last 1)" -replace '.*USABLE_STATE ', '' }
function Wait([string]$Pattern, [int]$Seconds = 60) {
    for ($i = 0; $i -lt $Seconds * 4; $i++) { $s = State; if ($s -match $Pattern) { return $s }; Start-Sleep -Milliseconds 250 }
    "TIMEOUT waiting for $Pattern, at: $s"
}
# The view of the player, and with -Shots also the body from the side.
function Shot([string]$Name, [switch]$Moving) {
    if (-not $Shots) { return }
    $quality = if ($Moving) { 'session' } else { 'picture' }
    [void](Invoke-SC /screenshot @{ name = $Name; ui = $false; quality = $quality })
    [void](C 'sc.Player.View tp 130 220'); [void](Invoke-SC /screenshot @{ name = "$Name-body"; ui = $false; quality = $quality }); [void](C 'sc.Player.View fp')
}

$n = 0
foreach ($line in (C 'sc.Panels.Hover' | Select-String 'USABLE_PLACE .*located=1' | Where-Object { $_ -match $Match })) {
    $m = [regex]::Match("$line", 'entity=(\S*) helper=(\S+) .*at=V\(([^)]*)\) yaw=([-0-9.]+) uses=(.*)$')
    $at = @{ X = 0.0; Y = 0.0; Z = 0.0 }
    foreach ($part in $m.Groups[3].Value -split ', ') { $k, $v = $part -split '='; $at[$k] = [double]$v }
    $yaw = [double]$m.Groups[4].Value * [math]::PI / 180
    foreach ($use in $m.Groups[5].Value -split ';') {
        $interaction = ($use -split '=')[0]; $n++
        "== $n $($m.Groups[2].Value) of $($m.Groups[1].Value): $use"
        # Cm to the left of the place and ahead of it, as the body in it looks. The points reach 1.6 m from the eye.
        foreach ($spot in @(@('left', 110, 75), @('ahead', 0, 95), @('right', -80, 75), @('beside-left', 90, 0), @('beside-right', -90, 0), @('behind', 0, -90))) {
            $x = $at.X + [math]::Cos($yaw) * $spot[2] + [math]::Sin($yaw) * $spot[1]
            $y = $at.Y + [math]::Sin($yaw) * $spot[2] - [math]::Cos($yaw) * $spot[1]
            [void](C ('sc.FP.Teleport {0} {1} {2}' -f $x, $y, ($at.Z - 40))); Start-Sleep 1
            [void](C ('sc.FP.AimAt {0} {1} {2}' -f $at.X, $at.Y, $at.Z)); Start-Sleep 1
            $started = "$(C "sc.Usable.Use $interaction" | Select-String 'USABLE_USE' | Select-Object -Last 1)" -replace '.*USABLE_USE ', ''
            if ($started -notmatch 'started=1') { "$($spot[0]): $started $(C 'sc.FP.Prompt' | Select-String 'FP_PROMPT_NOW')"; continue }
            $in = Wait 'state=enter'; Start-Sleep -Milliseconds 600; Shot "$n-$($spot[0])-in" -Moving
            $use1 = Wait 'state=use'; Start-Sleep 2; Shot "$n-$($spot[0])-use"
            [void](C 'sc.Usable.Use'); $out = Wait 'state=exit' 5; Start-Sleep -Milliseconds 600; Shot "$n-$($spot[0])-out" -Moving
            $end = Wait 'state=walking' 15
            "$($spot[0]): in $in | use $use1 | out $out | $end"
            "      $("$(C 'sc.FP.Where' | Select-String 'FP_WHERE|FP_AT|mode=' | Select-Object -First 1)" -replace '^.*?: ', '')"
        }
    }
}
