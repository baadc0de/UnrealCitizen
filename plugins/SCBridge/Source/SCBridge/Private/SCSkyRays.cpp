// Sun and cloud god rays for FSCSky (docs/07-sky-and-weather.md sections 8 and 10):
// per-pixel SkyAtmosphere cloud shadows for kilometre-scale cloud shafts, thin ground-hugging volumetric fog for
// near-ship and open-hold sun beams, and subtle screen-space bloom for edge glow behind a low sun.
#include "SCSky.h"
#include "SCVolumetricFog.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/DirectionalLight.h"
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
    // Snow, Blizzard: use the existing atmosphere and ground fog.
    {true, 0.032f, 0.013f, 0.85f, 1.0f, 0.009f, 0.32f, 10000.f, 0.70f, 8.5f, 0.040f, 10.0f, 4.0f},
    {false, 0.045f, 0.035f, 0.72f, 1.0f, 0.18f, 0.05f, 40000.f, 0.16f, 2.5f, 0.f, 10.0f, 4.0f},
};

const FColor WarmSunBloomTint(255, 244, 224, 255);

template <typename T> struct TRaySetting
{
    TFunction<T()> Read;
    TFunction<void(T)> Write;
    T Before{};
    TOptional<T> Applied;

    T Base()
    {
        const T Current = Read();
        if (!Applied || Current != *Applied) Before = Current;
        return Before;
    }

    void Set(T Value, float Tolerance = 0.f)
    {
        const T Current = Read();
        if (!Applied || Current != *Applied) Before = Current;
        bool bSame = Current == Value;
        if constexpr (std::is_floating_point_v<T>) bSame = FMath::IsNearlyEqual(Current, Value, Tolerance);
        if (!bSame) Write(Value);
        Applied = Read();
    }

    void Restore() const
    {
        if (Applied && Read() == *Applied && Before != *Applied) Write(Before);
    }
};

template <typename C, typename P, typename T, typename S>
TRaySetting<T> Track(C* Component, T P::*Field, S Setter)
{
    return {[Component, Field] { return Component->*Field; },
        [Component, Setter](T Value) { (Component->*Setter)(Value); }};
}
} // namespace

class FSCRayAir
{
public:
    explicit FSCRayAir(USkyAtmosphereComponent* C)
        : Mie(Track(C, &USkyAtmosphereComponent::MieScatteringScale, &USkyAtmosphereComponent::SetMieScatteringScale)),
          Anisotropy(Track(C, &USkyAtmosphereComponent::MieAnisotropy, &USkyAtmosphereComponent::SetMieAnisotropy)),
          Component(C) {}
    void Restore() const
    {
        if (!Component.IsValid()) return;
        Mie.Restore();
        Anisotropy.Restore();
    }
    TRaySetting<float> Mie, Anisotropy;
private:
    TWeakObjectPtr<USkyAtmosphereComponent> Component;
};

