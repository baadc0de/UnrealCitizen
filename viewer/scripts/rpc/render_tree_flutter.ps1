# Use the run lock for the clips or the alone lock for the GPU comparison.
param(
    [Parameter(Mandatory)][string]$Kit,
    [Parameter(Mandatory)][string]$Output,
    [int]$Port = 9071,
    [switch]$Benchmark,
    [switch]$CloseCheck
)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/SCRpc.psm1" -Force
$root = (Resolve-Path "$PSScriptRoot/../../..").Path
$kit = (Resolve-Path -LiteralPath $Kit).Path
$tag = "tree-flutter-$(Get-Date -Format yyyyMMdd-HHmmss)"
$work = (New-Item -ItemType Directory -Force "$root/out/codex/$tag").FullName
$out = [IO.Path]::GetFullPath($Output)
$log = "$root/viewer/Saved/Logs/$tag.log"
$ffmpeg = Find-SCFfmpeg
if (!$Benchmark -and !$ffmpeg) { throw 'ffmpeg is required' }
if ($Benchmark -and $Lock -ne 'alone') { throw 'GPU measurement requires the alone lock' }

function Check-Space {
    if ([IO.DriveInfo]::new('C').AvailableFreeSpace -lt 65GB) { throw 'Less than 65 GB free on C:' }
}
function Console([string]$Command) {
    $result = Invoke-SC /console @{ cmd = $Command } -TimeoutSec 120
    if (!$result.ok) { throw $result.error }
}
function Wait-Log([string]$Pattern, [int]$Seconds) {
    $end = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $end -and !$viewer.HasExited) {
        $line = Select-String -LiteralPath $log -Pattern $Pattern | Select-Object -Last 1
        if ($line) { return $line.Line }
        $fail = Select-String -LiteralPath $log -SimpleMatch 'TREEPROOF failed' | Select-Object -Last 1
        if ($fail) { throw $fail.Line }
        Start-Sleep -Milliseconds 500
    }
    throw "Viewer did not log $Pattern"
}
function Encode([string[]]$Arguments) {
    & $ffmpeg -hide_banner -loglevel error -y @Arguments
    if ($LASTEXITCODE) { throw "ffmpeg exited $LASTEXITCODE" }
}

