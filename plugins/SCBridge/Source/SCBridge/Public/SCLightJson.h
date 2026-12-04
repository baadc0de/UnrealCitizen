// WP-O1-4c-3a: the light records' JSON accessors and the MegaLights gate, shared by FSCLights and FSCLightImporter
// (defined in SCLights.cpp).
#pragma once
#include "CoreMinimal.h"
class FJsonObject;
namespace SCLightJson
{
using FLightJson = TSharedPtr<FJsonObject>;
SCBRIDGE_API FString LightString(const FLightJson& J, const TCHAR* K);
SCBRIDGE_API double LightNumber(const FLightJson& J, const TCHAR* K, double Default = 0);
SCBRIDGE_API FVector LightVector(const FLightJson& J, const TCHAR* K, FVector Default);
SCBRIDGE_API FQuat LightRotation(const FLightJson& J, const TCHAR* K);
SCBRIDGE_API FVector LightBasis(FVector V);
// Shadows follow the game: only lights authored `shadowParams.shadowCasting` cast them (2-4 per ship), with or without
// MegaLights. WP-U3b shadowed every light under MegaLights as a stand-in for the game's per-room light confinement;
// WP-L1 confines lights to their rooms with lighting channels instead (SCLightAreas), so the stand-in is gone.
// Packages without the authored field keep the radius-quartile rule.
SCBRIDGE_API bool ConsoleEnabled(const TCHAR* Name);
/** Whether MegaLights shades this machine's lights, by the engine fork's own gates (MegaLights::IsEnabled,
 *  MegaLightsRayTracing.cpp IsHardwareRayTracingSupported): MegaLights traces with inline ray tracing
 *  (CanUseInlineRayTracing), so a Win64 `RayTracingMode=Inline` run, which has no ray-generation shaders, has it; the
 *  fork has no software MegaLights. Per-view gates (the post-process volume's bMegaLights, a view without ray tracing, the
 *  Lumen path tracer taking direct lighting) are not machine state and are left out: the viewer's volume keeps MegaLights. */
struct FMegaLightsGate
{
    bool bRHI = false;              // not -nullrhi
    bool bEnableForProject = false; // r.MegaLights.EnableForProject
    bool bAllowed = false;          // r.MegaLights.Allowed (Basic lighting turns it off)
    bool bShaders = false;          // ShouldCompileMegaLightsShaders(platform)
    bool bRayTracing = false;       // IsRayTracingEnabled(platform)
    bool bHardwareRayTracing = false; // r.MegaLights.HardwareRayTracing
    bool bInlineRayTracing = false; // CanUseInlineRayTracing(platform): ray-generation shaders are not needed
    bool Active() const { return bRHI && bEnableForProject && bAllowed && bShaders && bRayTracing && bHardwareRayTracing && bInlineRayTracing; }
    SCBRIDGE_API static FMegaLightsGate Live();
};
SCBRIDGE_API bool MegaLightsActive();
// The authored light model is present when the exporter wrote the WP-R5b fields.
SCBRIDGE_API bool HasAuthoredModel(const FLightJson& J);
} // namespace SCLightJson
