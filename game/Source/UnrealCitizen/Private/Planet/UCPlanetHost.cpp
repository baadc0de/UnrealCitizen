// WP-W9 §5.4, §5.7-5.9 (J2): AUCPlanetHost implementation.
#include "Planet/UCPlanetHost.h"
#include "Planet/UCPlanetGround.h"
#include "Planet/UCPlanetSea.h"
#include "Planet/UCPlanetTileBuilder.h"
#include "Planet/UCSky.h"
#include "Async/Async.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Light.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "StaticMeshResources.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "SCMeshes.h"
#include "SCSeaGpu.h"
#include "SCSeaShore.h"
#include "SCSeaSpectrum.h"
#include "SCSky.h"
#include "SCTerrainTile.h"
#include "SCVehicle.h"
#include "SCViewerExposure.h"
#include "SCViewerSubsystem.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "Sim/UCSimSubsystem.h"
#include <atomic>
#include <cmath>

DEFINE_LOG_CATEGORY_STATIC(LogUCPlanetHost, Log, All);

namespace
{
std::atomic<int32> GOpenPlanetHandles{0};
std::atomic<uint64> GNextPlanetLoadId{1};
const FName PlanetCVarTag(TEXT("UCPlanetHost"));
constexpr int32 FrameHistorySize = 64;

TAutoConsoleVariable<int32> CVarUCPlanetNaniteWorkers(
    TEXT("uc.Planet.NaniteWorkers"), 4,
    TEXT("Worker count for the planet Nanite follow-up queue (0 disables Nanite upgrades)."));
TAutoConsoleVariable<int32> CVarUCPlanetPlainWorkers(
    TEXT("uc.Planet.PlainWorkers"), 2,
    TEXT("Steady-state worker count for plain planet tile builds."));

FString DigestHex(const uint8 (&Bytes)[32])
{
    FString Out;
    Out.Reserve(64);
    for (int32 I = 0; I < 32; ++I) Out.Appendf(TEXT("%02x"), Bytes[I]);
    return Out;
}

const TCHAR* PhaseName(const UcPlanetStatus& St, bool bFailed)
{
    if (bFailed) return St.result == UC_PLANET_CANCELLED ? TEXT("cancelled") : TEXT("failed");
    switch (St.phase)
    {
    case UC_PLANET_PHASE_MAPS: return TEXT("maps");
    case UC_PLANET_PHASE_ORBIT: return TEXT("orbit");
    case UC_PLANET_PHASE_READY: return TEXT("ready");
    default: return TEXT("unknown");
    }
}

FString ResolveInputDir(const FString& Raw)
{
    if (Raw.IsEmpty()) return Raw;
    if (IFileManager::Get().DirectoryExists(*Raw)) return FPaths::ConvertRelativePathToFull(Raw);
    const FString FromRepo = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("..") / Raw);
    if (IFileManager::Get().DirectoryExists(*FromRepo)) return FromRepo;
    return FPaths::ConvertRelativePathToFull(Raw);
}
} // namespace

class FUCPlanetSeaView final : public FWorldSceneViewExtension
{
public:
    FUCPlanetSeaView(const FAutoRegister& Register, AUCPlanetHost& Owner)
        : FWorldSceneViewExtension(Register, Owner.GetWorld()), Host(&Owner) {}

    void SetupViewFamily(FSceneViewFamily&) override {}
    void SetupView(FSceneViewFamily&, FSceneView&) override {}
    void BeginRenderViewFamily(FSceneViewFamily& Family) override
    {
        if (AUCPlanetHost* Planet = Host.Get()) Planet->UpdateSeaTextures(Planet->ClockTick(), &Family);
    }

private:
    TWeakObjectPtr<AUCPlanetHost> Host;
};

AUCPlanetHost::AUCPlanetHost()
{
#if SC_WITH_RPC
    // The frame capture's console steps evaluate the loaded leg and sea wind on its output clock.
    static FAutoConsoleCommandWithWorldAndArgs PoseTime(
        TEXT("uc.Planet.PoseTime"), TEXT("Evaluate the planet camera leg at a time in seconds, with an optional continuous wind speed in m/s."),
        FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
            double TimeS = 0.0;
            AUCPlanetHost* Host = Find(World);
            if (!Host || !Host->IsBakeReady() || Args.IsEmpty() || Args.Num() > 2
                || !LexTryParseString(TimeS, *Args[0]) || !FMath::IsFinite(TimeS)) return;
            if (Args.Num() == 2)
            {
                double Speed = 0.0;
                if (!LexTryParseString(Speed, *Args[1]) || !FMath::IsFinite(Speed) || Speed < 0.0 || Speed > 100.0)
                    return;
                Host->bWindOverride = true;
                Host->WindSpeedMps = float(Speed);
                Host->UpdateSeaTextures(Host->ClockTick());
            }
            Host->ActiveLegTimeS = TimeS;
            Host->ApplyPoseNow(Args.Num() == 2);
        }));
    static FAutoConsoleCommandWithWorldAndArgs SeaWindCmd(
        TEXT("uc.Planet.Wind"), TEXT("Set the planet sea wind speed (m/s) and optional body-frame direction (dx dy dz)."),
        FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
            AUCPlanetHost* Host = Find(World);
            if (!Host || !Host->IsLoaded() || Args.Num() < 1) return;
            double Speed = 0.0;
            if (!LexTryParseString(Speed, *Args[0]) || !FMath::IsFinite(Speed) || Speed < 0.0) return;
            FUCPlanetWindParams P;
            P.bHasSpeed = true;
            P.SpeedMps = float(Speed);
            if (Args.Num() >= 4)
            {
                double X = 0.0, Y = 0.0, Z = 0.0;
                if (LexTryParseString(X, *Args[1]) && LexTryParseString(Y, *Args[2]) && LexTryParseString(Z, *Args[3]))
                {
                    P.bHasDirection = true;
                    P.Direction = FVector(X, Y, Z);
                }
            }
            FString Err;
            Host->SetWind(P, Err);
        }));
#endif
    // Body-fixed root at world origin (0, 0, 0); Static mobility matches Static planet tile children without warnings.
    USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("BodyRoot"));
    Root->SetMobility(EComponentMobility::Static);
    SetRootComponent(Root);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
    SunLux = FSCSky::SunLux;
}

AUCPlanetHost::~AUCPlanetHost() = default;

AUCPlanetHost* AUCPlanetHost::Find(UWorld* World)
{
    if (!World) return nullptr;
    for (TActorIterator<AUCPlanetHost> It(World); It; ++It)
    {
        if (IsValid(*It)) return *It;
    }
    return nullptr;
}

int32 AUCPlanetHost::OpenHandleCount()
{
    return GOpenPlanetHandles.load();
}

bool AUCPlanetHost::IsLoaded() const
{
    return PlanetHandle.IsValid();
}

