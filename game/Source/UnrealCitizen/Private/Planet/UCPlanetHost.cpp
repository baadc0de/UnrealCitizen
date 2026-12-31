// WP-W9 §5.4, §5.7-5.9 (J2): AUCPlanetHost implementation.
#include "Planet/UCPlanetHost.h"
#include "Planet/UCPlanetGround.h"
#include "Planet/UCPlanetSea.h"
#include "Planet/UCSky.h"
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
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "SCMeshes.h"
#include "SCSky.h"
#include "SCTerrainTile.h"
#include "SCVehicle.h"
#include "SCViewerExposure.h"
#include "SCViewerSubsystem.h"
#include "Sim/UCSimSubsystem.h"
#include <atomic>
#include <cmath>

DEFINE_LOG_CATEGORY_STATIC(LogUCPlanetHost, Log, All);

namespace
{
std::atomic<int32> GOpenPlanetHandles{0};
std::atomic<uint64> GNextPlanetLoadId{1};
const FName PlanetCVarTag(TEXT("UCPlanetHost"));
constexpr int32 MaxInFlightWorkers = 4;
constexpr int32 MaxInstallsPerFrame = 8;
constexpr int32 MaxBoundQuestionsPerTick = 32;
constexpr int32 FrameHistorySize = 64;
constexpr int32 MaxTileRetries = 3;
constexpr double InitialTileBackoffS = 0.5;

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

class FUCPlanetBoundsAdapter final : public ISCPlanetBounds
{
public:
    FUCPlanet* Planet = nullptr;
    uint32 BodyIndex = 0;
    TOptional<double> SeaLevelM;

    bool Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const override
    {
        if (!Planet) return false;
        int32 Mm[2] = {0, 0};
        if (Planet->Bound(BodyIndex, Node.Face, Node.Level, Node.I, Node.J, Mm) != UC_OK) return false;
        Out.MinM = double(Mm[0]) * 0.001;
        Out.MaxM = double(Mm[1]) * 0.001;
        if (SeaLevelM.IsSet()) Out.MaxM = FMath::Max(Out.MaxM, *SeaLevelM);
        return true;
    }
};
} // namespace

struct AUCPlanetHost::FWorkerState
{
    TSharedPtr<FUCPlanet> Planet;
    std::atomic<bool> bCancelled{false};
    FCriticalSection CompletedMutex;
    TArray<FCompletedTile> Completed;
};