class FSCRayLight
{
public:
    explicit FSCRayLight(UDirectionalLightComponent* C)
        : CloudAtmosphere{[C] { return C->CloudShadowOnAtmosphereStrength; },
              [C](float Value) { C->CloudShadowOnAtmosphereStrength = Value; C->MarkRenderStateDirty(); }},
          Scattering(Track(C, &ULightComponent::VolumetricScatteringIntensity, &ULightComponent::SetVolumetricScatteringIntensity)),
          Bloom{[C] { return bool(C->bEnableLightShaftBloom); }, [C](bool bValue) { C->SetEnableLightShaftBloom(bValue); }},
          Scale(Track(C, &ULightComponent::BloomScale, &ULightComponent::SetBloomScale)),
          Threshold(Track(C, &ULightComponent::BloomThreshold, &ULightComponent::SetBloomThreshold)),
          MaxBrightness(Track(C, &ULightComponent::BloomMaxBrightness, &ULightComponent::SetBloomMaxBrightness)),
          Tint(Track(C, &ULightComponent::BloomTint, &ULightComponent::SetBloomTint)), Component(C) {}
    void Restore() const
    {
        if (!Component.IsValid()) return;
        CloudAtmosphere.Restore();
        Scattering.Restore();
        Bloom.Restore();
        Scale.Restore();
        Threshold.Restore();
        MaxBrightness.Restore();
        Tint.Restore();
    }
    TRaySetting<float> CloudAtmosphere, Scattering;
    TRaySetting<bool> Bloom;
    TRaySetting<float> Scale, Threshold, MaxBrightness;
    TRaySetting<FColor> Tint;
private:
    TWeakObjectPtr<UDirectionalLightComponent> Component;
};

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
    const bool bBlizzardHaze = Weather == ESCSkyWeather::Blizzard && !bLow;
    if ((AboveHorizon <= 0.f && !bBlizzardHaze) || bClearNoon)
    {
        RemoveRays();
        return;
    }

    // 1. Air: Mie haze and cloud-shadow-on-atmosphere strength; per-pixel tracing at Default for Broken and Deck.
    const bool bWantPerPixelAir = Preset.bPerPixelAir && !bLow;
    if (bWantPerPixelAir) AirRayCVars = FSCAirRayCVars::Hold();
    else AirRayCVars.Reset();

    if (ASkyAtmosphere* AirActor = Air.Get())
    {
        if (!RayAir) RayAir = MakeShared<FSCRayAir>(AirActor->GetComponent());
        const float BaseMie = RayAir->Mie.Base();
        const float BaseAniso = RayAir->Anisotropy.Base();
        float TargetMie = BaseMie;
        float TargetAniso = BaseAniso;
        if (!bLow)
        {
            if (Weather == ESCSkyWeather::Clear)
            {
                TargetMie = FMath::Lerp(BaseMie, FMath::Max(BaseMie, Preset.MieLow), LowSun);
                TargetAniso = FMath::Lerp(BaseAniso, Preset.MieAnisotropy, LowSun);
            }
            else
            {
                const float PresetMie = FMath::Lerp(Preset.MieHigh, Preset.MieLow, LowAirBlend);
                TargetMie = FMath::Lerp(BaseMie, FMath::Max(BaseMie, PresetMie), AboveHorizon);
                TargetAniso = FMath::Lerp(BaseAniso, Preset.MieAnisotropy, AboveHorizon);
            }
        }
        RayAir->Mie.Set(TargetMie, 1e-5f);
        RayAir->Anisotropy.Set(TargetAniso, 1e-4f);
    }

    // Blizzard visibility holds through noon and night. Fair-weather mist follows the low sun.
    const float FogDensity = bLow ? 0.f : Preset.FogDensity * (bBlizzardHaze ? 1.f : LowSun);
    if (USCVolumetricFog* Host = World->GetSubsystem<USCVolumetricFog>())
    {
        TOptional<FSCVolumetricFogSky> SkyFog;
        if (FogDensity > 1e-5f)
            SkyFog = FSCVolumetricFogSky{Up * (-State.AltitudeM * 100.0), FogDensity, Preset.FogHeightFalloff,
                Preset.FogPhaseG, Preset.FogDistanceCm};
        Host->SetSky(SkyFog);
    }

    // 3. Sun properties: cloud shadow on atmosphere, volumetric scattering boost, subtle screen-space bloom edge glow.
    if (ADirectionalLight* LightActor = Sun.Get())
    {
        if (!RayLight) RayLight = MakeShared<FSCRayLight>(CastChecked<UDirectionalLightComponent>(LightActor->GetLightComponent()));
        RayLight->CloudAtmosphere.Set(Preset.CloudShadowAtm * AboveHorizon, 1e-3f);
        RayLight->Scattering.Set(FogDensity > 1e-5f ? Preset.SunVolumetricScattering : RayLight->Scattering.Base(), 1e-3f);

        const float BloomScale = Preset.BloomScale * LowSun;
        const bool bBloom = BloomScale > 1e-4f;
        RayLight->Bloom.Set(bBloom);
        if (bBloom)
        {
            RayLight->Scale.Set(BloomScale, 1e-4f);
            RayLight->Threshold.Set(Preset.BloomThreshold, 1e-3f);
            RayLight->MaxBrightness.Set(Preset.BloomMaxBrightness, 1e-3f);
            RayLight->Tint.Set(WarmSunBloomTint);
        }
    }
}

UExponentialHeightFogComponent* FSCSky::GetFog() const
{
    const UWorld* World = Installed.Get();
    const USCVolumetricFog* Host = World ? World->GetSubsystem<USCVolumetricFog>() : nullptr;
    return Host ? Host->GetSkyFog() : nullptr;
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
        if (USCVolumetricFog* Host = World->GetSubsystem<USCVolumetricFog>()) Host->SetSky({});
        if (RayLight) RayLight->Restore();
        if (RayAir) RayAir->Restore();
    }
    RayLight.Reset();
    RayAir.Reset();
    AirRayCVars.Reset();
}