bool AUCPlanetHost::Load(const FUCPlanetLoadParams& Params, FString& OutError)
{
    if (IsLoaded())
    {
        OutError = TEXT("A planet is already loaded; call /planet/unload first.");
        return false;
    }
    // WP-W9 §5.4: read back the read-only launch CVars and refuse in one line when missing in rendering runs
    // (or whenever explicitly requested via CheckLaunchSettings).
    const bool bEnforceLaunchSettings = Params.CheckLaunchSettings.Get(!GUsingNullRHI && FApp::CanEverRender());
    FString LaunchErr;
    const bool bLaunchOk = SCPlanetLaunchSettings::Check(LaunchErr, &LaunchSettingsSnapshot);
    if (bEnforceLaunchSettings && !bLaunchOk)
    {
        OutError = LaunchErr;
        return false;
    }
    if (!UCSim::HasPlanet())
    {
        OutError = TEXT("The loaded ucsim library does not support UC_CAP_PLANET.");
        return false;
    }
    if (!FMath::IsFinite(Params.Relief) || Params.Relief < 0.0 || Params.Relief > 1.0)
    {
        OutError = TEXT("relief must be between 0 and 1.");
        return false;
    }
    if (Params.Threads == 0 || Params.Threads > UC_PLANET_THREADS_MAX)
    {
        OutError = FString::Printf(TEXT("threads must be between 1 and %u."), uint32(UC_PLANET_THREADS_MAX));
        return false;
    }
    if (Params.BodyId > 255)
    {
        OutError = TEXT("body id must be between 0 and 255.");
        return false;
    }
    if (Params.bHasWindSpeed && (!FMath::IsFinite(Params.WindSpeedMps) || Params.WindSpeedMps < 0.f || Params.WindSpeedMps > 100.f))
    {
        OutError = TEXT("wind_speed must be between 0 and 100 m/s.");
        return false;
    }
    if (Params.bHasWindDirection && (Params.WindDirection.ContainsNaN() || Params.WindDirection.SizeSquared() < 1e-12))
    {
        OutError = TEXT("wind_direction must be a finite non-zero vector.");
        return false;
    }
    if (Params.bHasWindAzimuth && !FMath::IsFinite(Params.WindAzimuthDeg))
    {
        OutError = TEXT("wind_azimuth must be finite.");
        return false;
    }
    if (!FMath::IsFinite(Params.RainIntensity) || Params.RainIntensity < 0.f || Params.RainIntensity > 1.f)
    {
        OutError = TEXT("rain must be between 0 and 1.");
        return false;
    }
    const uint32 MinRadius = Params.bCorpus ? uint32(UC_PLANET_TEST_RADIUS_MIN_M) : uint32(UC_PLANET_RADIUS_MIN_M);
    if (Params.RadiusM < MinRadius || Params.RadiusM > uint32(UC_PLANET_RADIUS_MAX_M))
    {
        OutError = FString::Printf(TEXT("radius_m must be between %u and %u."), MinRadius, uint32(UC_PLANET_RADIUS_MAX_M));
        return false;
    }

    FString PiecesFull;
    if (Params.bCorpus)
    {
        if (!Params.PiecesDir.IsEmpty())
        {
            OutError = TEXT("pieces must be omitted when corpus is true.");
            return false;
        }
    }
    else
    {
        if (Params.PiecesDir.IsEmpty())
        {
            OutError = TEXT("Supply a pieces folder or set corpus=true.");
            return false;
        }
        PiecesFull = ResolveInputDir(Params.PiecesDir);
        if (!IFileManager::Get().DirectoryExists(*PiecesFull))
        {
            OutError = FString::Printf(TEXT("pieces folder not found: %s"), *Params.PiecesDir);
            return false;
        }
    }

    FString CacheFull;
    if (!Params.CacheDir.Equals(TEXT("none"), ESearchCase::IgnoreCase))
    {
        if (Params.CacheDir.IsEmpty())
        {
            if (!Params.bCorpus)
            {
                CacheFull = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("PlanetCache"));
            }
        }
        else
        {
            CacheFull = FPaths::ConvertRelativePathToFull(Params.CacheDir);
        }
        if (!CacheFull.IsEmpty()) IFileManager::Get().MakeDirectory(*CacheFull, true);
    }

    FTCHARToUTF8 PiecesUtf8(*PiecesFull);
    FTCHARToUTF8 CacheUtf8(*CacheFull);

    UcPlanetBody BodyRow{};
    BodyRow.id = Params.BodyId;
    BodyRow.radius_m = Params.RadiusM;
    BodyRow.sea_mm = Params.SeaMm;
    BodyRow.relief_q16 = uint32(FMath::Clamp<int64>(FMath::RoundToInt64(Params.Relief * double(UC_PLANET_RELIEF_MAX_Q16)),
                                                    0, int64(UC_PLANET_RELIEF_MAX_Q16)));

    UcPlanetConfig Config = UCSim::Record<UcPlanetConfig>();
    Config.seed = Params.Seed;
    Config.bodies = &BodyRow;
    Config.body_count = 1;
    Config.threads = Params.Threads;
    Config.corpus = Params.bCorpus ? 1u : 0u;
    Config.sun_lat_q22 = FMath::Clamp(FMath::RoundToInt32(Params.SunLatRad * double(1u << 22)),
                                      -int32(UC_PLANET_SUN_LAT_MAX_Q22), int32(UC_PLANET_SUN_LAT_MAX_Q22));
    Config.pieces = PiecesUtf8.Length() > 0 ? reinterpret_cast<const uint8_t*>(PiecesUtf8.Get()) : nullptr;
    Config.pieces_len = uint32(PiecesUtf8.Length());
    Config.cache = CacheUtf8.Length() > 0 ? reinterpret_cast<const uint8_t*>(CacheUtf8.Get()) : nullptr;
    Config.cache_len = uint32(CacheUtf8.Length());

    // Drop the current place and any pending load before subscribing to environment changes.
    USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(this);
    if (Viewer) Viewer->SetEnvironment(TEXT("none"));

    uint32 OpenCode = 0;
    TUniquePtr<FUCPlanet> Opened = FUCPlanet::Open(Config, OpenCode);
    if (!Opened)
    {
        OutError = FString::Printf(TEXT("planet_open failed (code %u)."), OpenCode);
        return false;
    }

    SeaMaterial = Params.DrawsSea() ? UCPlanetSea::CreateMaterial(*this) : nullptr;
    if (Params.DrawsSea() && !SeaMaterial)
    {
        OutError = TEXT("The SCBridge planet sea material is missing.");
        return false;
    }

    LoadParams = Params;
    SkyBody = UCSky::GeneratedAir(Params.RadiusM, Params.SeaMm, Params.bAirless);
    SunBody = UCSky::GeneratedSpin(FMath::Clamp(Params.SunLatRad, -UE_HALF_PI, UE_HALF_PI));
    SunStartTick = UCSim::StartLabel();
    SunElapsedS = 0.0;
    LastLiveTick = LiveClockTick();
    const AUCPlanetHost* Defaults = GetDefault<AUCPlanetHost>();
    CameraFovDeg = Defaults->CameraFovDeg;
    SunLux = Defaults->SunLux;
    SunElevationDeg = Defaults->SunElevationDeg;
    SunAzimuthDeg = Defaults->SunAzimuthDeg;
    SunToDirection = Defaults->SunToDirection;
    bSunOverride = false;
    bSunRelativeToPose = false;
    const FUCSkyWind DefaultWind = UCSky::DefaultWind();
    bWindOverride = Params.bHasWindSpeed || Params.bHasWindDirection || Params.bHasWindAzimuth;
    WindDirection = Params.bHasWindDirection ? Params.WindDirection.GetSafeNormal() : DefaultWind.Direction;
    WindSpeedMps = Params.bHasWindSpeed ? Params.WindSpeedMps : DefaultWind.SpeedMps;
    RainIntensity = Params.RainIntensity;
    bBodyRainActive = false;
    SeaGpu.Reset();
    for (int32 B = 0; B < UCPlanetSea::WpoBandCount; ++B)
    {
        SeaFadeStartM[B] = UCPlanetSea::DefaultFadeStartM[B];
        SeaFadeEndM[B] = UCPlanetSea::DefaultFadeEndM[B];
    }
    bBakeReady = false;
    bBakeFailed = false;
    BakeFailureText.Empty();
    LastBakeStatus = UCSim::Record<UcPlanetStatus>();
    BodyInfo = UCSim::Record<UcPlanetBodyInfo>();
    SelectionBody = FSCPlanetBody();
    SelectionBody.RadiusM = double(Params.RadiusM);
    if (Params.DrawsSea())
        SelectionBody.FallbackBound.MaxM = FMath::Max(SelectionBody.FallbackBound.MaxM, double(Params.SeaMm) * 0.001);
    RecentFrameMs.Reset();
    FrameMsCursor = 0;
    FirstFullSeconds = -1.0;
    bMeasuredFirstFull = false;
    bPlayingLeg = false;
    bRideSea = false;
    bPendingResetStats = false;
    CurrentVelocityMps = FVector::ZeroVector;
    LoadGeneration = GNextPlanetLoadId.fetch_add(1);
    PoseGeneration = 0;

    PlanetHandle = TSharedPtr<FUCPlanet>(Opened.Release());
    GOpenPlanetHandles.fetch_add(1);
    bHandleCounted = true;
    PlanetHandle->Status(LastBakeStatus);

    OverflowLog = MakeShared<FUCPlanetOverflowLog>();
    OverflowLog->Start();

    // Body-fixed root at world origin, offset 0 (WP-W9 §5.8).
    SetActorLocationAndRotation(FVector::ZeroVector, FQuat::Identity, false, nullptr, ETeleportType::TeleportPhysics);
    GroundMaterial = nullptr;
    GroundMaterialKind = TEXT("pending");
    OrbitKeyHex.Empty();
    bOrbitMapsMatched = false;
    if (Viewer) EnvironmentRequestedHandle = Viewer->OnEnvironmentRequested.AddUObject(this, &AUCPlanetHost::EndForEnvironmentChange);
    InstallScene();
    // Refresh snapshot after InstallScene sets r.Shadow.Virtual.Clipmap.LastLevel = 25.
    FString UnusedLaunchErr;
    SCPlanetLaunchSettings::Check(UnusedLaunchErr, &LaunchSettingsSnapshot);

    // Default orbit view at (0, 0), altitude = body radius, looking straight down.
    FUCPlanetKey DefaultKey;
    DefaultKey.LatitudeDeg = 0.0;
    DefaultKey.LongitudeDeg = 0.0;
    DefaultKey.AltitudeM = double(Params.RadiusM);
    DefaultKey.HeadingDeg = 0.0;
    DefaultKey.PitchDeg = -90.0;
    DefaultKey.RollDeg = 0.0;
    DefaultKey.TimeS = 0.0;
    ActiveLeg.BodyRadiusM = double(Params.RadiusM);
    ActiveLeg.Keys = {DefaultKey};
    ActiveLegTimeS = 0.0;
    LastLatDeg = DefaultKey.LatitudeDeg;
    LastLonDeg = DefaultKey.LongitudeDeg;
    LastHeadingDeg = DefaultKey.HeadingDeg;
    LastPitchDeg = DefaultKey.PitchDeg;
    LastRollDeg = DefaultKey.RollDeg;
    bPosePending = true;
    ApplyPoseNow();
    SkyBody.CentreCm = GetActorLocation();
    RefreshAir();
    Sky.InstallBody(*GetWorld(), SkyBody, CurrentPose.WorldTransformCm().GetLocation());
    if (Params.bHasWindAzimuth && !Params.bHasWindDirection)
        WindDirection = LocalHorizontalFromAzimuth(Params.WindAzimuthDeg);
    const uint64 StartTick = ClockTick();
    UpdateSunRotation(StartTick);
    UpdateSea(StartTick);
    UpdateSeaTextures(StartTick);
    if (FSCSeaGpu::IsSupported()) SeaView = FSceneViewExtensions::NewExtension<FUCPlanetSeaView>(*this);

    UE_LOGF(LogUCPlanetHost, Display, "PLANET_LOAD radius_m=%u seed=%llu corpus=%d airless=%d relief=%.3f",
            Params.RadiusM, Params.Seed, Params.bCorpus ? 1 : 0, Params.bAirless ? 1 : 0, Params.Relief);
    return true;
}

