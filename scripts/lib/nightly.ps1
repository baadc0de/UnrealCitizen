# What a gate of scripts/nightly.ps1 calls that no other script has. Each gate runs in a PowerShell of its own, whose first lines set $root,
# $engine and $out (the folder of the run) and load this file. A gate fails by throwing or by its exit code.
. "$PSScriptRoot\editor.ps1"
$binaries = "$engine\Engine\Binaries\Win64"

function Invoke-Checked([scriptblock]$Call) {
    $global:LASTEXITCODE = 9009 # (what cannot be started sets none)
    & $Call
    if ($global:LASTEXITCODE -ne 0) { throw "exit $global:LASTEXITCODE`: $("$Call".Trim())" }
}

function Invoke-PlanetGate {
    $pieces = Join-Path $root 'out\planet\pieces'
    if (-not (Test-Path -LiteralPath (Join-Path $pieces 'sheets.json'))) {
        Invoke-Checked { & cargo run --locked --release -p uc-planet --example pieces -- $pieces }
    }
    $env:UC_PLANET_PIECES = $pieces
    Invoke-Checked { & scripts/test.ps1 -Profile archive -Package uc-planet -Test pin -Pass '--run-ignored only' }
}

function Build-Target([string]$Target, [string]$Project) {
    $of = @(if ($Project) { "-Project=$root\$Project" })
    Invoke-Checked { & "$engine\Engine\Build\BatchFiles\Build.bat" $Target Win64 Development @of -WaitMutex }
}

