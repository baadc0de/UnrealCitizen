// Sun and cloud god rays for FSCSky (docs/07-sky-and-weather.md sections 8 and 10):
// per-pixel SkyAtmosphere cloud shadows for kilometre-scale cloud shafts, thin ground-hugging volumetric fog for
// near-ship and open-hold sun beams, and subtle screen-space bloom for edge glow behind a low sun.
#include "SCSky.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace
{
TAutoConsoleVariable<int32> CVarSkyRays(
    TEXT("sc.Sky.Rays"), 1,
    TEXT("Enable sun and cloud god rays in FSCSky (0 = off, diagnostics)."),
    ECVF_Default);

struct FRayPreset
{
    bool bPerPixelAir;
    float MieLow;
    float MieHigh;
    float MieAnisotropy;
    float CloudShadowAtm;
    float FogDensity;
    float FogHeightFalloff;
    float FogDistanceCm;
    float FogPhaseG;
    float SunVolumetricScattering;
    float BloomScale;
    float BloomThreshold;
    float BloomMaxBrightness;
};

// Clear, Broken, Deck, Storm. Clear has zero boost at noon (LowSun = 0). Storm keeps LUT sky to avoid bright rim
// noise along the overcast horizon cutoff while retaining damp ground mist.
constexpr FRayPreset Presets[] = {
    // Clear
    {false, 0.008f, 0.f, 0.83f, 0.f, 0.005f, 0.38f, 10000.f, 0.72f, 8.0f, 0.045f, 10.0f, 4.5f},
    // Broken
    {true, 0.028f, 0.011f, 0.85f, 1.0f, 0.009f, 0.35f, 10000.f, 0.72f, 9.0f, 0.050f, 10.0f, 4.5f},
    // Deck
    {true, 0.032f, 0.013f, 0.85f, 1.0f, 0.009f, 0.32f, 10000.f, 0.70f, 8.5f, 0.040f, 10.0f, 4.0f},
    // Storm (solid overcast: keeps cloud shadow on air at 1 so the deck darkens the air beneath it)
    {false, 0.005f, 0.004f, 0.80f, 1.0f, 0.004f, 0.30f, 10000.f, 0.65f, 2.5f, 0.f, 10.0f, 4.0f},
};

const FColor WarmSunBloomTint(255, 244, 224, 255);
constexpr float AnalyticalFogMinOpacity = 0.0001f; // Passes PassesHeightFogThresholds (> 1e-5) without adding a grey veil.
constexpr float AnalyticalFogCutoffCm = 1.0f;      // Disables analytical height fog beyond 1 cm; volumetric fog ignores it.
constexpr float FogNearFadeInCm = 150.f;
} // namespace

// Per-pixel atmosphere and cloud aerial perspective tracing while a sky draws cloud rays at Default quality.
class FSCAirRayCVars
{
public:
    static TSharedRef<FSCAirRayCVars> Hold()
    {
        static TWeakPtr<FSCAirRayCVars> Held;
        auto Instance = Held.Pin();
        if (!Instance) Held = Instance = MakeShared<FSCAirRayCVars>();
        return Instance.ToSharedRef();
    }

    FSCAirRayCVars()
    {
        Visit([](IConsoleVariable& C, float Value, bool bInt) {
            if (bInt) C.Set(int32(Value), ECVF_SetByTemp, Tag());
            else C.Set(Value, ECVF_SetByTemp, Tag());
        });
    }
    ~FSCAirRayCVars()
    {
        Visit([](IConsoleVariable& C, float, bool) { C.Unset(ECVF_SetByTemp, Tag()); });
    }
    UE_NONCOPYABLE(FSCAirRayCVars)

private:
    static FName Tag() { return TEXT("SCAirRays"); }
    template <typename F> static void Visit(F Apply)
    {
        const struct { const TCHAR* Name; float Value; bool bInt; } Settings[] = {
            {TEXT("r.SkyAtmosphere.FastSkyLUT"), 0.f, true},
            {TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.FastApplyOnOpaque"), 0.f, true},
            {TEXT("r.SkyAtmosphere.SampleCountMin"), 6.f, false},
            {TEXT("r.SkyAtmosphere.SampleCountMax"), 20.f, false},
            {TEXT("r.SkyAtmosphere.DistanceToSampleCountMax"), 20.f, false},
            {TEXT("r.VolumetricCloud.HighQualityAerialPerspective"), 1.f, true},
        };
        for (const auto& S : Settings)
            if (auto* C = IConsoleManager::Get().FindConsoleVariable(S.Name)) Apply(*C, S.Value, S.bInt);
    }
};

// Froxel grid and history for crisp near-ship volumetric shafts while thin ground mist is active.
class FSCFogRayCVars
{
public:
    static TSharedRef<FSCFogRayCVars> Hold()
    {
        static TWeakPtr<FSCFogRayCVars> Held;
        auto Instance = Held.Pin();
        if (!Instance) Held = Instance = MakeShared<FSCFogRayCVars>();
        return Instance.ToSharedRef();
    }