void AUCPlanetHost::InstallScene()
{
    UWorld* World = GetWorld();
    if (!World || bSceneInstalled) return;
    bSceneInstalled = true;

    // 1. Disable world bounds kill plane, origin rebasing, and gravity while a planet is loaded (WP-W9 §5.8).
    if (AWorldSettings* Settings = World->GetWorldSettings())
    {
        const bool bPrevBounds = Settings->bEnableWorldBoundsChecks;
        const bool bPrevRebase = Settings->bEnableWorldOriginRebasing;
        const bool bPrevGravSet = Settings->bWorldGravitySet;
        const float PrevGravZ = Settings->WorldGravityZ;
        Settings->bEnableWorldBoundsChecks = false;
        Settings->bEnableWorldOriginRebasing = false;
        Settings->bWorldGravitySet = true;
        Settings->WorldGravityZ = 0.f;
        PutBack.Add([W = MakeWeakObjectPtr(World), bPrevBounds, bPrevRebase, bPrevGravSet, PrevGravZ] {
            if (AWorldSettings* S = W.IsValid() ? W->GetWorldSettings() : nullptr)
            {
                S->bEnableWorldBoundsChecks = bPrevBounds;
                S->bEnableWorldOriginRebasing = bPrevRebase;
                S->bWorldGravitySet = bPrevGravSet;
                S->WorldGravityZ = PrevGravZ;
                if (!bPrevGravSet) S->GetGravityZ();
            }
        });
    }

    // 2. Hide existing hangar, floor, lights, sky/air actors and ships at the origin; restore them on unload.
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        AActor* A = *It;
        if (!IsValid(A) || A == this) continue;
        const bool bHideActor = A->IsA<AStaticMeshActor>() || A->IsA<ALight>() || A->IsA<ASkyLight>() ||
                                A->IsA<ASkyAtmosphere>() || A->IsA<ASCVehicle>() ||
                                A->IsA<AVolumetricCloud>() || A->IsA<AExponentialHeightFog>();
        if (!bHideActor) continue;
        const bool bWasHidden = A->IsHidden();
        const bool bWasCollision = A->GetActorEnableCollision();
        TArray<TPair<TWeakObjectPtr<USceneComponent>, bool>> SavedVis;
        A->ForEachComponent<USceneComponent>(false, [&SavedVis](USceneComponent* C) {
            if (C->IsA<ULightComponent>() || C->IsA<USkyLightComponent>() || C->IsA<USkyAtmosphereComponent>() ||
                C->IsA<UVolumetricCloudComponent>() || C->IsA<UExponentialHeightFogComponent>())
            {
                SavedVis.Add({C, C->GetVisibleFlag()});
                C->SetVisibility(false);
            }
        });
        A->SetActorHiddenInGame(true);
        A->SetActorEnableCollision(false);
        PutBack.Add([WeakA = MakeWeakObjectPtr(A), bWasHidden, bWasCollision, SavedVis = MoveTemp(SavedVis)] {
            if (!WeakA.IsValid()) return;
            WeakA->SetActorHiddenInGame(bWasHidden);
            WeakA->SetActorEnableCollision(bWasCollision);
            for (const auto& Pair : SavedVis)
                if (Pair.Key.IsValid()) Pair.Key->SetVisibility(Pair.Value);
        });
    }

    auto SetTempCVarInt = [this](const TCHAR* Name, int32 Value) {
        if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
        {
            CVar->Set(Value, EConsoleVariableFlags(ECVF_SetByTemp | ECVF_Set_ReplaceExistingTag), PlanetCVarTag);
            PutBack.Add([CVar] { CVar->Unset(ECVF_SetByTemp, PlanetCVarTag); });
        }
    };
    SetTempCVarInt(TEXT("r.Shadow.Virtual.Clipmap.LastLevel"), 25);

    // Ensure the viewer's outdoor exposure volume is present in the world.
    bool bHasExposure = false;
    for (TActorIterator<APostProcessVolume> It(World); It; ++It)
    {
        if (IsValid(*It) && It->Tags.Contains(SCViewerExposure::VolumeTag))
        {
            bHasExposure = true;
            break;
        }
    }
    if (!bHasExposure)
    {
        if (APostProcessVolume* Vol = SCViewerExposure::Install(*World)) SpawnedActors.Add(Vol);
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags |= RF_Transient;
    SpawnParams.OverrideLevel = World->PersistentLevel;

    // Own ACameraActor driven by PoseAt (WP-W9 §5.9).
    if (ACameraActor* Cam = World->SpawnActor<ACameraActor>(SpawnParams))
    {
        CameraActor = Cam;
        SpawnedActors.Add(Cam);
        Cam->GetCameraComponent()->bConstrainAspectRatio = false;
        Cam->GetCameraComponent()->SetFieldOfView(CameraFovDeg);
        if (APlayerController* PC = World->GetFirstPlayerController())
        {
            OldViewTarget = PC->GetViewTarget();
            PC->SetViewTarget(Cam);
        }
    }
}

void AUCPlanetHost::EndForEnvironmentChange()
{
    Unload();
    Destroy();
}

uint64 AUCPlanetHost::LiveClockTick() const
{
    if (const UUCSimSubsystem* Sim = UUCSimSubsystem::Get(this); Sim && Sim->HasSession() && Sim->View().Serial > 0)
        return uint64(Sim->View().Tick);
    return SunStartTick + uint64(FMath::Max<int64>(0, FMath::RoundToInt64(SunElapsedS * 60.0)));
}

uint64 AUCPlanetHost::ClockTick() const
{
    const uint64 WorldTick = GetWorld() && GetWorld()->IsPaused() ? LastLiveTick : LiveClockTick();
    if (const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(this); Viewer && Viewer->GetCaptureClock())
    {
        const auto& Clock = Viewer->GetCaptureClock().GetValue();
        if (Clock.StartedS != CaptureStartedS)
        {
            CaptureStartedS = Clock.StartedS;
            CaptureStartTick = WorldTick;
        }
        return CaptureStartTick + uint64(FMath::RoundToInt64(Clock.ElapsedS * 60.0));
    }
    return WorldTick;
}

FVector AUCPlanetHost::LocalHorizontalFromAzimuth(double AzimuthDeg) const
{
    const FVector Up = CurrentPose.Up.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::XAxisVector);
    const double LatRad = std::asin(FMath::Clamp(Up.Z, -1.0, 1.0));
    const double LonRad = (FMath::Abs(Up.Z) < 0.999999) ? std::atan2(-Up.Y, Up.X) : FMath::DegreesToRadians(LastLonDeg);
    const double SinLat = std::sin(LatRad), CosLat = std::cos(LatRad);
    const double SinLon = std::sin(LonRad), CosLon = std::cos(LonRad);
    const FVector North(-SinLat * CosLon, SinLat * SinLon, CosLat);
    const FVector East(-SinLon, -CosLon, 0.0);
    const double AzRad = FMath::DegreesToRadians(AzimuthDeg);
    return (North * std::cos(AzRad) + East * std::sin(AzRad)).GetSafeNormal();
}

void AUCPlanetHost::SampleSeaWind(uint64 Tick)
{
    if (!bWindOverride)
    {
        const FUCSkyWind Sampled = UCSky::SampleWind(CurrentPose.PositionM, Tick);
        WindDirection = Sampled.Direction;
        WindSpeedMps = Sampled.SpeedMps;
    }
}

void AUCPlanetHost::UpdateSea(uint64 Tick)
{
    SampleSeaWind(Tick);
    UCPlanetSea::WpoFadeRanges(SelectionBody.RadiusM, SelectionBody.LeafLevel, SeaFadeStartM, SeaFadeEndM);
    const bool bWantRain = RainIntensity > 0.f && !LoadParams.bAirless && LoadParams.DrawsSea();
    if (bWantRain || bBodyRainActive)
    {
        FSCSkyWeatherState Weather;
        if (bWantRain)
        {
            Weather.bNeedsShelter = true;
            Weather.RainIntensity = RainIntensity;
            Weather.Wetness = RainIntensity;
            Weather.WeatherTime = float(double(Tick >= SunStartTick ? Tick - SunStartTick : 0) / 60.0);
            Weather.WindCmS = WindDirection * (double(WindSpeedMps) * 100.0);
        }
        const FVector CamCm = CameraActor.IsValid() ? CameraActor->GetActorLocation() : CurrentPose.WorldTransformCm().GetLocation();
        Sky.ApplyBodyWeather(CamCm, CurrentPose.Up, Weather);
        bBodyRainActive = bWantRain;
    }
}

void AUCPlanetHost::UpdateSeaTextures(uint64 Tick, const FSceneViewFamily* Family)
{
    if (!SeaMaterial) return;

    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(this);
    const bool bCapture = Viewer && Viewer->GetCaptureClock().IsSet();
    const double SeaRadiusM = LoadParams.RadiusM + LoadParams.SeaMm * 0.001;
    TOptional<FVector> EyeM;
    double ClosestSeaM = UCPlanetSea::SurfaceFadeEndM;
    if (Family)
    {
        bool bRelevantView = false;
        for (const FSceneView* View : Family->Views)
        {
            const bool bCaptureView = View->OverrideOutputFrameIndexValue.IsSet();
            if (View->bIsReflectionCapture || View->bIsPlanarReflection ||
                (View->bIsSceneCapture && !bCaptureView) || bCaptureView != bCapture) continue;
            bRelevantView = true;
            const FVector Candidate = (View->ViewMatrices.GetViewOrigin() - GetActorLocation()) * 0.01;
            const double DistanceToSeaM = FMath::Abs(Candidate.Size() - SeaRadiusM);
            if (DistanceToSeaM <= ClosestSeaM && TileBuilder && TileBuilder->HasSeaInView(*View))
            {
                EyeM = Candidate;
                ClosestSeaM = DistanceToSeaM;
            }
        }
        if (!bRelevantView) return;
        if (bCapture || GetWorld()->IsPaused()) SampleSeaWind(Tick);
    }

    FSCSeaFrame Frame;
    const float SeaLeafPostM = UCPlanetSea::LeafSpacingM(SelectionBody.RadiusM, SelectionBody.LeafLevel);
    const SCSeaSpectrum::FSeaState State(WindSpeedMps);
    TSharedPtr<const FSCSeaShorePatch> DrawnShore;
    if (EyeM && ClosestSeaM < 260.0 && FSCSeaGpu::IsSupported())
        DrawnShore = UpdateShorePatch(EyeM.GetValue(), SeaRadiusM);
    const float ShoreInfluence = SCSeaShore::ChartInfluence(ClosestSeaM, WindSpeedMps);
    const bool bNearShallows = DrawnShore && DrawnShore->bHasNearShallows && ClosestSeaM < 88.0 && WindSpeedMps > 0.45f;
    const bool bLeadSky = EyeM && ClosestSeaM < SeaFadeEndM[0] && FMath::Abs(EyeM->Z) >= 0.75 * SeaRadiusM;
    const bool bWaterSky = bNearShallows || bLeadSky;
    const float CloudCover = bWaterSky ? Sky.CoverAbove(GetActorLocation() + *EyeM * 100.0) : 0.f;
    FLinearColor ShoreSky = FLinearColor::Black;
    if (bWaterSky)
    {
        FSCSkyState SkyState;
        SkyState.Up = EyeM->GetSafeNormal();
        SkyState.ToSun = SunToDirection;
        ShoreSky = FSCSky::ComputeSkyAmbient(SkyState, SunLux, 1.f, FLinearColor::White)
            * FMath::Lerp(1.f, 0.48f, CloudCover);
    }
    SeaMaterial->SetVectorParameterValue(TEXT("ShoreSkyRadiance"), ShoreSky);
    if (EyeM && (SeaGpu || State.Energy > 0.f))
    {
        if (!SeaGpu) SeaGpu = MakeShared<FSCSeaGpu>();
        // A family that misses the sea cannot invalidate another family's fields in the same frame.
        if (GFrameCounter > LastSeaRenderFrame + 1) SeaGpu->Invalidate();
        LastSeaRenderFrame = GFrameCounter;
        FSCSeaFoamView FoamView{EyeM.GetValue(), WindDirection, ClosestSeaM < 1800.0 ? SeaRadiusM : 0.0};
        FoamView.Shore = DrawnShore;
        FoamView.ShoreInfluence = ShoreInfluence;
        FoamView.ShoreLeafPostM = SeaLeafPostM;
        FoamView.ShorePostFades = FVector4f(SeaFadeStartM[2], SeaFadeEndM[2], SeaFadeStartM[1], SeaFadeEndM[1]);
        if (bNearShallows)
        {
            FoamView.Sun = SunToDirection.GetSafeNormal();
            FoamView.DirectSun = FMath::SmoothStep(50.f, 5000.f, SunLux) *
                (1.f - FMath::SmoothStep(0.35f, 0.90f, CloudCover));
        }
        Frame = SeaGpu->Update(*this, LoadParams.Seed, Tick, State, FoamView);
        if (!bCapture && GetWorld()->IsPaused()) Frame.PreviousDisplacement = Frame.Displacement;
    }
    if (Family)
    {
        SetShoreMaterialPatch(DrawnShore);
        MaterialShoreInfluence = DrawnShore ? ShoreInfluence : 0.f;
    }

    const FVector PrevWind = Frame.PreviousDisplacement != Frame.Displacement ? RenderedSeaWind : WindDirection;
    UCPlanetSea::ApplySpectrum(*SeaMaterial, Frame, State, LoadParams.Seed, WindDirection, PrevWind,
                              SeaFadeStartM, SeaFadeEndM);
    SeaMaterial->SetScalarParameterValue(TEXT("SeaLeafPostM"), SeaLeafPostM);
    const float ShoreTime = float(Tick % SCSeaSpectrum::PeriodTicks) / 60.f;
    const FLinearColor ShoreState(ShoreTime, WindSpeedMps, State.SignificantHeightM);
    if (Family && LastShoreRenderFrame != GFrameCounter)
    {
        PreviousShoreState = LastShoreRenderFrame != MAX_uint64 && LastShoreRenderFrame + 1 == GFrameCounter
            ? RenderedShoreState : ShoreState;
        RenderedShoreState = ShoreState;
        LastShoreRenderFrame = GFrameCounter;
    }
    const bool bShoreAdvanced = Family && (bCapture || !GetWorld()->IsPaused()) &&
        PreviousShoreState.G == ShoreState.G && PreviousShoreState.B == ShoreState.B;
    SeaMaterial->SetVectorParameterValue(TEXT("ShoreState"), ShoreState);
    SeaMaterial->SetVectorParameterValue(TEXT("PrevShoreState"), bShoreAdvanced ? PreviousShoreState : ShoreState);
    const auto SetShore = [&](UMaterialInstanceDynamic& Material)
    {
        Material.SetScalarParameterValue(TEXT("ShoreChartInfluence"), MaterialShoreInfluence);
        Material.SetScalarParameterValue(TEXT("ShoreSeconds"), ShoreTime);
        Material.SetScalarParameterValue(TEXT("ShoreWindMps"), WindSpeedMps);
        Material.SetScalarParameterValue(TEXT("ShoreWaveHeightM"), State.SignificantHeightM);
    };
    SetShore(*SeaMaterial);
    if (UMaterialInstanceDynamic* Ground = Cast<UMaterialInstanceDynamic>(GroundMaterial.Get())) SetShore(*Ground);
    if (Frame.Displacement) RenderedSeaWind = WindDirection;
}

