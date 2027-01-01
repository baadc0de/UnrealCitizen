// FSCSkyShelter: snapped top-down orthographic sky-openness height capture, exterior/canopy M_SC_Glass
// capture-only depth proxies, MPC_SCWeather parameter push and the sc.Weather.ShelterView debug overlay (WP-Y6 PR 1).
#include "SCSkyShelter.h"
#include "SCDirt.h"
#include "SCLook.h"
#include "SCSkyPrecip.h"
#include "SCMaterialBuilder.h"
#include "SCMeshes.h"
#include "SCRigComponent.h"
#include "SCSky.h"
#include "SCVehicle.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneCaptureComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Math/RotationMatrix.h"
#include "ShowFlags/LightingShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCSkyShelter, Log, All);

namespace
{
TAutoConsoleVariable<int32> CVarShelterView(
    TEXT("sc.Weather.ShelterView"), 0,
    TEXT("Overlay the sky-openness shelter map over the scene (1 = sheltered red, open cyan; 0 = off)."),
    ECVF_Default);

TAutoConsoleVariable<int32> CVarShelterEveryFrame(
    TEXT("sc.Weather.ShelterCaptureEveryFrame"), 0,
    TEXT("Diagnostics only: force shelter depth capture every frame for ProfileGPU timing (0 = event-driven default)."),
    ECVF_Default);
TAutoConsoleVariable<int32> CVarCanopyRain(
    TEXT("sc.Weather.Canopy"), 1, TEXT("Draw rain on exposed canopy glass."), ECVF_Default);
TAutoConsoleVariable<float> CVarCanopyAirspeed(
    TEXT("sc.Weather.CanopyAirspeed"), -1.f,
    TEXT("Diagnostic canopy airspeed along the ship's forward axis, in m/s. Negative uses ship velocity."), ECVF_Default);

constexpr int32 CanopyRunDataIndex = 28;
constexpr int32 CanopyAxisDataIndex = 32;

// Scalar and vector names in MPC_SCWeather (shared across WP-Y6 PRs 1..4).
constexpr const TCHAR* ScalarNames[] = {
    TEXT("ShelterActive"), TEXT("ShelterInvWidth"), TEXT("ShelterTopOffset"), TEXT("ShelterSpan"), TEXT("ShelterBias"),
    TEXT("Wetness"), TEXT("Drying"), TEXT("RainIntensity"), TEXT("SnowAmount"), TEXT("SnowIntensity"), TEXT("WeatherTime"),
    TEXT("PuddleRoughnessFloor"), TEXT("CanopyWetness"),
};
constexpr const TCHAR* VectorNames[] = {
    TEXT("ShelterOriginHi"), TEXT("ShelterOriginLo"), TEXT("ShelterRight"), TEXT("ShelterForward"), TEXT("ShelterUp"),
    TEXT("WeatherWind"), TEXT("WeatherCamVel"), TEXT("WeatherSkyAmbient"),
};

// Session wetness override (sc.Weather.Wetness <0..1|auto>) and active shelter instances notified on change.
TOptional<float> GWetnessOverride;
TArray<FSCSkyShelter*> GActiveShelters;

int32 EffectiveReflectionQuality()
{
    const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.ReflectionQuality"));
    return Var ? Var->GetInt() : 3;
}

FAutoConsoleCommand GWetnessCmd(
    TEXT("sc.Weather.Wetness"),
    TEXT("sc.Weather.Wetness [0..1|auto]: show or force surface wetness in Outdoors (auto restores weather ramp)."),
    FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) {
        if (Args.IsValidIndex(0))
        {
            const FString& Arg = Args[0];
            if (Arg.Equals(TEXT("auto"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("off"), ESearchCase::IgnoreCase) ||
                Arg.Equals(TEXT("reset"), ESearchCase::IgnoreCase) || FCString::Atof(*Arg) < 0.f)
                FSCSkyShelter::SetWetnessOverride({});
            else
                FSCSkyShelter::SetWetnessOverride(FMath::Clamp(FCString::Atof(*Arg), 0.f, 1.f));
        }
        const float Effective = FSCSkyShelter::GetReportedWetness();
        const float Floor = FSCSkyShelter::ComputePuddleRoughnessFloor(EffectiveReflectionQuality(), false);
        const FString OverrideStr = GWetnessOverride.IsSet() ? FString::Printf(TEXT("%.3f"), *GWetnessOverride) : TEXT("auto");
        UE_LOGF(LogSCSkyShelter, Display, "WEATHER_WETNESS wetness=%.3f override=%ls reflection_quality=%d puddle_floor=%.3f",
                Effective, *OverrideStr, EffectiveReflectionQuality(), Floor);
    }));

// Game-thread list of live canopy depth proxies so other scene captures exclude them in O(proxies).
TArray<TWeakObjectPtr<UPrimitiveComponent>> GLiveShelterProxies;

void RegisterShelterProxy(UPrimitiveComponent* Proxy)
{
    GLiveShelterProxies.RemoveAllSwap([](const TWeakObjectPtr<UPrimitiveComponent>& P) { return !P.IsValid(); });
    if (Proxy) GLiveShelterProxies.AddUnique(Proxy);
}

void UnregisterShelterProxy(UPrimitiveComponent* Proxy)
{
    GLiveShelterProxies.RemoveAllSwap([Proxy](const TWeakObjectPtr<UPrimitiveComponent>& P) { return !P.IsValid() || P.Get() == Proxy; });
}