    FSCFogRayCVars()
    {
        Visit([](IConsoleVariable& C, float Value, bool bInt) {
            if (bInt) C.Set(int32(Value), ECVF_SetByTemp, Tag());
            else C.Set(Value, ECVF_SetByTemp, Tag());
        });
    }
    ~FSCFogRayCVars()
    {
        Visit([](IConsoleVariable& C, float, bool) { C.Unset(ECVF_SetByTemp, Tag()); });
    }
    UE_NONCOPYABLE(FSCFogRayCVars)

private:
    static FName Tag() { return TEXT("SCFogRays"); }
    template <typename F> static void Visit(F Apply)
    {
        const struct { const TCHAR* Name; float Value; bool bInt; } Settings[] = {
            {TEXT("r.VolumetricFog.GridPixelSize"), 8.f, true},
            {TEXT("r.VolumetricFog.GridSizeZ"), 64.f, true},
            {TEXT("r.VolumetricFog.HistoryWeight"), 0.9f, false},
            {TEXT("r.VolumetricFog.DepthDistributionScale"), 32.f, false},
        };
        for (const auto& S : Settings)
            if (auto* C = IConsoleManager::Get().FindConsoleVariable(S.Name)) Apply(*C, S.Value, S.bInt);
    }
};

void FSCSky::ApplyRays(const FSCSkyState& State)
{
    UWorld* World = Installed.Get();
    if (!World || World->bIsTearingDown) return;

    RayState = State;
    if (!RayToggleHandle.IsValid())
    {
        if (IConsoleVariable* Var = CVarSkyRays.AsVariable())
        {
            RayToggleHandle = Var->OnChangedDelegate().AddLambda([this](IConsoleVariable*) {
                UWorld* W = Installed.Get();
                if (!W || W->bIsTearingDown || !RayState.IsSet()) return;
                const FSCSkyState Copy = *RayState;
                ApplyRays(Copy);
            });
        }
    }

    if (!State.bOn || CVarSkyRays.GetValueOnGameThread() == 0)
    {
        RemoveRays();
        return;
    }

    // Decide on/off and strengths from the requested sun so sub-step moves to 0 deg or clear noon do not leave rays on.
    const FVector Up = State.Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    const FVector SunDir = State.ToSun.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    const double SunUp = FMath::Clamp(SunDir | Up, -1.0, 1.0);
    const float SunDeg = float(FMath::RadiansToDegrees(FMath::Asin(SunUp)));

    // Gone when the sun sets, strongest at low sun, off in clear noon light.
    const float AboveHorizon = FMath::SmoothStep(0.f, 2.5f, SunDeg);
    const float LowSun = AboveHorizon * (1.f - FMath::SmoothStep(18.f, 42.f, SunDeg));
    const float LowAirBlend = 1.f - FMath::SmoothStep(15.f, 45.f, SunDeg);

    const ESCSkyWeather Weather = State.Clouds.Weather;
    const bool bLow = State.Clouds.bLow;
    const FRayPreset& Preset = Presets[uint8(Weather)];

    const bool bClearNoon = Weather == ESCSkyWeather::Clear && LowSun <= 0.f;
    if (AboveHorizon <= 0.f || bClearNoon)
    {
        RemoveRays();
        return;
    }

    // Save the level's own atmosphere and sun settings once before modifying them.
    if (ASkyAtmosphere* AirActor = Air.Get(); AirActor && !bRayAirSaved)
    {
        USkyAtmosphereComponent* C = AirActor->GetComponent();
        BaseMieScatteringScale = C->MieScatteringScale;
        BaseMieAnisotropy = C->MieAnisotropy;
        bRayAirSaved = true;
        RestoreRayAir = [Weak = MakeWeakObjectPtr(C), Mie = BaseMieScatteringScale, Aniso = BaseMieAnisotropy] {
            if (USkyAtmosphereComponent* Saved = Weak.Get())
            {
                Saved->SetMieScatteringScale(Mie);
                Saved->SetMieAnisotropy(Aniso);
            }
        };
    }

    if (ADirectionalLight* LightActor = Sun.Get(); LightActor && !RestoreRayLight)
    {
        auto* C = CastChecked<UDirectionalLightComponent>(LightActor->GetLightComponent());
        BaseSunVolumetricScattering = C->VolumetricScatteringIntensity;
        RestoreRayLight = [Weak = MakeWeakObjectPtr(C), CloudAtm = C->CloudShadowOnAtmosphereStrength,
                           VSI = BaseSunVolumetricScattering, bBloom = bool(C->bEnableLightShaftBloom),
                           Scale = C->BloomScale, Threshold = C->BloomThreshold, MaxBright = C->BloomMaxBrightness,
                           Tint = C->BloomTint] {
            if (UDirectionalLightComponent* Saved = Weak.Get())
            {
                if (Saved->CloudShadowOnAtmosphereStrength != CloudAtm)
                {
                    Saved->CloudShadowOnAtmosphereStrength = CloudAtm;
                    Saved->MarkRenderStateDirty();
                }
                Saved->SetVolumetricScatteringIntensity(VSI);
                Saved->SetEnableLightShaftBloom(bBloom);
                Saved->SetBloomScale(Scale);
                Saved->SetBloomThreshold(Threshold);
                Saved->SetBloomMaxBrightness(MaxBright);
                Saved->SetBloomTint(Tint);
            }
        };
    }

    // 1. Air: Mie haze and cloud-shadow-on-atmosphere strength; per-pixel tracing at Default for Broken and Deck.
    const bool bWantPerPixelAir = Preset.bPerPixelAir && !bLow;
    if (bWantPerPixelAir) AirRayCVars = FSCAirRayCVars::Hold();
    else AirRayCVars.Reset();

    if (ASkyAtmosphere* AirActor = Air.Get())
    {
        USkyAtmosphereComponent* C = AirActor->GetComponent();
        float TargetMie = BaseMieScatteringScale;
        float TargetAniso = BaseMieAnisotropy;
        if (!bLow)
        {
            if (Weather == ESCSkyWeather::Clear)
            {
                TargetMie = FMath::Lerp(BaseMieScatteringScale, FMath::Max(BaseMieScatteringScale, Preset.MieLow), LowSun);
                TargetAniso = FMath::Lerp(BaseMieAnisotropy, Preset.MieAnisotropy, LowSun);
            }
            else
            {
                const float PresetMie = FMath::Lerp(Preset.MieHigh, Preset.MieLow, LowAirBlend);
                TargetMie = FMath::Lerp(BaseMieScatteringScale, FMath::Max(BaseMieScatteringScale, PresetMie), AboveHorizon);
                TargetAniso = FMath::Lerp(BaseMieAnisotropy, Preset.MieAnisotropy, AboveHorizon);
            }
        }
        if (!FMath::IsNearlyEqual(C->MieScatteringScale, TargetMie, 1e-5f)) C->SetMieScatteringScale(TargetMie);
        if (!FMath::IsNearlyEqual(C->MieAnisotropy, TargetAniso, 1e-4f)) C->SetMieAnisotropy(TargetAniso);
    }

    // 2. Thin ground volumetric fog (Default quality only, fading out with high sun).
    const float FogDensity = bLow ? 0.f : Preset.FogDensity * LowSun;
    if (FogDensity > 1e-5f)
    {
        FogRayCVars = FSCFogRayCVars::Hold();
        if (!Fog.IsValid())
        {
            FActorSpawnParameters Params;
            Params.ObjectFlags |= RF_Transient;
            Params.OverrideLevel = World->PersistentLevel;
            Fog = World->SpawnActor<AExponentialHeightFog>(Params);
            if (AExponentialHeightFog* FogActor = Fog.Get())
            {
                UExponentialHeightFogComponent* C = FogActor->GetComponent();
                C->bVisibleInRealTimeSkyCaptures = false;
                C->SetVolumetricFog(true);
                C->SetFogMaxOpacity(AnalyticalFogMinOpacity);
                C->SetFogCutoffDistance(AnalyticalFogCutoffCm);
                C->SetFogInscatteringColor(FLinearColor::Black);
                C->SetDirectionalInscatteringColor(FLinearColor::Black);
                C->SetSkyAtmosphereAmbientContributionColorScale(FLinearColor::Black);
                C->SetVolumetricFogAlbedo(FColor::White);
                C->SetVolumetricFogExtinctionScale(1.0f);
                C->SetVolumetricFogStartDistance(0.f);
                C->SetVolumetricFogNearFadeInDistance(FogNearFadeInCm);
            }
        }
        if (AExponentialHeightFog* FogActor = Fog.Get())
        {
            const FVector GroundOrigin = Up * (-State.AltitudeM * 100.0);
            if (!FogActor->GetActorLocation().Equals(GroundOrigin, 1.0)) FogActor->SetActorLocation(GroundOrigin);
            UExponentialHeightFogComponent* C = FogActor->GetComponent();
            if (!FMath::IsNearlyEqual(C->FogDensity, FogDensity, 1e-5f)) C->SetFogDensity(FogDensity);
            if (!FMath::IsNearlyEqual(C->FogHeightFalloff, Preset.FogHeightFalloff, 1e-4f)) C->SetFogHeightFalloff(Preset.FogHeightFalloff);
            if (!FMath::IsNearlyEqual(C->VolumetricFogScatteringDistribution, Preset.FogPhaseG, 1e-4f)) C->SetVolumetricFogScatteringDistribution(Preset.FogPhaseG);
            if (!FMath::IsNearlyEqual(C->VolumetricFogDistance, Preset.FogDistanceCm, 1.f)) C->SetVolumetricFogDistance(Preset.FogDistanceCm);
        }
    }
    else
    {
        if (Fog.IsValid() && !World->bIsTearingDown) Fog->Destroy();
        Fog.Reset();
        FogRayCVars.Reset();
    }

    // 3. Sun properties: cloud shadow on atmosphere, volumetric scattering boost, subtle screen-space bloom edge glow.
    if (ADirectionalLight* LightActor = Sun.Get())
    {
        auto* C = CastChecked<UDirectionalLightComponent>(LightActor->GetLightComponent());
        const float CloudAtm = Preset.CloudShadowAtm * AboveHorizon;
        if (!FMath::IsNearlyEqual(C->CloudShadowOnAtmosphereStrength, CloudAtm, 1e-3f))
        {
            C->CloudShadowOnAtmosphereStrength = CloudAtm;
            C->MarkRenderStateDirty();
        }
        const float VSI = FogDensity > 1e-5f ? Preset.SunVolumetricScattering : BaseSunVolumetricScattering;
        if (!FMath::IsNearlyEqual(C->VolumetricScatteringIntensity, VSI, 1e-3f)) C->SetVolumetricScatteringIntensity(VSI);

        const float BloomScale = Preset.BloomScale * LowSun;
        const bool bBloom = BloomScale > 1e-4f;
        if (bool(C->bEnableLightShaftBloom) != bBloom) C->SetEnableLightShaftBloom(bBloom);
        if (bBloom)
        {
            if (!FMath::IsNearlyEqual(C->BloomScale, BloomScale, 1e-4f)) C->SetBloomScale(BloomScale);
            if (!FMath::IsNearlyEqual(C->BloomThreshold, Preset.BloomThreshold, 1e-3f)) C->SetBloomThreshold(Preset.BloomThreshold);
            if (!FMath::IsNearlyEqual(C->BloomMaxBrightness, Preset.BloomMaxBrightness, 1e-3f)) C->SetBloomMaxBrightness(Preset.BloomMaxBrightness);
            if (C->BloomTint != WarmSunBloomTint) C->SetBloomTint(WarmSunBloomTint);
        }
    }
}

UExponentialHeightFogComponent* FSCSky::GetFog() const
{
    const AExponentialHeightFog* Actor = Fog.Get();
    return Actor ? Actor->GetComponent() : nullptr;
}

void FSCSky::RemoveRays(bool bLeaving)
{
    if (bLeaving)
    {
        if (RayToggleHandle.IsValid())
        {
            if (IConsoleVariable* Var = CVarSkyRays.AsVariable()) Var->OnChangedDelegate().Remove(RayToggleHandle);
            RayToggleHandle.Reset();
        }
        RayState.Reset();
    }
    if (UWorld* World = Installed.Get(); World && !World->bIsTearingDown)
    {
        if (Fog.IsValid()) Fog->Destroy();
        if (RestoreRayLight) RestoreRayLight();
        if (RestoreRayAir) RestoreRayAir();
    }
    RestoreRayLight = nullptr;
    RestoreRayAir = nullptr;
    bRayAirSaved = false;
    BaseMieScatteringScale = 0.f;
    BaseMieAnisotropy = 0.f;
    BaseSunVolumetricScattering = 1.f;
    Fog.Reset();
    AirRayCVars.Reset();
    FogRayCVars.Reset();
}
