# viewer/scripts/package_viewer.ps1 -Release takes a release build of scbridge.dll, whatever was staged before, and refuses
# a package with another one. In a scratch checkout with stand-ins for the engine and the library's build.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$scratch = Join-Path $root "out\codex\package-viewer-$PID"
$engine = Join-Path $scratch 'engine'
$library = 'plugins\SCBridgeImport\Source\ThirdParty\SCBridgeLib\lib\Win64'
function New-File($path, $text) {
    New-Item -ItemType Directory -Force (Split-Path $path) | Out-Null
    Set-Content -LiteralPath $path $text -Encoding Ascii
}
try {
    New-Item -ItemType Directory -Force "$scratch\viewer\scripts" | Out-Null
    Copy-Item "$root\viewer\scripts\package_viewer.ps1" "$scratch\viewer\scripts"
    New-File "$scratch\viewer\release\README.txt" 'readme @BUILD_YEAR@'
    New-File "$scratch\LICENSE" 'license'
    New-File "$scratch\scripts\build_ffi.ps1" ('param([switch]$Release, [switch]$NoHeaderWrite)' + "`n" +
        'Set-Content -LiteralPath "$PSScriptRoot\..\' + $library + '\scbridge.dll" $(if ($Release) { "release" } else { "debug" })')
    # The stand-in engine packages the staged library, or the old one when STALE is set.
    New-File "$engine\Engine\Build\BatchFiles\RunUAT.bat" (@(
        '@echo off', "set BIN=$scratch\package\Windows\SCViewer\Binaries\Win64", 'mkdir "%BIN%" 2>nul',
        "echo viewer> `"$scratch\package\Windows\SCViewer.exe`"", 'for %%f in (embree4 tbb12 tbbmalloc) do echo %%f> "%BIN%\%%f.dll"',
        "copy /y `"$scratch\$library\scbridge.dll`" `"%BIN%`" >nul", 'if defined STALE echo debug> "%BIN%\scbridge.dll"', 'exit /b 0') -join "`r`n")
    $package = { & "$scratch\viewer\scripts\package_viewer.ps1" -Release -Version 0.0.0 -Engine $engine -Out "$scratch\package" | Out-Null }

    New-File "$scratch\$library\scbridge.dll" 'debug'
    & $package
    $got = Get-Content -LiteralPath "$scratch\out\release\stage\SCViewer\SCViewer\Binaries\Win64\scbridge.dll"
    if ($got -cne 'release') { throw "The public package has the $got library" }

    $env:STALE = '1'
    $refused = $false
    try { & $package } catch { $refused = $_.Exception.Message -like 'The package has another scbridge.dll*' }
    if (-not $refused) { throw 'A package with an old library was accepted' }
} finally {
    Remove-Item Env:STALE -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $scratch -Recurse -Force
}
'PASS package viewer'