UMaterialParameterCollection* LoadWeatherMpc()
{
    return LoadObject<UMaterialParameterCollection>(nullptr, FSCSkyShelter::MpcPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

UTextureRenderTarget2D* LoadShelterRenderTarget()
{
    return LoadObject<UTextureRenderTarget2D>(nullptr, FSCSkyShelter::RenderTargetPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

UMaterialInterface* LoadShelterDebugMaterial()
{
    return LoadObject<UMaterialInterface>(nullptr, FSCSkyShelter::DebugMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

uint64 HashCombine64(uint64 A, uint64 B)
{
    A ^= B + 0x9e3779b97f4a7c15ULL + (A << 6) + (A >> 2);
    return A;
}

uint64 QuantizeTexel(double V)
{
    return uint64(FMath::FloorToInt64(V / FSCSkyShelter::TexelCm + 0.5));
}

bool SphereOverlapsWindow(const FBoxSphereBounds& Bounds, const FSCSkyShelterBasis& Window)
{
    const FVector Rel = Bounds.Origin - Window.Origin;
    const double R = double(Bounds.SphereRadius);
    const double HalfW = double(Window.WidthCm) * 0.5 + R;
    if (FMath::Abs(Rel | Window.Right) > HalfW || FMath::Abs(Rel | Window.Forward) > HalfW) return false;
    const double H = Rel | Window.Up;
    return H + R >= double(Window.TopOffsetCm - Window.SpanCm) && H - R <= double(Window.TopOffsetCm);
}

bool IsExteriorGlassComponent(const UStaticMeshComponent* Comp, bool* bOuterPane = nullptr)
{
    if (!Comp || !Comp->IsRegistered() || !Comp->IsVisible() || !Comp->GetStaticMesh()) return false;
    if (Comp->bVisibleInSceneCaptureOnly) return false; // skip our own proxies
    if (Comp->Bounds.SphereRadius < FSCSkyShelter::MinCanopyRadiusCm) return false;
    const FLightingChannels& C = Comp->LightingChannels;
    const bool bExterior = C.bChannel0 && !C.bChannel1 && !C.bChannel2;
    bool bHasExteriorGlass = false;
    const int32 NumMats = Comp->GetNumMaterials();
    for (int32 M = 0; M < NumMats; ++M)
    {
        const UMaterialInterface* MI = Comp->GetMaterial(M);
        if (!FSCMaterialBuilder::IsGlassMaster(MI)) continue;
        // Exterior glass (channel 0) and authored canopy glass (SpecularColor.R == 0, which FSCLightAreas
        // often assigns to the cockpit room channel) both keep rain off until opened.
        const bool bAuthoredCanopy = SCLook::SelectGlassProfile(MI, false) == SCLook::EGlassProfile::Canopy;
        if (bAuthoredCanopy)
        {
            if (bOuterPane) *bOuterPane = true;
            return true;
        }
        bHasExteriorGlass |= bExterior;
    }
    if (bHasExteriorGlass && bOuterPane)
    {
        const TArray<float>& Data = Comp->GetCustomPrimitiveData().Data;
        *bOuterPane = Data.IsValidIndex(FSCDirt::ExteriorDataIndex) && Data[FSCDirt::ExteriorDataIndex] > 0.5f;
    }
    return bHasExteriorGlass;
}
} // namespace

FSCSkyShelterBasis FSCSkyShelterBasis::Make(const FVector& InUp, const FVector& SnappedOrigin, float InWidthCm,
                                            float InTopOffsetCm, float InSpanCm, float InBiasCm)
{
    FSCSkyShelterBasis B;
    B.Up = InUp.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    // Deterministic tangent basis: when Up == (0,0,1), choose Ref = (0,1,0) so Right = Ref x Up = (1,0,0), Forward = Up x Right = (0,1,0).
    const FVector Ref = FMath::Abs(B.Up.Y) < 0.9 ? FVector::YAxisVector : FVector::XAxisVector;
    B.Right = FVector::CrossProduct(Ref, B.Up).GetSafeNormal();
    B.Forward = FVector::CrossProduct(B.Up, B.Right).GetSafeNormal();
    B.Origin = SnappedOrigin;
    B.WidthCm = FMath::Max(InWidthCm, 100.f);
    B.TopOffsetCm = InTopOffsetCm;
    B.SpanCm = FMath::Max(InSpanCm, 100.f);
    B.BiasCm = InBiasCm;
    return B;
}

FVector FSCSkyShelterBasis::Snap(const FVector& Position, const FVector& Right, const FVector& Forward, const FVector& Up,
                                 double LateralStepCm, double VerticalStepCm)
{
    const double R = FMath::FloorToDouble((Position | Right) / LateralStepCm + 0.5) * LateralStepCm;
    const double F = FMath::FloorToDouble((Position | Forward) / LateralStepCm + 0.5) * LateralStepCm;
    const double U = FMath::FloorToDouble((Position | Up) / VerticalStepCm + 0.5) * VerticalStepCm;
    return Right * R + Forward * F + Up * U;
}

void FSCSkyShelterBasis::SplitOrigin(const FVector& InOrigin, FVector3f& OutHi, FVector3f& OutLo)
{
    const FVector Coarse(FMath::FloorToDouble(InOrigin.X / OriginGridCm) * OriginGridCm,
                         FMath::FloorToDouble(InOrigin.Y / OriginGridCm) * OriginGridCm,
                         FMath::FloorToDouble(InOrigin.Z / OriginGridCm) * OriginGridCm);
    const FVector Rest = InOrigin - Coarse;
    OutHi = FVector3f(float(Coarse.X), float(Coarse.Y), float(Coarse.Z));
    OutLo = FVector3f(float(Rest.X), float(Rest.Y), float(Rest.Z));
}

FRotator FSCSkyShelterBasis::CameraRotation() const
{
    // Camera +X (look direction) = -Up, camera +Y (screen right) = +Right, camera +Z (screen up) = (-Up) x Right = -Forward.
    // Because texture V=0 is at NDC +Y (screen up), +V maps strictly to +Forward and +U maps strictly to +Right.
    return FRotationMatrix::MakeFromXY(-Up, Right).Rotator();
}

bool FSCSkyShelterBasis::Project(const FVector& WorldPoint, FVector2D& OutUV, double& OutHeightCm) const
{
    const FVector Rel = WorldPoint - Origin;
    const double InvWidth = 1.0 / double(WidthCm);
    OutUV.X = (Rel | Right) * InvWidth + 0.5;
    OutUV.Y = (Rel | Forward) * InvWidth + 0.5;
    OutHeightCm = Rel | Up;
    return OutUV.X >= 0.0 && OutUV.X <= 1.0 && OutUV.Y >= 0.0 && OutUV.Y <= 1.0;
}

float FSCSkyShelter::ComputePuddleRoughnessFloor(int32 ReflectionQuality, bool bLow)
{
    // Viewer default top quality is Epic (@3); High (@2) and below or Low weather raise puddle roughness past Lumen's 0.40 trace cutoff.
    return (bLow || ReflectionQuality < 3) ? DegradedPuddleRoughness : MirrorPuddleRoughness;
}

void FSCSkyShelter::SetWetnessOverride(TOptional<float> Value)
{
    GWetnessOverride = Value.IsSet() ? TOptional<float>(FMath::Clamp(*Value, 0.f, 1.f)) : TOptional<float>();
    for (FSCSkyShelter* S : GActiveShelters)
        if (S) S->RefreshDebugView();
}

TOptional<float> FSCSkyShelter::GetWetnessOverride()
{
    return GWetnessOverride;
}

void FSCSkyShelter::RefreshAll()
{
    for (FSCSkyShelter* S : GActiveShelters)
        if (S) S->RefreshDebugView();
}

float FSCSkyShelter::GetReportedWetness()
{
    return GActiveShelters.IsEmpty() ? 0.f : GActiveShelters.Last()->GetEffectiveWetness();
}

void FSCSkyShelter::EvaluateGroundCurves(float Wetness, float Drying, float DryRoughness, float& OutGroundBlend,
                                         float& OutPuddleFill, float& OutRoughness)
{
    const float W = FMath::Clamp(Wetness, 0.f, 1.f);
    const float DryR = FMath::Clamp(DryRoughness, 0.f, 1.f);
    const float Porous = FMath::SmoothStep(0.66f, 0.86f, DryR);
    const float Raining = FMath::Clamp(1.f - Drying, 0.f, 1.f);
    const float GroundCurve = FMath::Lerp(FMath::SmoothStep(0.34f, 0.92f, W), FMath::SmoothStep(0.02f, 0.65f, W), Raining);
    const float PuddleCurve = FMath::Lerp(FMath::SmoothStep(0.04f, 0.78f, W), FMath::SmoothStep(0.18f, 0.98f, W), Raining);
    OutGroundBlend = FMath::Lerp(W, GroundCurve, Porous);
    OutPuddleFill = PuddleCurve;
    const float HullFilmR = FMath::Lerp(FMath::Min(DryR, 0.24f), 0.11f, FMath::Clamp(DryR / 0.68f, 0.f, 1.f));
    const float DampGroundR = FMath::Lerp(0.48f, 0.56f, FMath::Clamp((DryR - 0.72f) / 0.28f, 0.f, 1.f));
    const float TargetR = FMath::Lerp(FMath::Max(HullFilmR, MirrorPuddleRoughness * 0.65f), DampGroundR, Porous);
    OutRoughness = FMath::Lerp(DryR, TargetR, OutGroundBlend);
}

float FSCSkyShelter::EvaluateRunoffNoise(const FVector3f& TilePos, const FVector3f& Right, const FVector3f& Forward,
                                         const FVector3f& Up, float WeatherTime)
{
    auto Hash2 = [](int32 X, int32 Y) -> float {
        uint32 H = uint32(X) * 1597334677u ^ uint32(Y) * 3812015801u;
        H = (H ^ (H >> 16)) * 0x7feb352du;
        return float((H ^ (H >> 15)) & 0xffffu) / 65535.f;
    };
    auto Wrap = [](int32 V, int32 Period) -> int32 {
        const int32 M = V % Period;
        return M < 0 ? M + Period : M;
    };
    auto Noise2P = [&](float U, float V, int32 PeriodX, int32 PeriodY) -> float {
        const int32 Px = FMath::FloorToInt(U);
        const int32 Py = FMath::FloorToInt(V);
        const float Fx = U - float(Px);
        const float Fy = V - float(Py);
        const float Tx = Fx * Fx * (3.f - 2.f * Fx);
        const float Ty = Fy * Fy * (3.f - 2.f * Fy);
        const float A = Hash2(Wrap(Px, PeriodX), Wrap(Py, PeriodY));
        const float B = Hash2(Wrap(Px + 1, PeriodX), Wrap(Py, PeriodY));
        const float C = Hash2(Wrap(Px, PeriodX), Wrap(Py + 1, PeriodY));
        const float D = Hash2(Wrap(Px + 1, PeriodX), Wrap(Py + 1, PeriodY));
        return FMath::Lerp(FMath::Lerp(A, B, Tx), FMath::Lerp(C, D, Tx), Ty);
    };
    const float Px = FVector3f::DotProduct(TilePos, Right);
    const float Py = FVector3f::DotProduct(TilePos, Forward);
    const float Ph = FVector3f::DotProduct(TilePos, Up);
    const float S1 = Noise2P((Px + Py) / 16.f, (Ph + WeatherTime * 42.f) / 128.f, 4096, 512);
    const float S2 = Noise2P((2.f * Px - Py) / 32.f + 11.4f, (Ph + WeatherTime * 28.f) / 256.f, 2048, 256);
    return FMath::SmoothStep(0.54f, 0.82f, S1 * 0.65f + S2 * 0.35f);
}

float FSCSkyShelter::EvaluateSurfaceOpenness(float Exterior, float Ship, bool bShelterActive, bool bInMap,
                                             float HeightBelowRoofCm, float UpDot, float BiasCm)
{
    if (Exterior <= 0.001f || (Ship > 0.5f && !bShelterActive)) return 0.f;
    if (!bShelterActive || !bInMap) return 1.f;
    if (Ship > 0.5f && UpDot < -0.15f) return 0.f;
    const float SlopeTan = UpDot > 0.05f ? FMath::Clamp(FMath::Sqrt(FMath::Max(0.f, 1.f - UpDot * UpDot)) / FMath::Max(UpDot, 0.25f), 0.f, 1.6f) : 0.f;
    const float EffBias = BiasCm + SlopeTan * 12.5f;
    // HeightBelowRoofCm = sh - h, so h - sh = -HeightBelowRoofCm.
    return FMath::SmoothStep(-EffBias - 4.f, -EffBias + 2.f, -HeightBelowRoofCm);
}

FVector FSCSkyShelter::CanopyRunDirection(const FVector& Up, const FVector& AirCmS)
{
    const double Stream = FMath::SmoothStep(2000.0, 6000.0, AirCmS.Size());
    return FMath::Lerp(-Up, -AirCmS.GetSafeNormal(), Stream);
}

float FSCSkyShelter::GetEffectiveWetness() const
{
    if (!bSkyOn) return 0.f;
    return FMath::Clamp(GWetnessOverride.IsSet() ? *GWetnessOverride : WeatherState.Wetness, 0.f, 1.f);
}

void FSCSkyShelter::ZeroParameters(UWorld* World)
{
    UMaterialParameterCollection* Mpc = LoadWeatherMpc();
    UMaterialParameterCollectionInstance* Inst = World && Mpc ? World->GetParameterCollectionInstance(Mpc) : nullptr;
    if (!Inst) return;
    for (const TCHAR* Name : ScalarNames) Inst->SetScalarParameterValue(Name, 0.f);
    for (const TCHAR* Name : VectorNames) Inst->SetVectorParameterValue(Name, FLinearColor(0.f, 0.f, 0.f, 0.f));
}

void FSCSkyShelter::ExcludeProxies(USceneCaptureComponent* OtherCapture)
{
    if (!OtherCapture) return;
    UWorld* World = OtherCapture->GetWorld();
    OtherCapture->HiddenComponents.RemoveAllSwap([](const TWeakObjectPtr<UPrimitiveComponent>& C) { return !C.IsValid(); });
    GLiveShelterProxies.RemoveAllSwap([](const TWeakObjectPtr<UPrimitiveComponent>& P) { return !P.IsValid(); });
    for (const TWeakObjectPtr<UPrimitiveComponent>& Proxy : GLiveShelterProxies)
    {
        if (UPrimitiveComponent* Comp = Proxy.Get(); Comp && (!World || Comp->GetWorld() == World))
            OtherCapture->HideComponent(Comp);
    }
}

bool FSCSkyShelter::ShouldCapture() const
{
    const bool bDebugView = CVarShelterView.GetValueOnGameThread() != 0;
    if (bDebugView) return true;
    const bool bHasSurfaceEffect = WeatherState.bNeedsShelter || GetEffectiveWetness() > 0.001f ||
                                   WeatherState.SnowAmount > 0.001f || WeatherState.SnowIntensity > 0.001f ||
                                   FSCSkyPrecip::GetRainOverride().Get(0.f) > 0.001f;
    return bSkyOn && bHasSurfaceEffect && !WeatherState.bLow;
}

void FSCSkyShelter::Apply(UWorld& World, const FSCSkyState& State)
{
    const bool bWorldChanged = Installed.Get() != &World;
    if (bWorldChanged) Remove();
    Installed = &World;
    GActiveShelters.AddUnique(this);
    bSkyOn = State.bOn;
    WeatherState = State.Weather;
    const FVector NewUp = State.Up.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
    if ((NewUp | WantedUp) < 0.9999) bForceRecapture = true;
    WantedUp = NewUp;

    if (!DebugToggleHandle.IsValid())
    {
        if (IConsoleVariable* Var = CVarShelterView.AsVariable())
            DebugToggleHandle = Var->OnChangedDelegate().AddLambda([this](IConsoleVariable*) { RefreshDebugView(); });
    }

    const bool bShowDebug = CVarShelterView.GetValueOnGameThread() != 0;
    if (!ShouldCapture())
    {
        DestroyCaptureActor();
        DestroyGlassProxies();
        ApplyDebugOverlay(World, false);
        bCaptureActive = false;
        bHasCapturedOnce = false;
        bDeferredPending = false;
        LastCaptureRequest = ECaptureRequest::None;
        // Low quality still pushes Wetness / PuddleRoughnessFloor (with ShelterActive=0, gated by DirtExterior) when wet.
        const bool bLowWet = bSkyOn && WeatherState.bLow && GetEffectiveWetness() > 0.001f;
        if (bLowWet) PushParameters(World, false);
        else ClearParameters(World);
        return;
    }

    EnsureCaptureActor(World);
    ApplyDebugOverlay(World, bShowDebug);
    if (bHasView || bForceRecapture || !bHasCapturedOnce) UpdateView(LastViewPosition);
}

void FSCSkyShelter::UpdateWeather(UWorld& World, const FSCSkyWeatherState& Weather)
{
    if (Installed.Get() != &World) return;
    WeatherState = Weather;
    const bool bShowDebug = CVarShelterView.GetValueOnGameThread() != 0;
    if (!ShouldCapture())
    {
        if (CaptureActor.IsValid() || bCaptureActive)
        {
            DestroyCaptureActor();
            DestroyGlassProxies();
            ApplyDebugOverlay(World, false);
            bCaptureActive = false;
            bHasCapturedOnce = false;
            bDeferredPending = false;
            LastCaptureRequest = ECaptureRequest::None;
        }
        const bool bLowWet = bSkyOn && WeatherState.bLow && GetEffectiveWetness() > 0.001f;
        if (bLowWet) PushParameters(World, false);
        else ClearParameters(World);
        return;
    }
    EnsureCaptureActor(World);
    ApplyDebugOverlay(World, bShowDebug);
    PushParameters(World, true);
}

void FSCSkyShelter::RefreshDebugView()
{
    UWorld* World = Installed.Get();
    if (!World || World->bIsTearingDown) return;
    const bool bShowDebug = CVarShelterView.GetValueOnGameThread() != 0;
    if (!ShouldCapture())
    {
        DestroyCaptureActor();
        DestroyGlassProxies();
        ApplyDebugOverlay(*World, false);
        bCaptureActive = false;
        bHasCapturedOnce = false;
        bDeferredPending = false;
        LastCaptureRequest = ECaptureRequest::None;
        const bool bLowWet = bSkyOn && WeatherState.bLow && GetEffectiveWetness() > 0.001f;
        if (bLowWet) PushParameters(*World, false);
        else ClearParameters(*World);
        return;
    }
    EnsureCaptureActor(*World);
    ApplyDebugOverlay(*World, bShowDebug);
    bForceRecapture = true;
    UpdateView(LastViewPosition);
}

void FSCSkyShelter::EnsureCaptureActor(UWorld& World)
{
    if (CaptureActor.IsValid() && Capture.IsValid() && RenderTarget.IsValid()) return;
    DestroyCaptureActor();

    UTextureRenderTarget2D* RT = LoadShelterRenderTarget();
    if (!RT)
    {
        RT = NewObject<UTextureRenderTarget2D>(&World, NAME_None, RF_Transient);
        RT->RenderTargetFormat = RTF_R32f;
        RT->ClearColor = FLinearColor(DefaultSpanCm, 0.f, 0.f, 0.f);
        RT->Filter = TF_Nearest;
        RT->AddressX = TA_Clamp;
        RT->AddressY = TA_Clamp;
        RT->bAutoGenerateMips = false;
        RT->SRGB = false;
        RT->InitCustomFormat(Resolution, Resolution, PF_R32_FLOAT, true);
        RT->UpdateResourceImmediate(true);
    }
    RenderTarget = RT;

    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.OverrideLevel = World.PersistentLevel;
    AActor* Actor = World.SpawnActor<AActor>(Params);
    if (!Actor) return;
    CaptureActor = Actor;

    auto* Root = NewObject<USceneComponent>(Actor, TEXT("ShelterRoot"), RF_Transient);
    Actor->SetRootComponent(Root);
    Root->RegisterComponent();

    // Standalone unlit orthographic SceneDepth capture (bRenderInMainRenderer = false).
    // Running outside the main view's FDeferredShadingSceneRenderer avoids UE6's StochasticLighting
    // TileClassificationMarkGBuffer null dereference on CustomRenderPass re-capture across camera cuts.
    auto* Cap = NewObject<USceneCaptureComponent2D>(Actor, TEXT("ShelterCapture"), RF_Transient);
    Cap->SetupAttachment(Root);
    Cap->ProjectionType = ECameraProjectionMode::Orthographic;
    Cap->OrthoWidth = DefaultWidthCm;
    Cap->bAutoCalculateOrthoPlanes = false;
    Cap->bOverride_CustomNearClippingPlane = true;
    Cap->CustomNearClippingPlane = 0.f;
    Cap->MaxViewDistanceOverride = DefaultSpanCm;
    Cap->CaptureSource = ESceneCaptureSource::SCS_SceneDepth;
    Cap->bRenderInMainRenderer = false;
    Cap->bCaptureEveryFrame = false;
    Cap->bCaptureOnMovement = false;
    Cap->bAlwaysPersistRenderingState = false;
    Cap->bUseRayTracingIfEnabled = false;
    Cap->TextureTarget = RT;
    Cap->ProfilingEventName = TEXT("SCSkyShelter");
    Cap->RegisterComponent();

    // OnRegister resets ShowFlags from archetype; strip every pass that does not contribute opaque depth.
    Cap->ShowFlags.DisableFeaturesForUnlit(false);
    auto& Prim = Cap->ShowFlags.AsMutable<FPrimitiveShowFlags>();
    Prim.SetDecals(false);
    Prim.SetTranslucency(false);
    Prim.SetParticles(false);
    Prim.SetTextRender(false);
    Prim.SetPaper2DSprites(false);
    Prim.SetHair(false);
    Prim.SetWidgetComponents(false);
    Prim.SetMediaPlanes(false);
    Prim.SetInstancedGrass(false);
    auto& Light = Cap->ShowFlags.AsMutable<FLightingShowFlags>();
    Light.SetLighting(false);
    Light.SetDeferredLighting(false);
    Light.SetDeferredAtmospherePass(false);
    Light.SetDynamicShadows(false);
    Light.SetFog(false);
    Light.SetVolumetricFog(false);
    Light.SetCloud(false);
    Light.SetSkyLighting(false);
    Light.SetGlobalIllumination(false);
    Light.SetAmbientOcclusion(false);
    Light.SetScreenSpaceAO(false);
    Light.SetDistanceFieldAO(false);
    Light.SetReflectionEnvironment(false);
    Light.SetScreenSpaceReflections(false);
    Light.SetLumenGlobalIllumination(false);
    Light.SetLumenReflections(false);
    Light.SetMegaLights(false);
    Light.SetPointLights(false);
    Light.SetSpotLights(false);
    Light.SetRectLights(false);
    auto& PP = Cap->ShowFlags.AsMutable<FPostProcessShowFlags>();
    PP.SetPostProcessing(false);
    PP.SetAntiAliasing(false);
    PP.SetTemporalAA(false);
    PP.SetMotionBlur(false);
    PP.SetSeparateTranslucency(false);
    PP.SetBloom(false);
    PP.SetEyeAdaptation(false);
    PP.SetDepthOfField(false);

    Actor->AddInstanceComponent(Cap);
    Capture = Cap;
    bForceRecapture = true;
    UE_LOGF(LogSCSkyShelter, Display, "SKY_SHELTER installed rt=%ls main_renderer=0", *RT->GetPathName());
}

void FSCSkyShelter::DestroyCaptureActor()
{
    if (AActor* Actor = CaptureActor.Get(); Actor && Actor->GetWorld() && !Actor->GetWorld()->bIsTearingDown)
        Actor->Destroy();
    CaptureActor.Reset();
    Capture.Reset();
    CapturedShipPoses.Reset();
    CanopyCapture.Reset();
    bCanopyCaptureActive = false;
    DebugOverlay.Reset();
    RenderTarget.Reset();
}

void FSCSkyShelter::SyncGlassProxies(UWorld& World)
{
    // Remove proxies whose source canopy disappeared, hid, or stopped qualifying.
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Stale;
    for (const auto& [Source, Proxy] : GlassProxies)
    {
        if (!Source.IsValid() || !Proxy.IsValid() || !IsExteriorGlassComponent(Source.Get()))
            Stale.Add(Source);
    }
    for (const TWeakObjectPtr<UStaticMeshComponent>& Key : Stale)
    {
        if (UStaticMeshComponent* Source = Key.Get()) Source->SetCustomPrimitiveDataFloat(CanopyAxisDataIndex, 0.f);
        if (TWeakObjectPtr<UStaticMeshComponent>* Found = GlassProxies.Find(Key); Found && Found->IsValid())
        {
            UnregisterShelterProxy(Found->Get());
            Found->Get()->DestroyComponent();
        }
        GlassProxies.Remove(Key);
    }

    const int32 PrevCount = GlassProxies.Num();
    UMaterialInterface* OpaqueMat = nullptr;
    for (TActorIterator<ASCVehicle> It(&World); It; ++It)
    {
        ASCVehicle* Vehicle = *It;
        if (!IsValid(Vehicle) || Vehicle->IsHidden()) continue;
        TInlineComponentArray<UStaticMeshComponent*> Meshes(Vehicle);
        for (UStaticMeshComponent* Comp : Meshes)
        {
            if (GlassProxies.Contains(Comp)) continue;
            bool bOuterPane = false;
            if (!IsExteriorGlassComponent(Comp, &bOuterPane)) continue;
            if (!OpaqueMat)
            {
                OpaqueMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/MI_SC_Fallback_TwoSided.MI_SC_Fallback_TwoSided"),
                                                           nullptr, LOAD_NoWarn | LOAD_Quiet);
                if (!OpaqueMat)
                    OpaqueMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
            }
            if (!OpaqueMat) return;
            UStaticMeshComponent* Proxy = nullptr;
            if (const auto* ISM = Cast<UInstancedStaticMeshComponent>(Comp))
            {
                auto* ProxyISM = NewObject<UInstancedStaticMeshComponent>(Vehicle, NAME_None, RF_Transient);
                ProxyISM->SetStaticMesh(Comp->GetStaticMesh());
                const int32 NumInst = ISM->GetInstanceCount();
                for (int32 I = 0; I < NumInst; ++I)
                {
                    FTransform InstT;
                    if (ISM->GetInstanceTransform(I, InstT, false)) ProxyISM->AddInstance(InstT, false);
                }
                Proxy = ProxyISM;
            }
            else
            {
                Proxy = NewObject<UStaticMeshComponent>(Vehicle, NAME_None, RF_Transient);
                Proxy->SetStaticMesh(Comp->GetStaticMesh());
            }
            // Isolate proxies completely from lighting, Lumen, distance fields, ray tracing, reflections and shadows.
            Proxy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Proxy->SetCastShadow(false);
            Proxy->bCastDynamicShadow = false;
            Proxy->bCastStaticShadow = false;
            Proxy->bCastContactShadow = false;
            Proxy->bAffectDynamicIndirectLighting = false;
            Proxy->bAffectIndirectLightingWhileHidden = false;
            Proxy->bAffectDistanceFieldLighting = false;
            Proxy->bVisibleInRayTracing = false;
            Proxy->bVisibleInReflectionCaptures = false;
            Proxy->bVisibleInRealTimeSkyCaptures = false;
            Proxy->SetVisibleInSceneCaptureOnly(true);
            const int32 NumMats = Comp->GetNumMaterials();
            for (int32 M = 0; M < NumMats; ++M)
            {
                UMaterialInterface* SlotMat = Comp->GetMaterial(M);
                Proxy->SetMaterial(M, FSCMaterialBuilder::IsGlassMaster(SlotMat) ? OpaqueMat : SlotMat);
            }
            // Attached with identity relative transform so animated canopies move their depth proxy in lockstep.
            Proxy->SetupAttachment(Comp);
            Proxy->SetRelativeTransform(FTransform::Identity);
            Proxy->RegisterComponent();
            GlassProxies.Add(Comp, Proxy);
            if (bOuterPane)
            {
                const FVector Extent = Comp->GetStaticMesh()->GetBounds().BoxExtent;
                const int32 Axis = Extent.X <= Extent.Y && Extent.X <= Extent.Z ? 1 : (Extent.Y <= Extent.Z ? 2 : 3);
                Comp->SetCustomPrimitiveDataFloat(CanopyAxisDataIndex, float(Axis));
            }
            RegisterShelterProxy(Proxy);
        }
    }
    if (GlassProxies.Num() != PrevCount)
        UE_LOGF(LogSCSkyShelter, Display, "SKY_SHELTER glass_proxies=%d", GlassProxies.Num());
}

void FSCSkyShelter::DestroyGlassProxies()
{
    for (auto& [Source, Proxy] : GlassProxies)
    {
        if (Source.IsValid()) Source->SetCustomPrimitiveDataFloat(CanopyAxisDataIndex, 0.f);
        if (Proxy.IsValid())
        {
            UnregisterShelterProxy(Proxy.Get());
            Proxy->DestroyComponent();
        }
    }
    GlassProxies.Reset();
    CanopyMotion.Reset();
}

void FSCSkyShelter::UpdateCanopyAir()
{
    const float Override = CVarCanopyAirspeed.GetValueOnGameThread();
    for (const auto& [Source, Proxy] : GlassProxies)
    {
        UStaticMeshComponent* Pane = Source.Get();
        AActor* Ship = Pane ? Pane->GetOwner() : nullptr;
        if (!Ship) continue;
        FShipMotion& Motion = CanopyMotion.FindOrAdd(Ship);
        if (Motion.Time != WeatherState.WeatherTime)
        {
            const FVector Position = Ship->GetActorLocation();
            const double Dt = WeatherState.WeatherTime - Motion.Time;
            Motion.Air = Ship->GetVelocity();
            if (Motion.Air.IsNearlyZero() && Motion.Time >= 0.f && Dt > 0.0001 && Dt < 0.25)
            {
                const FVector Kinematic = (Position - Motion.Position) / Dt;
                // Discard view cuts and teleports, including edits to the preview ship's position.
                if (Kinematic.SizeSquared() < FMath::Square(40000.0)) Motion.Air = Kinematic;
            }
            Motion.Position = Position;
            Motion.Time = WeatherState.WeatherTime;
        }
        const FVector Air = Override < 0.f ? Motion.Air : Ship->GetActorForwardVector() * (Override * 100.0);
        const FVector Run = CanopyRunDirection(WantedUp, Air);
        const float Data[] = {float(Run.X), float(Run.Y), float(Run.Z), float(Air.Size() * 0.01)};
        Pane->SetCustomPrimitiveDataFloatArray(CanopyRunDataIndex, MakeArrayView(Data));
    }
}
uint64 FSCSkyShelter::ComputeVehicleFingerprint(UWorld& World, const FSCSkyShelterBasis& Window) const
{
    uint64 Hash = 14695981039346656037ULL;
    for (TActorIterator<ASCVehicle> It(&World); It; ++It)
    {
        const ASCVehicle* Vehicle = *It;
        if (!IsValid(Vehicle) || Vehicle->IsHidden()) continue;
        // Hash only visible non-proxy primitives overlapping the capture window, quantized to whole texels.
        TInlineComponentArray<UPrimitiveComponent*> Prims(Vehicle);
        for (const UPrimitiveComponent* P : Prims)
        {
            if (!FSCMeshes::IsInspectionComponent(P) || !P->IsRegistered() || !P->IsVisible() || P->bVisibleInSceneCaptureOnly) continue;
            if (!SphereOverlapsWindow(P->Bounds, Window)) continue;
            Hash = HashCombine64(Hash, uint64(P->GetUniqueID()));
            if (const auto* Rig = Cast<USCRigComponent>(P))
                Hash = HashCombine64(Hash, Rig->PoseEvaluations);
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.Origin.X));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.Origin.Y));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.Origin.Z));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.BoxExtent.X));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.BoxExtent.Y));
            Hash = HashCombine64(Hash, QuantizeTexel(P->Bounds.BoxExtent.Z));
        }
    }
    return Hash;
}

