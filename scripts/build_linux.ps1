# Build and test the replay workspace in Arch. Only the bot report goes to stdout. Arguments go to uc-bot; an argument
# naming an existing Windows file is passed as its WSL path (build_linux.sh copies it into the Linux filesystem).
# -BotOnly skips the build's tests (a repeated bot run, UC_BOT_ONLY=1).
# -NoBot stops after build and tests (UC_NO_BOT=1): the determinism gate builds this side first and runs its bot
# later, beside the Windows one.
# -Redirect <prefix> starts the run beside another process instead of waiting for it: the bot's lines go to
# <prefix>.out (plain ASCII, which the redirection hands on unchanged), its errors to <prefix>.err, and the
# process comes back to the caller, who waits for it or kills it.
# (No parameter is positional: a named one that is not a switch would take the bot's first argument.)
[CmdletBinding(PositionalBinding = $false)]
param([switch]$BotOnly, [switch]$NoBot, [string]$Redirect, [Parameter(ValueFromRemainingArguments)] [string[]]$BotArgs)

$workspace = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$linuxArgs = @(foreach ($a in $BotArgs) {
    if ($a -and (Test-Path -LiteralPath $a -PathType Leaf)) {
        # C:\x\y -> /mnt/c/x/y (WSL's argument passing would eat the backslashes).
        $full = (Resolve-Path -LiteralPath $a).Path
        '/mnt/' + $full.Substring(0, 1).ToLowerInvariant() + ($full.Substring(2) -replace '\\', '/')
    } else { $a }
})
$only = if ($BotOnly) { '1' } else { '' }
$skip = if ($NoBot) { '1' } else { '' }
if ($Redirect) {
    # PS 5.1's Start-Process joins -ArgumentList itself and quotes nothing, so an argument with a space would be
    # split (none of them holds a quote): quote each one here.
    $arguments = (@('-d', 'archlinux', '-u', 'root', '--cd', $workspace, '-e', 'env', "UC_BOT_ONLY=$only", "UC_NO_BOT=$skip", 'bash', 'scripts/build_linux.sh') + $linuxArgs |
        ForEach-Object { if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ } }) -join ' '
    Start-Process -FilePath wsl.exe -ArgumentList $arguments -RedirectStandardOutput "$Redirect.out" -RedirectStandardError "$Redirect.err" -NoNewWindow -PassThru
    return
}
$global:LASTEXITCODE = 9009 # (what cannot be started sets none)
# -e executes without a shell string, so each argument arrives as it is (a shell string loses the quoting).
& wsl.exe -d archlinux -u root --cd $workspace -e env "UC_BOT_ONLY=$only" "UC_NO_BOT=$skip" bash scripts/build_linux.sh @linuxArgs
exit $global:LASTEXITCODE
