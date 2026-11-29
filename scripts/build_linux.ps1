# Build and test the replay workspace in Arch. Only the bot report goes to stdout.
[CmdletBinding()]
param()

$workspace = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
& wsl.exe -d archlinux -u root --cd $workspace -- bash -lc 'exec bash scripts/build_linux.sh'
exit $LASTEXITCODE