bool FSCSkyShelter::UpdateCanopyCapture(const FSCSkyShelterBasis& Window)
{
    const float Rain = FSCSkyPrecip::GetRainOverride().Get(WeatherState.RainIntensity);
    const bool bWasActive = bCanopyCaptureActive;
    bCanopyCaptureActive = false;
    if (CVarCanopyRain.GetValueOnGameThread() == 0 || (CanopyRainCover <= 0.f && Rain <= 0.001f)) return false;
    for (const auto& [Source, Proxy] : GlassProxies)
    {
        if (Source.IsValid() && Proxy.IsValid() && SphereOverlapsWindow(Source->Bounds, Window))
        {
            const TArray<float>& Data = Source->GetCustomPrimitiveData().Data;
            if (Data.IsValidIndex(CanopyAxisDataIndex) && Data[CanopyAxisDataIndex] > 0) { bCanopyCaptureActive = true; break; }
        }
    }
    if (!bCanopyCaptureActive) return false;
    if (!CanopyCapture.IsValid())
    {
        auto* Target = LoadObject<UTextureRenderTarget2D>(nullptr,
            TEXT("/SCBridge/Materials/RT_SC_CanopyShelter.RT_SC_CanopyShelter"), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Target) { bCanopyCaptureActive = false; return false; }
        auto* Cap = DuplicateObject<USceneCaptureComponent2D>(Capture.Get(), CaptureActor.Get(), TEXT("CanopyShelter"));
        Cap->TextureTarget = Target;
        Cap->bCaptureEveryFrame = false;
        Cap->ProfilingEventName = TEXT("SCCanopyShelter");
        CaptureActor->AddInstanceComponent(Cap);
        Cap->RegisterComponent();
        Cap->ShowFlags = Capture->ShowFlags;
        CanopyCapture = Cap;
    }
    return !bWasActive;
}

