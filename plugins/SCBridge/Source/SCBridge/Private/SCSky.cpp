// FSCSky: takes over or makes the sun, the sky light and the air of a world, and sets them.
#include "SCSky.h"
#include "SCVehicle.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "SCViewerEngineFeatures.h"
#if !defined(SCVIEWER_ENGINE_PLANET_SUN) || SCVIEWER_ENGINE_PLANET_SUN < 1
#error "SCBridge needs the SCViewer fork of UE 6 (scripts/engine_pin.json) with the sun through the air (docs/07-sky-and-weather.md E1, E3): SCVIEWER_ENGINE_PLANET_SUN 1"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCSky, Log, All);

namespace
{
IConsoleVariable* AerialDepth()
{
    return IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkyAtmosphere.AerialPerspectiveLUT.Depth"));
}
const FName BodyAerialDepthTag(TEXT("SCSkyBody"));

/** The world's actor of a kind, one that is drawn before a hidden one. */
template <typename T, typename C> T* Find(UWorld& World, C Component)
{
    T* Hidden = nullptr;
    for (TActorIterator<T> It(&World); It; ++It)
    {
        if (!IsValid(*It)) continue;
        if (!It->IsHidden() && Component(*It)->GetVisibleFlag()) return *It;
        if (!Hidden) Hidden = *It;
    }
    return Hidden;
}
void Show(AActor* Actor, USceneComponent* Component, bool bShow)
{
    if (Actor->IsHidden() == bShow) Actor->SetActorHiddenInGame(!bShow);
    Component->SetVisibility(bShow);
}
}

/** The engine keeps the light of Lumen and of the sky's capture in a fixed range: up to EV 12 by default, and ground in the sun is about EV 15.
 *  Four stops more as long as a sky holds this, so that a hangar's picture stays as it is. */
class FSCStoredLight
{
public:
    static TSharedRef<FSCStoredLight> Hold()
    {
        static TWeakPtr<FSCStoredLight> Held; // one for all worlds: the setting is the process's
        TSharedPtr<FSCStoredLight> Now = Held.Pin();
        if (!Now) Held = Now = MakeShared<FSCStoredLight>();
        return Now.ToSharedRef();
    }
    // The priority that keeps one value for each tag: taking ours out leaves what everybody else has set.
    FSCStoredLight() { if (IConsoleVariable* Range = Find()) Range->Set(8.f, ECVF_SetByTemp, Tag()); }
    ~FSCStoredLight() { if (IConsoleVariable* Range = Find()) Range->Unset(ECVF_SetByTemp, Tag()); }
    UE_NONCOPYABLE(FSCStoredLight)

private:
    static IConsoleVariable* Find() { return IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.CachedLightingPreExposure")); }
    static FName Tag() { return TEXT("SCSky"); }
};

/** A process-wide lookup serves every body view, so it must reach the farthest active view. */
class FSCBodyAerialDepth
{
public:
    static TSharedRef<FSCBodyAerialDepth> Hold()
    {
        static TWeakPtr<FSCBodyAerialDepth> Held;
        TSharedPtr<FSCBodyAerialDepth> Now = Held.Pin();
        if (!Now) Held = Now = MakeShared<FSCBodyAerialDepth>();
        return Now.ToSharedRef();
    }

    FSCBodyAerialDepth()
    {
        if (const IConsoleVariable* Depth = AerialDepth()) BaselineKm = Depth->GetFloat();
    }

