// WP-O1-4c-3a: the lights a vehicle carries at run time — their authored states and styles, shadows, look scales, the
// flashlight, gobo light functions, the container basis lights and audio hang from, verification and probes. Split from
// FSCLightImporter, which keeps what builds lights from a package (Build, LoadGobo), so the importer can leave the runtime
// module (SCBridgeImport, O1-4c-3).
#pragma once
#include "CoreMinimal.h"
class AActor;
class ASCVehicle;
class UWorld;
struct FSCImportedLightState;
class FJsonObject;
class ULightComponent;
enum class ESCLightIntensityScale : uint8 { Wall, FloorWash };
class SCBRIDGE_API FSCLights
{
public:
    /** Component tag prefix naming the entity an attached light rides (`parent_entity_id`, WP-P5). */
    static constexpr const TCHAR* RidesTagPrefix = TEXT("SCRides:");
    /** Whether every local light casts shadows (the look, D15: USCViewerSettings::bShadowAllLights): only while
     *  MegaLights shades the lights, which traces their shadows at a fixed cost. Without it (no hardware ray tracing:
     *  Basic lighting) each caster is a virtual shadow map, and a hangar has hundreds of lights. Pure. */
    static constexpr bool EveryLightCasts(bool bShadowAllLights, bool bMegaLightsActive) { return bShadowAllLights && bMegaLightsActive; }
    /** Whether a local light casts shadows: the authored casters always, the others when every light does. Pure. */
    static constexpr bool CastsShadow(bool bAuthoredCaster, bool bEveryLightCasts) { return bAuthoredCaster || bEveryLightCasts; }
    /** Console overrides of the two decisions below, for this session: never saved, and never written to the settings
     *  (`sc.Look.ShadowAll 2` sets both, for the fallback of before holistic review REND-7; `sc.Look.Confine` the second). */
    struct FPolicyOverride
    {
        TOptional<bool> EveryLightCasts;
        TOptional<bool> Confine;
    };
    static FPolicyOverride& PolicyOverride();
    /** The decision in effect: the override, else EveryLightCasts of the setting. The importer, RefreshShadows and Verify
     *  all cast by CastsShadow(authored, this). */
    static bool EveryLightCastsNow(bool bMegaLightsActive);
    /** Whether area-only lights are confined to their room's lighting channel (WP-L1) now: the override, else the
     *  setting (USCViewerSettings::bConfineLightsToRooms, off). The look confines nothing because every light is shadowed
     *  there. Without MegaLights the unauthored lights are not, and area-only lights then reach through walls; confinement
     *  is still not forced on there, because with per-component channels a ship's rooms lose the hangar's light and its
     *  canopy reads black from outside (PR #117 round 1; measured in viewer/README.md). */
    static bool ConfinesLightsNow();
    /** The light policy of the machine the vehicle now runs on (after every load; a prepared level saved the policy of the
     *  machine that prepared it): Vehicle->bMegaLightsActive, each local light's shadow (CastsShadow) and each light's
     *  lighting channels (FSCLightAreas::ConfineLights). */
    static void RefreshShadows(ASCVehicle* Vehicle);
    /** RefreshShadows for a given MegaLights state (the live one is SCLightJson::MegaLightsActive). Both mark the vehicle
     *  for FollowMegaLights' next reconciliation. */
    static void RefreshShadows(ASCVehicle* Vehicle, bool bMegaLightsActive);
    /** MegaLights can change after a load (console, a route's `r.MegaLights.Allowed 0`, Basic lighting switched at run
     *  time), and a vehicle can finish loading between two ticks (a load pumped by WaitForLoad) under a state the next
     *  tick no longer has. In World only: when the state differs from the one this world last saw, every vehicle of World
     *  whose policy was applied for the other state is refreshed; and every vehicle RefreshShadows marked since (each load
     *  does) is reconciled with the state, changed or not. Returns how many vehicles were refreshed. The viewer
     *  subsystem's tick calls FollowMegaLightsLive with its game world (PR #117 rounds 2 and 3). */
    static int32 FollowMegaLights(UWorld* World, bool bMegaLightsActive);
    /** Marks a vehicle whose policy was just applied (an import, RefreshShadows) for the next FollowMegaLights of its world. */
    static void NoteMegaLightsPolicy(ASCVehicle* Vehicle);
    static void FollowMegaLightsLive(UWorld* World);
    /** Put the light's authored state StateKey (`defaultState`, `auxiliaryState`, `emergencyState`, ...) on light Index of
     *  Vehicle->LightStates: intensity (StateCandela), colour and style. False when the light authors no such state. */
    static bool ApplyState(ASCVehicle* Vehicle, int32 Index, FName StateKey);
    /** State.AuthoredStates from its light record (State.Json): each authored state's intensity, colour and style, as
     *  ApplyState puts it on. The import calls it; a prepared level saves the result. */
    static void AuthorStates(FSCImportedLightState& State);
    static void TickStyles(ASCVehicle* Vehicle);
    static void ResumeStyles(ASCVehicle* Vehicle);
    /** Set one look adjustment on a package light, returning false for legacy components. */
    static bool SetIntensityScale(ASCVehicle* Vehicle, ULightComponent* Light, ESCLightIntensityScale Layer, float Scale);
    // UE candela for one light state. Packages with the authored light fields (bulb_radius_m, …) use the game
    // renderer's model (FSCStarEngine::PointCandela / PlanarCandela; viewer/verification/WP-U3b.md §13); older packages
    // keep the x1500 proxy.
    static double StateCandela(const TSharedPtr<FJsonObject>& Light, const TSharedPtr<FJsonObject>& State);
    /** Whether the game lights surfaces with the light at all. Not with `affectsObjects` off (`affects_objects`: fog lights and the
     *  sources of a glow or a lens flare; about a third of a ship's or hangar's lit lights) and not with a projector that has no
     *  texture (StarCitizen.exe 4.10.201.48085 sub_1408b5470, sub_146e13240). Packages without the field light everything. */
    static bool LightsSurfaces(const TSharedPtr<FJsonObject>& Light);
    static bool LightsFog(const TSharedPtr<FJsonObject>& Light);
    static void ApplyFog(ULightComponent& Light, const FSCImportedLightState& State, bool bMegaLightsActive);
    /** Beam length (m) of a focused projector (FSCStarEngine::BeamLength); 0 for every other light. */
    static double BeamLengthM(const TSharedPtr<FJsonObject>& Light);
    /**
     * The distance law of a point or projector light: candela / (max(d, BulbM) + OffsetM)^2, d in metres from its authored
     * position (the engine fork's bulb offset law). A focused projector's light point lies its beam length behind that position, inside
     * the fixture, where a traced shadow would never let it out; so the light stays at its lens and the law carries the length:
     * exact on the axis, and the square beam is narrower by the bulb's radius.
     */
    struct FDistanceLaw { double BulbM = 0, OffsetM = 0; };
    static FDistanceLaw DistanceLaw(const TSharedPtr<FJsonObject>& Light);
    // The component class Build creates for a light record; nullptr for the records it builds nothing for (the
    // ambient proxy, a light that lights no surface, a foreign transform basis, an unknown kind).
    static UClass* ComponentClass(const TSharedPtr<FJsonObject>& Light);
    // Fallback shadow rule (no MegaLights) of one scene instance: the upper-quartile attenuation radius (metres) of
    // its point, spot and area records.
    static double ShadowRadiusThreshold(const TArray<FString>& LightJson);
    // Whether the vehicle's light components are what Build makes of its manifest: order, state, the candela of the
    // intensity rule in candela units, shadow flags and gobo materials.
    static bool Verify(ASCVehicle* Vehicle);
    // Diagnostic: the Top local lights of World by unshadowed illuminance (lux at normal incidence, UE's photometric
    // model: candela / d^2, attenuation window, spot cone) at a world point, each with a visibility trace to the point.
    // ReceiverChannels (lighting-channel bits of the surface at Point; 0 = ignore channels) leaves out the lights
    // that cannot shade that surface and reports them as `gated`.
    static TArray<FString> Probe(const UWorld* World, const FVector& Point, const AActor* Ignore, int32 Top, uint8 ReceiverChannels = 0);
    // A game projector is its texture over a square frustum of half-angle FOV / 2 (TiledShading samples SpotTexArray at
    // the projected position with a border sampler) with no cone falloff. The engine fork's spot light shape (WP-E1 E1-3)
    // renders exactly that: Shape SquareFrustum with OuterConeAngle = FOV / 2 (UE's light function UVs then span the
    // square: LightFunctionScale stays uniform) and LightFunctionAddress Border (black outside the gobo). The half-FOV has
    // the client's limits (FSCStarEngine::MinHalfFovDeg, MaxHalfFovDeg), inside UE's 88.9 degrees. The game's near-depth cut (projDepthCutoff) is a focused projector's beam length:
    // nothing behind the lens is lit. With the light at its lens (DistanceLaw) that holds by itself, and ProjectorNearClip stays 0.
    static void MakeProjector(class USpotLightComponent* Spot, double HalfFovDeg);
    // The light-function material of a gobo: one M_SC_LightFunction instance per texture on the vehicle (the light function atlas
    // de-duplicates slots by material; a MID per light exhausts it). Null without a texture or the master material.
    static class UMaterialInterface* GoboLightFunction(ASCVehicle* Vehicle, class UTexture2D* Texture);
    // The game's personal light (an item's SCItemFlashlightParams split, FSCFlashlight) as UE spot-light settings: the light
    // model of every imported light (FSCStarEngine::PointCandela of the authored diffuseMult over the attenuation bulb, no
    // attenuation tweak; the bulb offset law; the forced range fade), radius = distance, the SRGB8 colour, and a projector
    // (MakeProjector) of half-angle fov / 2 whose gobo is the light cookie.
    struct FFlashlightSettings
    {
        double Candela = 0, RadiusCm = 0, BulbCm = 0, OffsetCm = 0, HalfFovDeg = 0, RangeFadeFraction = 0;
        FLinearColor Color = FLinearColor::White;
        bool bBulbOffset = false; // the bulb offset law applies (ULocalLightComponent::IsValidBulbOffsetAttenuation)
    };
    static FFlashlightSettings FlashlightSettings(const struct FSCFlashlight& Light);
    // Apply FlashlightSettings to a movable spot light; LightFunction is the cookie's (GoboLightFunction), null when unavailable.
    static void ApplyFlashlight(class USpotLightComponent* Spot, const struct FSCFlashlight& Light, class UMaterialInterface* LightFunction);
    // Container-local CryEngine vector (metres) -> the axes of the component its lights hang from (still metres).
    static FVector ContainerBasis(const FVector& Cry, bool bHelperFrame);
    /** Put light Index's style (its authored light style at the vehicle's style time) on its component. */
    static void ApplyStyle(ASCVehicle* Vehicle, int32 Index);
};