void FSCSkyShelter::UpdateView(const FVector& ViewPosition, double NowSec, bool bImmediateCapture)
{
    LastViewPosition = ViewPosition;
    bHasView = true;
    LastCaptureRequest = ECaptureRequest::None;

    UWorld* World = Installed.Get();
    if (!World || World->bIsTearingDown || !ShouldCapture()) return;

    EnsureCaptureActor(*World);
    USceneCaptureComponent2D* Cap = Capture.Get();
    if (!Cap) return;

    const double TimeSec = NowSec >= 0.0 ? NowSec : World->GetTimeSeconds();
    const FSCSkyShelterBasis Frame =
        FSCSkyShelterBasis::Make(WantedUp, FVector::ZeroVector, DefaultWidthCm, DefaultTopOffsetCm, DefaultSpanCm, DefaultBiasCm);
    const FVector Snapped = FSCSkyShelterBasis::Snap(ViewPosition, Frame.Right, Frame.Forward, Frame.Up, SnapStepCm, VerticalSnapCm);
    const FSCSkyShelterBasis Window =
        FSCSkyShelterBasis::Make(WantedUp, Snapped, DefaultWidthCm, DefaultTopOffsetCm, DefaultSpanCm, DefaultBiasCm);
    const uint64 VehicleHash = ComputeVehicleFingerprint(*World, Window);

    const bool bMovedCell = !bHasCapturedOnce || !Snapped.Equals(Basis.Origin, 1.0);
    const bool bUpChanged = !bHasCapturedOnce || (Window.Up | Basis.Up) < 0.9999;
    const bool bVehiclesChanged = !bHasCapturedOnce || VehicleHash != LastVehicleHash;
    const double SinceLast = TimeSec - LastCaptureTimeSec;
    const bool bImmediate = bForceRecapture || bMovedCell || bUpChanged;
    const bool bMoverDue = bVehiclesChanged && SinceLast >= MinRecaptureIntervalSec;
    // Periodic refresh while wet catches non-vehicle movers (place doors, removed roofs) without actor registration.
    const bool bPeriodicDue = bHasCapturedOnce && SinceLast >= MaxRefreshIntervalSec;
    const bool bFlushDeferred = bImmediateCapture && bDeferredPending;
    const bool bEveryFrame = CVarShelterEveryFrame.GetValueOnGameThread() != 0;
    Cap->bCaptureEveryFrame = bEveryFrame;

    if (bVehiclesChanged || !bHasCapturedOnce) SyncGlassProxies(*World);
    const bool bCanopyStarted = UpdateCanopyCapture(Window);
    if (CanopyRainCover > 0.f && CVarCanopyRain.GetValueOnGameThread() != 0) UpdateCanopyAir();

    if (bImmediate || bMoverDue || bPeriodicDue || bFlushDeferred || bEveryFrame || bCanopyStarted)
    {
        LastVehicleHash = VehicleHash;
        TriggerCapture(*World, Snapped, Window.Up, TimeSec, bImmediateCapture);
    }
    else
    {
        // Keep non-shelter weather parameters live even on idle frames where no depth recapture is needed.
        PushParameters(*World, true);
    }
}

