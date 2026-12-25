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
#
# Usage: powershell -File scripts/install_dlss.ps1 -Zip <path to ..._DLSS..._Plugin_vX.Y.Z.zip>
param([Parameter(Mandatory = $true)][string]$Zip)
$PSDefaultParameterValues['*:ErrorAction'] = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $repo 'plugins\NVIDIA'
$work = Join-Path ([IO.Path]::GetTempPath()) ('dlss-' + [guid]::NewGuid().ToString('N'))

Write-Host "Extracting $Zip"
Expand-Archive -LiteralPath $Zip -DestinationPath $work
New-Item -ItemType Directory -Force $dest | Out-Null
foreach ($plugin in 'DLSS', 'StreamlineNGXCommon') {
    $src = Join-Path $work "Plugins\$plugin"
    if (-not (Test-Path (Join-Path $src "$plugin.uplugin"))) { throw "$plugin not found in $Zip" }
    $target = Join-Path $dest $plugin
    if (Test-Path $target) { Remove-Item -LiteralPath $target -Recurse -Force }
    Copy-Item -LiteralPath $src -Destination $target -Recurse
    foreach ($stale in 'Binaries\Win64', 'Intermediate') {
        $p = Join-Path $target $stale
        if (Test-Path $p) { Remove-Item -LiteralPath $p -Recurse -Force }
    }
    Write-Host "Installed $plugin -> $target"
}
Remove-Item -LiteralPath $work -Recurse -Force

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
foreach ($f in $fixes) {
    $file = Join-Path $dest "DLSS\Source\$($f[0])"
    $text = [IO.File]::ReadAllText($file)
    $count = ([regex]::Matches($text, [regex]::Escape($f[1]))).Count
    if ($count -ne $f[3]) { throw "UE 6 fix: expected $($f[3]) x '$($f[1])' in $($f[0]), found $count" }
    $new = if ($text.Contains("`r`n")) { $f[2].Replace("`n", "`r`n") } else { $f[2] }
    [IO.File]::WriteAllText($file, $text.Replace($f[1], $new))
}
Write-Host "Applied $($fixes.Count) UE 6 fixes."

# The plugins declare the zip's engine version (5.8.0). An interactive editor asks whether to load them anyway; an
# unattended one (the cook of a packaged build) answers No and skips them, so their global shaders are not cooked and the
# packaged game, which loads them, stops at start ("Missing global shader FVelocityCombineCS"). Declare 6.0.
foreach ($plugin in 'DLSS', 'StreamlineNGXCommon') {
    $file = Join-Path $dest "$plugin\$plugin.uplugin"
    $text = [IO.File]::ReadAllText($file)
    $count = ([regex]::Matches($text, '"EngineVersion": "5\.8\.0"')).Count
    if ($count -ne 1) { throw "UE 6 fix: expected one EngineVersion 5.8.0 in $plugin.uplugin, found $count" }
    [IO.File]::WriteAllText($file, $text.Replace('"EngineVersion": "5.8.0"', '"EngineVersion": "6.0.0"'))
}
Write-Host "Declared UE 6.0 in DLSS.uplugin and StreamlineNGXCommon.uplugin. Build SCViewerEditor to compile the plugin."