    void Set(const FSCSky& Sky, float HorizonKm)
    {
        const float RequestKm = BaselineKm > 0.f && HorizonKm > BaselineKm ? 8.f * FMath::CeilToFloat(HorizonKm / 8.f) : 0.f;
        if (Requests.FindRef(&Sky) == RequestKm) return;
        if (RequestKm > 0.f) Requests.Add(&Sky, RequestKm);
        else Requests.Remove(&Sky);

        float FarthestKm = 0.f;
        for (const auto& Entry : Requests) FarthestKm = FMath::Max(FarthestKm, Entry.Value);
        if (FarthestKm == AppliedKm) return;
        if (IConsoleVariable* Depth = AerialDepth())
        {
            if (FarthestKm > 0.f)
                Depth->Set(FarthestKm, EConsoleVariableFlags(ECVF_SetByTemp | ECVF_Set_ReplaceExistingTag), BodyAerialDepthTag);
            else
                Depth->Unset(ECVF_SetByTemp, BodyAerialDepthTag);
        }
        AppliedKm = FarthestKm;
    }

private:
    TMap<const FSCSky*, float> Requests;
    float BaselineKm = 0.f;
    float AppliedKm = 0.f;
};

void FSCSky::Install(UWorld& World)
{
    Install(World, nullptr);
}

void FSCSky::Install(UWorld& World, const FVector* BodyCamera)
{
    const bool bNewBodySky = BodyCamera != nullptr;
    if (Installed.Get() == &World && bBodySky == bNewBodySky && Sun.IsValid() && SkyLight.IsValid() && Air.IsValid()) return;
    Remove();
    Installed = &World;
    bBodySky = bNewBodySky;
    StoredLight = FSCStoredLight::Hold();
    // What is put back for an actor of the level: whether it was drawn and where it stood.
    auto Keep = [this](AActor* Actor, USceneComponent* Component) {
        PutBack.Add([A = MakeWeakObjectPtr(Actor), C = MakeWeakObjectPtr(Component), bHidden = Actor->IsHidden(), bVisible = Component->GetVisibleFlag(),
                     At = Actor->GetActorTransform()] {
            if (!A.IsValid() || !C.IsValid()) return;
            A->SetActorTransform(At);
            A->SetActorHiddenInGame(bHidden);
            C->SetVisibility(bVisible);
        });
    };
    auto Spawn = [this, &World]<typename T>(TWeakObjectPtr<T>& Out) {
        FActorSpawnParameters Params;
        Params.ObjectFlags |= RF_Transient;
        Params.OverrideLevel = World.PersistentLevel;
        Out = World.SpawnActor<T>(Params);
        if (Out.IsValid()) Made.Add(Out.Get());
    };

    if (!bBodySky) Sun = Find<ADirectionalLight>(World, [](ADirectionalLight* A) { return A->GetLightComponent(); });
    if (Sun.IsValid())
    {
        Keep(Sun.Get(), Sun->GetLightComponent());
        PutBack.Add([C = MakeWeakObjectPtr(Sun->GetLightComponent()), Channels = Sun->GetLightComponent()->LightingChannels] {
            if (!C.IsValid()) return;
            // A ship that came meanwhile found this sun in its rooms already: it stays there, as FSCLightAreas::Apply would have left it.
            bool bRooms = false;
            for (TActorIterator<ASCVehicle> It(C->GetWorld()); It; ++It) bRooms |= !It->LightRoomChannels.IsEmpty();
            C->SetLightingChannels(Channels.bChannel0, Channels.bChannel1 || bRooms, Channels.bChannel2 || bRooms);
        });
    }
    else
    {
        Spawn(Sun);
        if (Sun.IsValid())
        {
            Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
            Sun->GetLightComponent()->SetIntensity(SunLux);
            Sun->GetLightComponent()->SetCastShadows(true);
            UDirectionalLightComponent* C = CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());
            C->SetAtmosphereSunLight(true);
            if (bBodySky) C->bPerPixelAtmosphereTransmittance = true;
            C->SetAtmosphereSunDiskColorScale(FLinearColor(0.1f, 0.1f, 0.1f)); // the disc in the sky, not the light: its full glow shows rings
        }
    }
    // Ship rooms are drawn on channels of their own. A ship that loads opens them on the lights that are there (FSCLightAreas), not on
    // a sun that comes after it.
    if (Sun.IsValid()) Sun->GetLightComponent()->SetLightingChannels(true, true, true);

