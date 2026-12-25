# NVIDIA's DLSS plugins as scripts/install_dlss.ps1 of this checkout installs them into plugins\NVIDIA. Git ignores that folder
# (NVIDIA's license does not allow committing it), and both projects compile it: a repair made there by hand, or a plugin that is
# not there at all, shows nowhere else. Dot-source this file.

# The digest of each plugin with the script's fixes in it. A change of the fixes changes them: the script then stops and names the new ones.
$dlssInstalled = [ordered]@{
    DLSS                = '8C952074076EB76A7B3EEB0EFA8426C09C976E05FD6EE85452233C394FA871B6'
    StreamlineNGXCommon = '3D2A575D6A7872D59E63F6E016AA7D0F15C0A80016227D9384E961F4CF681E9D'
}

# A plugin's digest: the SHA-256 of its files' list, one line "<path> <SHA-256>" each, ordered by path. What UnrealBuildTool
# makes in it is not part of it. A link in it is an error: UnrealBuildTool follows it, this does not, and the installer makes none.
function Get-PluginDigest([string]$Directory) {
    $top = (Get-Item -LiteralPath $Directory -ErrorAction Stop).FullName.Length + 1
    $entries = @(Get-Item -LiteralPath $Directory -Force) + @(Get-ChildItem -LiteralPath $Directory -Recurse -Force -ErrorAction Stop)
    $links = @($entries | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })
    if ($links) { throw "$($links[0].FullName) is a link" }
    $lines = [string[]]@($entries | Where-Object { -not $_.PSIsContainer -and $_.FullName.Substring($top) -notmatch '^(Binaries\\Win64|Intermediate)\\' } |
        ForEach-Object { '{0} {1}' -f $_.FullName.Substring($top).Replace('\', '/'), (Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName -ErrorAction Stop).Hash })
    [Array]::Sort($lines, [StringComparer]::Ordinal)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($lines -join "`n"))).Replace('-', '') } finally { $sha.Dispose() }
}

# Why plugins\NVIDIA of the checkout Root is not what the script installs, or ''.
function Get-DlssProblem([string]$Root) {
    $folder = Join-Path $Root 'plugins\NVIDIA'
    foreach ($plugin in $dlssInstalled.Keys) {
        if (-not (Test-Path -LiteralPath "$folder\$plugin\$plugin.uplugin")) { return "NVIDIA's $plugin is not installed, so nothing here built or ran with DLSS (scripts/install_dlss.ps1)" }
        try { $digest = Get-PluginDigest "$folder\$plugin" } catch { return "plugins/NVIDIA/$plugin cannot be read: $($_.Exception.Message)" }
        if ($digest -ne $dlssInstalled[$plugin]) { return "plugins/NVIDIA/$plugin is not what scripts/install_dlss.ps1 installs: a repair belongs into its fixes, where the other checkouts get it" }
    }
    $other = @(Get-ChildItem -LiteralPath $folder -Force | Where-Object { @($dlssInstalled.Keys) -notcontains $_.Name })
    if ($other) { return "plugins/NVIDIA holds $($other[0].Name), which git ignores and scripts/install_dlss.ps1 does not install" }
    return ''
}
