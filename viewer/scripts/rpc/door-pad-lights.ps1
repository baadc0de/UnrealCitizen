# WP-I1 verification: the light buttons on a door pad, pressed as a player does (RPC driver).
#   Import-Module ./viewer/scripts/rpc/SCRpc.psm1
#   $p = Start-SCViewer -Port 8772 -ShotDir <dir> -Extra '-SCLoad=CRUS_Starlifter_C2 -SCCamera=first'
#   Invoke-SC /wait @{ until = 'idle'; timeout_s = 1800 }
#   viewer/scripts/rpc/door-pad-lights.ps1 -Port $p.SCRpcPort -ShotDir <dir> [-Pad <PANEL_AIM index>] [-Room 4]
# The pad (default: the first with a light button; on the C2 that is the front door's outside pad, which reaches no lights,
# and 7 is the bridge's) from sc.Panels.Hover, which gives its buttons where its face shows them
# now (vehicle-relative cm). For each press the view is held on the button, the popout logged, E pressed; then the pad
# (...-pad) and the room behind the player (...-room, from -Room metres before the pad) are shot. FP_CMD gives the door's
# state after each press (open=): only the door's own button may change it, and that press leaves the lights. A door with a
# sensor opens again by itself while the player stands there.
param([int]$Port = 8772, [string]$ShotDir = '', [int]$Pad = -1, [double]$Room = 0.7, [double]$RoomPitch = -8, [string]$Tag = 'pad')
Import-Module "$PSScriptRoot\SCRpc.psm1" -Force
Set-SCRpcPort $Port
function C([string]$Cmd) { (Invoke-SC /console @{ cmd = $Cmd }).lines }
function Shot([string]$Name, [switch]$Ui) { [void](Invoke-SC /screenshot @{ name = "$Tag-$Name"; ui = [bool]$Ui }) }
function Pads { C 'sc.Panels.Hover' | Select-String 'PANEL_AIM .*:Lights' | ForEach-Object { "$_" } }
function Vec([string]$Text, [string]$Key) {
    $m = [regex]::Match($Text, "$Key=V\(([^)]*)\)") # a zero component is left out
    if (-not $m.Success) { throw "no $Key in: $Text" }
    foreach ($axis in 'X', 'Y', 'Z') { $a = [regex]::Match($m.Groups[1].Value, "$axis=([-0-9.]+)"); if ($a.Success) { [double]$a.Groups[1].Value } else { 0.0 } }
}
function Line { Pads | Where-Object { $_ -match "PANEL_AIM index=$Pad " } | Select-Object -First 1 }
function Prompt { (C 'sc.FP.Prompt' | Select-String 'FP_PROMPT_NOW' | Select-Object -First 1) -replace '.*FP_PROMPT_NOW ', '' }
function State { "   the pad's buttons now: $(([regex]::Matches((Line), '[=,]([^:=,]+:[^@,]+)@') | ForEach-Object { $_.Groups[1].Value }) -join ' ')" }
function View([double[]]$At) {
    # The capsule in front of the pad, its eye level with the point looked at.
    [void](C ('sc.FP.Place {0} {1} {2}' -f ($Centre[0] + $Normal[0] * 45), ($Centre[1] + $Normal[1] * 45), ($Centre[2] - 64)))
    [void](C ('sc.FP.AimAt {0} {1} {2}' -f $At[0], $At[1], $At[2])); Start-Sleep 2
}
function RoomShot([string]$Name) {
    [void](C ('sc.FP.Place {0} {1} {2}' -f ($Centre[0] + $Normal[0] * $Room * 100), ($Centre[1] + $Normal[1] * $Room * 100), ($Centre[2] - 40)))
    [void](C ('sc.FP.Look {0} {1}' -f ([math]::Atan2($Normal[1], $Normal[0]) * 180 / [math]::PI), $RoomPitch)); Start-Sleep 3
    Shot "$Name-room"
}

$all = Pads
$all
if ($Pad -lt 0) { $Pad = [int][regex]::Match("$($all | Select-Object -First 1)", 'index=(\d+)').Groups[1].Value }
$Centre = Vec (Line) 'centre'; $Normal = Vec (Line) 'normal'
[void](C 'sc.FP.Noclip 1')
"== pad $Pad centre=$($Centre -join ',') normal=$($Normal -join ',')"
RoomShot '0-before'; View $Centre; Shot '0-before-pad' -Ui; State
$n = 0
foreach ($press in 'LightsLow', 'LightsOn', 'LightsAlarm', 'OpenDoor', 'LightsLow', 'LightsOn') {
    $n++
    $b = [regex]::Match((Line), "[=,]([^:=,]+):$press@([-0-9.]+)/([-0-9.]+)/([-0-9.]+)")
    if (-not $b.Success) { "== $n $press - the pad shows no such button now"; continue }
    "== $n $press ($($b.Groups[1].Value))"
    View (2..4 | ForEach-Object { [double]$b.Groups[$_].Value })
    "   prompt: $(Prompt)"; Shot "$n-$press-aimed" -Ui
    C 'sc.FP.Interact' | Select-String 'LIGHT_PANEL_PRESS|LIGHT_GROUP_STATE|FP_INTERACT|FP_CMD' | ForEach-Object { "   $_" }
    Start-Sleep 3; Shot "$n-$press-pad" -Ui; State
    RoomShot "$n-$press"
}
C 'sc.Lights.Groups' | Select-String 'LIGHT_GROUP ' | Where-Object { "$_" -notmatch 'state=imported' }