    if (!bBodySky) SkyLight = Find<ASkyLight>(World, [](ASkyLight* A) { return A->GetLightComponent(); });
    if (SkyLight.IsValid()) Keep(SkyLight.Get(), SkyLight->GetLightComponent());
    else
    {
        Spawn(SkyLight);
        if (SkyLight.IsValid())
        {
            USkyLightComponent* C = SkyLight->GetLightComponent();
            C->SetMobility(EComponentMobility::Movable);
            if (BodyCamera)
            {
                SkyLight->SetActorLocation(*BodyCamera);
                C->bLowerHemisphereIsBlack = false;
            }
        }
    }
    if (SkyLight.IsValid() && !SkyLight->GetLightComponent()->bRealTimeCapture)
    {
        // The engine captures sky and air again when they change, over a dozen frames. The strength it had was for another picture.
        USkyLightComponent* C = SkyLight->GetLightComponent();
        PutBack.Add([C = MakeWeakObjectPtr(C), Intensity = C->Intensity] {
            if (!C.IsValid()) return;
            C->SetIntensity(Intensity);
            C->SetRealTimeCapture(false);
        });
        C->SetIntensity(1);
        C->SetRealTimeCapture(true);
    }

    if (!bBodySky) Air = Find<ASkyAtmosphere>(World, [](ASkyAtmosphere* A) { return A->GetComponent(); });
    if (Air.IsValid())
    {
        Keep(Air.Get(), Air->GetComponent());
        PutBack.Add([C = MakeWeakObjectPtr(Air->GetComponent()), Mode = Air->GetComponent()->TransformMode,
                     Horizon = Air->GetComponent()->GroundHorizonHeight] {
            if (!C.IsValid()) return;
            C->TransformMode = Mode;
            C->SetGroundHorizonHeight(Horizon);
            C->MarkRenderStateDirty();
        });
    }
    else Spawn(Air);
    if (Air.IsValid())
    {
        Air->GetComponent()->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
        Air->GetComponent()->MarkRenderStateDirty();
    }
    UE_LOGF(LogSCSky, Display, "SKY installed world=%ls made=%d", *World.GetName(), Made.Num());
}

namespace
{
double SunAngle(const FVector& A, const FVector& B)
{
    return FMath::RadiansToDegrees(FMath::Atan2(FVector::CrossProduct(A, B).Length(), A | B));
}

bool ShadowTipNeedsUpdate(const FVector& Shown, const FVector& Wanted, const FVector& Up)
{
    const double FromUp = Shown | Up, ToUp = Wanted | Up;
    // No ground shadow below the horizon. Publish the crossing without projecting an infinite tip.
    if (FromUp <= 0.0 || ToUp <= 0.0) return (FromUp > 0.0) != (ToUp > 0.0);

    // Compare the two projected tips before dividing by their elevations. This covers heading as well as height.
    constexpr double TipBudgetM = 0.1;
    constexpr double CasterHeightM = 10.0;
    return (Wanted * FromUp - Shown * ToUp).Length() * CasterHeightM >= TipBudgetM * (FromUp * ToUp);
}
}