# The libraries that the editors link, and the engine's own targets.
function Build-Engine {
    foreach ($script in 'game\scripts\build_ucsim.ps1', 'scripts\build_ffi.ps1') { Invoke-Checked { & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$root\$script" -NoHeaderWrite } }
    foreach ($target in 'ShaderCompileWorker', 'UnrealEditor') { Build-Target $target }
}

# The engine in the shared checkout has to be the commit that this repository names, with no file changed and no source file added: another one's results say nothing about it.
function Assert-EngineAtPin {
    $ErrorActionPreference = 'Continue' # (git's exit code counts, not what it writes to its error stream)
    $pin = (Get-Content -Raw -LiteralPath "$root\scripts\engine_pin.json" | ConvertFrom-Json).commit
    $head = [string](Invoke-Checked { & git -C $engine rev-parse HEAD })
    if ($head -ne $pin) { throw "the engine is at $head, scripts/engine_pin.json names $pin" }
    $changed = @(Invoke-Checked { & git -C $engine status --porcelain --untracked-files=no })
    $changed += @(Invoke-Checked { & git -C $engine ls-files --others --exclude-standard -- '*.c' '*.cc' '*.cpp' '*.cxx' '*.ixx' '*.h' '*.hpp' '*.inl' '*.inc' '*.rc' '*.ispc' '*.isph' '*.proto' '*.cs' '*.usf' '*.ush' })
    if ($changed) { throw "$($changed.Count) files of the engine are changed or new (first: $($changed[0].Trim()))" }
    "engine $pin"
}

# The installed game has to be the version that this repository names: with another one, what the tests of its data say is about the game and not about our commits.
function Assert-GameAtPin {
    $archive = [string](Invoke-Checked { & cargo run -q --locked -p scbridge-ffi --example discover } | Select-Object -Last 1)
    $found = (Get-Content -Raw -LiteralPath (Join-Path (Split-Path $archive) 'build_manifest.id') | ConvertFrom-Json).Data
    $pin = (Get-Content -Raw -LiteralPath "$root\scripts\game_pin.json" | ConvertFrom-Json).version
    if ($found.Version -ne $pin) { throw "the installed game is $($found.Version) ($($found.Branch)), scripts/game_pin.json names $pin`: docs/development/game-update.md" }
    "game $pin"
}

# NVIDIA's plugins, which are in no repository, as this commit names them.
function Assert-Dlss {
    . "$root\scripts\lib\dlss.ps1"
    $problem = Get-DlssProblem $root
    if ($problem) { throw "$problem (scripts/install_dlss.ps1, in $root)" }
}

# An ordinary prep: what is up to date stays.
function Invoke-Prep([string]$Scenario) {
    $log = "$out\prep-$Scenario.editor.log"
    $run = Invoke-Editor -Editor "$binaries\UnrealEditor-Cmd.exe" -Log $log -TimeoutMin 180 -Arguments (@("$root\game\UnrealCitizen.uproject", '-run=SCPrepare', "-Scenario=$Scenario",
        '-AllowCommandletRendering', '-unattended', '-nosplash', "-abslog=$log") | ForEach-Object { Format-EditorArg $_ })
    $run.Text -split "`r?`n" -match 'SC_PREPARE'
    if ($run.ExitCode -ne 0 -or $run.Text -notmatch 'SC_PREPARE_DONE scenario=') { throw "prep of $Scenario failed: exit $($run.ExitCode), $log" }
}

# The one figure of the cost table that has a limit, which its row names (WP-F8 section 10 "Cost"). Without the row it was not measured.
function Assert-WalkerCost {
    $row = Select-String -LiteralPath "$out\cost.txt" -Pattern '^WALKER_TICK_COST_US .*p99 ([\d.]+), .*\(target ([\d.]+)\)' | Select-Object -First 1
    if (-not $row) { throw 'the cost of a walker was not measured' }
    $p99, $limit = $row.Matches[0].Groups[1..2] | ForEach-Object { [double]::Parse($_.Value, [Globalization.CultureInfo]::InvariantCulture) }
    if ($p99 -gt $limit) { throw "a walker costs $p99 us per tick (p99), the limit is $limit" }
    "a walker costs $p99 us per tick (p99), within $limit"
}

# General sim runs may omit prerequisites covered by a dedicated nightly scenario gate.
function Assert-SimWitness([string]$Folder) {
    $runs = @(Get-Content -Raw -LiteralPath "$Folder\summary.json" | ConvertFrom-Json | ForEach-Object { $_ })
    if ($runs.Count -ne 2) { throw "$($runs.Count) runs instead of 2" }
    $routed = (Import-PowerShellDataFile "$PSScriptRoot\prerequisite_exits.psd1").Entries | Where-Object { $_.Nightly }
    foreach ($run in $runs) {
        $unexpected = foreach ($message in $run.prerequisite_exits) {
            if ($message -and -not ($routed | Where-Object { $message -cmatch $_.Match })) { $message }
        }
        $lacks = @($run.groups_without_result) + @($unexpected) | Where-Object { $_ }
        if ($lacks) { throw "run $($run.run) did not check: $($lacks -join '; ')" }
    }
}

function Get-SimIdentityFilter([string]$Gate) {
    $entries = (Import-PowerShellDataFile "$PSScriptRoot\prerequisite_exits.psd1").Entries | Where-Object { $_.Nightly -ceq $Gate }
    if (-not $entries) { throw "No sim identity tests for $Gate" }
    $tests = foreach ($entry in $entries) {
        if ($entry.IdentityTests) {
            $entry.IdentityTests -split '\s+' | ForEach-Object { "UnrealCitizen.Sim.Identity.PIE.$_" }
        } else { $entry.Test }
    }
    ($tests | Sort-Object -Unique) -join '+'
}

function Invoke-SimIdentityGate([string]$Gate, [string]$Extra) {
    & "$root\scripts\ue_tests.ps1" -NoRebuild -Filter (Get-SimIdentityFilter $Gate) -Extra $Extra -RequireWitness -TimeoutMin 120 -Engine $engine
}

function Invoke-RuntimeMeshTests([switch]$StageOnly, [switch]$SkipStage) {
    $stage = "$out\runtime-mesh"
    # The Development game needs cooked shaders and a map. Stage loose files for this run.
    if (!$SkipStage) {
        Invoke-Checked {
            & "$engine\Engine\Build\BatchFiles\RunUAT.bat" BuildCookRun "-project=$root\viewer\SCViewer.uproject" -platform=Win64 -clientconfig=Development -cook -stage -skipzenstore -nocompileeditor -nodebuginfo -unattended `
                "-stagingdirectory=$stage" '-map=/Game/Maps/Viewer' '-AdditionalCookerOptions=-NoDefaultMaps -Cook.AllowLooseCookedPackageWriter=true'
        }
    }
    if ($StageOnly) { return }
    & "$root\scripts\ue_tests.ps1" -Project viewer -NoRebuild -Filter SCBridge.RuntimeMesh -RequireWitness -Engine $engine `
        -GameClient "$stage\Windows\SCViewer\Binaries\Win64\SCViewer.exe"
}

function Get-ViewerZip([string]$Out, [string]$Day) { Join-Path $Out "SCViewer-nightly-$Day-win64.zip" }

function Invoke-ViewerPackage {
    try {
        & "$root\viewer\scripts\package_viewer.ps1" -Release -Version "nightly-$day" -Out "$out\viewer-archive" -ReleaseDir $out -PrebuiltFfi:$prebuiltViewerFfi
    } finally {
        try { Remove-Folder "$out\viewer-archive" } finally { Remove-Folder "$out\stage" }
    }
}

function Measure-ViewerPicture([string]$Path) {
    Add-Type -AssemblyName System.Drawing
    $image = [Drawing.Bitmap]::new($Path)
    try {
        # Sample a 32 by 24 grid. Ignore isolated highlights, black edges and compression noise.
        $light = @(for ($y = 0; $y -lt 24; $y++) {
            for ($x = 0; $x -lt 32; $x++) {
                $pixel = $image.GetPixel([Math]::Floor(($x + 0.5) * $image.Width / 32), [Math]::Floor(($y + 0.5) * $image.Height / 24))
                (0.2126 * $pixel.R + 0.7152 * $pixel.G + 0.0722 * $pixel.B)
            }
        })
        [Array]::Sort($light)
        $low = $light[38]
        $high = $light[729]
        [pscustomobject]@{
            Good = $image.Width -ge 640 -and $image.Height -ge 360 -and $high -ge 24 -and ($high - $low) -ge 16
            Size = "$($image.Width)x$($image.Height)"
            P05 = [math]::Round($low, 1)
            P95 = [math]::Round($high, 1)
        }
    } finally { $image.Dispose() }
}

function Assert-ViewerRan([string]$Text) {
    if ($Text -match '(?im)fatal error|critical error|assertion failed|could not (?:find|load) (?:the )?module|(?:module|plugin)[^\r\n]*(?:not found|failed to load|could not be (?:found|loaded))|missing modules?') {
        throw 'Fatal error or missing module in viewer log'
    }
    if ($Text -notmatch 'VEHICLE_SPAWN idx=0 entity=DRAK_Cutlass_Black ok=1\b' -or
        $Text -notmatch 'AUTOMATION_DONE all_succeeded=1' -or $Text -notmatch 'SCRIPT_DONE ') {
        throw 'Shipping load or screenshot route did not finish'
    }
    if ($Text -match 'Missing master material') { throw 'Missing master material in viewer log' }
}

function Assert-ViewerLog([string]$Text) {
    Assert-ViewerRan $Text
    $ship = [regex]::Match($Text, 'VIEWER_LOAD result=ESCLoadPhase::Succeeded entity=DRAK_Cutlass_Black reused=0 [^\r\n]*export_cache_hit=0 tar_bytes=[1-9]\d*\b[^\r\n]*').Value
    if (-not $ship -or $Text -notmatch 'ENVIRONMENT_IMPORT [^\r\n]*\bmeshes=[1-9]' -or $Text -match 'ENVIRONMENT failed:') {
        throw 'Cold ship or default hangar import not witnessed'
    }
    foreach ($counter in 'assets', 'instances', 'live_static_meshes', 'live_mids') {
        if ($ship -notmatch "\b$counter=[1-9]\d*\b") { throw "Ship load has no positive $counter count" }
    }
    if ($Text -notmatch '(?m)^[^\r\n]*: RUNTIME_NANITE ' -or $Text -match '\bRUNTIME_NANITE_FALLBACK\b') {
        throw 'Runtime Nanite build missing or fell back'
    }
}

function Assert-OutdoorsLog([string]$Text) {
    Assert-ViewerRan $Text
    foreach ($witness in 'OUTDOORS entered mesh=1 material=1 ', 'SKY_CLOUDS installed weather=3', 'SKY_SHELTER installed ', 'PRECIP_CREATED drops=[1-9]\d* splashes=[1-9]') {
        if ($Text -notmatch $witness) { throw "Outdoors without its witness: $witness" }
    }
}

# Runs the unpacked Shipping viewer to its end. With $Loaded, notes which of the DLLs it has to bring along were loaded from its folder.
function Invoke-ShippingViewer([string]$Install, [string[]]$Argv, [string[]]$Needed = @(), [hashtable]$Loaded = @{}) {
    $startup = [Diagnostics.ProcessStartInfo]::new("$Install\SCViewer.exe", (($Argv | ForEach-Object { Format-EditorArg $_ }) -join ' '))
    $startup.WorkingDirectory = $Install
    $startup.UseShellExecute = $false
    $startup.EnvironmentVariables['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot"
    $startup.EnvironmentVariables.Remove('SC_DATA_P4K')
    $launcher = [Diagnostics.Process]::Start($startup)
    try {
        $shipping = $null
        $deadline = (Get-Date).AddMinutes(20)
        while (-not $launcher.WaitForExit(500)) {
            if ((Get-Date) -ge $deadline) { throw 'Shipping viewer timed out after 20 minutes' }
            if ($Loaded.Count -eq $Needed.Count) { continue }
            if (-not $shipping) {
                $child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($launcher.Id)" |
                    Where-Object { $_.ExecutablePath -like "$Install\SCViewer\Binaries\Win64\SCViewer*.exe" } | Select-Object -First 1
                if ($child) { $shipping = Get-Process -Id $child.ProcessId -ErrorAction SilentlyContinue }
            }
            if ($shipping -and -not $shipping.HasExited) {
                $shipping.Refresh() # The mesh builder can load dependencies after the first sample.
                foreach ($dll in $shipping.Modules) {
                    if ($dll.ModuleName -notin $Needed) { continue }
                    if (-not $dll.FileName.StartsWith("$Install\", [StringComparison]::OrdinalIgnoreCase)) { throw "Loaded outside the unpacked viewer: $($dll.FileName)" }
                    $Loaded[$dll.ModuleName] = $dll.FileName
                }
            }
        }
        if ($launcher.ExitCode -ne 0) { throw "Shipping viewer exit $($launcher.ExitCode)" }
    } finally {
        if (-not $launcher.HasExited) {
            $null = & "$env:SystemRoot\System32\taskkill.exe" /T /F /PID $launcher.Id
            $null = $launcher.WaitForExit(5000)
        }
    }
}

function Assert-ViewerPicture([string]$Path) {
    $measured = Measure-ViewerPicture $Path
    "VIEWER_PICTURE $([IO.Path]::GetFileName($Path)) $($measured.Size) luma_p05=$($measured.P05) luma_p95=$($measured.P95)"
    if (-not $measured.Good) { throw "Shipping screenshot is too small, dark or uniform: $([IO.Path]::GetFileName($Path))" }
}

function Invoke-ViewerCheck {
    $unpacked = "$out\viewer-unpacked"
    $null = New-Item -ItemType Directory -Path $unpacked
    $install = "$unpacked\SCViewer"
    $verify = "$install\verify"
    try {
        $zip = Get-ViewerZip $out $day
        Invoke-Checked { & "$env:SystemRoot\System32\tar.exe" -xf $zip -C $unpacked }
        $null = New-Item -ItemType Directory -Path $verify
        $common = @('-unattended', '-nosplash', '-muteaudio', '-nohdr', '-RenderOffScreen', '-windowed', '-ForceRes', '-ResX=1280', '-ResY=720',
            "-userdir=$verify\user", "-SCCacheDir=$verify\cache", '-SCLoad=DRAK_Cutlass_Black', '-SCCamera=orbit', "-SCShotDir=$verify", '-SCQuitAfterLoad')

        [IO.File]::WriteAllText("$verify\route.txt", "4 shot viewer-check 1`n")
        $needed = 'scbridge.dll', 'embree4.dll', 'tbb12.dll', 'tbbmalloc.dll'
        $loaded = @{}
        # A fresh user dir gets the archive hangar. -SCDefaults would select the procedural hangar.
        Invoke-ShippingViewer $install ($common + "-abslog=$verify\viewer-shipping.log", "-SCScript=$verify\route.txt", '-SCHold=15') $needed $loaded
        $missing = @($needed | Where-Object { -not $loaded.ContainsKey($_) })
        if ($missing) { throw "Packaged DLLs not witnessed: $($missing -join ', ')" }
        $loaded.Values | Sort-Object | ForEach-Object { "Loaded $_" }
        Assert-ViewerLog ([IO.File]::ReadAllText("$verify\viewer-shipping.log"))
        Assert-ViewerPicture "$verify\viewer-check.png"

        # The same ship from the cache, outdoors in the weather that uses every part of the sky.
        [IO.File]::WriteAllText("$verify\outdoors.txt", "20 shot viewer-outdoors 1`n")
        Invoke-ShippingViewer $install ($common + "-abslog=$verify\viewer-outdoors.log", "-SCScript=$verify\outdoors.txt", '-SCHold=30', '-SCEnvironment=outdoors', '-SCWeather=storm')
        Assert-OutdoorsLog ([IO.File]::ReadAllText("$verify\viewer-outdoors.log"))
        Assert-ViewerPicture "$verify\viewer-outdoors.png"
    } finally {
        try {
            foreach ($file in 'viewer-shipping.log', 'viewer-check.png', 'viewer-outdoors.log', 'viewer-outdoors.png') {
                if (Test-Path -LiteralPath "$verify\$file") { Copy-Item -LiteralPath "$verify\$file" -Destination $out }
            }
        } finally { Remove-Folder $unpacked }
    }
}

function Get-ViewerReleaseBlock([string[]]$Passed) {
    $required = 'engine', 'engine-last', 'viewer-editor', 'gpu-window', 'gpu-editor', 'gpu-sea', 'gpu-route', 'runtime-mesh', 'viewer-package', 'viewer-check', 'rust', 'ue-viewer'
    $missing = @($required | Where-Object { $_ -notin $Passed })
    if ($missing) { "requires passing gates $($missing -join ', ')" }
}

function Get-ViewerChangeTitles([string]$Root, [string]$Commit, [string]$Previous) {
    $ErrorActionPreference = 'Continue'
    $paths = 'viewer/', 'plugins/', 'vendor/', 'Cargo.toml', 'Cargo.lock', 'scripts/engine_pin.json',
        'crates/scbridge-ffi/', 'crates/scviewer-core/', 'crates/uc-pack/', 'crates/uc-rules/', 'crates/uc-world-walk/', 'crates/uc-core/', 'crates/uc-protocol/'
    $ref = if ($Previous) { "refs/tags/$Previous" } else { 'refs/tags/viewer-v0.1.1' }
    & git -C $Root merge-base --is-ancestor $ref $Commit 2>$null
    if ($LASTEXITCODE -eq 0) { $range = "$ref..$Commit"; $limit = 40 }
    elseif ($Previous) { throw "previous release tag $Previous is missing or is outside the tested history" }
    else { $range = $Commit; $limit = 20 }
    $encoding = [Console]::OutputEncoding
    try {
        [Console]::OutputEncoding = [Text.Encoding]::UTF8
        & git -C $Root -c i18n.logOutputEncoding=UTF-8 log "-$limit" --format=%s $range -- @paths
        if ($LASTEXITCODE -ne 0) { throw 'git could not read viewer changes' }
    } finally { [Console]::OutputEncoding = $encoding }
}

function New-ViewerReleaseNotes([string]$Notice, [string]$Day, [string[]]$Titles, [string]$Commit, [string]$Hash) {
    $homePage = 'https://github.com/baadc0de/UnrealCitizen'
    $lines = @($Notice, '',
        "This automatic build for $Day was tested by loading one ship and received less testing than the [stable release]($homePage/releases/latest).", '',
        "Unzip the Windows download and run SCViewer.exe. See the [user guide]($homePage/blob/main/docs/viewer/USER_GUIDE.md) for setup.", '',
        '## Viewer changes', '') + @($Titles | Select-Object -First 40 | ForEach-Object { "- $_" }) +
        @('', "Commit: ``$Commit``", "ZIP SHA-256: ``$Hash``", '')
    $lines -join "`n"
}

function Invoke-ViewerRelease([string[]]$Passed, [string]$Day, [string]$Commit, [string]$Root, [string]$Out, [string]$Zip,
                              [Parameter(Mandatory)]$Gh, [string]$Repo = 'baadc0de/UnrealCitizen') {
    $result = [pscustomobject]@{ Line = ''; Failed = $false }
    $blocked = Get-ViewerReleaseBlock $Passed
    if ($blocked) { $result.Line = "Viewer release: none, $blocked"; return $result }
    $tag = "nightly-$Day"
    $title = "SC Viewer nightly $Day"
    $api = "repos/$Repo"
    function Invoke-ReleaseGh([string[]]$Argv) {
        $ErrorActionPreference = 'Continue'
        $global:LASTEXITCODE = 9009
        $said = @(& $Gh @Argv 2>&1 | ForEach-Object { "$_" })
        if ($LASTEXITCODE -ne 0) {
            [IO.File]::AppendAllLines("$Out\viewer-release.log", [string[]]$said)
            $operation = if ($Argv[0] -eq 'release') { $Argv[0..1] -join ' ' } else { 'api' }
            $detail = $said | Where-Object { $_.Trim() } | Select-Object -First 1
            if ($detail) { $detail = ", $($detail.Substring(0, [Math]::Min(180, $detail.Length)))" }
            throw "gh $operation failed (exit $LASTEXITCODE$detail, see viewer-release.log)"
        }
        $said
    }
    function Get-NightlyReleaseRows {
        $rows = @(Invoke-ReleaseGh @('api', '--paginate', "$api/releases?per_page=100", '--jq',
            '.[] | [.id,.tag_name,.draft,.target_commitish] | @tsv'))
        foreach ($row in $rows) {
            $id, $name, $draft, $target = $row -split "`t", 4
            if ($id -match '^\d+$' -and $name -match '^nightly-\d{4}-\d{2}-\d{2}$') {
                [pscustomobject]@{ Id = $id; Tag = $name; Draft = $draft -eq 'true'; Target = $target }
            }
        }
    }
    function Get-TodayTag {
        Invoke-ReleaseGh @('api', "$api/git/matching-refs/tags/$tag", '--jq', '.[] | [.ref,.object.sha] | @tsv') |
            Where-Object { $_ -like "refs/tags/$tag`t*" }
    }
    try {
        if ($Commit -notmatch '^[0-9a-f]{40}$' -or $Day -notmatch '^\d{4}-\d{2}-\d{2}$') { throw 'expected a full commit and a release date' }
        $releases = @(Get-NightlyReleaseRows)
        if ((Get-TodayTag) -or ($releases | Where-Object Tag -eq $tag)) {
            $result.Line = "Viewer release: none, tag or release $tag already exists"
            return $result
        }
        $previous = $releases | Where-Object { -not $_.Draft } | Sort-Object Tag -Descending | Select-Object -First 1
        $titles = @(Get-ViewerChangeTitles $Root $Commit $previous.Tag)
        if (-not $titles) { $result.Line = 'Viewer release: none, no viewer changes'; return $result }
        $notice = ([IO.File]::ReadAllText("$Root\viewer\release\RELEASE_NOTES.md") -split '\r?\n\s*\r?\n', 2)[0]
        $hash = (Get-FileHash -LiteralPath $Zip -Algorithm SHA256 -ErrorAction Stop).Hash
        $notes = "$Out\viewer-release-notes.md"
        [IO.File]::WriteAllText($notes, (New-ViewerReleaseNotes $notice $Day $titles $Commit $hash))
        try {
            $url = Invoke-ReleaseGh @('release', 'create', $tag, $Zip, '--repo', $Repo, '--target', $Commit, '--prerelease',
                '--latest=false', '--title', $title, '--notes-file', $notes) | Where-Object { $_ -match '^https://\S+$' } | Select-Object -Last 1
            if (-not $url) { throw 'gh release create returned no release URL' }
        } catch {
            $failure = $_.Exception.Message
            # gh normally deletes its draft on upload/publish errors. Check for remnants after an ambiguous failure.
            try {
                $today = Get-NightlyReleaseRows | Where-Object Tag -eq $tag | Select-Object -First 1
                if ($today.Draft -and $today.Target -eq $Commit) {
                    $null = Invoke-ReleaseGh @('api', '--method', 'DELETE', "$api/releases/$($today.Id)")
                }
                if ((-not $today -or ($today.Draft -and $today.Target -eq $Commit)) -and
                    (Get-TodayTag) -eq "refs/tags/$tag`t$Commit") {
                    $null = Invoke-ReleaseGh @('api', '--method', 'DELETE', "$api/git/refs/tags/$tag")
                }
            } catch { $failure += ". Cleanup failed: $($_.Exception.Message)" }
            throw $failure
        }
        $result.Line = "Viewer release: $url"
    } catch {
        $result.Failed = $true
        $result.Line = "Viewer release: none, $($_.Exception.Message -replace '\s+', ' ')"
    }
    return $result
}

# The clearance scenario's ships do not spawn at rest on their gear (docs/work-packages/WP-F7, open). This passes when the contact gate refuses for that: its one test has these
# two errors, each once, and nothing else is wrong. When the gate passes, the finding is repaired, and this has to become a plain gate.
function Assert-ClearanceRefusal([string]$Vehicle, [int]$Environment, [string]$Offset) {
    $folder = "$out\clearance-$Vehicle-$Environment"
    $global:LASTEXITCODE = 0
    $refused = try { & "$root\scripts\contact_gate.ps1" -Scenario phase1_clearance -Vehicle $Vehicle -Environment $Environment -OutDir $folder | Out-Host; $global:LASTEXITCODE -ne 0 } catch { Write-Host "$_"; $true }
    if (-not $refused) { throw 'it is known to refuse, and it passes: make it a plain gate' }
    $run = Get-Content -Raw -LiteralPath "$folder\editor\summary.json" | ConvertFrom-Json
    $errors = @(Select-String -LiteralPath "$folder\editor\run1.log" -Pattern 'LogAutomationController: Error: (?!Test Completed\. )(.*)' | ForEach-Object { $_.Matches[0].Groups[1].Value })
    $known = "ship is $([regex]::Escape($Offset))\S{1,3} from its resting transform .*its spawn does not rest it on its gear", "^Expected 'an outcome per query' to be [1-9]\d*, but it was 0\."
    if ($run.exit -ne 0 -or $run.timed_out -or @($run.failed).Count -ne 1 -or $run.sessions_opened -ne $run.sessions_closed -or $run.prerequisite_exits -or $run.unknown_prerequisite_exits -or
        $run.groups_without_result -or $errors.Count -ne 2 -or @($known | Where-Object { @($errors -match $_).Count -ne 1 }).Count) { throw "it refuses, but not as it is known to: $($errors -join ' | ')" }
    $global:LASTEXITCODE = 0
    "refuses as known: $Offset degrees from rest"
}

# Automation tests that scripts/ue_tests.ps1 does not run: those that need the GPU (it runs with -nullrhi), and the engine fork's own. Each name has to
# have a result, and each result to be Success; a test that ended early for want of something is a failure here, because the caller gives it everything.
function Invoke-Tests([string]$Name, [string]$Project, [string[]]$Tests, [string[]]$Extra = @(), [string]$Exe = 'UnrealEditor-Cmd.exe') {
    $log = "$out\$Name.editor.log"
    $run = Invoke-Editor -Editor "$binaries\$Exe" -Log $log -TimeoutMin 45 -Arguments (@("$root\$Project", "-ExecCmds=Automation RunTests $($Tests -join '+')") + $Extra + @('-nosplash',
        '-unattended', '-nopause', '-nosound', '-TestExit=Automation Test Queue Empty', "-abslog=$log") | ForEach-Object { Format-EditorArg $_ })
    $results = @(Get-AutomationResults $run.Text)
    $results | ForEach-Object { "$($_.Result) $($_.Test)" }
    $silent = @($Tests | Where-Object { $name = $_.Trim('^', '$', '.'); -not ($results | Where-Object { $_.Test -eq $name -or $_.Test.StartsWith("$name.") }) })
    $early = Get-PrerequisiteExits -Text $run.Text -Engine $engine
    $early = @($early.Gates | ForEach-Object { $_.Message }) + @($early.Unknown)
    if ($run.ExitCode -ne 0 -or $silent -or $early -or ($results | Where-Object { $_.Result -ne 'Success' })) {
        throw "exit $($run.ExitCode); without a result: $($silent -join ', '); ended early: $($early -join ', '); $log"
    }
}

# The test passes without its two pictures when it finds no terrain level or no writer (scripts/lib/prerequisite_exits.psd1).
function Assert-TerrainViews {
    $said = Get-Content -Raw -LiteralPath "$out\terrain-view.editor.log"
    foreach ($view in 'wide', 'near') {
        $png = "$out\terrain-$view.png"
        if (-not (Test-Path -LiteralPath $png) -or $said -notmatch "UCTERRAIN view $view [^\r\n]* png=$([regex]::Escape($png)) ok=1") { throw "no picture of the terrain, $view`: $png" }
    }
}

# A route in the viewer (viewer/scripts/routes), which has to log these patterns in this order. The viewer stays open at a route's end: one that ends by itself has crashed.
function Invoke-Route([string]$Route, [string[]]$Extra, [string[]]$InOrder) {
    $log = "$out\route-$Route.viewer.log"
    $viewer = Start-Process -FilePath "$binaries\UnrealEditor.exe" -PassThru -WindowStyle Minimized -WorkingDirectory $root -ArgumentList (@("$root\viewer\SCViewer.uproject", '-game', '-windowed',
        '-resx=1920', '-resy=1080', '-nosplash', '-RenderOffScreen', '-unattended', '-nopause', '-SCDefaults', '-nohdr') + $Extra + @("-SCScript=$root\viewer\scripts\routes\$Route.txt",
        "-SCShotDir=$out\route-$Route", "-abslog=$log") | ForEach-Object { Format-EditorArg $_ })
    $null = $viewer.Handle
    $until = (Get-Date).AddMinutes(15)
    try { while (-not $viewer.HasExited -and (Get-Date) -lt $until -and -not ((Test-Path -LiteralPath $log) -and (Select-String -LiteralPath $log -Pattern 'SCRIPT_DONE' -Quiet))) { Start-Sleep 2 }; $crashed = $viewer.WaitForExit(10000) } # (it clears up after the route)
    finally { if (-not $viewer.HasExited) { $viewer.Kill(); $null = $viewer.WaitForExit(30000) } }
    $text = if (Test-Path -LiteralPath $log) { Get-Content -Raw -LiteralPath $log } else { '' }
    $text -split "`r?`n" -match 'SCRIPT_|VEHICLE_SPAWN|Error:'
    if ($crashed) { throw "the viewer ended by itself, exit $($viewer.ExitCode); $log" }
    if ($text -notmatch "(?s)$($InOrder -join '.*')") { throw "the route did not log, in this order: $($InOrder -join ' | '); $log" }
}

# (The exporter writes names that make a path longer than the 260 characters which Remove-Item knows.)
function Remove-Folder([string]$Path) { if ([IO.Directory]::Exists("\\?\$Path")) { [IO.Directory]::Delete("\\?\$Path", $true) } }

# A test with a ship as the exporter writes it today ($package in the test). It is some GB, and goes afterwards.
function Use-ExportedShip([string]$Entity, [scriptblock]$Test) {
    $package = "$out\export-$Entity"
    if (Test-Path -LiteralPath $package) { throw "$package is there already" }
    Invoke-Checked { & cargo build --locked -q -p scviewer-cli --bin scviewer --target-dir target }
    try {
        Invoke-Checked { & "$root\target\debug\scviewer.exe" decomposed $Entity $package } | Out-Host
        & $Test
    }
    finally { Remove-Folder $package }
}