AUCPlanetHost::AUCPlanetHost()
{
#if SC_WITH_RPC
    // The frame capture's console steps evaluate the loaded leg and sea wind on its output clock.
    static FAutoConsoleCommandWithWorldAndArgs PoseTime(
        TEXT("uc.Planet.PoseTime"), TEXT("Evaluate the planet camera's current leg at a time in seconds."),
        FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
            double TimeS = 0.0;
            AUCPlanetHost* Host = Find(World);
            if (Host && Host->IsBakeReady() && Args.Num() == 1 && LexTryParseString(TimeS, *Args[0]) && FMath::IsFinite(TimeS))
            {
                Host->ActiveLegTimeS = TimeS;
                Host->ApplyPoseNow();
            }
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
    return Workers.IsValid() && Workers->Planet.IsValid();
}

bool AUCPlanetHost::Load(const FUCPlanetLoadParams& Params, FString& OutError)
{
    if (IsLoaded())
    {
        OutError = TEXT("A planet is already loaded; call /planet/unload first.");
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
    bSunOverride = false;
    bSunRelativeToPose = false;
    const FUCSkyWind DefaultWind = UCSky::DefaultWind();
    bWindOverride = Params.bHasWindSpeed || Params.bHasWindDirection || Params.bHasWindAzimuth;
    WindDirection = Params.bHasWindDirection ? Params.WindDirection.GetSafeNormal() : DefaultWind.Direction;
    WindSpeedMps = Params.bHasWindSpeed ? Params.WindSpeedMps : DefaultWind.SpeedMps;
    RainIntensity = Params.RainIntensity;
    bBodyRainActive = false;
    bHasLastSeaFrame = false;
    LastWavePhase = PrevWavePhase = 0.f;
    LastWindDirection = PrevWindDirection = WindDirection;
    LastWindSpeedMps = PrevWindSpeedMps = WindSpeedMps;
    SeaFadeStartM = UCPlanetSea::DefaultFadeStartM;
    SeaFadeEndM = UCPlanetSea::DefaultFadeEndM;
    bBakeReady = false;
    bBakeFailed = false;
    BakeFailureText.Empty();
    LastBakeStatus = UCSim::Record<UcPlanetStatus>();
    BodyInfo = UCSim::Record<UcPlanetBodyInfo>();
    SelectionBody = FSCPlanetBody();
    SelectionBody.RadiusM = double(Params.RadiusM);
    if (Params.DrawsSea())
        SelectionBody.FallbackBound.MaxM = FMath::Max(SelectionBody.FallbackBound.MaxM, double(Params.SeaMm) * 0.001);
    BoundCache.Reset();
    LastSelection = FSCPlanetSelection();
    FailedTiles.Reset();
    GivenUpTileCount = 0;
    WorkerLaunchCounts.Reset();
    InstalledNodesForTest.Reset();
    InstalledTileCount = 0;
    DiscardedObsoleteCount = 0;
    RecentFrameMs.Reset();
    FrameMsCursor = 0;
    FirstFullSeconds = -1.0;
    bMeasuredFirstFull = false;
    LoadGeneration = GNextPlanetLoadId.fetch_add(1);
    PoseGeneration = 0;

    Workers = MakeShared<FWorkerState>();
    Workers->Planet = TSharedPtr<FUCPlanet>(Opened.Release());
    GOpenPlanetHandles.fetch_add(1);
    bHandleCounted = true;
    Workers->Planet->Status(LastBakeStatus);

    // Body-fixed root at world origin, offset 0 (WP-W9 §5.8).
    SetActorLocationAndRotation(FVector::ZeroVector, FQuat::Identity, false, nullptr, ETeleportType::TeleportPhysics);
    GroundMaterial = nullptr;
    GroundMaterialKind = TEXT("pending");
    OrbitKeyHex.Empty();
    bOrbitMapsMatched = false;
    if (Viewer) EnvironmentRequestedHandle = Viewer->OnEnvironmentRequested.AddUObject(this, &AUCPlanetHost::EndForEnvironmentChange);
    InstallScene();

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
    UpdateSea(StartTick, true);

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

uint64 AUCPlanetHost::ClockTick() const
{
    if (const UUCSimSubsystem* Sim = UUCSimSubsystem::Get(this); Sim && Sim->HasSession() && Sim->View().Serial > 0)
        return uint64(Sim->View().Tick);
    return SunStartTick + uint64(FMath::Max<int64>(0, FMath::RoundToInt64(SunElapsedS * 60.0)));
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

void AUCPlanetHost::UpdateSea(uint64 Tick, bool bAdvanceFrame)
{
    if (!bWindOverride)
    {
        const FUCSkyWind Sampled = UCSky::SampleWind(CurrentPose.PositionM, Tick);
        WindDirection = Sampled.Direction;
        WindSpeedMps = Sampled.SpeedMps;
    }
    UCPlanetSea::WpoFadeRange(SelectionBody.RadiusM, SelectionBody.LeafLevel, SeaFadeStartM, SeaFadeEndM);
    const float Phase = UCPlanetSea::PhaseAtTick(Tick);
    if (bAdvanceFrame)
    {
        if (!bHasLastSeaFrame)
        {
            PrevWavePhase = Phase;
            PrevWindDirection = WindDirection;
            PrevWindSpeedMps = WindSpeedMps;
        }
        else
        {
            PrevWavePhase = LastWavePhase;
            PrevWindDirection = LastWindDirection;
            PrevWindSpeedMps = LastWindSpeedMps;
        }
        LastWavePhase = Phase;
        LastWindDirection = WindDirection;
        LastWindSpeedMps = WindSpeedMps;
        bHasLastSeaFrame = true;
    }
    if (SeaMaterial)
    {
        UCPlanetSea::ApplyMaterialParameters(*SeaMaterial, Phase, PrevWavePhase, WindDirection, WindSpeedMps,
                                             PrevWindDirection, PrevWindSpeedMps, SeaFadeStartM, SeaFadeEndM);
    }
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

void AUCPlanetHost::UpdateSunRotation(uint64 Tick)
{
    if (!bSunOverride)
    {
        UCSky::BodyToSun(SunBody, Tick, SunToDirection);
    }
    else if (bSunRelativeToPose)
    {
        const FVector Up = CurrentPose.Up.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::XAxisVector);
        const double LatRad = std::asin(FMath::Clamp(Up.Z, -1.0, 1.0));
        const double LonRad = (FMath::Abs(Up.Z) < 0.999999) ? std::atan2(-Up.Y, Up.X) : FMath::DegreesToRadians(LastLonDeg);
        const double SinLat = std::sin(LatRad), CosLat = std::cos(LatRad);
        const double SinLon = std::sin(LonRad), CosLon = std::cos(LonRad);
        const FVector North(-SinLat * CosLon, SinLat * SinLon, CosLat);
        const FVector East(-SinLon, -CosLon, 0.0);
        const double AzRad = FMath::DegreesToRadians(SunAzimuthDeg);
        const double ElRad = FMath::DegreesToRadians(SunElevationDeg);
        SunToDirection = ((North * std::cos(AzRad) + East * std::sin(AzRad)) * std::cos(ElRad) + Up * std::sin(ElRad)).GetSafeNormal();
    }
    if (const ACameraActor* Camera = CameraActor.Get())
        Sky.ApplyBody(Camera->GetActorLocation(), SunToDirection, SunLux);
}

void AUCPlanetHost::RefreshAir()
{
    double FloorM = LoadParams.SeaMm * 0.001;
    if (!LoadParams.DrawsSea())
    {
        FloorM = SelectionBody.FallbackBound.MinM;
        if (bBakeReady)
        {
            double LowestM = TNumericLimits<double>::Max();
            for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
            {
                int32 RootMm[2];
                if (Workers->Planet->Bound(0, Face, 0, 0, 0, RootMm) != UC_OK)
                {
                    LowestM = FloorM;
                    break;
                }
                LowestM = FMath::Min(LowestM, RootMm[0] * 0.001);
            }
            FloorM = LowestM;
        }
    }
    SkyBody.BottomRadiusKm = float(FMath::Max(0.1, (SelectionBody.RadiusM + FloorM - 200.0) * 0.001));
    SkyBody.bAirless = LoadParams.bAirless;
    Sky.SetBody(SkyBody);
}

void AUCPlanetHost::ResolveGroundMaterial(FString& Detail)
{
    // The prepared orbit colours contain water, so a dry body uses the terrain palette at every distance.
    GroundMaterial = UCPlanetGround::ResolveMaterial(this, GroundContentRoot, LoadParams.DrawsSea() ? OrbitKeyHex : FString(),
                                                    GroundMaterialKind, bOrbitMapsMatched, Detail);
}

double AUCPlanetHost::CurrentWallSeconds() const
{
    return FPlatformTime::Seconds() + TestClockOffsetS;
}

bool AUCPlanetHost::QueryHeightMm(const FVector& UnitDir, int32& OutMm) const
{
    if (!bBakeReady || !IsLoaded()) return false;
    const FVector D = UnitDir.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::XAxisVector);
    const double Arr[3] = {D.X, D.Y, D.Z};
    return Workers->Planet->Height(0, Arr, OutMm) == UC_OK;
}

void AUCPlanetHost::GetDrawnTiles(TArray<FDrawnTileInfo>& Out) const
{
    Out.Reset();
    Out.Reserve(Drawn.Num());
    for (const FSCPlanetNode& Node : Drawn)
    {
        if (const FBuiltTile* Entry = Built.Find(Node); Entry && Entry->Component)
        {
            Out.Add({Node, Entry->Component.Get()});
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
}

void AUCPlanetHost::AdvanceClockForTest(double DeltaSeconds)
{
    TestClockOffsetS += DeltaSeconds;
}

void AUCPlanetHost::WaitForInFlightTasksForTest()
{
    if (!ActiveTasks.IsEmpty())
    {
        UE::Tasks::Wait(ActiveTasks);
    }
}

int32 AUCPlanetHost::GetWorkerLaunchCountForTest(const FSCPlanetNode& Node) const
{
    const int32* Count = WorkerLaunchCounts.Find(Node);
    return Count ? *Count : 0;
}

bool AUCPlanetHost::WasNodeInstalledForTest(const FSCPlanetNode& Node) const
{
    return InstalledNodesForTest.Contains(Node);
}

double AUCPlanetHost::QueryGroundHeightM(const FVector& UnitDir) const
{
    int32 HeightMm = 0;
    if (!QueryHeightMm(UnitDir, HeightMm)) return 0.0;
    return double(HeightMm) * 0.001;
}

void AUCPlanetHost::ApplyPoseNow()
{
    ActiveLeg.BodyRadiusM = double(LoadParams.RadiusM);
    CurrentPose = UCPlanet::PoseAt(ActiveLeg, ActiveLegTimeS, [this](const FVector& Up) { return QueryGroundHeightM(Up); });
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
        PoseStartWallS = FPlatformTime::Seconds();
        FirstFullSeconds = -1.0;
        bMeasuredFirstFull = false;
        bNeedSelection = true;
    }
}

bool AUCPlanetHost::SetPoseLeg(const FUCPlanetLeg& Leg, double TimeS, double KeyLatDeg, double KeyLonDeg, double KeyHeadingDeg,
                               double KeyPitchDeg, double KeyRollDeg, TOptional<float> FovDeg, FString& OutError)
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
            if (!ActiveTasks.IsEmpty()) UE::Tasks::Wait(ActiveTasks);
            ActiveTasks.Reset();
            Workers->Completed.Reset();
            ClearTiles();
            SeaMaterial = LoadParams.DrawsSea() ? NewSea : nullptr;
            SelectionBody.FallbackBound = FSCPlanetBody().FallbackBound;
            if (LoadParams.DrawsSea())
                SelectionBody.FallbackBound.MaxM = FMath::Max(SelectionBody.FallbackBound.MaxM, LoadParams.SeaMm * 0.001);
            if (bBakeReady)
            {
                FString Detail;
                ResolveGroundMaterial(Detail);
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
    UpdateSea(ClockTick(), false);
    return true;
}

bool AUCPlanetHost::DrawnEqualsWanted() const
{
    if (Drawn.Num() != LastSelection.Wanted.Num()) return false;
    for (const FSCPlanetNode& W : LastSelection.Wanted)
    {
        if (!Drawn.Contains(W)) return false;
    }
    return true;
}

bool AUCPlanetHost::HasActionableRequests() const
{
    for (const FSCPlanetNode& Req : LastSelection.Requests)
    {
        const FTileFailure* Fail = FailedTiles.Find(Req);
        if (!Fail || !Fail->bGivenUp) return true;
    }
    return false;
}

void AUCPlanetHost::RecordTileFailure(const FSCPlanetNode& Node, double NowWallS)
{
    FTileFailure& Fail = FailedTiles.FindOrAdd(Node);
    ++Fail.Attempts;
    if (Fail.Attempts >= MaxTileRetries)
    {
        if (!Fail.bGivenUp)
        {
            Fail.bGivenUp = true;
            ++GivenUpTileCount;
            UE_LOGF(LogUCPlanetHost, Warning, "PLANET_TILE_GIVEUP (%u,%u,%u,%u) after %d attempts",
                    Node.Face, Node.Level, Node.I, Node.J, Fail.Attempts);
        }
    }
    else
    {
        const double BackoffS = InitialTileBackoffS * double(1 << (Fail.Attempts - 1));
        Fail.RetryAfterWallS = NowWallS + BackoffS;
    }
}

void AUCPlanetHost::RunSelection(TSet<FSCPlanetNode>& OutBuiltNodeSet)
{
    FUCPlanetBoundsAdapter BoundsAdapter;
    BoundsAdapter.Planet = Workers->Planet.Get();
    BoundsAdapter.BodyIndex = 0;
    if (LoadParams.DrawsSea()) BoundsAdapter.SeaLevelM = double(LoadParams.SeaMm) * 0.001;

    TMap<FSCPlanetNode, FSCPlanetHeightBound> BuiltRanges;
    BuiltRanges.Reserve(Built.Num());
    OutBuiltNodeSet.Reset();
    OutBuiltNodeSet.Reserve(Built.Num());
    for (const TPair<FSCPlanetNode, FBuiltTile>& Pair : Built)
    {
        BuiltRanges.Add(Pair.Key, {Pair.Value.Placement.MinHeightM, Pair.Value.Placement.MaxHeightM});
        OutBuiltNodeSet.Add(Pair.Key);
    }

    // Simple J2 host: no speed rule (zero velocity passed to Select).
    FSCPlanetSelectionInput SelIn;
    SelIn.CameraPositionM = CurrentPose.PositionM;
    SelIn.CameraVelocityMps = FVector::ZeroVector;
    SelIn.Body = SelectionBody;
    SelIn.Built = &BuiltRanges;
    SelIn.Bounds = &BoundsAdapter;
    SelIn.BoundCache = &BoundCache;
    SelIn.MaxBoundQuestions = MaxBoundQuestionsPerTick;

    LastSelection = SCPlanetSelection::Select(SelIn);
    bNeedSelection = LastSelection.BudgetFallbacks > 0;
}

bool AUCPlanetHost::IsBusy() const
{
    if (!IsLoaded() || bBakeFailed) return false;
    if (!bBakeReady || bPosePending || bNeedSelection) return true;
    if (!InFlight.IsEmpty() || !PendingInstall.IsEmpty() || HasActionableRequests()) return true;
    return GivenUpTileCount == 0 && !DrawnEqualsWanted();
}

bool AUCPlanetHost::IsSettled() const
{
    if (!IsLoaded() || !bBakeReady || bBakeFailed || bPosePending || bNeedSelection) return false;
    if (!InFlight.IsEmpty() || !PendingInstall.IsEmpty() || HasActionableRequests()) return false;
    return GivenUpTileCount > 0 || DrawnEqualsWanted();
}

double AUCPlanetHost::MedianFrameMs() const
{
    if (RecentFrameMs.IsEmpty()) return 0.0;
    TArray<double> Sorted = RecentFrameMs;
    Sorted.Sort();
    return Sorted[Sorted.Num() / 2];
}

void AUCPlanetHost::DestroyTileEntry(FBuiltTile& Entry)
{
    if (Entry.Component)
    {
        Entry.Component->DestroyComponent();
        Entry.Component = nullptr;
    }
    Entry.Mesh.Reset();
}

void AUCPlanetHost::ClearTiles()
{
    for (TPair<FSCPlanetNode, FBuiltTile>& Pair : Built) DestroyTileEntry(Pair.Value);
    Built.Reset();
    Drawn.Reset();
    InFlight.Reset();
    PendingInstall.Reset();
    FailedTiles.Reset();
    GivenUpTileCount = 0;
    BoundCache.Reset();
    LastSelection = FSCPlanetSelection();
    bNeedSelection = true;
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
    UpdateSunRotation(Tick);
    UpdateSea(Tick, true);

    // 1. Poll background bake status until ready or failed.
    if (!bBakeReady && !bBakeFailed)
    {
        const uint32 Rc = Workers->Planet->Status(LastBakeStatus);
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
        const uint32 BodyRc = Workers->Planet->Body(0, BodyInfo);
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
        bBakeReady = true;
        RefreshAir();
        ApplyPoseNow();
        UpdateSea(ClockTick(), false);
        UE_LOGF(LogUCPlanetHost, Display, "PLANET_READY radius_m=%u k=%u levels=%u ground=%ls (%ls)",
                BodyInfo.radius_m, BodyInfo.k, BodyInfo.levels, *GroundMaterialKind, *GroundDetail);
    }
    if (bBakeFailed) return;

    const double NowWallS = CurrentWallSeconds();

    // 2. Harvest completed worker builds and prune finished task handles.
    ActiveTasks.RemoveAllSwap([](const UE::Tasks::FTask& T) { return T.IsCompleted(); });
    {
        TArray<FCompletedTile> NewlyDone;
        {
            FScopeLock Lock(&Workers->CompletedMutex);
            NewlyDone = MoveTemp(Workers->Completed);
        }
        for (FCompletedTile& Item : NewlyDone)
        {
            InFlight.Remove(Item.Node);
            if (Item.PlainData)
            {
                PendingInstall.Add(MoveTemp(Item));
            }
            else if (!Workers->bCancelled.load())
            {
                UE_LOGF(LogUCPlanetHost, Warning, "PLANET_TILE_FAIL (%u,%u,%u,%u): %ls",
                        Item.Node.Face, Item.Node.Level, Item.Node.I, Item.Node.J, *Item.Error);
                RecordTileFailure(Item.Node, NowWallS);
            }
        }
    }

    // 3. Refresh selection before installing when the pose changed so tiles made obsolete by a jump are dropped first.
    TSet<FSCPlanetNode> BuiltNodeSet;
    bool bSelectionFresh = false;
    if (bNeedSelection)
    {
        RunSelection(BuiltNodeSet);
        bSelectionFresh = true;
    }

    // 4. Discard obsolete completed tiles before InstallPlain, then install a bounded number on the game thread.
    if (!PendingInstall.IsEmpty())
    {
        TSet<FSCPlanetNode> StillWanted;
        StillWanted.Reserve(LastSelection.Wanted.Num() + LastSelection.Requests.Num());
        for (const FSCPlanetNode& N : LastSelection.Wanted) StillWanted.Add(N);
        for (const FSCPlanetNode& N : LastSelection.Requests) StillWanted.Add(N);

        int32 InstalledThisTick = 0;
        int32 Cursor = 0;
        while (Cursor < PendingInstall.Num())
        {
            const FSCPlanetNode Node = PendingInstall[Cursor].Node;
            if (Built.Contains(Node))
            {
                PendingInstall.RemoveAt(Cursor, EAllowShrinking::No);
                continue;
            }
            if (!StillWanted.Contains(Node))
            {
                PendingInstall.RemoveAt(Cursor, EAllowShrinking::No);
                ++DiscardedObsoleteCount;
                continue;
            }
            if (InstalledThisTick >= MaxInstallsPerFrame)
            {
                ++Cursor;
                continue;
            }

            FCompletedTile Item = MoveTemp(PendingInstall[Cursor]);
            PendingInstall.RemoveAt(Cursor, EAllowShrinking::No);

            FSCMeshBuildStats Stats;
            FString InstallErr;
            UMaterialInterface* Materials[] = {GroundMaterial.Get(), SeaMaterial.Get(), SeaMaterial.Get()};
            UStaticMesh* Mesh = FSCMeshes::InstallPlain(*Item.PlainData, this, NAME_None,
                MakeArrayView(Materials, Item.PlainData->MaterialSlots), Stats, InstallErr);
            if (!Mesh)
            {
                UE_LOGF(LogUCPlanetHost, Warning, "PLANET_INSTALL_FAIL (%u,%u,%u,%u): %ls",
                        Item.Node.Face, Item.Node.Level, Item.Node.I, Item.Node.J, *InstallErr);
                RecordTileFailure(Item.Node, NowWallS);
                continue;
            }
            FailedTiles.Remove(Item.Node);
            FBuiltTile Entry;
            Entry.Mesh = TStrongObjectPtr<UStaticMesh>(Mesh);
            Entry.Placement = Item.Placement;
            Built.Add(Item.Node, MoveTemp(Entry));
            InstalledNodesForTest.Add(Item.Node);
            ++InstalledThisTick;
            ++InstalledTileCount;
            bNeedSelection = true;
            bSelectionFresh = false;
        }
    }

    // 5. Run pure selection (if not already fresh) and shared swap step.
    const bool bWantSwapStep = bSelectionFresh || bNeedSelection || HasActionableRequests() ||
                               LastSelection.BudgetFallbacks > 0 || (GivenUpTileCount == 0 && !DrawnEqualsWanted());
    if (bWantSwapStep)
    {
        if (!bSelectionFresh) RunSelection(BuiltNodeSet);

        const FSCPlanetSwapResult Swap = SCPlanetSelection::StepSwap(SelectionBody, LastSelection.Wanted, BuiltNodeSet, Drawn);

        // Register newly drawn components first (with mesh and SetUpPlanet applied before RegisterComponent), then retire replaced ones.
        for (const FSCPlanetNode& AddNode : Swap.AddedToDrawn)
        {
            FBuiltTile* Entry = Built.Find(AddNode);
            if (!Entry || !Entry->Mesh.IsValid() || Entry->Component) continue;
            UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
            AddInstanceComponent(Comp);
            Comp->SetupAttachment(GetRootComponent());
            Comp->SetRelativeTransform(Entry->Placement.RelativeTransform);
            Comp->SetStaticMesh(Entry->Mesh.Get());
            SCTerrainTile::SetUpPlanet(*Comp, GroundMaterial.Get(), Entry->Placement.CentreXmm,
                                       Entry->Placement.CentreYmm, Entry->Placement.RadialMm);
            // Wave WPO runs strictly on finest leaf tiles so coarser tiles never crack against LOD borders.
            const bool bLeafTile = AddNode.Level >= SelectionBody.LeafLevel;
            const bool bHasSea = Entry->Mesh->GetStaticMaterials().Num() > 1;
            const bool bPureSea = bHasSea && Entry->Mesh->GetRenderData() &&
                                  !Entry->Mesh->GetRenderData()->LODResources[0].Sections.IsEmpty() &&
                                  Entry->Mesh->GetRenderData()->LODResources[0].Sections[0].MaterialIndex != 0;
            Comp->SetEvaluateWorldPositionOffset(bLeafTile);
            Comp->SetCustomPrimitiveDataFloat(3, bLeafTile ? 1.f : 0.f);
            if (bLeafTile && bHasSea)
            {
                // Avoid stale static VSM pages on WPO-displaced sea tiles, and skip BLAS on pure-ocean leaves.
                Comp->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Auto;
                if (bPureSea) Comp->SetVisibleInRayTracing(false);
            }
            Comp->RegisterComponent();
            Entry->Component = Comp;
        }
        for (const FSCPlanetNode& RemNode : Swap.RemovedFromDrawn)
        {
            if (FBuiltTile* Entry = Built.Find(RemNode); Entry && Entry->Component)
            {
                Entry->Component->DestroyComponent();
                Entry->Component = nullptr;
            }
        }
        for (const FSCPlanetNode& DropNode : Swap.DroppedFromBuilt)
        {
            if (FBuiltTile* Entry = Built.Find(DropNode))
            {
                DestroyTileEntry(*Entry);
                Built.Remove(DropNode);
            }
        }
    }

    // 6. Launch worker tasks for the highest-priority actionable unbuilt requests (honouring failure back-off and give-up).
    TSet<FSCPlanetNode> PendingSet;
    PendingSet.Reserve(PendingInstall.Num());
    for (const FCompletedTile& Item : PendingInstall) PendingSet.Add(Item.Node);

    for (const FSCPlanetNode& Req : LastSelection.Requests)
    {
        if (InFlight.Num() >= MaxInFlightWorkers) break;
        if (Built.Contains(Req) || InFlight.Contains(Req) || PendingSet.Contains(Req)) continue;
        if (const FTileFailure* Fail = FailedTiles.Find(Req))
        {
            if (Fail->bGivenUp || NowWallS < Fail->RetryAfterWallS) continue;
        }

        InFlight.Add(Req);
        ++WorkerLaunchCounts.FindOrAdd(Req);
        const bool bForceFail = TileFailFilterForTest && TileFailFilterForTest(Req);
        TSharedPtr<FWorkerState> State = Workers;
        const double BodyRadiusM = SelectionBody.RadiusM;
        const TOptional<int32> SeaMm = LoadParams.DrawsSea() ? TOptional<int32>(LoadParams.SeaMm) : TOptional<int32>();
        UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [State, BodyRadiusM, SeaMm, Req, bForceFail] {
            FCompletedTile Result;
            Result.Node = Req;
            if (bForceFail)
            {
                Result.Error = TEXT("injected tile failure");
            }
            else if (!State->bCancelled.load())
            {
                UcPlanetTile UcTile = UCSim::Record<UcPlanetTile>();
                TArray<UcPlanetPost> Posts;
                const uint32 Rc = State->Planet->Tile(0, Req.Face, Req.Level, Req.I, Req.J, UcTile, Posts);
                if (Rc == UC_OK && !State->bCancelled.load())
                {
                    FSCDerivedMesh Derived;
                    if (UCPlanetTileMesh::Describe(UcTile, Posts, BodyRadiusM, Derived, Result.Placement, Result.Error, SeaMm) &&
                        !State->bCancelled.load())
                    {
                        Result.PlainData = FSCMeshes::BuildPlain(Derived, Result.Error);
                        if (Result.PlainData && Result.PlainData->MaterialSlots > 1)
                            UCPlanetSea::SetSectionFlags(*Result.PlainData);
                    }
                }
                else if (Rc != UC_OK)
                {
                    Result.Error = FString::Printf(TEXT("planet_tile failed (code %u)"), Rc);
                }
            }
            FScopeLock Lock(&State->CompletedMutex);
            State->Completed.Add(MoveTemp(Result));
        });
        ActiveTasks.Add(MoveTemp(Task));
    }

    // 6. Keep frame cap open while loading; record first-full time once Drawn == Wanted.
    if (IsBusy())
    {
        if (USCViewerSubsystem* V = USCViewerSubsystem::Get(this)) V->NoteLoading();
    }
    else if (!bMeasuredFirstFull && IsSettled())
    {
        FirstFullSeconds = FPlatformTime::Seconds() - PoseStartWallS;
        bMeasuredFirstFull = true;
        UE_LOGF(LogUCPlanetHost, Display, "PLANET_FULL alt=%.1fm tiles=%d first_full_s=%.3f frame_ms=%.2f",
                CurrentPose.AltitudeM, Drawn.Num(), FirstFullSeconds, MedianFrameMs());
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
    return O;
}

TSharedRef<FJsonObject> AUCPlanetHost::StatusJson() const
{
    if (!IsLoaded()) return UnloadedStatusJson();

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

    int32 ActionableRequests = 0;
    for (const FSCPlanetNode& Req : LastSelection.Requests)
    {
        const FTileFailure* Fail = FailedTiles.Find(Req);
        if (!Fail || !Fail->bGivenUp) ++ActionableRequests;
    }
    const int32 Waiting = FMath::Max(ActionableRequests, InFlight.Num() + PendingInstall.Num());
    O->SetNumberField(TEXT("tiles_wanted"), LastSelection.Wanted.Num());
    O->SetNumberField(TEXT("tiles_drawn"), Drawn.Num());
    O->SetNumberField(TEXT("tiles_built"), Built.Num());
    O->SetNumberField(TEXT("tiles_waiting"), Waiting);
    O->SetNumberField(TEXT("tiles_in_flight"), InFlight.Num());
    O->SetNumberField(TEXT("tiles_pending_install"), PendingInstall.Num());
    O->SetNumberField(TEXT("tiles_failed"), GivenUpTileCount);
    O->SetStringField(TEXT("ground_material"), GroundMaterialKind);
    O->SetBoolField(TEXT("orbit_maps_matched"), bOrbitMapsMatched);
    O->SetBoolField(TEXT("settled"), IsSettled());
    O->SetNumberField(TEXT("handles"), OpenHandleCount());
    O->SetNumberField(TEXT("first_full_s"), FirstFullSeconds);
    O->SetNumberField(TEXT("frame_ms"), MedianFrameMs());

    // Least and greatest height across drawn tiles (or cached root bounds before tiles draw).
    bool bHaveHeight = false;
    double MinH = 0.0, MaxH = 0.0;
    for (const FSCPlanetNode& N : Drawn)
    {
        if (const FBuiltTile* Entry = Built.Find(N))
        {
            MinH = bHaveHeight ? FMath::Min(MinH, Entry->Placement.MinHeightM) : Entry->Placement.MinHeightM;
            MaxH = bHaveHeight ? FMath::Max(MaxH, Entry->Placement.MaxHeightM) : Entry->Placement.MaxHeightM;
            bHaveHeight = true;
        }
    }
    if (!bHaveHeight)
    {
        for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
        {
            if (const FSCPlanetHeightBound* B = BoundCache.Entries.Find(FSCPlanetNode{Face, 0, 0, 0}))
            {
                MinH = bHaveHeight ? FMath::Min(MinH, B->MinM) : B->MinM;
                MaxH = bHaveHeight ? FMath::Max(MaxH, B->MaxM) : B->MaxM;
                bHaveHeight = true;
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
    SunObj->SetNumberField(TEXT("elevation_deg"), SunElevationDeg);
    SunObj->SetNumberField(TEXT("azimuth_deg"), SunAzimuthDeg);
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
    WindObj->SetNumberField(TEXT("fade_start_m"), double(SeaFadeStartM));
    WindObj->SetNumberField(TEXT("fade_end_m"), double(SeaFadeEndM));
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
    if (Workers.IsValid())
    {
        Workers->bCancelled.store(true);
        if (Workers->Planet.IsValid()) Workers->Planet->Cancel();
        if (!ActiveTasks.IsEmpty())
        {
            UE::Tasks::Wait(ActiveTasks);
            ActiveTasks.Reset();
        }
        if (Workers->Planet.IsValid())
        {
            Workers->Planet->Close();
            Workers->Planet.Reset();
        }
        if (bHandleCounted)
        {
            GOpenPlanetHandles.fetch_sub(1);
            bHandleCounted = false;
        }
        Workers.Reset();
    }
    else
    {
        ActiveTasks.Reset();
    }

    ClearTiles();
    bBakeReady = false;
    bBakeFailed = false;
    LoadGeneration = 0;
    PoseGeneration = 0;
    GroundMaterial = nullptr;
    SeaMaterial = nullptr;
    bWindOverride = false;
    RainIntensity = 0.f;
    bBodyRainActive = false;
    bHasLastSeaFrame = false;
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