FVector FSCSunMotion::Update(const FVector& Direction, const FVector& Up, double TimeS)
{
    constexpr double StepDegrees = 0.1;
    constexpr double FastDegreesPerSecond = 0.2;
    // Wait a little longer than the last sample interval, including a 60 Hz clock sampled by a faster renderer.
    const double StopDelayS = FMath::Clamp(1.2 * SampleIntervalS, 0.020, 0.10);
    const double ElapsedS = TimeS - LastChangeS;
    if (!Shown || ElapsedS < 0.0)
    {
        Shown = Wanted = Direction;
        LastChangeS = TimeS;
        SampleIntervalS = 0.0;
        bStopped = false;
    }
    else if (Direction == Wanted)
    {
        if (ElapsedS >= StopDelayS)
        {
            Shown = Wanted;
            bStopped = true;
        }
    }
    else
    {
        // After a hold, measure the resumed movement against the previous cadence.
        const double IntervalS = bStopped && SampleIntervalS > 0.0 ? FMath::Min(ElapsedS, SampleIntervalS) : ElapsedS;
        const bool bFast = IntervalS > 0.0 && SunAngle(Wanted, Direction) > FastDegreesPerSecond * IntervalS;
        if (SunAngle(*Shown, Direction) >= StepDegrees - 1e-9 ||
            (bFast && ShadowTipNeedsUpdate(*Shown, Direction, Up)))
            Shown = Direction;
        Wanted = Direction;
        LastChangeS = TimeS;
        if (IntervalS > 0.0) SampleIntervalS = IntervalS;
        bStopped = false;
    }
    return *Shown;
}

FLinearColor FSCSky::ComputeSkyAmbient(const FSCSkyState& State, float SunIntensityLux, float SkyLightIntensity,
                                       const FLinearColor& SkyLightColor)
{
    if (!State.bOn || SunIntensityLux <= 0.f || SkyLightIntensity <= 0.f) return FLinearColor(0.f, 0.f, 0.f, 0.f);
    const FVector Up = State.Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    const FVector SunDir = State.ToSun.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    const float SunUp = float(FMath::Clamp(SunDir | Up, -1.0, 1.0));
    const float SunDeg = FMath::RadiansToDegrees(FMath::Asin(SunUp));
    // Strictly zero once civil twilight ends so night precipitation never glows.
    const float DayMask = FMath::SmoothStep(-4.0f, 2.5f, SunDeg);
    if (DayMask <= 0.f) return FLinearColor(0.f, 0.f, 0.f, 0.f);

    static constexpr float WeatherFactor[] = {1.0f, 0.72f, 0.42f, 0.22f, 0.42f, 0.29f};
    const float CloudScale = WeatherFactor[uint8(State.Clouds.Weather)];
    const float ElevScale = FMath::Lerp(0.035f, 1.0f, FMath::Pow(FMath::Clamp(SunUp, 0.f, 1.f), 0.72f));
    const float WarmBlend = 1.f - FMath::SmoothStep(1.5f, 14.0f, SunDeg);
    const FLinearColor CoolTint(0.88f, 0.93f, 1.00f, 1.f);
    const FLinearColor SunsetTint(1.06f, 0.76f, 0.74f, 1.f);
    const FLinearColor Tint = FMath::Lerp(CoolTint, SunsetTint, WarmBlend) * SkyLightColor;
    // Physical scene-linear sky radiance (cd/m2) matching SkyAtmosphere + cloud deck luminance.
    const float Lum = SunIntensityLux * 0.125f * SkyLightIntensity * CloudScale * ElevScale * DayMask;
    return FLinearColor(Tint.R * Lum, Tint.G * Lum, Tint.B * Lum, Lum);
}