const FTransform* FSCSkyShelter::GetCapturedShipPose(const ASCVehicle* Ship) const
{
    return CapturedShipPoses.Find(TWeakObjectPtr<const ASCVehicle>(Ship));
}

void FSCSkyShelter::TriggerCapture(UWorld& World, const FVector& SnappedOrigin, const FVector& Up, double NowSec,
                                   bool bImmediateCapture)
{
    USceneCaptureComponent2D* Cap = Capture.Get();
    if (!Cap) return;

    Basis = FSCSkyShelterBasis::Make(Up, SnappedOrigin, DefaultWidthCm, DefaultTopOffsetCm, DefaultSpanCm, DefaultBiasCm);
    Cap->SetWorldLocationAndRotation(Basis.CameraLocation(), Basis.CameraRotation());
    CapturedShipPoses.Reset();
    for (TActorIterator<ASCVehicle> It(&World); It; ++It)
        if (!It->IsHidden()) CapturedShipPoses.Add(TWeakObjectPtr<const ASCVehicle>(*It), It->GetActorTransform());
    if (!Cap->bCaptureEveryFrame)
    {
        if (bImmediateCapture)
        {
            Cap->CaptureScene();
            LastCaptureRequest = ECaptureRequest::Immediate;
            bDeferredPending = false;
        }
        else
        {
            Cap->CaptureSceneDeferred();
            LastCaptureRequest = ECaptureRequest::Deferred;
            bDeferredPending = true;
        }
    }
    else
    {
        LastCaptureRequest = ECaptureRequest::Deferred;
        bDeferredPending = false;
    }

    if (USceneCaptureComponent2D* Opaque = CanopyCapture.Get(); Opaque && bCanopyCaptureActive)
    {
        // The particle depth includes glazing. Its proxy must not be a roof for the glass that it represents.
        Opaque->HiddenComponents.Reset();
        for (const auto& Entry : GlassProxies)
            if (auto* Proxy = Entry.Value.Get()) Opaque->HideComponent(Proxy);
        Opaque->SetWorldLocationAndRotation(Basis.CameraLocation(), Basis.CameraRotation());
        if (bImmediateCapture) Opaque->CaptureScene();
        else Opaque->CaptureSceneDeferred();
    }

    ++CaptureCount;
    LastCaptureTimeSec = NowSec;
    bCaptureActive = true;
    bHasCapturedOnce = true;
    bForceRecapture = false;
    PushParameters(World, true);
    UE_LOGF(LogSCSkyShelter, Verbose, "SKY_SHELTER capture=%d origin=(%.0f,%.0f,%.0f) up=(%.2f,%.2f,%.2f) proxies=%d",
            CaptureCount, Basis.Origin.X, Basis.Origin.Y, Basis.Origin.Z, Basis.Up.X, Basis.Up.Y, Basis.Up.Z, GlassProxies.Num());
}