TSharedPtr<const FSCSeaShorePatch> AUCPlanetHost::UpdateShorePatch(const FVector& EyeM, double SeaRadiusM)
{
    const FVector CentreM = EyeM.GetSafeNormal() * SeaRadiusM;
    if (PendingShorePatch.IsValid() && PendingShorePatch.IsReady())
    {
        ShorePatch = PendingShorePatch.Get();
        PendingShorePatch.Reset();
    }
    const double DistanceSq = ShorePatch ? FVector::DistSquared(CentreM, ShorePatch->CentreM) : TNumericLimits<double>::Max();
    if (DistanceSq > FMath::Square(ShorePatch ? double(ShorePatch->RefreshDistanceM()) : 48.0) && !PendingShorePatch.IsValid() && PlanetHandle)
    {
        PendingShorePatch = Async(EAsyncExecution::ThreadPool,
            [Planet = PlanetHandle, CentreM, SeaMm = LoadParams.SeaMm]() -> TSharedPtr<const FSCSeaShorePatch>
        {
            auto Patch = MakeShared<FSCSeaShorePatch>();
            Patch->CentreM = CentreM;
            const FVector Up = CentreM.GetSafeNormal();
            const FVector Reference = FMath::Abs(Up.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector;
            Patch->AxisX = FVector::CrossProduct(Reference, Up).GetSafeNormal();
            Patch->AxisY = FVector::CrossProduct(Up, Patch->AxisX);
            const auto Depth = [&](float X, float Y, float& DepthM)
            {
                const FVector Dir = (CentreM + X * Patch->AxisX + Y * Patch->AxisY).GetSafeNormal();
                const double Direction[] = {Dir.X, Dir.Y, Dir.Z};
                int32 HeightMm = 0;
                if (Planet->Height(0, Direction, HeightMm, true) != UC_OK) return false;
                DepthM = float((double(SeaMm) - HeightMm) * 0.001);
                return true;
            };
            if (!Patch->SampleDepth(Depth)) return {};
            if (Patch->DepthExposure.IsEmpty()) return Patch;
            Patch->BuildExposure();
            return Patch;
        });
    }
    return ShorePatch && DistanceSq < FMath::Square(115.0) && !ShorePatch->DepthExposure.IsEmpty() ? ShorePatch : nullptr;
}

void AUCPlanetHost::SetShoreMaterialPatch(TSharedPtr<const FSCSeaShorePatch> Patch)
{
    if (MaterialShorePatch == Patch) return;
    MaterialShorePatch = MoveTemp(Patch);
    ShoreExposureTexture = nullptr;
    if (MaterialShorePatch)
    {
        constexpr int32 Side = FSCSeaShorePatch::Side;
        ShoreExposureTexture = UTexture2D::CreateTransient(Side, Side, PF_G8);
        if (ShoreExposureTexture)
        {
            FTexture2DMipMap& Mip = ShoreExposureTexture->GetPlatformData()->Mips[0];
            auto* Pixels = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
            for (const FVector2f& Post : MaterialShorePatch->DepthExposure)
                *Pixels++ = uint8(FMath::RoundToInt(255.f * Post.Y));
            Mip.BulkData.Unlock();
            ShoreExposureTexture->SRGB = false;
            ShoreExposureTexture->Filter = TF_Bilinear;
            ShoreExposureTexture->UpdateResource();
        }
    }
    if (SeaMaterial) ApplyShoreMaterialPatch(*SeaMaterial);
    if (UMaterialInstanceDynamic* Ground = Cast<UMaterialInstanceDynamic>(GroundMaterial.Get())) ApplyShoreMaterialPatch(*Ground);
}

void AUCPlanetHost::ApplyShoreMaterialPatch(UMaterialInstanceDynamic& Material) const
{
    const bool bHasPatch = MaterialShorePatch && ShoreExposureTexture;
    Material.SetScalarParameterValue(TEXT("ShorePatchSide"), bHasPatch ? float(FSCSeaShorePatch::Side) : 0.f);
    if (!bHasPatch) return;
    const FVector Centre = MaterialShorePatch->CentreM / SCSeaSpectrum::MeshCellM;
    const FVector Origin(FMath::FloorToDouble(Centre.X), FMath::FloorToDouble(Centre.Y), FMath::FloorToDouble(Centre.Z));
    Material.SetVectorParameterValue(TEXT("ShorePatchCell"), FLinearColor(Origin));
    Material.SetVectorParameterValue(TEXT("ShorePatchOffset"), FLinearColor(Centre - Origin));
    Material.SetVectorParameterValue(TEXT("ShorePatchX"), FLinearColor(MaterialShorePatch->AxisX));
    Material.SetVectorParameterValue(TEXT("ShorePatchY"), FLinearColor(MaterialShorePatch->AxisY));
    Material.SetScalarParameterValue(TEXT("ShorePatchStepM"), FSCSeaShorePatch::StepM);
    Material.SetTextureParameterValue(TEXT("ShoreExposure"), ShoreExposureTexture);
}

void AUCPlanetHost::UpdateSunRotation(uint64 Tick)
{
    if (!bSunOverride)
    {
        UCSky::BodyToSun(SunBody, Tick, SunToDirection);
    }
    else if (bSunRelativeToPose)
    {
        const FVector Up = CurrentPose.Up.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::XAxisVector);
        const double ElRad = FMath::DegreesToRadians(SunElevationDeg);
        SunToDirection = LocalHorizontalFromAzimuth(SunAzimuthDeg) * std::cos(ElRad) + Up * std::sin(ElRad);
    }
    if (const ACameraActor* Camera = CameraActor.Get())
        Sky.ApplyBody(Camera->GetActorLocation(), SunToDirection, SunLux);
    const FVector Sun = SunToDirection.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
    const FLinearColor SunDirection(float(Sun.X), float(Sun.Y), float(Sun.Z), 0.f);
    const auto SetSun = [&](UMaterialInstanceDynamic& Material)
    {
        Material.SetVectorParameterValue(TEXT("SunDirection"), SunDirection);
        Material.SetScalarParameterValue(TEXT("SunLux"), FMath::Max(0.f, SunLux));
    };
    if (SeaMaterial) SetSun(*SeaMaterial);
    if (UMaterialInstanceDynamic* Ground = Cast<UMaterialInstanceDynamic>(GroundMaterial.Get())) SetSun(*Ground);
}

void AUCPlanetHost::RefreshAir()
{
    double FloorM = LoadParams.SeaMm * 0.001;
    if (!LoadParams.DrawsSea())
    {
        FloorM = SelectionBody.FallbackBound.MinM;
        if (bBakeReady && PlanetHandle.IsValid())
        {
            double LowestM = TNumericLimits<double>::Max();
            for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
            {
                int32 RootMm[2];
                if (PlanetHandle->Bound(0, Face, 0, 0, 0, RootMm) != UC_OK)
                {
                    LowestM = FloorM;
                    break;
                }
                LowestM = FMath::Min(LowestM, RootMm[0] * 0.001);
            }
            FloorM = LowestM;
        }
    }
    SkyBody.BottomRadiusKm = float(FMath::Max(0.1, (SelectionBody.RadiusM + FloorM - UCSky::AirBelowGroundM) * 0.001));
    SkyBody.bAirless = LoadParams.bAirless;
    Sky.SetBody(SkyBody);
}

