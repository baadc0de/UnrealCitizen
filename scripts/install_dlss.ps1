# Install NVIDIA's DLSS Unreal plugin into plugins/NVIDIA (gitignored: NVIDIA's license does not allow committing it)
# from the zip downloaded at https://developer.nvidia.com/rtx/dlss, and make it compile on the UE 6 fork (plan D24).
#
# Copies DLSS and its one dependency, StreamlineNGXCommon (the other plugins in the zip are not used), drops the
# prebuilt editor modules and intermediates (built for the zip's engine version; UBT rebuilds them) and keeps NVIDIA's
# runtime DLLs (Binaries/ThirdParty). NVIDIA has no release for UE 5.9 or later yet; its newest (8.7.2, UE 5.8) needs:
#   - its "UE 5.3 or later" checks to hold on 6.0 too (they ask for major version 5, so 6.0 took the oldest code);
#   - the upscaler's fork under its new name and the show flag at its new place;
#   - no overrides of the denoiser functions UE 6 removed;
#   - format arguments cast for the engine's compile-time format-string check (enum / int64 values passed to %d / %u).
# Each replacement must match exactly as often as stated or the script stops: a newer plugin may not need them, or may
# need others. The plugin is a project plugin: UBT compiles it against the engine the project builds with.
# Only 8.7.2 itself is taken: every file of the two plugins is checked by content. For another release go through the fixes
# below, then put its digests in (here and in scripts/lib/dlss.ps1).
# Everything is unpacked, checked and changed in a temporary directory first; plugins\NVIDIA is replaced, as one
# directory, only when that has succeeded. A zip that does not fit leaves it as it was. Plugins that were changed there by hand are not
# deleted but moved to out\install_dlss-replaced-<time>: git ignores plugins\NVIDIA, so nobody else has the change.
#
# Usage: powershell -ExecutionPolicy Bypass -File scripts/install_dlss.ps1 -Zip <path to ..._DLSS..._Plugin_vX.Y.Z.zip>
param([Parameter(Mandatory = $true)][string]$Zip)
# Every failure ends the script with exit code 1, a .NET exception too (PowerShell would print it and go on). No native
# program is called here, whose progress on stderr this setting would turn into errors.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\lib\dlss.ps1"
$repo = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $repo 'plugins\NVIDIA'
# (One name per checkout: a run that was killed leaves it, 2 GB, and the next one finds and removes it.)
$work = Join-Path ([IO.Path]::GetTempPath()) ('dlss-' + [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes($repo.ToLowerInvariant())), 0, 8).Replace('-', ''))

$plugins = @($dlssInstalled.Keys)
$staged = Join-Path $work 'Plugins'

# The replacement: plugins\NVIDIA is moved to $previous, then $incoming (its complete successor) to plugins\NVIDIA. Two
# renames, on the repository's drive, in the git-ignored out\: Unreal looks for plugins in every directory below plugins\,
# so a copy left there by a run that was killed would be found beside the installed one. Killed between the renames, a run
# leaves no NVIDIA plugin (never half of each version), and the next run, whatever its zip, first puts the old ones back.
$swap = Join-Path $repo 'out\install_dlss'
$incoming = Join-Path $swap 'incoming'
$previous = Join-Path $swap 'previous'
function Restore-Installed {
    if ((Test-Path -LiteralPath $previous) -and -not (Test-Path -LiteralPath $dest)) {
        [IO.Directory]::Move($previous, $dest)
        Write-Host "Put the installed plugins back: $dest"
    }
}
function Clear-Swap {
    # Called with a plugins\NVIDIA in place, or none ever installed. The backup gets another name before it is deleted: what
    # is called $previous is always whole, also after a deletion that was cut short.
    if (Test-Path -LiteralPath $previous) {
        $edited = @($plugins | Where-Object { Test-Path -LiteralPath "$previous\$_" } | Where-Object { try { (Get-PluginDigest "$previous\$_") -ne $dlssInstalled[$_] } catch { $true } })
        if ($edited) {
            $kept = "$swap-replaced-$(Get-Date -Format 'yyyyMMdd-HHmmss')"
            [IO.Directory]::Move($previous, $kept)
            Write-Host "The $($edited -join ' and ') that was installed is not this script's: changed by hand, or installed by another version of it. Kept in $kept. Delete it when nothing in it is needed"
        }
        else { [IO.Directory]::Move($previous, (Join-Path $swap ('old-' + [guid]::NewGuid().ToString('N')))) }
    }
    if (Test-Path -LiteralPath $swap) { Remove-Item -LiteralPath $swap -Recurse -Force }
}

