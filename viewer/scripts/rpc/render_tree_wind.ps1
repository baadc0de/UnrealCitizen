# Run through the shared viewer lock. Provide a proof kit or shots for a prepared valley.
param(
    [string]$Kit,
    [string]$ValleyShots,
    [string]$LeafShots,
    [Parameter(Mandatory)][string]$Output,
    [ValidateSet('tree-wind-4k60','valley-wind-4k60')][string]$Name = 'tree-wind-4k60',
    [int]$Port = 9071,
    [string]$Tag = (Get-Date -Format 'yyyyMMdd-HHmmss'),
    [switch]$Probe,
    [switch]$PreviewPath,
    [switch]$MasterOnly,
    [switch]$EncodeOnly,
    [switch]$Resume
)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/SCRpc.psm1" -Force
$root = (Resolve-Path "$PSScriptRoot/../../..").Path
if ([bool]$Kit -eq [bool]$ValleyShots) { throw 'Specify either Kit or ValleyShots' }
if ($LeafShots -and !$Kit) { throw 'LeafShots requires the proof kit' }
if ($PreviewPath -and ((!$ValleyShots -and !$LeafShots) -or $Probe -or $Resume)) { throw 'PreviewPath requires a fresh shot list' }
if ($EncodeOnly -and ($MasterOnly -or $Probe -or $PreviewPath)) { throw 'EncodeOnly requires completed masters' }
if ($Kit) { $kit = (Resolve-Path -LiteralPath $Kit).Path }
if ($Tag -notmatch '^[\w-]+$') { throw 'Use a tag with letters, digits, hyphens or underscores' }
$work = (New-Item -ItemType Directory -Force "$root/out/codex/tree-film-$Tag").FullName
$proof = Join-Path $work ("proof-" + [guid]::NewGuid().ToString('N'))
$output = [IO.Path]::GetFullPath($Output)
$logName = "tree-film-$Tag.log"
$project = if ($ValleyShots) { 'game' } else { 'viewer' }
$log = "$root/$project/Saved/Logs/$logName"
$ffmpeg = Find-SCFfmpeg
if (!$ffmpeg) { throw 'ffmpeg is required' }
$ffprobe = Join-Path (Split-Path -Parent $ffmpeg) 'ffprobe.exe'
$fps = if ($PreviewPath) { 1 } else { 60 }
$font = (Join-Path $env:SystemRoot 'Fonts/segoeui.ttf').Replace('\','/').Replace(':','\:')

function Check-Space {
    if ([IO.DriveInfo]::new('C').AvailableFreeSpace -lt 65.5GB) { throw 'C: is approaching the 65 GB capture floor' }
}
function Console([string]$Command) {
    $result = Invoke-SC /console @{ cmd = $Command } -TimeoutSec 120
    if (!$result.ok) { throw $result.error }
}
function Encode([string[]]$Arguments) {
    & $ffmpeg -hide_banner -loglevel error -y @Arguments
    if ($LASTEXITCODE) { throw "ffmpeg exited $LASTEXITCODE" }
}
function Start-Encoder([string[]]$Arguments) {
    $start = [Diagnostics.ProcessStartInfo]::new($ffmpeg)
    $start.Arguments = '-hide_banner -loglevel error -y ' + (($Arguments | ForEach-Object { '"' + $_ + '"' }) -join ' ')
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardInput = $true
    [Diagnostics.Process]::Start($start)
}
function Decimal([double]$Value) {
    $Value.ToString('0.000', [Globalization.CultureInfo]::InvariantCulture)
}
function Assert-Motion([string]$File, [int]$Count, [int]$MovingFrames) {
    $rows = & $ffmpeg -hide_banner -loglevel error -i $File -an -f framemd5 -
    if ($LASTEXITCODE) { throw 'Could not hash decoded frames' }
    $hashes = @($rows | Where-Object { $_ -match '^0,' } | ForEach-Object { ($_ -split ',')[-1].Trim() })
    if ($hashes.Count -ne $Count) { throw "$File has $($hashes.Count) frames, expected $Count" }
    for ($i = 1; $i -lt $MovingFrames; ++$i) {
        if ($hashes[$i] -eq $hashes[$i-1]) { throw "$File has equal decoded neighbours at $i" }
    }
}

$shots = @(
    @{ name='breeze'; seconds=8; speed=6; distance=50; start=0 }
    @{ name='wind'; seconds=10; speed=10; distance=50; start=0 }
    @{ name='far'; seconds=6; speed=10; distance=150; start=10 }
    @{ name='crown'; seconds=8; speed=10; start=16; close=$true }
    @{ name='before-now'; seconds=8; speed=10; distance=50; start=24; sliding=$true }
)
if ($ValleyShots -or $LeafShots) {
    $shotFile = if ($ValleyShots) { $ValleyShots } else { $LeafShots }
    $shots = Get-Content -Raw -LiteralPath $shotFile | ConvertFrom-Json
    if (!$shots.Count -or ($shots | Where-Object { $_.name -notmatch '^[\w-]+$' -or
        $_.seconds -lt 1 -or [int]$_.seconds -ne $_.seconds -or $_.at.Count -ne 3 -or $_.look.Count -ne 3 -or
        $_.sun.Count -ne 2 -or $_.lens -lt 15 -or $_.lens -gt 120 -or
        ($null -ne $_.endSpeed -and ($_.fadeSeconds -le 0 -or $_.fadeSeconds -gt $_.seconds)) })) {
        throw 'Invalid valley shot name, duration, camera, sun or wind fade'
    }
}
$duration = ($shots.seconds | Measure-Object -Sum).Sum
if (!$EncodeOnly) {
Check-Space
# The render target has its own native resolution. Use a smaller control viewport.
$level = if ($ValleyShots) { '-Scenario=valley_meadow -SCNoUI' } else { '/Game/Maps/Presets/Viewer_Daylight -SCNoArchive' }
$viewer = Start-SCViewer -Game:([bool]$ValleyShots) -Extra "$level -SCDefaults -NoHDR" `
    -Port $Port -Log $logName -ShotDir $work -ResX 1280 -ResY 720
try {
    if ($ValleyShots) {
        $ready = Invoke-SC /wait @{ until='scenario'; timeout_s=480 } -TimeoutSec 500
        if (!$ready.ok) { throw "Prepared valley did not load. $($ready.error)" }
        Console 'sc.PlantWind.Audit'
        if (Select-String -Quiet -LiteralPath $log -SimpleMatch 'skinning buffer reached max capacity') {
            throw 'The renderer dropped plant poses while loading the valley'
        }
    } else {
        $extra = if ($LeafShots) { ' leaves' } else { '' }
        Console ('sc.TreeProof.Load "{0}" "{1}"{2}' -f $kit, $proof, $extra)
        $deadline = (Get-Date).AddMinutes(5)
        do {
            $status = Select-String -LiteralPath $log -Pattern 'TREEPROOF (ready|failed)' | Select-Object -Last 1
            if ($status -or $viewer.HasExited -or (Get-Date) -ge $deadline) { break }
            Start-Sleep -Milliseconds 500
        } while ($true)
        if (!$status -or $status.Line -notmatch 'TREEPROOF ready') { throw "Tree proof did not load. $status" }
        Select-String -LiteralPath $log -SimpleMatch 'TREEBEAM ' | ForEach-Object { $_.Line }
        $wind = (Select-String -LiteralPath $log -SimpleMatch 'TREEWIND speed=0.0' | Select-Object -Last 1).Line
        if ($wind -notmatch 'x=([+-]?[0-9.]+) y=([+-]?[0-9.]+)') { throw 'No tree wind direction' }
        $alongX = [double]$Matches[1]; $alongY = [double]$Matches[2]
        $viewX = -$alongY; $viewY = $alongX
        Console 'sc.TreeProof.Meadow'
    }
    Console 'r.HDR.EnableHDROutput 0'
    Console 'r.DynamicRes.OperationMode 0'
    Console 'r.ScreenPercentage 100'
    Console 'r.VSync 0'
    Console 't.MaxFPS 0'
    Console 'r.MotionBlurQuality 0'
    if ($LeafShots) { Console 'r.ProfileGPU.ShowUI 0' }
    foreach ($shot in $shots) {
        if ($Probe -and !$ValleyShots -and $shot.name -in @('breeze','before-now')) { continue }
        Check-Space
        $dir = Join-Path $work $shot.name
        $frames = if ($Probe) { 12 } else { $shot.seconds * $fps }
        if ($PreviewPath) { ++$frames }
        $source = Join-Path $dir 'png8'
        $master = "$work/$($shot.name)-master.mp4"
        $captionFile = "$work/$($shot.name)-labels.json"
        if ($Resume -and !$Probe -and (Test-Path -LiteralPath $master) -and (Test-Path -LiteralPath $captionFile) -and
            !(Test-Path -LiteralPath $source)) {
            "$($shot.name) already encoded"
            continue
        }
        $still = $null
        if ($ValleyShots) {
            # Set the shot before the recorder's fixed-step warmup.
            $camera = @{ mode='fly'; at=$shot.at; look_at=$shot.look }
            $wind = "sc.PlantWind $($shot.speed)"
            if ($null -ne $shot.heading) { $wind += " $(Decimal $shot.heading)" }
            $setup = @(@{console='t.MaxFPS 0'}, @{camera=$camera},
                       @{console=$wind},
                       @{console="sc.PlantWind.Lens $($shot.lens)"},
                       @{console="sc.PlantWind.Sun $($shot.sun[0]) $($shot.sun[1])"})
            if ($null -ne $shot.showShip) {
                $setup += @{console="sc.PlantWind.ShowShip $([int][bool]$shot.showShip)"}
            }
            $steps = @()
            if ($shot.to -or $shot.lookTo) {
                $endAt = if ($shot.to) { $shot.to } else { $shot.at }
                $endLook = if ($shot.lookTo) { $shot.lookTo } else { $shot.look }
                $steps += @{ at=0; move=@{seconds=$shot.seconds; ease='inOut'
                    from=@{at=$shot.at; lookAt=$shot.look}; to=@{at=$endAt; lookAt=$endLook}} }
            }
            $moving = "$($shot.speed) m/s"
            if ($null -ne $shot.endSpeed) {
                $moving = "$($shot.speed) to $($shot.endSpeed) m/s"
                $fadeEnd = [math]::Min($frames - 1, [math]::Ceiling($fps * $shot.fadeSeconds))
                for ($i = 1; $i -le $fadeEnd; ++$i) {
                    $amount = [math]::Min(1.0, $i / ($fps * $shot.fadeSeconds))
                    $amount = $amount * $amount * (3 - 2 * $amount)
                    $speed = $shot.speed + $amount * ($shot.endSpeed - $shot.speed)
                    $steps += @{ at=($i - .25) / $fps; console="sc.PlantWind $(Decimal $speed)" }
                }
            }
        } elseif ($LeafShots) {
            $clip = if ($shot.speed -eq 6) { 1 } else { 2 }
            $camera = @{mode='fly'; at=$shot.at; look_at=$shot.look}
            $setup = @(@{console='t.MaxFPS 0'}, @{camera=$camera}, @{console="sc.TreeProof.Lens $($shot.lens)"},
                       @{console="sc.PlantWind.Sun $($shot.sun[0]) $($shot.sun[1])"},
                       @{console="sc.TreeProof.Leaves $($shot.leaves)"}, @{console="sc.TreeProof.Speed $($shot.speed)"},
                       @{console="sc.TreeProof.Pose $clip 480"})
            $steps = @(for ($i = 0; $i -lt $frames; ++$i) {
                @{at=[math]::Max(0., ($i - .25) / $fps); console="sc.TreeProof.Pose $clip $(480 + [int]($i * 60 / $fps))"}
            })
            $moving = "$($shot.speed) m/s"
        } else {
            $first = $shot.start * $fps
            $clip = if ($shot.speed -eq 6) { 1 } else { 2 }
            $fov = if ($shot.distance -eq 150) { 42 } else { 85 }
            $camera = if ($shot.close) {
                # The right tree stands seven metres along the wind from the midpoint.
                @{ mode='fly'; at=@(($viewX * 15 + $alongX * 9), ($viewY * 15 + $alongY * 9), 4)
                   look_at=@(($alongX * 8), ($alongY * 8), 27) }
            } else {
                @{ mode='fly'; at=@(($viewX * $shot.distance), ($viewY * $shot.distance), 17); look_at=@(0,0,17) }
            }
            $compare = if ($shot.sliding) { 'sliding' } else { 'still' }
            $steps = @(for ($i = 0; $i -lt $frames; ++$i) {
                # Run immediately before the sample, including after a streaming hold.
                @{ at = ([math]::Max(0.0, ($i - .25) / $fps)); console = "sc.TreeProof.Pose $clip $($first + $i)" }
            })
            $setup = @(@{ console='t.MaxFPS 0' }, @{ camera=$camera }, @{ console="sc.TreeProof.Lens $fov" },
                       @{ console="sc.TreeProof.Compare $compare" }, @{ console="sc.TreeProof.Speed $($shot.speed)" },
                       @{ console=$steps[0].console })
            $still = if ($shot.sliding) { 'Before' } elseif (!$shot.close) { 'Still' }
            $moving = if ($shot.sliding) { 'Now' } elseif ($shot.close) { 'Bending in the wind, 10 m/s' }
                      else { "Bending in the wind, $($shot.speed) m/s, $($shot.distance) m away" }
        }
        $request = @{
            path=$dir; frames=$frames; fps=$fps; width=3840; height=2160
            outputs=@('png8'); quality='picture'; timeout_s=3600
            setup=$setup; steps=$steps; fast_png=[bool]($ValleyShots -or $LeafShots)
        }
        if ($Probe) {
            $request.warmup_frames = 64
            $request.steps = @($steps | Where-Object { $_.at -le ($frames - 1) / $fps })
        }
        if ($PreviewPath) {
            $request.width = 960
            $request.height = 540
            $request.warmup_frames = 12
        }
        $encoder = $null
        $job = $null
        try {
            if (!$Probe -and !$PreviewPath) {
                $filter = 'scale=in_range=full:out_range=tv:out_color_matrix=bt709,format=yuv420p'
                $masterQp = if ($LeafShots) { '11' } else { '8' }
                $encoder = Start-Encoder @('-f','image2pipe','-framerate',"$fps",'-vcodec','png','-i','pipe:0',
                    '-frames:v',"$frames",'-vf',$filter,'-an','-c:v','libx264','-preset','veryfast','-qp',$masterQp,
                    '-x264-params','keyint=120:scenecut=0:ipratio=1:pbratio=1:mbtree=0',
                    '-color_primaries','bt709','-color_trc','bt709','-colorspace','bt709','-color_range','tv',$master)
            }
            $job = Start-Job -ArgumentList "$PSScriptRoot/SCRpc.psm1", $Port, $viewer.Id, $request -ScriptBlock {
                param($Module, $Port, $PidExpected, $Request)
                Import-Module $Module
                Set-SCRpcPort $Port
                if ((Invoke-SC /health).pid -ne $PidExpected) { throw 'The render port is no longer ours' }
                Invoke-SCRender $Request
            }
            $sent = 0
            while ($true) {
                Check-Space
                if ($encoder -and $sent -lt $frames) {
                    $path = Join-Path $source ('{0:000000}.png' -f $sent)
                    $png = $null
                    # UE closes the file after the entire PNG has been written.
                    if (Test-Path -LiteralPath $path) {
                        try { $png = [IO.File]::Open($path, 'Open', 'Read', 'None') }
                        catch [IO.IOException] { }
                    }
                    if ($png) {
                        try {
                            $png.CopyTo($encoder.StandardInput.BaseStream)
                        } finally { $png.Dispose() }
                        Remove-Item -LiteralPath $path -Force
                        ++$sent
                        continue
                    }
                }
                if ($job.State -notin @('NotStarted','Running')) { break }
                if ($viewer.HasExited) { throw 'Viewer exited during capture' }
                Start-Sleep -Milliseconds 100
            }
            $result = Receive-Job $job
            if (!$result.ok -or $result.frames -ne $frames) { throw "Render $($shot.name) failed. $($result.error)" }
            if ($ValleyShots -and (Select-String -Quiet -LiteralPath $log -SimpleMatch 'skinning buffer reached max capacity')) {
                throw 'The renderer dropped plant poses during the shot'
            }
            Console 't.MaxFPS 15'
            "$($shot.name) $frames native frames in $([math]::Round($result.render_s,1)) s"
            if ($encoder) {
                if ($sent -ne $frames) { throw "Sent $sent of $frames frames to the master encoder" }
                $encoder.StandardInput.Close()
                if (!$encoder.WaitForExit(60000) -or $encoder.ExitCode) { throw 'A shot encoder failed to finish' }
            }
            if ($LeafShots -and $shot.profile -and !$PreviewPath) {
                Console 'profilegpu'
                Start-Sleep -Seconds 2
            }
        } finally {
            if ($job) { Remove-Job -Job $job -Force }
            if ($encoder) {
                if (!$encoder.HasExited) { $encoder.Kill() }
                $encoder.Dispose()
            }
        }
        if ($PreviewPath) {
            $rows = [int][math]::Ceiling($frames / 4.0)
            Encode @('-framerate','1','-i',"$source/%06d.png",'-vf',"scale=480:270,tile=4x$rows",
                     '-frames:v','1',"$work/$($shot.name)-path.png")
        } elseif ($Probe) {
            Encode @('-i',"$source/000000.png",'-vf','scale=768:432','-frames:v','1',"$work/$($shot.name)-preview.png")
        } else {
            @{ still=$still; moving=$moving } | ConvertTo-Json -Compress | Set-Content -Encoding UTF8 $captionFile
        }
        $resolved = (Resolve-Path -LiteralPath $source).Path
        if ($resolved -ne (Join-Path $work "$($shot.name)\png8")) { throw "Unexpected frame directory $resolved" }
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
} finally {
    "viewer $(Stop-SCViewer $viewer)"
}
}
if ($Probe -or $PreviewPath -or $MasterOnly) { return }

$null = New-Item -ItemType Directory -Force $output
foreach ($variant in @('clean','captions')) {
    $list = "$work/$variant.txt"
    foreach ($shot in $shots) {
        Check-Space
        $prefix = "$work/$($shot.name)"
        $master = "$prefix-master.mp4"
        $segment = "$prefix-$variant.mp4"
        $filter = 'format=yuv420p'
        if ($variant -eq 'captions') {
            $labels = Get-Content -Raw -LiteralPath "$prefix-labels.json" | ConvertFrom-Json
            $caption = "fontfile='$font':fontsize=40:fontcolor=white:shadowcolor=black@0.65:shadowx=2:shadowy=3:y=h-112"
            if ($labels.still) {
                $filter += ",drawtext=${caption}:x=96:text='$($labels.still)',drawtext=${caption}:x=w/2+96:text='$($labels.moving)'"
            } else {
                $filter += ",drawtext=${caption}:x=96:text='$($labels.moving)'"
            }
        }
        $frames = $shot.seconds * $fps
        # A full intra refresh changes the texture of the crown for one frame. Put it at the cut.
        Encode @('-i',$master,'-vf',$filter,'-an','-c:v','libx264','-preset','fast','-profile:v','high',
                 '-level:v','5.2','-crf','13','-maxrate','150M','-bufsize','150M',
                 '-x264-params',"keyint=${frames}:scenecut=0:bframes=2:b-adapt=0:ipratio=1:pbratio=1:mbtree=0:aq-mode=1:aq-strength=0.4:qcomp=0.85",
                 '-field_order','progressive','-color_primaries','bt709','-color_trc','bt709','-colorspace','bt709',
                 '-color_range','tv','-movflags','+faststart',$segment)
        if ($variant -eq 'clean') {
            $movingFrames = if ($null -ne $shot.endSpeed) { [int]($shot.fadeSeconds * $fps) } else { $frames }
            Assert-Motion $segment $frames $movingFrames
        }
        "Encoded $($shot.name) $variant"
    }
    $shots | ForEach-Object { "file '$($_.name)-$variant.mp4'" } | Set-Content -LiteralPath $list -Encoding ASCII
    $suffix = if ($variant -eq 'clean') { '-clean' } else { '' }
    $file = "$output/$Name$suffix.mp4"
    Encode @('-f','concat','-safe','1','-i',$list,'-c','copy',
             '-bsf:v','h264_metadata=colour_primaries=1:transfer_characteristics=1:matrix_coefficients=1:video_full_range_flag=0',
             '-color_primaries','bt709','-color_trc','bt709','-colorspace','bt709','-color_range','tv',
             '-movflags','+faststart+write_colr',$file)
    $data = & $ffprobe -v error -show_streams -show_format -of json $file | ConvertFrom-Json
    $v = $data.streams[0]
    if ($LASTEXITCODE -or $data.streams.Count -ne 1 -or $v.codec_name -ne 'h264' -or $v.profile -ne 'High' -or
        $v.width -ne 3840 -or $v.height -ne 2160 -or $v.avg_frame_rate -ne '60/1' -or $v.nb_frames -ne ($duration * $fps) -or
        $v.pix_fmt -ne 'yuv420p' -or $v.color_range -ne 'tv' -or $v.color_space -ne 'bt709' -or
        $v.color_transfer -ne 'bt709' -or $v.color_primaries -ne 'bt709' -or $v.field_order -ne 'progressive' -or
        $v.has_b_frames -ne 2 -or [double]$data.format.duration -ne $duration) { throw "$file failed output validation" }
    $keys = & $ffprobe -v error -skip_frame nokey -select_streams v:0 -show_frames `
        -show_entries frame=best_effort_timestamp_time -of csv=p=0 $file
    $times = @($keys | Where-Object { $_ -match '^\d+\.\d+' } | ForEach-Object { [double](($_ -split ',')[0]) })
    $start = 0
    $expectedKeys = foreach ($shot in $shots) {
        $start
        $start += $shot.seconds
    }
    if ($LASTEXITCODE -or ($times -join ',') -ne ($expectedKeys -join ',')) {
        throw "$file has unexpected key frame times"
    }
    foreach ($shot in $shots) {
        Remove-Item -LiteralPath "$work/$($shot.name)-$variant.mp4"
    }
    "$file $($data.format.duration) s $($v.nb_frames) frames $($data.format.bit_rate) bit/s"
}
$firstFrame = 0
$sampleFrames = foreach ($shot in $shots) {
    $length = $shot.seconds * $fps
    $firstFrame
    ($firstFrame + [int]($length / 2))
    ($firstFrame + $length - 1)
    $firstFrame += $length
}
$pick = ($sampleFrames | ForEach-Object { "eq(n\,$_)"} ) -join '+'
$rows = [int][math]::Ceiling($sampleFrames.Count / 4.0)
Encode @('-i',"$output/$Name.mp4",'-vf',"select=$pick,scale=512:288:flags=lanczos,tile=4x$rows",
         '-frames:v','1',"$work/$Name-contact.png")
