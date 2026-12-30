# Record a shot list in the prepared valley through the shared viewer lock.
param(
    [Parameter(Mandatory)][string]$ValleyShots,
    [Parameter(Mandatory)][string]$Output,
    [ValidateSet('tree-wind-1080p60','valley-wind-1080p60')][string]$Name = 'tree-wind-1080p60',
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
if ($PreviewPath -and ($Probe -or $Resume)) { throw 'PreviewPath requires a fresh shot list' }
if ($EncodeOnly -and ($MasterOnly -or $Probe -or $PreviewPath)) { throw 'EncodeOnly requires completed masters' }
if ($Tag -notmatch '^[\w-]+$') { throw 'Use a tag with letters, digits, hyphens or underscores' }
$work = (New-Item -ItemType Directory -Force "$root/out/codex/tree-film-$Tag").FullName
$output = [IO.Path]::GetFullPath($Output)
$logName = "tree-film-$Tag.log"
$log = "$root/game/Saved/Logs/$logName"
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

$shots = Get-Content -Raw -LiteralPath $ValleyShots | ConvertFrom-Json
if (!$shots.Count -or ($shots | Where-Object { $_.name -notmatch '^[\w-]+$' -or
        $_.seconds -lt 1 -or [int]$_.seconds -ne $_.seconds -or $_.at.Count -ne 3 -or $_.look.Count -ne 3 -or
        $_.sun.Count -ne 2 -or $_.lens -lt 15 -or $_.lens -gt 120 -or
        ($null -ne $_.endSpeed -and ($_.fadeSeconds -le 0 -or $_.fadeSeconds -gt $_.seconds)) })) {
    throw 'Invalid valley shot name, duration, camera, sun or wind fade'
}
$duration = ($shots.seconds | Measure-Object -Sum).Sum
if (!$EncodeOnly) {
Check-Space
# The render target has its own native resolution. Use a smaller control viewport.
$viewer = Start-SCViewer -Game -Extra "-Scenario=valley_meadow -SCNoUI -SCDefaults -NoHDR" `
    -Port $Port -Log $logName -ShotDir $work -ResX 1280 -ResY 720
try {
    $ready = Invoke-SC /wait @{ until='scenario'; timeout_s=480 } -TimeoutSec 500
    if (!$ready.ok) { throw "Prepared valley did not load. $($ready.error)" }
    Console 'sc.PlantWind.Audit'
    if (Select-String -Quiet -LiteralPath $log -SimpleMatch 'skinning buffer reached max capacity') {
        throw 'The renderer dropped plant poses while loading the valley'
    }
    Console 'r.HDR.EnableHDROutput 0'
    Console 'r.DynamicRes.OperationMode 0'
    Console 'r.ScreenPercentage 100'
    Console 'r.VSync 0'
    Console 't.MaxFPS 0'
    Console 'r.MotionBlurQuality 0'
    foreach ($shot in $shots) {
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
        $request = @{
            path=$dir; frames=$frames; fps=$fps; width=1920; height=1080
            outputs=@('png8'); quality='picture'; timeout_s=3600
            setup=$setup; steps=$steps; fast_png=$true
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
                $encoder = Start-Encoder @('-f','image2pipe','-framerate',"$fps",'-vcodec','png','-i','pipe:0',
                    '-frames:v',"$frames",'-vf',$filter,'-an','-c:v','libx264','-preset','veryfast','-qp','8',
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
            if ((Select-String -Quiet -LiteralPath $log -SimpleMatch 'skinning buffer reached max capacity')) {
                throw 'The renderer dropped plant poses during the shot'
            }
            Console 't.MaxFPS 15'
            "$($shot.name) $frames native frames in $([math]::Round($result.render_s,1)) s"
            if ($encoder) {
                if ($sent -ne $frames) { throw "Sent $sent of $frames frames to the master encoder" }
                $encoder.StandardInput.Close()
                if (!$encoder.WaitForExit(60000) -or $encoder.ExitCode) { throw 'A shot encoder failed to finish' }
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
            @{ moving=$moving } | ConvertTo-Json -Compress | Set-Content -Encoding UTF8 $captionFile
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
            $caption = "fontfile='$font':fontsize=20:fontcolor=white:shadowcolor=black@0.65:shadowx=1:shadowy=2:y=h-56"
            $filter += ",drawtext=${caption}:x=48:text='$($labels.moving)'"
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
        $v.width -ne 1920 -or $v.height -ne 1080 -or $v.avg_frame_rate -ne '60/1' -or $v.nb_frames -ne ($duration * $fps) -or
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
