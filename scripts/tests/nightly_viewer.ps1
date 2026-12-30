# A release runs against an injected gh in a throwaway checkout.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
. "$root\scripts\lib\nightly.ps1"
$scratch = "$root\out\codex\nightly-viewer-$PID"
$oldPath = $env:PATH
try {
    $null = New-Item -ItemType Directory -Force "$scratch\viewer\release"
    $env:PATH = "$scratch;$oldPath"
    $stub = {
        param([Parameter(ValueFromRemainingArguments)][string[]]$Argv)
        if ($Argv -match 'baadc0de' -or ($Argv -join ' ') -notmatch 'fixture/nightly') { throw 'Unexpected repository' }
        $global:LASTEXITCODE = 0
        $calls.Add(($Argv -join ' '))
        $tag = 'nightly-2026-12-30'
        if ($Argv[0] -eq 'api') {
            if ($Argv[1] -eq '--method') { return }
            if ($Argv -match '/matching-refs/') {
                if ($exists -or ($failCreate -and $calls -match '^release create')) { "refs/tags/$tag`t$commit" }
                return
            }
            if ($previous) { "1`t$previous`tfalse`t$base`thttps://example.invalid/previous" }
            if ($failCreate -and $calls -match '^release create') { "2`t$tag`ttrue`t$commit`thttps://example.invalid/draft" }
        } elseif ($Argv[0] -eq 'release' -and $Argv[1] -eq 'create') {
            foreach ($value in @('--prerelease', '--latest=false', '--target', $commit, $zip, $tag, 'SC Viewer nightly 2026-12-30')) {
                if ($value -notin $Argv) { throw "missing create argument: $value" }
            }
            if ($failCreate) { $global:LASTEXITCODE = 1; return }
            'https://example.invalid/new-release'
        } else { throw "Unexpected gh call: $Argv" }
    }
    $gh = "$scratch\gh.ps1"
    [IO.File]::WriteAllText($gh, $stub.ToString())
    # Bind the stand-in by absolute path as well as putting it first on PATH.
    function Invoke-FixtureRelease {
        Invoke-ViewerRelease $passed '2026-12-30' $commit $scratch $scratch $zip $gh 'fixture/nightly'
    }

    $calls = [Collections.Generic.List[string]]::new()
    $null = & git -C $scratch init -q
    Set-Content "$scratch\viewer\release\RELEASE_NOTES.md" "Verbatim notice.`n`nOld release notes."
    & git -C $scratch add viewer
    & git -C $scratch -c user.name=Fixture -c user.email=fixture@example.invalid commit -qm 'viewer change'
    $base = & git -C $scratch rev-parse HEAD
    $previous = $null
    $zip = "$scratch\SCViewer-nightly-2026-12-30-win64.zip"
    [IO.File]::WriteAllText($zip, 'asset')
    Set-Content "$scratch\other.txt" 'game change'
    & git -C $scratch add other.txt
    & git -C $scratch -c user.name=Fixture -c user.email=fixture@example.invalid commit -qm 'game change'
    $commit = & git -C $scratch rev-parse HEAD

    $passed = 'viewer-editor', 'gpu-window', 'gpu-editor', 'gpu-route', 'runtime-mesh', 'viewer-package', 'rust', 'ue-viewer'
    $release = Invoke-FixtureRelease
    if ($release.Line -notmatch 'viewer-check' -or $calls.Count) { throw 'A missing check must prevent all gh calls' }
    $passed += 'viewer-check'
    $exists = $true
    if ((Invoke-FixtureRelease).Line -notmatch 'tag.*exists') { throw 'An existing tag was accepted' }
    $exists = $false
    $previous = 'nightly-2026-12-29'
    & git -C $scratch update-ref "refs/tags/$previous" $base
    if ((Invoke-FixtureRelease).Line -notmatch 'no viewer changes' -or $calls -match '^release create') { throw 'Game-only changes caused a release' }
    $previous = $null
    $release = Invoke-FixtureRelease
    if ($release.Failed) { throw $release.Line }
    $notes = [IO.File]::ReadAllText("$scratch\viewer-release-notes.md")
    $hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
    if ($release.Failed -or $release.Line -ne 'Viewer release: https://example.invalid/new-release' -or
        -not $notes.StartsWith("Verbatim notice.`n`n") -or $notes -notmatch '(?m)^- viewer change$' -or
        $notes -match 'game change|Old release notes' -or $notes -notmatch $commit -or $notes -notmatch $hash) { throw 'Wrong release or notes' }

    $calls.Clear()
    $failCreate = $true
    $release = Invoke-FixtureRelease
    if (-not $release.Failed -or $release.Line -notmatch 'create failed' -or
        ($calls -notcontains 'api --method DELETE repos/fixture/nightly/releases/2') -or
        ($calls -notcontains 'api --method DELETE repos/fixture/nightly/git/refs/tags/nightly-2026-12-30')) { throw 'Failed publication did not clean up' }

    Add-Type -AssemblyName System.Drawing
    $image = [Drawing.Bitmap]::new(640, 360)
    $graphics = [Drawing.Graphics]::FromImage($image)
    try {
        $path = "$scratch\picture.png"
        $graphics.Clear([Drawing.Color]::Black)
        $image.Save($path, [Drawing.Imaging.ImageFormat]::Png)
        if ((Measure-ViewerPicture $path).Good) { throw 'A black picture passed' }
        $graphics.Clear([Drawing.Color]::White)
        $image.Save($path, [Drawing.Imaging.ImageFormat]::Png)
        if ((Measure-ViewerPicture $path).Good) { throw 'A solid white picture passed' }
        $graphics.FillRectangle([Drawing.Brushes]::Gray, 0, 0, 320, 360)
        $image.Save($path, [Drawing.Imaging.ImageFormat]::Png)
        if (-not (Measure-ViewerPicture $path).Good) { throw 'A varied picture failed' }
    } finally { $graphics.Dispose(); $image.Dispose() }
} finally {
    $env:PATH = $oldPath
    Remove-Item -LiteralPath $scratch -Recurse -Force
}
'PASS nightly viewer'