void FSCSkyShelter::ClearParameters(UWorld& World)
{
    CanopyRainCover = 0.f;
    if (!bParametersPushed) return;
    ZeroParameters(&World);
    bParametersPushed = false;
}

void FSCSkyShelter::PushParameters(UWorld& World, bool bActive)
{
    UMaterialParameterCollection* Mpc = LoadWeatherMpc();
    UMaterialParameterCollectionInstance* Inst = Mpc ? World.GetParameterCollectionInstance(Mpc) : nullptr;
    if (!Inst) return;

    const float Wet = GetEffectiveWetness();
    const float Rain = FSCSkyPrecip::GetRainOverride().Get(WeatherState.RainIntensity);
    const bool bRaining = bActive && Rain > 0.001f && WeatherState.SnowIntensity <= 0.001f;
    if (bRaining) CanopyRainCover = FMath::Lerp(0.35f, 1.f, FMath::SmoothStep(0.25f, 1.f, Rain));
    else if (!bActive || Wet <= 0.001f) CanopyRainCover = 0.f;
    const float CanopyWetness = bCanopyCaptureActive && CVarCanopyRain.GetValueOnGameThread() != 0
        ? CanopyRainCover * FMath::Max(Wet, bRaining ? 0.3f * Rain : 0.f) : 0.f;
    bParametersPushed = true;
    FVector3f OriginHi, OriginLo;
    FSCSkyShelterBasis::SplitOrigin(Basis.Origin, OriginHi, OriginLo);

    Inst->SetScalarParameterValue(TEXT("ShelterActive"), bActive ? 1.f : 0.f);
    Inst->SetScalarParameterValue(TEXT("ShelterInvWidth"), 1.f / Basis.WidthCm);
    Inst->SetScalarParameterValue(TEXT("ShelterTopOffset"), Basis.TopOffsetCm);
    Inst->SetScalarParameterValue(TEXT("ShelterSpan"), Basis.SpanCm);
    Inst->SetScalarParameterValue(TEXT("ShelterBias"), Basis.BiasCm);
    Inst->SetScalarParameterValue(TEXT("Wetness"), Wet);
    Inst->SetScalarParameterValue(TEXT("CanopyWetness"), CanopyWetness);
    Inst->SetScalarParameterValue(TEXT("Drying"), FMath::Clamp(WeatherState.Drying, 0.f, 1.f));
    Inst->SetScalarParameterValue(TEXT("RainIntensity"), WeatherState.RainIntensity);
    Inst->SetScalarParameterValue(TEXT("SnowAmount"), WeatherState.bLow ? 0.f : WeatherState.SnowAmount);
    Inst->SetScalarParameterValue(TEXT("SnowIntensity"), WeatherState.bLow ? 0.f : WeatherState.SnowIntensity);
    Inst->SetScalarParameterValue(TEXT("WeatherTime"), WeatherState.WeatherTime);
    Inst->SetScalarParameterValue(TEXT("PuddleRoughnessFloor"),
                                  ComputePuddleRoughnessFloor(EffectiveReflectionQuality(), WeatherState.bLow));

    Inst->SetVectorParameterValue(TEXT("ShelterOriginHi"), FLinearColor(OriginHi.X, OriginHi.Y, OriginHi.Z, 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterOriginLo"), FLinearColor(OriginLo.X, OriginLo.Y, OriginLo.Z, 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterRight"), FLinearColor(float(Basis.Right.X), float(Basis.Right.Y), float(Basis.Right.Z), 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterForward"), FLinearColor(float(Basis.Forward.X), float(Basis.Forward.Y), float(Basis.Forward.Z), 0.f));
    Inst->SetVectorParameterValue(TEXT("ShelterUp"), FLinearColor(float(Basis.Up.X), float(Basis.Up.Y), float(Basis.Up.Z), 0.f));
    Inst->SetVectorParameterValue(TEXT("WeatherSkyAmbient"), WeatherState.SkyAmbient);
    Inst->SetVectorParameterValue(TEXT("WeatherWind"), FLinearColor(float(WeatherState.WindCmS.X), float(WeatherState.WindCmS.Y), float(WeatherState.WindCmS.Z), 0.f));
}

void FSCSkyShelter::ApplyDebugOverlay(UWorld& World, bool bShow)
{
    if (!bShow)
    {
        if (UPostProcessComponent* PP = DebugOverlay.Get())
        {
            PP->bEnabled = false;
            PP->DestroyComponent();
        }
        DebugOverlay.Reset();
        return;
    }

    AActor* Actor = CaptureActor.Get();
    UMaterialInterface* DebugMat = LoadShelterDebugMaterial();
    if (!Actor || !DebugMat) return;

    UPostProcessComponent* PP = DebugOverlay.Get();
    if (!PP)
    {
        PP = NewObject<UPostProcessComponent>(Actor, TEXT("ShelterDebugOverlay"), RF_Transient);
        PP->bUnbound = true;
        PP->Priority = 200;
        PP->Settings.AddBlendable(DebugMat, 1.f);
        PP->SetupAttachment(Actor->GetRootComponent());
        PP->RegisterComponent();
        Actor->AddInstanceComponent(PP);
        DebugOverlay = PP;
    }
    PP->bEnabled = true;
}

void FSCSkyShelter::Remove()
{
    GActiveShelters.Remove(this);
    if (DebugToggleHandle.IsValid())
    {
        if (IConsoleVariable* Var = CVarShelterView.AsVariable()) Var->OnChangedDelegate().Remove(DebugToggleHandle);
        DebugToggleHandle.Reset();
    }
    DestroyGlassProxies();
    DestroyCaptureActor();
    if (UWorld* World = Installed.Get(); World && !World->bIsTearingDown) ClearParameters(*World);
    bParametersPushed = false;
    Installed.Reset();
    bDeferredPending = false;
    LastCaptureRequest = ECaptureRequest::None;
    WeatherState = {};
    WantedUp = FVector::UpVector;
    LastVehicleHash = 0;
    LastCaptureTimeSec = -1e9;
    bSkyOn = false;
    bHasView = false;
    bCaptureActive = false;
    bForceRecapture = false;
    bHasCapturedOnce = false;
}