Check-Space
$viewer = Start-SCViewer -Extra '/Game/Maps/Presets/Viewer_Daylight -SCNoArchive -SCDefaults -NoHDR' `
    -Port $Port -Log "$tag.log" -ShotDir $work -ResX 1920 -ResY 1080
try {
    Console ('sc.TreeProof.Load "{0}" "{1}"' -f $kit, $work)
    Wait-Log 'TREEPROOF ready' 420
    Select-String -LiteralPath $log -Pattern 'TREEFLUTTER|TREECONTACT|TREEBEAM|TREEPROOF voxel_bytes' | ForEach-Object Line
    $gap = (Select-String -LiteralPath $log -SimpleMatch 'TREECONTACT pose=flutter' | Select-Object -Last 1).Line
    if (!$Benchmark -and ($gap -notmatch 'p99_cm=([0-9.]+)' -or [double]$Matches[1] -gt 15)) {
        throw "The crown gap check must pass before filming. $gap"
    }
    $wind = Wait-Log 'TREEWIND speed=0.0' 15
    if ($wind -notmatch 'x=([+-]?[0-9.]+) y=([+-]?[0-9.]+)') { throw 'No tree wind direction' }
    $x = [double]$Matches[1]; $y = [double]$Matches[2]
    Console 'r.HDR.EnableHDROutput 0'
    Console 'r.DynamicRes.OperationMode 0'
    Console 'r.ScreenPercentage 100'
    Console 'r.MotionBlurQuality 0'
    Console 'r.VSync 0'
    Console 't.MaxFPS 0'
    $near = @{ mode='fly'; at=@((-$y*18+$x*7.8),($x*18+$y*7.8),28.6); look_at=@(($x*7.8),($y*7.8),28.6) }
    if ($Benchmark) {
        Console 'r.Skinning.DefaultAnimationMinScreenSize 0.001'
        $view = Invoke-SC /camera @{ mode='fly'; at=@(0,-410,150); look_at=@(0,0,10) }
        if (!$view.ok) { throw $view.error }
        foreach ($mode in @('wind','still','static')) {
            Console "sc.TreeProof.Benchmark $mode"
            Wait-Log "TREEGPU mode=$mode " 90
        }
        $near.at = @((-$y*15+$x*7.8),($x*15+$y*7.8),28.6)
        $view = Invoke-SC /camera $near
        if (!$view.ok) { throw $view.error }
        Console 'sc.TreeProof.Lens 56'
        foreach ($mode in @('one-triangle','one-voxel')) {
            Console "sc.TreeProof.Benchmark $mode"
            Wait-Log "TREEGPU mode=$mode " 90
        }
        Console 'r.Nanite.Visualize Voxels'
        Console 'ShowFlag.VisualizeNanite 1'
        $shot = Invoke-SC /screenshot @{name='voxels-15m';quality='session';timeout_s=30}
        if (!$shot.ok) { throw $shot.error }
        return
    }

    $far = @{ mode='fly'; at=@((-$y*50),($x*50),17); look_at=@(0,0,17) }
    Console 'sc.TreeProof.Lens 70'
    Console 'sc.TreeProof.Speed 10'
    Console 'r.Nanite.Visualize Voxels'
    Console 'ShowFlag.VisualizeNanite 1'
    foreach ($distance in @(15,50)) {
        $check = @{ mode='fly'; at=@((-$y*$distance+$x*7),($x*$distance+$y*7),26); look_at=@(($x*7),($y*7),26) }
        $cam = Invoke-SC /camera $check
        if (!$cam.ok) { throw $cam.error }
        $shot = Invoke-SC /screenshot @{name="voxel-check-${distance}m";quality='session';timeout_s=30}
        if (!$shot.ok) { throw $shot.error }
    }
    Console 'ShowFlag.VisualizeNanite 0'
    Console 'r.Nanite.Visualize off'
    Console 'sc.TreeProof.Meadow'
    $null = New-Item -ItemType Directory -Force $out
    foreach ($speed in @(6,10)) {
        $clip = if ($speed -eq 6) { 1 } else { 2 }
        $views = if ($CloseCheck) { @(1) } else { @(0,1) }
        foreach ($close in $views) {
            Check-Space
            $view = if ($close) { $near } else { $far }
            $fov = if ($close) { 56 } else { 70 }
            $first = (4 + 4 * $close) * 60
            $name = "$speed-$close"
            $dir = Join-Path $work $name
            $steps = @(for ($i = 0; $i -lt 240; ++$i) {
                @{ at=[math]::Max(0.0,($i-.25)/60); console="sc.TreeProof.Pose $clip $($first+$i)" }
            })
            $result = Invoke-SCRender @{
                path=$dir; frames=240; fps=60; width=1920; height=1080; quality='picture'; outputs=@('png8'); timeout_s=1500
                setup=@(@{camera=$view}, @{console="sc.TreeProof.Lens $fov"}, @{console="sc.TreeProof.Near $close"},
                    @{console="sc.TreeProof.Speed $speed"}, @{console=$steps[0].console})
                steps=$steps
            }
            if (!$result.ok -or $result.frames -ne 240) { throw "Render $name failed. $($result.error)" }
            "$name rendered in $([math]::Round($result.render_s,1)) seconds"
            $raw = Join-Path $dir 'png8'
            Encode @('-framerate','60','-i',"$raw/%06d.png",'-an','-c:v','libx264','-preset','veryfast','-crf','15',
                '-profile:v','high','-pix_fmt','yuv420p','-vf',
                'scale=in_range=full:out_range=tv:out_color_matrix=bt709,format=yuv420p,setparams=range=limited:color_primaries=bt709:color_trc=bt709:colorspace=bt709',
                '-x264-params','keyint=30:min-keyint=30:scenecut=0:bframes=2:b-adapt=0', '-movflags','+faststart',"$work/$name.mp4")
            $resolved = (Resolve-Path -LiteralPath $raw).Path
            if ($resolved -ne (Join-Path $work "$name\png8")) { throw "Unexpected frame directory $resolved" }
            Remove-Item -LiteralPath $resolved -Recurse -Force
        }
        $list = "$work/$speed.txt"
        $views | ForEach-Object { "file '$speed-$_.mp4'" } | Set-Content -LiteralPath $list -Encoding ASCII
        Encode @('-f','concat','-safe','1','-i',$list,'-c','copy','-color_primaries','bt709','-color_trc','bt709',
            '-colorspace','bt709','-color_range','tv','-movflags','+faststart+write_colr',"$out/flutter-${speed}ms.mp4")
    }
} finally {
    "viewer $(Stop-SCViewer $viewer)"
}