void AUCPlanetHost::ResolveGroundMaterial(FString& Detail)
{
    // The prepared orbit colours contain water, so a dry body uses the terrain palette at every distance.
    // Wrap prepared materials in a transient MID so FSCTerrainLayerAtlas binds at run time without touching assets.
    UMaterialInterface* Base = UCPlanetGround::ResolveMaterial(this, GroundContentRoot, LoadParams.DrawsSea() ? OrbitKeyHex : FString(),
                                                               GroundMaterialKind, bOrbitMapsMatched, Detail);
    UMaterialInterface* Palette = nullptr;
    if (LoadParams.DrawsSea() && GroundMaterialKind == TEXT("fallback"))
    {
        // The vertex palette and wet shore also work without a prepared ground kit.
        Palette = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/SCBridge/Materials/MI_SC_PlanetGroundFallback.MI_SC_PlanetGroundFallback"));
        if (Palette) Base = Palette;
    }
    if (Base && (Palette || GroundMaterialKind != TEXT("fallback")))
    {
        UMaterialInstanceDynamic* Ground = UMaterialInstanceDynamic::Create(Base, this);
        ApplyShoreMaterialPatch(*Ground);
        GroundMaterial = Ground;
    }
    else
    {
        GroundMaterial = Base;
    }
}

void AUCPlanetHost::RebuildTileFactory()
{
    if (TileFactory)
    {
        TileFactory->Shutdown();
        TileFactory.Reset();
    }
    if (TileBuilder)
    {
        TileBuilder->CancelAndJoin();
        TileBuilder.Reset();
    }
    if (!PlanetHandle.IsValid()) return;

    const TOptional<int32> SeaMm = LoadParams.DrawsSea() ? TOptional<int32>(LoadParams.SeaMm) : TOptional<int32>();
    const bool bUseLayerAtlas = GroundMaterialKind != TEXT("fallback") && Cast<UMaterialInstanceDynamic>(GroundMaterial.Get()) != nullptr;
    TileBuilder = MakeShared<FUCPlanetTileBuilder>(
        this, PlanetHandle, SelectionBody.RadiusM, GroundMaterial.Get(), SeaMaterial.Get(), SeaMm, SelectionBody.LeafLevel, bUseLayerAtlas);
    if (TileFailFilterForTest) TileBuilder->SetTileFailFilterForTest(TileFailFilterForTest);

    FSCPlanetFactoryConfig FactoryCfg;
    FactoryCfg.PlainWorkers = LoadParams.PlainWorkers > 0
        ? LoadParams.PlainWorkers
        : FMath::Max(1, CVarUCPlanetPlainWorkers.GetValueOnGameThread());
    FactoryCfg.ColdStartPlainWorkers = FMath::Max(4, FactoryCfg.PlainWorkers);
    FactoryCfg.NaniteWorkers = LoadParams.NaniteWorkers >= 0
        ? LoadParams.NaniteWorkers
        : FMath::Max(0, CVarUCPlanetNaniteWorkers.GetValueOnGameThread());
    TileFactory = MakeUnique<FSCPlanetFactory>(SelectionBody, *TileBuilder, FactoryCfg);
}

double AUCPlanetHost::CurrentWallSeconds() const
{
    return FPlatformTime::Seconds() + TestClockOffsetS;
}

bool AUCPlanetHost::QueryHeightMm(const FVector& UnitDir, int32& OutMm, bool bRender) const
{
    if (!bBakeReady || !IsLoaded()) return false;
    const FVector D = UnitDir.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::XAxisVector);
    const double Arr[3] = {D.X, D.Y, D.Z};
    return PlanetHandle->Height(0, Arr, OutMm, bRender) == UC_OK;
}

bool AUCPlanetHost::QueryTile(const FSCPlanetNode& Node, UcPlanetTile& OutTile, TArray<UcPlanetPost>& OutPosts) const
{
    if (!bBakeReady || !IsLoaded()) return false;
    OutTile = UCSim::Record<UcPlanetTile>();
    return PlanetHandle->Tile(0, Node.Face, Node.Level, Node.I, Node.J, OutTile, OutPosts) == UC_OK;
}

void AUCPlanetHost::GetDrawnTiles(TArray<FDrawnTileInfo>& Out) const
{
    Out.Reset();
    if (!TileFactory || !TileBuilder) return;
    TArray<FSCPlanetDrawnTile> FactoryDrawn;
    TileFactory->GetDrawnTiles(FactoryDrawn);
    Out.Reserve(FactoryDrawn.Num());
    for (const FSCPlanetDrawnTile& Item : FactoryDrawn)
    {
        if (const UStaticMeshComponent* Comp = TileBuilder->FindComponent(Item.ComponentHandle))
        {
            Out.Add({Item.Node, Comp});
        }
    }
}

void AUCPlanetHost::SetGroundContentRootForTest(const FString& Root)
{
    GroundContentRoot = Root;
}

void AUCPlanetHost::SetTileFailFilterForTest(TFunction<bool(const FSCPlanetNode&)> Filter)
{
    TileFailFilterForTest = MoveTemp(Filter);
    if (TileBuilder) TileBuilder->SetTileFailFilterForTest(TileFailFilterForTest);
}

void AUCPlanetHost::AdvanceClockForTest(double DeltaSeconds)
{
    TestClockOffsetS += DeltaSeconds;
}

void AUCPlanetHost::WaitForInFlightTasksForTest()
{
    if (TileBuilder) TileBuilder->WaitForInFlightPlainTasksForTest();
}

int32 AUCPlanetHost::GetWorkerLaunchCountForTest(const FSCPlanetNode& Node) const
{
    return TileBuilder ? TileBuilder->GetWorkerLaunchCountForTest(Node) : 0;
}

bool AUCPlanetHost::WasNodeInstalledForTest(const FSCPlanetNode& Node) const
{
    return TileBuilder ? TileBuilder->WasNodeInstalledForTest(Node) : false;
}

int32 AUCPlanetHost::GetInstalledTileCountForTest() const
{
    return TileBuilder ? TileBuilder->GetInstalledTileCountForTest() : 0;
}

int32 AUCPlanetHost::GetDiscardedObsoleteCountForTest() const
{
    return TileFactory ? int32(TileFactory->GetDiscardedObsoleteCount()) : 0;
}

int32 AUCPlanetHost::GetFailedTileCount() const
{
    return TileFactory ? TileFactory->GetGivenUpTileCount() : 0;
}

double AUCPlanetHost::QueryGroundHeightM(const FVector& UnitDir, bool bRender) const
{
    int32 HeightMm = 0;
    if (!QueryHeightMm(UnitDir, HeightMm, bRender)) return 0.0;
    return double(HeightMm) * 0.001;
}

double AUCPlanetHost::QuerySurfaceHeightM(const FVector& UnitDir, uint64 Tick) const
{
    if (!bRideSea || !LoadParams.DrawsSea()) return QueryGroundHeightM(UnitDir);
    const double GroundM = QueryGroundHeightM(UnitDir, true);
    const double SeaM = double(LoadParams.SeaMm) * 0.001;
    const double DepthM = SeaM - GroundM;
    if (DepthM < -SCSeaShore::RunupLimitM) return GroundM;
    const FVector Up = UnitDir.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::XAxisVector);
    const double SeaRadiusM = double(LoadParams.RadiusM) + SeaM - UCPlanetSea::SurfaceBiasCm * 0.01;
    const FVector SeaPosM = Up * SeaRadiusM;
    FVector ShoreGradient = FVector::ZeroVector;
    if (DepthM < 16.0)
    {
        const FVector A = FVector::CrossProduct(FMath::Abs(Up.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector, Up).GetSafeNormal();
        const FVector B = FVector::CrossProduct(Up, A);
        const auto Rise = [&](const FVector& Along)
        {
            constexpr double StepM = 1.0;
            const double T = StepM / SeaRadiusM;
            return (QueryGroundHeightM((Up + T * Along).GetSafeNormal(), true)
                - QueryGroundHeightM((Up - T * Along).GetSafeNormal(), true)) / (2.0 * StepM);
        };
        ShoreGradient = -A * Rise(A) - B * Rise(B);
    }
    const float ShoreExposure = MaterialShorePatch
        ? FMath::Lerp(1.f, MaterialShorePatch->ExposureAt(SeaPosM), MaterialShoreInfluence) : 1.f;
    const FVector Wave = UCPlanetSea::EvaluateWave(SeaPosM, float(DepthM), 0.f, 3, LoadParams.Seed, Tick,
        WindDirection, WindSpeedMps, SeaFadeStartM, SeaFadeEndM, ShoreGradient, ShoreExposure,
        UCPlanetSea::LeafSpacingM(SelectionBody.RadiusM, SelectionBody.LeafLevel));
    return FMath::Max(GroundM, SeaM - UCPlanetSea::SurfaceBiasCm * 0.01 + FVector::DotProduct(Wave, Up));
}