void FSCSky::Apply(const FSCSkyState& State)
{
    if (bBodySky) return;
    if (ADirectionalLight* A = Sun.Get())
    {
        Show(A, A->GetLightComponent(), State.bOn);
        TurnSun(State.ToSun, State.Up);
    }
    if (ASkyLight* A = SkyLight.Get()) Show(A, A->GetLightComponent(), State.bOn);
    if (ASkyAtmosphere* A = Air.Get())
    {
        USkyAtmosphereComponent* C = A->GetComponent();
        Show(A, C, State.bOn);
        const double GroundM = FMath::IsFinite(State.GroundAboveBottomM) ? FMath::Max(0.0, State.GroundAboveBottomM) : 0.0;
        const double RadiusCm = double(C->BottomRadius) * 1e5 + (GroundM + State.AltitudeM) * 100;
        const FVector Centre = State.Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector) * -RadiusCm;
        if (!A->GetActorLocation().Equals(Centre, 0.01)) A->SetActorLocation(Centre);
        C->SetGroundHorizonHeight(float(GroundM * 1e-3));
    }
    ApplyClouds(State);
    ApplyRays(State);
    const float CurSunLux = Sun.IsValid() ? Sun->GetLightComponent()->Intensity : SunLux;
    const float CurSkyInt = SkyLight.IsValid() ? SkyLight->GetLightComponent()->Intensity : 1.f;
    const FLinearColor CurSkyCol = SkyLight.IsValid() ? SkyLight->GetLightComponent()->GetLightColor() : FLinearColor::White;
    CachedSkyAmbient = ComputeSkyAmbient(State, CurSunLux, CurSkyInt, CurSkyCol);
    ApplyRainShafts(State);
    // The sky drives the shelter height capture and precipitation field on behalf of active weather.
    if (UWorld* World = Installed.Get())
    {
        FSCSkyState WithAmbient = State;
        WithAmbient.Weather.SkyAmbient = CachedSkyAmbient;
        Shelter.Apply(*World, WithAmbient);
        Precip.Apply(*World, WithAmbient, &Shelter);
    }
}

void FSCSky::UpdateWeather(const FSCSkyWeatherState& Weather)
{
    if (UWorld* World = Installed.Get())
    {
        FSCSkyWeatherState WithAmbient = Weather;
        WithAmbient.SkyAmbient = CachedSkyAmbient;
        Shelter.UpdateWeather(*World, WithAmbient);
        Precip.UpdateWeather(*World, WithAmbient);
        UpdateRainShafts(WithAmbient);
    }
}

void FSCSky::UpdateView(const FVector& Position, bool bImmediateShelter)
{
    if (!bBodySky && RayState && TurnSun(RayState->ToSun, RayState->Up))
        ApplyClouds(*RayState);
    Shelter.UpdateView(Position, -1.0, bImmediateShelter);
    Precip.UpdateView(Position);
}

void FSCSky::InstallBody(UWorld& World, const FSCSkyBody& Body, const FVector& CameraCm)
{
    Install(World, &CameraCm);
    if (!BodyAerialDepth) BodyAerialDepth = FSCBodyAerialDepth::Hold();
    SetBody(Body);
    if (ASkyLight* A = SkyLight.Get(); A && A->GetActorLocation() != CameraCm) A->SetActorLocation(CameraCm);
}

void FSCSky::SetBody(const FSCSkyBody& Body)
{
    if (!bBodySky) return;
    if (ASkyAtmosphere* A = Air.Get())
    {
        USkyAtmosphereComponent* C = A->GetComponent();
        A->SetActorLocation(Body.CentreCm);
        C->SetBottomRadius(Body.BottomRadiusKm);
        C->SetGroundHorizonHeight(Body.GroundAboveBottomKm);
        C->SetAtmosphereHeight(Body.HeightKm);
        C->SetGroundAlbedo(Body.GroundAlbedo);
        C->SetRayleighScattering(Body.Rayleigh);
        C->SetRayleighExponentialDistribution(Body.RayleighHeightKm);
        C->SetRayleighScatteringScale(Body.bAirless ? 0.f : Body.RayleighScale);
        C->SetMieScattering(Body.Mie);
        C->SetMieExponentialDistribution(Body.MieHeightKm);
        C->SetMieScatteringScale(Body.bAirless ? 0.f : Body.MieScale);
        C->SetMieAbsorptionScale(Body.bAirless ? 0.f : Body.MieAbsorption);
        C->SetOtherAbsorptionScale(Body.bAirless ? 0.f : Body.OtherAbsorption);
        C->SetMultiScatteringFactor(Body.bAirless ? 0.f : 1.f);
        C->SetTransmittanceMinLightElevationAngle(90.f);
        C->SetAerialPerspectiveStartDepth(0.f);
    }
}

