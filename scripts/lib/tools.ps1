# Resolves the Windows tools the Rust gate's tests launch (dot-sourced by scripts/test.ps1; docs/development/building.md).
#
# crates/scbridge-ffi/tests/shell.rs runs python3, which runs Git's bash, which runs rg and python3. By name, each of
# them depends on the launching shell's PATH: Windows puts a Store stub for python3 and the WSL launcher for bash in
# %LOCALAPPDATA%\Microsoft\WindowsApps (and bash.exe in System32), Git puts only Git\cmd on the machine PATH, and a
# process older than a PATH change (the Claude desktop app's PowerShell tool) does not see %USERPROFILE%\.local\bin.
# The gate must give the same answer from every shell, so it resolves each tool to a full path, refuses the stubs, and
# hands the paths to the test.
#
#   . "$PSScriptRoot\lib\tools.ps1"
#   $t = Get-CTestTools            # throws naming the missing tool and where it looked
#   $t.Python  $t.Rg  $t.Bash  $t.PathPrefix   (directories for the runner's PATH: python3, rg, Git's usr\bin)

function Test-StubPath([string]$Path) { $Path -match '\\WindowsApps\\|\\Windows\\System32\\|\\Windows\\SysWOW64\\' }

function Resolve-Tool([string]$Name) {
    $seen = @()
    # The process PATH first, then the PATH the registry holds now (a process started before a change misses it), then
    # where docs/development/building.md says the tools live.
    $dirs = @($env:PATH -split ';') +
            @([Environment]::GetEnvironmentVariable('PATH', 'User') -split ';') +
            @([Environment]::GetEnvironmentVariable('PATH', 'Machine') -split ';') +
            @((Join-Path $env:USERPROFILE '.local\bin'), (Join-Path $env:USERPROFILE '.cargo\bin'))
    foreach ($d in $dirs) {
        if (-not $d) { continue }
        $candidate = Join-Path ([Environment]::ExpandEnvironmentVariables($d)) "$Name.exe"
        if ($seen -contains $candidate) { continue }
        $seen += $candidate
        if ((Test-Path -LiteralPath $candidate -PathType Leaf) -and -not (Test-StubPath $candidate)) { return $candidate }
    }
    return $null
}

function Resolve-GitBash {
    # Git for Windows: <root>\cmd\git.exe, <root>\<mingw64|ucrt64>\libexec\git-core, <root>\usr\bin\bash.exe.
    $starts = @()
    $git = Resolve-Tool 'git'
    if ($git) { $starts += (Split-Path -Parent $git) }
    try { $exec = & git --exec-path 2>$null; if ($global:LASTEXITCODE -eq 0 -and $exec) { $starts += ($exec -replace '/', '\') } } catch {}
    foreach ($s in $starts) {
        $d = $s
        for ($i = 0; $i -lt 5 -and $d; $i++) {
            $candidate = Join-Path $d 'usr\bin\bash.exe'
            if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
            $d = Split-Path -Parent $d
        }
    }
    return $null
}

function Get-CTestTools {
    $python = Resolve-Tool 'python3'
    $rg = Resolve-Tool 'rg'
    $bash = Resolve-GitBash
    $missing = @()
    if (-not $python) { $missing += 'python3 (uv''s Python: `uv python install --default`, python3.exe in %USERPROFILE%\.local\bin)' }
    if (-not $rg) { $missing += 'rg (ripgrep, rg.exe in %USERPROFILE%\.local\bin)' }
    if (-not $bash) { $missing += 'Git''s bash.exe (Git for Windows: <Git>\usr\bin\bash.exe, found from git --exec-path)' }
    if ($missing) {
        throw "the scbridge-ffi C-runner test needs: $($missing -join '; '). Looked on the process PATH, the registry PATH and in %USERPROFILE%\.local\bin, refusing the stubs under WindowsApps and System32 (AGENTS.md ""Building"")."
    }
    # A real interpreter, not something that only has the name.
    $version = & $python -I -c 'import sys; print(sys.version_info[0])' 2>$null
    if ($global:LASTEXITCODE -ne 0 -or "$version".Trim() -ne '3') { throw "$python does not run as Python 3 (exit $global:LASTEXITCODE)" }
    [pscustomobject]@{
        Python = $python; Rg = $rg; Bash = $bash
        PathPrefix = (@((Split-Path -Parent $python), (Split-Path -Parent $rg), (Split-Path -Parent $bash)) | Select-Object -Unique) -join ';'
    }
}