void AUCPlanetHost::ApplyPoseNow(bool bSmoothMove)
{
    ActiveLeg.BodyRadiusM = double(LoadParams.RadiusM);
    const FVector PrevPosM = CurrentPose.PositionM;
    const bool bHadPrevPose = !PrevPosM.IsZero();
    const uint64 Tick = ClockTick();
    auto SurfaceFn = [this, Tick](const FVector& Up) { return QuerySurfaceHeightM(Up, Tick); };
    CurrentPose = UCPlanet::PoseAt(ActiveLeg, ActiveLegTimeS, SurfaceFn);

    if (bPlayingLeg && ActiveLeg.Keys.Num() >= 2)
    {
        const double EndS = ActiveLeg.Keys.Last().TimeS;
        const double StepS = FMath::Min(0.05, FMath::Max(1e-3, EndS - ActiveLegTimeS));
        if (ActiveLegTimeS < EndS)
        {
            const FUCPlanetPose NextPose = UCPlanet::PoseAt(ActiveLeg, FMath::Min(EndS, ActiveLegTimeS + StepS), SurfaceFn);
            CurrentVelocityMps = (NextPose.PositionM - CurrentPose.PositionM) / StepS;
        }
        else
        {
            CurrentVelocityMps = FVector::ZeroVector;
        }
    }
    else
    {
        CurrentVelocityMps = FVector::ZeroVector;
    }

    const FTransform CamTransform = CurrentPose.WorldTransformCm();
    if (ACameraActor* Cam = CameraActor.Get())
    {
        Cam->SetActorTransform(CamTransform, false, nullptr, ETeleportType::TeleportPhysics);
        Cam->GetCameraComponent()->SetFieldOfView(CameraFovDeg);
        if (APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
        {
            if (PC->GetViewTarget() != Cam) PC->SetViewTarget(Cam);
        }
    }
    UpdateSunRotation(ClockTick());
    if (bBakeReady)
    {
        bPosePending = false;
        if (!bSmoothMove)
        {
            PoseStartWallS = FPlatformTime::Seconds();
            FirstFullSeconds = -1.0;
            bMeasuredFirstFull = false;
        }
        if (TileFactory)
        {
            if (bPendingResetStats)
            {
                TileFactory->ResetLegStats();
                if (OverflowLog) OverflowLog->Reset();
                bPendingResetStats = false;
            }
            const bool bJumpedFar = !bHadPrevPose || (CurrentPose.PositionM - PrevPosM).Size() > 500.0;
            if ((!bPlayingLeg && !bSmoothMove) || bJumpedFar) TileFactory->NoteTeleport();
            else TileFactory->MarkSelectionDirty();
        }
    }
}

void AUCPlanetHost::AdvanceLegPlayback(double DeltaSeconds)
{
    if (!bPlayingLeg || ActiveLeg.Keys.Num() < 2) return;
    const double Dt = FMath::Max(0.0, DeltaSeconds);
    const double EndS = ActiveLeg.Keys.Last().TimeS;
    const FVector PrevPosM = CurrentPose.PositionM;

    ActiveLegTimeS += Dt;
    const bool bFinishedLeg = ActiveLegTimeS >= EndS;
    if (bFinishedLeg)
    {
        ActiveLegTimeS = EndS;
        bPlayingLeg = false;
    }

    const uint64 Tick = ClockTick();
    auto SurfaceFn = [this, Tick](const FVector& Up) { return QuerySurfaceHeightM(Up, Tick); };
    CurrentPose = UCPlanet::PoseAt(ActiveLeg, ActiveLegTimeS, SurfaceFn);
    if (Dt > 1e-6)
    {
        CurrentVelocityMps = (CurrentPose.PositionM - PrevPosM) / Dt;
    }

    const FVector Up = CurrentPose.Up;
    LastLatDeg = FMath::RadiansToDegrees(std::asin(FMath::Clamp(Up.Z, -1.0, 1.0)));
    if (FMath::Abs(Up.Z) < 0.999999) LastLonDeg = FMath::RadiansToDegrees(std::atan2(-Up.Y, Up.X));

    const FTransform CamTransform = CurrentPose.WorldTransformCm();
    if (ACameraActor* Cam = CameraActor.Get())
    {
        Cam->SetActorTransform(CamTransform, false, nullptr, ETeleportType::TeleportPhysics);
    }
    UpdateSunRotation(ClockTick());
    if (bFinishedLeg && TileFactory)
    {
        const FSCPlanetFactoryStats S = TileFactory->Stats();
        const int32 Overflows = OverflowLog ? OverflowLog->Snapshot().Num() : 0;
        UE_LOGF(LogUCPlanetHost, Display,
                "PLANET_LEG_END dur_s=%.2f speed_mps=%.1f finest_lv=%u plain_rate=%.2f nanite_rate=%.2f "
                "drawn=%d(plain=%d,nanite=%d) plain_share=%.3f plain_share_mean=%.3f "
                "holes=%lld level_jumps=%lld late=%lld(pending=%d) max_req_ms=%.1f "
                "dbl_frames=%lld dbl_max=%d gt_ms_tile=%.4f gt_worst_tick=%.3f gt_worst_tile=%.3f "
                "plain_build_ms=%.2f installed_plain=%lld frame_ms=%.2f overflows=%d",
                EndS - ActiveLeg.Keys[0].TimeS, CurrentVelocityMps.Size(), S.FinestAllowedLevel,
                S.PlainRateTilesPerSec, S.NaniteRateTilesPerSec, S.TilesDrawn, S.TilesDrawnPlain, S.TilesDrawnNanite,
                S.PlainShare, S.PlainShareMean, S.HolesSeen, S.LevelJumpViolations, S.LateTiles, S.LateTilesPending,
                S.MaxRequestToDrawMs, S.DoubleDrawFrames, S.MaxDoubleDrawFrames, S.GtMsPerTile,
                S.GtWorstInstallTickMs, S.GtWorstTileInstallMs, S.PlainBuildMsMean, S.TilesInstalledPlain,
                MedianFrameMs(), Overflows);
    }
}

bool AUCPlanetHost::SetPoseLeg(const FUCPlanetLeg& Leg, double TimeS, double KeyLatDeg, double KeyLonDeg, double KeyHeadingDeg,
                               double KeyPitchDeg, double KeyRollDeg, TOptional<float> FovDeg, FString& OutError,
                               bool bPlay, bool bResetStats, bool bInRideSea)
{
    if (!IsLoaded())
    {
        OutError = TEXT("No planet is loaded; call /planet/load first.");
        return false;
    }
    if (bBakeFailed)
    {
        OutError = BakeFailureText.IsEmpty() ? TEXT("The planet bake failed.") : BakeFailureText;
        return false;
    }
    if (Leg.Keys.IsEmpty() || !FMath::IsFinite(TimeS))
    {
        OutError = TEXT("A pose needs at least one key and a finite time.");
        return false;
    }
    if (FovDeg.IsSet() && (!FMath::IsFinite(*FovDeg) || *FovDeg <= 1.f || *FovDeg >= 179.f))
    {
        OutError = TEXT("fov must be between 1 and 179 degrees.");
        return false;
    }
    ActiveLeg = Leg;
    ActiveLeg.BodyRadiusM = double(LoadParams.RadiusM);
    ActiveLegTimeS = TimeS;
    bPlayingLeg = bPlay && ActiveLeg.Keys.Num() >= 2 && ActiveLegTimeS < ActiveLeg.Keys.Last().TimeS;
    bRideSea = bInRideSea;
    bPendingResetStats = bResetStats || bPlayingLeg;
    LastLatDeg = KeyLatDeg;
    LastLonDeg = KeyLonDeg;
    LastHeadingDeg = KeyHeadingDeg;
    LastPitchDeg = KeyPitchDeg;
    LastRollDeg = KeyRollDeg;
    if (FovDeg.IsSet()) CameraFovDeg = *FovDeg;
    ++PoseGeneration;
    bPosePending = true;
    ApplyPoseNow();
    return true;
}

bool AUCPlanetHost::SetSun(const FUCPlanetSunParams& Params, FString& OutError)
{
    if (!IsLoaded())
    {
        OutError = TEXT("No planet is loaded; call /planet/load first.");
        return false;
    }
    if (Params.bHasLux && (!FMath::IsFinite(Params.Lux) || Params.Lux < 0.f))
    {
        OutError = TEXT("lux must be a finite non-negative number.");
        return false;
    }
    FUCPlanetLoadParams Proposed = LoadParams;
    if (Params.bHasAirless) Proposed.bAirless = Params.bAirless;
    UMaterialInstanceDynamic* NewSea = SeaMaterial.Get();
    if (Proposed.DrawsSea() && !NewSea)
    {
        NewSea = UCPlanetSea::CreateMaterial(*this);
        if (!NewSea)
        {
            OutError = TEXT("The SCBridge planet sea material is missing.");
            return false;
        }
    }
    if (Params.bHasDirection)
    {
        if (Params.Direction.ContainsNaN() || Params.Direction.SizeSquared() < 1e-12)
        {
            OutError = TEXT("sun direction must be a finite non-zero vector.");
            return false;
        }
        bSunOverride = true;
        bSunRelativeToPose = false;
        SunToDirection = Params.Direction.GetSafeNormal();
    }
    else if (Params.bHasElevation || Params.bHasAzimuth)
    {
        if (Params.bHasElevation && (!FMath::IsFinite(Params.ElevationDeg) || Params.ElevationDeg < -90.0 || Params.ElevationDeg > 90.0))
        {
            OutError = TEXT("elevation must be between -90 and 90 degrees.");
            return false;
        }
        if (Params.bHasAzimuth && !FMath::IsFinite(Params.AzimuthDeg))
        {
            OutError = TEXT("azimuth must be finite.");
            return false;
        }
        bSunOverride = true;
        bSunRelativeToPose = true;
        if (Params.bHasElevation) SunElevationDeg = Params.ElevationDeg;
        if (Params.bHasAzimuth) SunAzimuthDeg = Params.AzimuthDeg;
    }
    if (Params.bHasLux) SunLux = Params.Lux;
    if (Proposed.bAirless != LoadParams.bAirless)
    {
        const bool bSeaChanged = Proposed.DrawsSea() != LoadParams.DrawsSea();
        LoadParams.bAirless = Proposed.bAirless;
        if (bSeaChanged)
        {
            if (TileFactory)
            {
                TileFactory->Shutdown();
                TileFactory.Reset();
            }
            if (TileBuilder)
            {
                TileBuilder->CancelAndJoin();
                TileBuilder.Reset();
            }
            SeaGpu.Reset();
            SeaMaterial = LoadParams.DrawsSea() ? NewSea : nullptr;
            if (SeaMaterial) ApplyShoreMaterialPatch(*SeaMaterial);
            UpdateSeaTextures(ClockTick());
            SelectionBody.FallbackBound = FSCPlanetBody().FallbackBound;
            if (LoadParams.DrawsSea())
                SelectionBody.FallbackBound.MaxM = FMath::Max(SelectionBody.FallbackBound.MaxM, LoadParams.SeaMm * 0.001);
            if (bBakeReady)
            {
                FString Detail;
                ResolveGroundMaterial(Detail);
                RebuildTileFactory();
                ApplyPoseNow();
            }
        }
        RefreshAir();
    }
    UpdateSunRotation(ClockTick());
    return true;
}

bool AUCPlanetHost::SetWind(const FUCPlanetWindParams& Params, FString& OutError)
{
    if (!IsLoaded())
    {
        OutError = TEXT("No planet is loaded; call /planet/load first.");
        return false;
    }
    if (Params.bHasSpeed && (!FMath::IsFinite(Params.SpeedMps) || Params.SpeedMps < 0.f || Params.SpeedMps > 100.f))
    {
        OutError = TEXT("wind speed must be between 0 and 100 m/s.");
        return false;
    }
    if (Params.bHasDirection && (Params.Direction.ContainsNaN() || Params.Direction.SizeSquared() < 1e-12))
    {
        OutError = TEXT("wind direction must be a finite non-zero vector.");
        return false;
    }
    if (Params.bHasAzimuth && !FMath::IsFinite(Params.AzimuthDeg))
    {
        OutError = TEXT("wind azimuth must be finite.");
        return false;
    }
    if (Params.bHasRain && (!FMath::IsFinite(Params.RainIntensity) || Params.RainIntensity < 0.f || Params.RainIntensity > 1.f))
    {
        OutError = TEXT("rain must be between 0 and 1.");
        return false;
    }
    const float PreviousSpeed = WindSpeedMps;
    const FVector PreviousDirection = WindDirection;
    if (Params.bReset)
    {
        bWindOverride = false;
        const FUCSkyWind Default = UCSky::DefaultWind();
        WindDirection = Default.Direction;
        WindSpeedMps = Default.SpeedMps;
        RainIntensity = 0.f;
    }
    if (Params.bHasDirection)
    {
        bWindOverride = true;
        WindDirection = Params.Direction.GetSafeNormal();
    }
    else if (Params.bHasAzimuth)
    {
        bWindOverride = true;
        WindDirection = LocalHorizontalFromAzimuth(Params.AzimuthDeg);
    }
    if (Params.bHasSpeed)
    {
        bWindOverride = true;
        WindSpeedMps = Params.SpeedMps;
    }
    if (Params.bHasRain)
    {
        RainIntensity = Params.RainIntensity;
    }
    UpdateSea(ClockTick());
    if (SeaGpu && (WindSpeedMps != PreviousSpeed || WindDirection != PreviousDirection))
        SeaGpu->InvalidateFoam();
    UpdateSeaTextures(ClockTick());
    return true;
}

bool AUCPlanetHost::IsBusy() const
{
    if (!IsLoaded() || bBakeFailed) return false;
    if (!bBakeReady || bPosePending || bPlayingLeg || !TileFactory) return true;
    return TileFactory->IsBusy();
}

bool AUCPlanetHost::IsSettled() const
{
    if (!IsLoaded() || !bBakeReady || bBakeFailed || bPosePending || bPlayingLeg || !TileFactory) return false;
    return TileFactory->IsSettled();
}

double AUCPlanetHost::MedianFrameMs() const
{
    if (RecentFrameMs.IsEmpty()) return 0.0;
    TArray<double> Sorted = RecentFrameMs;
    Sorted.Sort();
    return Sorted[Sorted.Num() / 2];
}

void AUCPlanetHost::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    StepHost(DeltaSeconds);
}