void FSCSky::ApplyBody(const FVector& CameraCm, const FVector& WantedSun, float Lux)
{
    if (!bBodySky) return;
    if (ASkyLight* A = SkyLight.Get(); A && A->GetActorLocation() != CameraCm) A->SetActorLocation(CameraCm);
    const FVector Up = Air.IsValid() ? (CameraCm - Air->GetActorLocation()).GetSafeNormal() : FVector::UpVector;
    TurnSun(WantedSun, Up);
    if (ADirectionalLight* A = Sun.Get(); A && A->GetLightComponent()->Intensity != Lux)
        A->GetLightComponent()->SetIntensity(Lux);
    if (const ASkyAtmosphere* A = Air.Get(); A && BodyAerialDepth)
    {
        const double RadiusKm = A->GetComponent()->BottomRadius;
        const double CameraRadiusKm = FVector::Distance(CameraCm, A->GetActorLocation()) * 1e-5;
        const double HorizonKm = FMath::Sqrt(FMath::Max(0.0, FMath::Square(CameraRadiusKm) - FMath::Square(RadiusKm)));
        BodyAerialDepth->Set(*this, float(HorizonKm));
    }
}

void FSCSky::ApplyBodyWeather(const FVector& CameraCm, const FVector& Up, const FSCSkyWeatherState& Weather)
{
    if (!bBodySky) return;
    if (UWorld* World = Installed.Get())
    {
        FSCSkyState State;
        State.bOn = true;
        State.Up = Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
        State.Weather = Weather;
        State.Clouds.Weather = Weather.RainIntensity > 0.001f ? ESCSkyWeather::Storm : ESCSkyWeather::Clear;
        if (const ADirectionalLight* SunActor = Sun.Get())
        {
            State.ToSun = -SunActor->GetActorForwardVector();
            const USkyLightComponent* Light = SkyLight.IsValid() ? SkyLight->GetLightComponent() : nullptr;
            State.Weather.SkyAmbient = ComputeSkyAmbient(State, SunActor->GetLightComponent()->Intensity,
                Light ? Light->Intensity : 0.f, Light ? Light->GetLightColor() : FLinearColor::White);
        }
        Shelter.Apply(*World, State);
        if (Weather.bNeedsShelter) Shelter.UpdateView(CameraCm);
    }
}

bool FSCSky::TurnSun(const FVector& WantedSun, const FVector& Up)
{
    if (ADirectionalLight* A = Sun.Get())
    {
        const FVector Wanted = WantedSun.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
        const auto Previous = SunMotion.GetShown();
        // Offline frames advance at their authored rate. Live measurements use wall time.
        const double Now = FApp::UseFixedTimeStep() ? FApp::GetCurrentTime() : FPlatformTime::Seconds();
        const FVector Next = SunMotion.Update(Wanted, Up.GetSafeNormal(), Now);
        if (Previous && Next == *Previous) return false;
        A->SetActorRotation((-Next).Rotation());
        return true;
    }
    return false;
}

void FSCSky::Remove()
{
    Precip.Remove();
    Shelter.Remove();
    RemoveRays(true);
    RemoveClouds();
    if (BodyAerialDepth)
    {
        BodyAerialDepth->Set(*this, 0.f);
        BodyAerialDepth.Reset();
    }
    const UWorld* World = Installed.Get();
    // A world that is going takes its actors along.
    if (World && !World->bIsTearingDown)
    {
        for (const TWeakObjectPtr<AActor>& A : Made)
            if (A.IsValid()) A->Destroy();
        for (int32 I = PutBack.Num() - 1; I >= 0; --I) PutBack[I]();
    }
    StoredLight.Reset();
    Made.Reset();
    PutBack.Reset();
    SunMotion = {};
    Installed.Reset();
    bBodySky = false;
    Sun.Reset();
    SkyLight.Reset();
    Air.Reset();
}