# What the archive must hold: the files of 8.7.2, each at its place, without the prebuilt modules. The fixes read some of the
# sources only, and NGX's build rules pass a DLL that is not at its place over in silence: anything else could replace plugins
# that work with some that do not build, or that run without DLSS. (The digests with the fixes in: scripts/lib/dlss.ps1.)
$digests = @{
    DLSS                = 'D15B76BAEFB30D2827CBCAC9A8F0F2503F2D58E18F6D465446BC42294A5AA2E3'
    StreamlineNGXCommon = '193064CBB2322BB6C2759D5D171A833B3A3A60B7618616B52694988C02973574'
}

# The fixes: file relative to DLSS\Source, exact old text, new text, expected matches. "`n" stands for the file's line end.
$since3 = 'ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 3', '(ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 3)'
$fixes = @(
    # Version checks.
    @('DLSS\Private\DLSS.cpp', $since3[0], $since3[1], 2),
    @('DLSS\Private\DLSSUpscaler.cpp', $since3[0], $since3[1], 10),
    @('DLSS\Private\DLSSUpscaler.cpp', '#if ENGINE_MINOR_VERSION <= 2', '#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION <= 2', 1),
    @('DLSS\Private\DLSSUpscalerHistory.h', $since3[0], $since3[1], 3),
    @('DLSS\Private\DLSSUpscalerHistory.h', 'ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8', '(ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8)', 1),
    @('DLSS\Private\DLSSUpscalerPrivate.h', $since3[0], $since3[1], 4),
    @('DLSSUtility\Private\BiasCurrentColorPass.cpp', $since3[0], $since3[1], 3),
    @('DLSSUtility\Private\BiasCurrentColorPass.cpp', 'ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 2', '(ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 2)', 1),
    @('DLSSUtility\Private\GBufferResolvePass.cpp', $since3[0], $since3[1], 3),
    @('DLSSUtility\Private\GBufferResolvePass.cpp', '#if ENGINE_MAJOR_VERSION < 5 || ENGINE_MINOR_VERSION < 3', '#if ENGINE_MAJOR_VERSION < 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 3)', 1),
    @('DLSSUtility\Public\BiasCurrentColorPass.h', $since3[0], $since3[1], 2),
    @('DLSSUtility\Public\GBufferResolvePass.h', $since3[0], $since3[1], 2),
    @('DLSSUtility\Public\VelocityCombinePass.h', $since3[0], $since3[1], 1),
    # The upscaler interface and the show flags.
    @('DLSS\Private\DLSSUpscalerPrivate.h', 'virtual ITemporalUpscaler* Fork_GameThread(', 'virtual ITemporalUpscaler* Fork_AnyThread(', 1),
    @('DLSS\Private\DLSSUpscaler.cpp', 'FDLSSSceneViewFamilyUpscaler::Fork_GameThread(', 'FDLSSSceneViewFamilyUpscaler::Fork_AnyThread(', 1),
    @('DLSS\Private\DLSSUpscaler.cpp', 'ViewFamily.EngineShowFlags.AntiAliasing', 'ViewFamily.EngineShowFlags.As<FPostProcessShowFlags>().AntiAliasing', 1),
    @('DLSS\Private\DLSSUpscaler.cpp', '#include "ScenePrivate.h"', "#include `"ScenePrivate.h`"`n#include `"ShowFlags/PostProcessShowFlags.h`"", 1),
    # The denoiser functions UE 6 removed: their declarations, then their definitions (a guard opens before each and closes
    # before the next function).
    @('DLSS\Private\DLSSDenoiser.h', 'virtual FAmbientOcclusionOutputs DenoiseAmbientOcclusion(', "#if ENGINE_MAJOR_VERSION < 6`n`tvirtual FAmbientOcclusionOutputs DenoiseAmbientOcclusion(", 1),
    @('DLSS\Private\DLSSDenoiser.h', 'virtual FSSDSignalTextures DenoiseDiffuseIndirect(', "#endif`n`tvirtual FSSDSignalTextures DenoiseDiffuseIndirect(", 1),
    @('DLSS\Private\DLSSDenoiser.h', 'virtual FSSDSignalTextures DenoiseScreenSpaceDiffuseIndirect(', "#if ENGINE_MAJOR_VERSION < 6`n`tvirtual FSSDSignalTextures DenoiseScreenSpaceDiffuseIndirect(", 1),
    @('DLSS\Private\DLSSDenoiser.h', 'virtual FSSDSignalTextures DenoiseDiffuseIndirectHarmonic(', "#endif`n`tvirtual FSSDSignalTextures DenoiseDiffuseIndirectHarmonic(", 1),
    @('DLSS\Private\DLSSDenoiser.h', 'virtual FDiffuseIndirectOutputs DenoiseSkyLight(', "#if ENGINE_MAJOR_VERSION < 6`n`tvirtual FDiffuseIndirectOutputs DenoiseSkyLight(", 1),
    @('DLSS\Private\DLSSDenoiser.h', '#if (ENGINE_MAJOR_VERSION == 5) && (ENGINE_MINOR_VERSION < 4)', "#endif`n#if (ENGINE_MAJOR_VERSION == 5) && (ENGINE_MINOR_VERSION < 4)", 1),
    @('DLSS\Private\DLSSDenoiser.h', 'virtual bool SupportsScreenSpaceDiffuseIndirectDenoiser(', "#if ENGINE_MAJOR_VERSION < 6`n`tvirtual bool SupportsScreenSpaceDiffuseIndirectDenoiser(", 1),
    @('DLSS\Private\DLSSDenoiser.h', 'const IScreenSpaceDenoiser* GetWrappedDenoiser() const;', "#endif`n`tconst IScreenSpaceDenoiser* GetWrappedDenoiser() const;", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', 'IScreenSpaceDenoiser::FAmbientOcclusionOutputs FDLSSDenoiser::DenoiseAmbientOcclusion(', "#if ENGINE_MAJOR_VERSION < 6`nIScreenSpaceDenoiser::FAmbientOcclusionOutputs FDLSSDenoiser::DenoiseAmbientOcclusion(", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', 'FSSDSignalTextures FDLSSDenoiser::DenoiseDiffuseIndirect(', "#endif`nFSSDSignalTextures FDLSSDenoiser::DenoiseDiffuseIndirect(", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', 'FSSDSignalTextures FDLSSDenoiser::DenoiseScreenSpaceDiffuseIndirect(', "#if ENGINE_MAJOR_VERSION < 6`nFSSDSignalTextures FDLSSDenoiser::DenoiseScreenSpaceDiffuseIndirect(", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', 'FSSDSignalTextures FDLSSDenoiser::DenoiseDiffuseIndirectHarmonic(', "#endif`nFSSDSignalTextures FDLSSDenoiser::DenoiseDiffuseIndirectHarmonic(", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', 'IScreenSpaceDenoiser::FDiffuseIndirectOutputs FDLSSDenoiser::DenoiseSkyLight(', "#if ENGINE_MAJOR_VERSION < 6`nIScreenSpaceDenoiser::FDiffuseIndirectOutputs FDLSSDenoiser::DenoiseSkyLight(", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', '#if (ENGINE_MAJOR_VERSION == 5) && (ENGINE_MINOR_VERSION < 4)', "#endif`n#if (ENGINE_MAJOR_VERSION == 5) && (ENGINE_MINOR_VERSION < 4)", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', 'bool FDLSSDenoiser::SupportsScreenSpaceDiffuseIndirectDenoiser(', "#if ENGINE_MAJOR_VERSION < 6`nbool FDLSSDenoiser::SupportsScreenSpaceDiffuseIndirectDenoiser(", 1),
    @('DLSS\Private\DLSSDenoiser.cpp', 'const IScreenSpaceDenoiser* FDLSSDenoiser::GetWrappedDenoiser() const', "#endif`nconst IScreenSpaceDenoiser* FDLSSDenoiser::GetWrappedDenoiser() const", 1),
    # Format strings.
    @('DLSSBlueprint\Private\DLSSLibrary.cpp', 'with an invalid DLSSMode enum value (%d)', 'with an invalid DLSSMode enum value (%lld)', 2),
    @('DLSSBlueprint\Private\DLSSLibrary.cpp', 'InDLSSQualityMode from the higher level code"), InDLSSQualityMode);', 'InDLSSQualityMode from the higher level code"), int32(InDLSSQualityMode));', 1),
    @('DLSSBlueprint\Private\DLSSLibrary.cpp', 'QueryDLSSSRSupport() %u "), DLSSModule->QueryDLSSSRSupport());', 'QueryDLSSSRSupport() %u "), uint32(DLSSModule->QueryDLSSSRSupport()));', 1),
    @('DLSS\Private\DLSSUpscaler.cpp', 'TEXT("%u is not a valid Quality mode"), DLSSQualityMode);', 'TEXT("%u is not a valid Quality mode"), uint32(DLSSQualityMode));', 1),
    @('DLSS\Private\DLSSUpscaler.cpp', 'GetMaxUpsampleResolutionFraction(), DLSSQualityMode);', 'GetMaxUpsampleResolutionFraction(), int32(DLSSQualityMode));', 1),
    @('DLSS\Private\DLSSUpscaler.cpp', 'TEXT("%u is not a valid Quality mode"), Quality);', 'TEXT("%u is not a valid Quality mode"), uint32(Quality));', 4)
)
if ((Test-Path -LiteralPath $dest) -and ((Get-Item -LiteralPath $dest -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
    throw "$dest is a link: run the script of the checkout it leads to"
}
# One run at a time in a checkout, from its first look at the swap directory to its last. The file goes with the process
# that holds it, however that ends.
$null = New-Item -ItemType Directory -Force (Split-Path -Parent $swap)
try { $lock = New-Object IO.FileStream("$swap.lock", [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None, 1, [IO.FileOptions]::DeleteOnClose) }
catch { throw "another run of this script is at work in this checkout ($swap.lock): $($_.Exception.Message)" }
try {
    Restore-Installed
    foreach ($d in '.incoming', '.previous') {
        if (Test-Path -LiteralPath (Join-Path $dest $d)) {
            throw "$dest\$d was left by an interrupted run of an earlier version of this script. Unreal finds the plugins in it, and .previous can hold the only whole copy of those that were installed. Move it out of plugins\, run this script again, and delete it once the plugins are installed"
        }
    }
    # The directory is replaced as a whole. What it holds besides the two plugins, and links, which a copy or a deletion would follow, are for whoever put them there.
    if (Test-Path -LiteralPath $dest) {
        $odd = @(Get-ChildItem -LiteralPath $dest -Force | Where-Object { $_.Name -notin $plugins }) + @(Get-ChildItem -LiteralPath $dest -Recurse -Force -Attributes ReparsePoint)
        if ($odd) { throw "$dest holds more than $($plugins -join ' and '), or a link: $(($odd | ForEach-Object FullName | Sort-Object -Unique) -join ', '). Move that out of $dest first" }
    }
    Clear-Swap
    Write-Host "Extracting $Zip"
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
    Expand-Archive -LiteralPath $Zip -DestinationPath $work
    foreach ($plugin in $plugins) {
        if (-not (Test-Path -LiteralPath (Join-Path $staged "$plugin\$plugin.uplugin"))) { throw "$plugin not found in $Zip" }
        foreach ($stale in 'Binaries\Win64', 'Intermediate') {
            $p = Join-Path $staged "$plugin\$stale"
            if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Recurse -Force }
        }
    }
    foreach ($plugin in $plugins) {
        $digest = Get-PluginDigest (Join-Path $staged $plugin)
        if ($digest -ne $digests[$plugin]) { throw "$plugin in $Zip is not 8.7.2's: an incomplete or changed archive, or another release (its digest is $digest)" }
    }
    foreach ($f in $fixes) {
        $file = Join-Path $staged "DLSS\Source\$($f[0])"
        $text = [IO.File]::ReadAllText($file)
        $count = ([regex]::Matches($text, [regex]::Escape($f[1]))).Count
        if ($count -ne $f[3]) { throw "UE 6 fix: expected $($f[3]) x '$($f[1])' in $($f[0]), found $count" }
        $new = if ($text.Contains("`r`n")) { $f[2].Replace("`n", "`r`n") } else { $f[2] }
        [IO.File]::WriteAllText($file, $text.Replace($f[1], $new))
    }
    # The plugins declare the zip's engine version (5.8.0). An interactive editor asks whether to load them anyway; an
    # unattended one (the cook of a packaged build) answers No and skips them, so their global shaders are not cooked and
    # the packaged game, which loads them, stops at start ("Missing global shader FVelocityCombineCS"). Declare 6.0.
    foreach ($plugin in $plugins) {
        $file = Join-Path $staged "$plugin\$plugin.uplugin"
        $text = [IO.File]::ReadAllText($file)
        $count = ([regex]::Matches($text, '"EngineVersion": "5\.8\.0"')).Count
        if ($count -ne 1) { throw "UE 6 fix: expected one EngineVersion 5.8.0 in $plugin.uplugin, found $count" }
        [IO.File]::WriteAllText($file, $text.Replace('"EngineVersion": "5.8.0"', '"EngineVersion": "6.0.0"'))
    }
    # What the gates compare plugins\NVIDIA with (ue_tests.ps1 -Full) has to be what is installed here.
    foreach ($plugin in $plugins) {
        $digest = Get-PluginDigest (Join-Path $staged $plugin)
        if ($digest -ne $dlssInstalled[$plugin]) { throw "with the fixes of this script $plugin has the digest $digest, not the one in scripts/lib/dlss.ps1: when the fixes were changed, put it there" }
    }
    Write-Host "Applied $($fixes.Count) UE 6 fixes; declared UE 6.0 in both plugins."
    # The zip's file times are the day NVIDIA packed it. UBT compares times only, and keeps the objects of a project plugin
    # below the project (Intermediate\External), which this script does not touch: a source older than the last build would
    # keep the object of the version before.
    $now = Get-Date
    foreach ($f in Get-ChildItem -LiteralPath ($plugins | ForEach-Object { Join-Path $staged $_ }) -Recurse -File -Force) {
        $f.IsReadOnly = $false
        $f.LastWriteTime = $now
    }

    $null = New-Item -ItemType Directory -Force $incoming, (Split-Path -Parent $dest)
    foreach ($plugin in $plugins) { Copy-Item -LiteralPath (Join-Path $staged $plugin) -Destination $incoming -Recurse }
    if (Test-Path -LiteralPath $dest) {
        # A file held open makes the rename fail, with nothing changed. A loaded DLL does not: ask for each one.
        foreach ($dll in Get-ChildItem -LiteralPath $dest -Recurse -File -Force -Filter *.dll) {
            $readOnly = $dll.IsReadOnly
            try {
                if ($readOnly) { $dll.IsReadOnly = $false } # only to ask
                [IO.File]::Open($dll.FullName, 'Open', 'ReadWrite', 'None').Dispose()
            }
            catch { throw "$($dll.FullName) is in use: close the editor or game that runs with it. $($_.Exception.Message)" }
            finally { if ($readOnly) { $dll.IsReadOnly = $true } }
        }
        [IO.Directory]::Move($dest, $previous)
    }
    [IO.Directory]::Move($incoming, $dest)
    foreach ($plugin in $plugins) { Write-Host "Installed $plugin -> $(Join-Path $dest $plugin)" }
}
finally {
    # Also on Ctrl+C, which runs no catch block. What cannot be deleted is outside the plugin tree and left for the next run.
    try {
        Restore-Installed
        try { Clear-Swap } catch { Write-Warning "$swap could not be deleted: $($_.Exception.Message)" }
        if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction Continue }
    }
    finally { $lock.Dispose() }
}
Write-Host 'Build SCViewerEditor (and UnrealCitizenEditor) to compile the plugin.'