void AUCPlanetHost::StepHost(float DeltaSeconds)
{
    if (!IsLoaded()) return;

    if (DeltaSeconds > 0.f && FMath::IsFinite(DeltaSeconds))
    {
        SunElapsedS += DeltaSeconds;
        const double Ms = double(DeltaSeconds) * 1000.0;
        if (RecentFrameMs.Num() < FrameHistorySize) RecentFrameMs.Add(Ms);
        else RecentFrameMs[FrameMsCursor % FrameHistorySize] = Ms;
        ++FrameMsCursor;
    }

    const uint64 Tick = ClockTick();
    if (!GetWorld()->IsPaused()) LastLiveTick = LiveClockTick();
    UpdateSunRotation(Tick);
    UpdateSea(Tick);

    // 1. Poll background bake status until ready or failed.
    if (!bBakeReady && !bBakeFailed)
    {
        const uint32 Rc = PlanetHandle->Status(LastBakeStatus);
        if (Rc != UC_OK)
        {
            bBakeFailed = true;
            BakeFailureText = FString::Printf(TEXT("planet_status failed (code %u)."), Rc);
            return;
        }
        if (LastBakeStatus.result != UC_OK)
        {
            bBakeFailed = true;
            BakeFailureText = FString::Printf(TEXT("planet bake ended with code %u."), LastBakeStatus.result);
            return;
        }
        if (LastBakeStatus.phase != UC_PLANET_PHASE_READY)
        {
            if (USCViewerSubsystem* V = USCViewerSubsystem::Get(this)) V->NoteLoading();
            return;
        }
        const uint32 BodyRc = PlanetHandle->Body(0, BodyInfo);
        if (BodyRc != UC_OK || BodyInfo.levels == 0)
        {
            bBakeFailed = true;
            BakeFailureText = FString::Printf(TEXT("planet_body failed (code %u)."), BodyRc);
            return;
        }
        SelectionBody.RadiusM = double(BodyInfo.radius_m);
        SelectionBody.LeafLevel = uint8(BodyInfo.levels - 1);
        SelectionBody.CoarsestLevel = 0;
        SelectionBody.PlainRateTilesPerSec = 30.0;
        OrbitKeyHex = (BodyInfo.size >= UC_PLANET_BODY_INFO_SIZE_V3_1) ? DigestHex(BodyInfo.orbit_key) : FString();
        FString GroundDetail;
        ResolveGroundMaterial(GroundDetail);
        RebuildTileFactory();
        bBakeReady = true;
        RefreshAir();
        ApplyPoseNow();
        UpdateSea(ClockTick());
        const int32 PlainW = LoadParams.PlainWorkers > 0
            ? LoadParams.PlainWorkers
            : FMath::Max(1, CVarUCPlanetPlainWorkers.GetValueOnGameThread());
        const int32 NaniteW = LoadParams.NaniteWorkers >= 0
            ? LoadParams.NaniteWorkers
            : FMath::Max(0, CVarUCPlanetNaniteWorkers.GetValueOnGameThread());
        UE_LOGF(LogUCPlanetHost, Display, "PLANET_READY radius_m=%u k=%u levels=%u ground=%ls (%ls) sea=%d plain_workers=%d nanite_workers=%d",
                BodyInfo.radius_m, BodyInfo.k, BodyInfo.levels, *GroundMaterialKind, *GroundDetail,
                LoadParams.DrawsSea() ? 1 : 0, PlainW, NaniteW);
    }
    if (bBakeFailed || !TileFactory) return;

    // 2. Advance real-time scripted flight leg playback if active, or ride moving sea surface when stationary.
    if (bPlayingLeg)
    {
        AdvanceLegPlayback(double(DeltaSeconds));
    }
    else
    {
        CurrentVelocityMps = FVector::ZeroVector;
        if (bRideSea && LoadParams.DrawsSea() && !ActiveLeg.Keys.IsEmpty())
        {
            auto SurfaceFn = [this, Tick](const FVector& Up) { return QuerySurfaceHeightM(Up, Tick); };
            CurrentPose = UCPlanet::PoseAt(ActiveLeg, ActiveLegTimeS, SurfaceFn);
            if (ACameraActor* Cam = CameraActor.Get())
            {
                Cam->SetActorTransform(CurrentPose.WorldTransformCm(), false, nullptr, ETeleportType::TeleportPhysics);
            }
            UpdateSunRotation(Tick);
        }
    }

    // 3. Step the tile factory (speed rule, 2 ms GT budget, proxy-gated swaps, Nanite queue, early release).
    TileFactory->Step(CurrentPose.PositionM, CurrentVelocityMps, CurrentWallSeconds(), double(DeltaSeconds));

    // 4. Keep frame cap open while loading; record first-full time once settled.
    if (IsBusy())
    {
        if (USCViewerSubsystem* V = USCViewerSubsystem::Get(this)) V->NoteLoading();
    }
    else if (!bMeasuredFirstFull && IsSettled())
    {
        FirstFullSeconds = FPlatformTime::Seconds() - PoseStartWallS;
        bMeasuredFirstFull = true;
        const FSCPlanetFactoryStats St = TileFactory->Stats();
        UE_LOGF(LogUCPlanetHost, Display, "PLANET_FULL alt=%.1fm tiles=%d first_full_s=%.3f frame_ms=%.2f gt_ms_tile=%.3f",
                CurrentPose.AltitudeM, St.TilesDrawn, FirstFullSeconds, MedianFrameMs(), St.GtMsPerTile);
    }
}

TSharedRef<FJsonObject> AUCPlanetHost::UnloadedStatusJson()
{
    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("ok"), true);
    O->SetBoolField(TEXT("loaded"), false);
    O->SetStringField(TEXT("phase"), TEXT("none"));
    O->SetNumberField(TEXT("progress"), 0.0);
    O->SetNumberField(TEXT("tiles_wanted"), 0);
    O->SetNumberField(TEXT("tiles_drawn"), 0);
    O->SetNumberField(TEXT("tiles_built"), 0);
    O->SetNumberField(TEXT("tiles_waiting"), 0);
    O->SetNumberField(TEXT("tiles_failed"), 0);
    O->SetStringField(TEXT("ground_material"), TEXT("none"));
    O->SetBoolField(TEXT("orbit_maps_matched"), false);
    O->SetBoolField(TEXT("settled"), false);
    O->SetNumberField(TEXT("handles"), OpenHandleCount());
    FSCPlanetLaunchSettingsSnapshot Snap;
    FString UnusedErr;
    SCPlanetLaunchSettings::Check(UnusedErr, &Snap);
    FUCPlanetTileBuilder::AppendUnloadedStatusJson(Snap, *O);
    return O;
}

