# Build and test the replay workspace in Arch. Only the bot report goes to stdout. Arguments go to uc-bot; an argument
# naming an existing Windows file is passed as its WSL path (build_linux.sh copies it into the Linux filesystem).
# -BotOnly skips the build's tests (a repeated bot run, UC_BOT_ONLY=1).
[CmdletBinding()]
param([switch]$BotOnly, [Parameter(ValueFromRemainingArguments)] [string[]]$BotArgs)

$workspace = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$linuxArgs = @(foreach ($a in $BotArgs) {
    if ($a -and (Test-Path -LiteralPath $a -PathType Leaf)) {
        # C:\x\y -> /mnt/c/x/y (WSL's argument passing would eat the backslashes).
        $full = (Resolve-Path -LiteralPath $a).Path
        '/mnt/' + $full.Substring(0, 1).ToLowerInvariant() + ($full.Substring(2) -replace '\\', '/')
    } else { $a }
})
$only = if ($BotOnly) { '1' } else { '' }
# -e executes without a shell string, so each argument arrives as it is (a shell string loses the quoting).
$global:LASTEXITCODE = 9009 # (what cannot be started sets none)
& wsl.exe -d archlinux -u root --cd $workspace -e env "UC_BOT_ONLY=$only" bash scripts/build_linux.sh @linuxArgs
exit $global:LASTEXITCODE
