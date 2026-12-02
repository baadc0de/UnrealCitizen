# Build and test the replay workspace in Arch. Only the bot report goes to stdout. Arguments go to uc-bot; an argument
# naming an existing Windows file is passed as its WSL path (build_linux.sh copies it into the Linux filesystem).
# -BotOnly skips the build's tests (a repeated bot run, UC_BOT_ONLY=1).
[CmdletBinding()]
param([switch]$BotOnly, [Parameter(ValueFromRemainingArguments)] [string[]]$BotArgs)

$workspace = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$linuxArgs = @(foreach ($a in $BotArgs) {
    if ($a -and (Test-Path -LiteralPath $a -PathType Leaf)) {
        (& wsl.exe -d archlinux -u root -- wslpath -a ((Resolve-Path -LiteralPath $a).Path)).Trim()
    } else { $a }
})
$only = if ($BotOnly) { '1' } else { '' }
& wsl.exe -d archlinux -u root --cd $workspace -- env "UC_BOT_ONLY=$only" bash -lc 'exec bash scripts/build_linux.sh "$@"' bash @linuxArgs
exit $LASTEXITCODE