TSharedRef<FJsonObject> AUCPlanetHost::StatusJson() const
{
    if (!IsLoaded()) return UnloadedStatusJson();

    const FSCPlanetFactoryStats St = TileFactory ? TileFactory->Stats() : FSCPlanetFactoryStats();

    TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("ok"), true);
    O->SetBoolField(TEXT("loaded"), true);
    O->SetStringField(TEXT("phase"), PhaseName(LastBakeStatus, bBakeFailed));
    const double Progress = LastBakeStatus.total > 0 ? double(LastBakeStatus.done) / double(LastBakeStatus.total) : 0.0;
    O->SetNumberField(TEXT("progress"), Progress);
    O->SetNumberField(TEXT("done"), double(LastBakeStatus.done));
    O->SetNumberField(TEXT("total"), double(LastBakeStatus.total));
    O->SetNumberField(TEXT("result"), double(LastBakeStatus.result));
    if (bBakeFailed && !BakeFailureText.IsEmpty()) O->SetStringField(TEXT("bake_error"), BakeFailureText);

    O->SetNumberField(TEXT("tiles_wanted"), St.TilesWanted);
    O->SetNumberField(TEXT("tiles_drawn"), St.TilesDrawn);
    O->SetNumberField(TEXT("tiles_built"), St.TilesBuilt);
    O->SetNumberField(TEXT("tiles_waiting"), St.TilesWaiting);
    O->SetNumberField(TEXT("tiles_in_flight"), St.PlainInFlight);
    O->SetNumberField(TEXT("tiles_pending_install"), St.PlainPendingInstall);
    O->SetNumberField(TEXT("tiles_failed"), St.TilesFailed);
    O->SetStringField(TEXT("ground_material"), GroundMaterialKind);
    O->SetBoolField(TEXT("orbit_maps_matched"), bOrbitMapsMatched);
    O->SetBoolField(TEXT("settled"), IsSettled());
    O->SetNumberField(TEXT("handles"), OpenHandleCount());
    O->SetNumberField(TEXT("first_full_s"), FirstFullSeconds);
    O->SetNumberField(TEXT("frame_ms"), MedianFrameMs());

    const TArray<FString> Overflows = OverflowLog ? OverflowLog->Snapshot() : TArray<FString>();
    const double LegEndS = !ActiveLeg.Keys.IsEmpty() ? ActiveLeg.Keys.Last().TimeS : 0.0;
    FUCPlanetTileBuilder::AppendStatusJson(St, LaunchSettingsSnapshot, Overflows, bPlayingLeg, ActiveLegTimeS, LegEndS, *O);

    // Least and greatest height across drawn tiles (or cached root bounds before tiles draw).
    bool bHaveHeight = false;
    double MinH = 0.0, MaxH = 0.0;
    if (TileFactory)
    {
        TArray<FSCPlanetDrawnTile> DrawnTiles;
        TileFactory->GetDrawnTiles(DrawnTiles);
        for (const FSCPlanetDrawnTile& Item : DrawnTiles)
        {
            MinH = bHaveHeight ? FMath::Min(MinH, Item.HeightRange.MinM) : Item.HeightRange.MinM;
            MaxH = bHaveHeight ? FMath::Max(MaxH, Item.HeightRange.MaxM) : Item.HeightRange.MaxM;
            bHaveHeight = true;
        }
        if (!bHaveHeight)
        {
            const FSCPlanetBoundCache& Cache = TileFactory->GetBoundCache();
            for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
            {
                if (const FSCPlanetHeightBound* B = Cache.Entries.Find(FSCPlanetNode{Face, 0, 0, 0}))
                {
                    MinH = bHaveHeight ? FMath::Min(MinH, B->MinM) : B->MinM;
                    MaxH = bHaveHeight ? FMath::Max(MaxH, B->MaxM) : B->MaxM;
                    bHaveHeight = true;
                }
            }
        }
    }
    O->SetNumberField(TEXT("min_height_m"), MinH);
    O->SetNumberField(TEXT("max_height_m"), MaxH);

    TSharedRef<FJsonObject> BodyObj = MakeShared<FJsonObject>();
    BodyObj->SetNumberField(TEXT("id"), double(LoadParams.BodyId));
    BodyObj->SetNumberField(TEXT("radius_m"), double(LoadParams.RadiusM));
    BodyObj->SetNumberField(TEXT("sea_mm"), double(LoadParams.SeaMm));
    BodyObj->SetNumberField(TEXT("relief"), LoadParams.Relief);
    BodyObj->SetBoolField(TEXT("airless"), LoadParams.bAirless);
    BodyObj->SetBoolField(TEXT("draw_sea"), LoadParams.DrawsSea());
    BodyObj->SetNumberField(TEXT("k"), double(BodyInfo.k));
    BodyObj->SetNumberField(TEXT("levels"), double(BodyInfo.levels));
    O->SetObjectField(TEXT("body"), BodyObj);

    TSharedRef<FJsonObject> Digests = MakeShared<FJsonObject>();
    Digests->SetStringField(TEXT("pieces"), DigestHex(LastBakeStatus.pieces_digest));
    Digests->SetStringField(TEXT("map"), DigestHex(LastBakeStatus.map_digests[0]));
    if (!OrbitKeyHex.IsEmpty()) Digests->SetStringField(TEXT("orbit_key"), OrbitKeyHex);
    Digests->SetNumberField(TEXT("generator_version"), double(LastBakeStatus.generator_version));
    O->SetObjectField(TEXT("digests"), Digests);

    TSharedRef<FJsonObject> CamObj = MakeShared<FJsonObject>();
    CamObj->SetNumberField(TEXT("lat"), LastLatDeg);
    CamObj->SetNumberField(TEXT("lon"), LastLonDeg);
    CamObj->SetNumberField(TEXT("altitude_m"), CurrentPose.AltitudeM);
    CamObj->SetNumberField(TEXT("ground_height_m"), CurrentPose.GroundHeightM);
    CamObj->SetNumberField(TEXT("heading"), LastHeadingDeg);
    CamObj->SetNumberField(TEXT("pitch"), LastPitchDeg);
    CamObj->SetNumberField(TEXT("roll"), LastRollDeg);
    CamObj->SetNumberField(TEXT("fov"), double(CameraFovDeg));
    TArray<TSharedPtr<FJsonValue>> PosArr = {
        MakeShared<FJsonValueNumber>(CurrentPose.PositionM.X),
        MakeShared<FJsonValueNumber>(CurrentPose.PositionM.Y),
        MakeShared<FJsonValueNumber>(CurrentPose.PositionM.Z),
    };
    CamObj->SetArrayField(TEXT("pos_m"), PosArr);
    O->SetObjectField(TEXT("camera"), CamObj);

    TSharedRef<FJsonObject> SunObj = MakeShared<FJsonObject>();
    const FVector SunUp = CurrentPose.Up.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::XAxisVector);
    const FVector North = LocalHorizontalFromAzimuth(0.0);
    const FVector East = SunUp ^ North;
    const double Elevation = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(SunToDirection | SunUp, -1.0, 1.0)));
    const double Azimuth = FRotator::ClampAxis(FMath::RadiansToDegrees(FMath::Atan2(SunToDirection | East, SunToDirection | North)));
    SunObj->SetNumberField(TEXT("elevation_deg"), bSunRelativeToPose ? SunElevationDeg : Elevation);
    SunObj->SetNumberField(TEXT("azimuth_deg"), bSunRelativeToPose ? SunAzimuthDeg : Azimuth);
    SunObj->SetNumberField(TEXT("lux"), double(SunLux));
    TArray<TSharedPtr<FJsonValue>> SunDirArr = {
        MakeShared<FJsonValueNumber>(SunToDirection.X),
        MakeShared<FJsonValueNumber>(SunToDirection.Y),
        MakeShared<FJsonValueNumber>(SunToDirection.Z),
    };
    SunObj->SetArrayField(TEXT("direction"), SunDirArr);
    O->SetObjectField(TEXT("sun"), SunObj);

    TSharedRef<FJsonObject> WindObj = MakeShared<FJsonObject>();
    WindObj->SetNumberField(TEXT("speed_mps"), double(WindSpeedMps));
    WindObj->SetNumberField(TEXT("rain"), double(RainIntensity));
    WindObj->SetNumberField(TEXT("fade_start_m"), double(SeaFadeStartM[2]));
    WindObj->SetNumberField(TEXT("fade_end_m"), double(SeaFadeEndM[0]));
    WindObj->SetNumberField(TEXT("fade_long_start_m"), double(SeaFadeStartM[0]));
    WindObj->SetNumberField(TEXT("fade_long_end_m"), double(SeaFadeEndM[0]));
    WindObj->SetNumberField(TEXT("fade_mid_start_m"), double(SeaFadeStartM[1]));
    WindObj->SetNumberField(TEXT("fade_mid_end_m"), double(SeaFadeEndM[1]));
    WindObj->SetNumberField(TEXT("fade_short_start_m"), double(SeaFadeStartM[2]));
    WindObj->SetNumberField(TEXT("fade_short_end_m"), double(SeaFadeEndM[2]));
    TArray<TSharedPtr<FJsonValue>> WindDirArr = {
        MakeShared<FJsonValueNumber>(WindDirection.X),
        MakeShared<FJsonValueNumber>(WindDirection.Y),
        MakeShared<FJsonValueNumber>(WindDirection.Z),
    };
    WindObj->SetArrayField(TEXT("direction"), WindDirArr);
    O->SetObjectField(TEXT("wind"), WindObj);
    return O;
}

void AUCPlanetHost::Unload()
{
    if (EnvironmentRequestedHandle.IsValid())
    {
        if (USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(this)) Viewer->OnEnvironmentRequested.Remove(EnvironmentRequestedHandle);
        EnvironmentRequestedHandle.Reset();
    }
    if (TileFactory)
    {
        TileFactory->Shutdown();
        TileFactory.Reset();
    }
    if (TileBuilder)
    {
        TileBuilder->CancelAndJoin();
        TileBuilder.Reset();
    }
    if (OverflowLog)
    {
        OverflowLog->Stop();
        OverflowLog.Reset();
    }
    if (PlanetHandle.IsValid())
    {
        PlanetHandle->Cancel();
        PlanetHandle->Close();
        if (PendingShorePatch.IsValid())
        {
            PendingShorePatch.Wait();
            PendingShorePatch.Reset();
        }
        ShorePatch.Reset();
        PlanetHandle.Reset();
        if (bHandleCounted)
        {
            GOpenPlanetHandles.fetch_sub(1);
            bHandleCounted = false;
        }
    }

    bBakeReady = false;
    bBakeFailed = false;
    bPlayingLeg = false;
    bRideSea = false;
    bPendingResetStats = false;
    CurrentVelocityMps = FVector::ZeroVector;
    LoadGeneration = 0;
    PoseGeneration = 0;
    GroundMaterial = nullptr;
    SeaMaterial = nullptr;
    MaterialShorePatch.Reset();
    ShoreExposureTexture = nullptr;
    LastShoreRenderFrame = MAX_uint64;
    bWindOverride = false;
    RainIntensity = 0.f;
    bBodyRainActive = false;
    SeaView.Reset();
    SeaGpu.Reset();
    CaptureStartedS = -1.0;
    GroundMaterialKind = TEXT("none");
    OrbitKeyHex.Empty();
    bOrbitMapsMatched = false;

    UWorld* World = GetWorld();
    const bool bTearingDown = !World || World->bIsTearingDown;
    Sky.Remove();
    if (!bTearingDown)
    {
        if (APlayerController* PC = World->GetFirstPlayerController();
            PC && CameraActor.IsValid() && PC->GetViewTarget() == CameraActor.Get())
        {
            PC->SetViewTarget(OldViewTarget.IsValid() ? OldViewTarget.Get() : Cast<AActor>(PC->GetPawn()));
        }
        for (const TWeakObjectPtr<AActor>& A : SpawnedActors)
            if (A.IsValid()) A->Destroy();
        for (int32 I = PutBack.Num() - 1; I >= 0; --I) PutBack[I]();
    }
    else
    {
        // Even on world teardown, always unset process-wide temporary CVars.
        if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Clipmap.LastLevel")))
            CVar->Unset(ECVF_SetByTemp, PlanetCVarTag);
    }

    SpawnedActors.Reset();
    PutBack.Reset();
    CameraActor.Reset();
    OldViewTarget.Reset();
    bSceneInstalled = false;
}

void AUCPlanetHost::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Unload();
    Super::EndPlay(EndPlayReason);
}
