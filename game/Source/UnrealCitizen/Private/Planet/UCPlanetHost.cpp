// WP-W9 §5.4, §5.7-5.9 (J2): AUCPlanetHost implementation.
#include "Planet/UCPlanetHost.h"
#include "Planet/UCPlanetGround.h"
#include "Planet/UCPlanetTileBuilder.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Light.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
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
#include "SCSky.h"
#include "SCTerrainTile.h"
#include "SCVehicle.h"
#include "SCViewerExposure.h"
#include "SCViewerSubsystem.h"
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

AUCPlanetHost::AUCPlanetHost()
{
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

    uint32 OpenCode = 0;
    TUniquePtr<FUCPlanet> Opened = FUCPlanet::Open(Config, OpenCode);
    if (!Opened)
    {
        OutError = FString::Printf(TEXT("planet_open failed (code %u)."), OpenCode);
        return false;
    }

    LoadParams = Params;
    bAirless = Params.bAirless;
    bBakeReady = false;
    bBakeFailed = false;
    BakeFailureText.Empty();
    bBottomRadiusUpdated = false;
    LastBakeStatus = UCSim::Record<UcPlanetStatus>();
    BodyInfo = UCSim::Record<UcPlanetBodyInfo>();
    SelectionBody = FSCPlanetBody();
    SelectionBody.RadiusM = double(Params.RadiusM);
    RecentFrameMs.Reset();
    FrameMsCursor = 0;
    FirstFullSeconds = -1.0;
    bMeasuredFirstFull = false;
    bPlayingLeg = false;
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
    InstallSceneAndSky();
    // Refresh snapshot after InstallSceneAndSky sets r.Shadow.Virtual.Clipmap.LastLevel = 25.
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

    UE_LOGF(LogUCPlanetHost, Display, "PLANET_LOAD radius_m=%u seed=%llu corpus=%d airless=%d relief=%.3f",
            Params.RadiusM, Params.Seed, Params.bCorpus ? 1 : 0, Params.bAirless ? 1 : 0, Params.Relief);
    return true;
}

void AUCPlanetHost::InstallSceneAndSky()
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
                                A->IsA<ASkyAtmosphere>() || A->IsA<ASCVehicle>();
        if (!bHideActor) continue;
        const bool bWasHidden = A->IsHidden();
        const bool bWasCollision = A->GetActorEnableCollision();
        TArray<TPair<TWeakObjectPtr<USceneComponent>, bool>> SavedVis;
        A->ForEachComponent<USceneComponent>(false, [&SavedVis](USceneComponent* C) {
            if (C->IsA<ULightComponent>() || C->IsA<USkyLightComponent>() || C->IsA<USkyAtmosphereComponent>())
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

    // 3. Outdoor exposure headroom (FSCSky convention) + VSM clipmap extent for planetary distances (WP-W9 §5.4).
    auto SetTempCVarFloat = [this](const TCHAR* Name, float Value) {
        if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
        {
            CVar->Set(Value, EConsoleVariableFlags(ECVF_SetByTemp | ECVF_Set_ReplaceExistingTag), PlanetCVarTag);
            PutBack.Add([CVar] { CVar->Unset(ECVF_SetByTemp, PlanetCVarTag); });
        }
    };
    auto SetTempCVarInt = [this](const TCHAR* Name, int32 Value) {
        if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
        {
            CVar->Set(Value, EConsoleVariableFlags(ECVF_SetByTemp | ECVF_Set_ReplaceExistingTag), PlanetCVarTag);
            PutBack.Add([CVar] { CVar->Unset(ECVF_SetByTemp, PlanetCVarTag); });
        }
    };
    SetTempCVarFloat(TEXT("r.EyeAdaptation.CachedLightingPreExposure"), 8.f);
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

    // 4. Sun: movable directional light with per-pixel atmosphere transmittance (WP-W9 §5.7).
    if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(SpawnParams))
    {
        SunActor = Sun;
        SpawnedActors.Add(Sun);
        if (UDirectionalLightComponent* C = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
        {
            C->SetMobility(EComponentMobility::Movable);
            C->SetIntensity(SunLux);
            C->SetCastShadows(true);
            C->SetAtmosphereSunLight(true);
            C->SetAtmosphereSunLightIndex(0);
            C->SetAtmosphereSunDiskColorScale(FLinearColor(0.1f, 0.1f, 0.1f));
            C->bPerPixelAtmosphereTransmittance = true;
            C->SetLightingChannels(true, true, true);
            C->MarkRenderStateDirty();
        }
    }

    // 5. Sky atmosphere centred at the body's centre (0, 0, 0), radius in km (WP-W9 §5.7).
    if (ASkyAtmosphere* Air = World->SpawnActor<ASkyAtmosphere>(SpawnParams))
    {
        AirActor = Air;
        SpawnedActors.Add(Air);
        Air->SetActorLocation(FVector::ZeroVector);
        if (USkyAtmosphereComponent* C = Air->GetComponent())
        {
            const double BodyKm = double(LoadParams.RadiusM) * 0.001;
            const double SeaKm = double(LoadParams.SeaMm) * 1e-6;
            C->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
            C->SetBottomRadius(float(FMath::Max(0.1, BodyKm + SeaKm - 0.2)));
            C->SetAtmosphereHeight(float(FMath::Clamp(BodyKm * 0.06, 10.0, 60.0)));
            C->SetGroundAlbedo(FColor(48, 46, 43, 255));
            C->SetTransmittanceMinLightElevationAngle(90.0f);
            C->SetAerialPespectiveViewDistanceScale(1.0f);
            C->MarkRenderStateDirty();
        }
    }

    // 6. Real-time sky light, carried to the camera before the first frame and every frame (WP-W9 §5.7).
    if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(SpawnParams))
    {
        SkyLightActor = Sky;
        SpawnedActors.Add(Sky);
        if (USkyLightComponent* C = Sky->GetLightComponent())
        {
            C->SetMobility(EComponentMobility::Movable);
            C->SetIntensity(1.0f);
            C->bLowerHemisphereIsBlack = false;
            C->SetRealTimeCapture(true);
            C->MarkRenderStateDirty();
        }
    }

    ApplyAirlessSetting();

    // 7. Own ACameraActor driven by PoseAt (WP-W9 §5.9).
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

void AUCPlanetHost::ApplyAirlessSetting()
{
    if (ASkyAtmosphere* Air = AirActor.Get())
    {
        if (USkyAtmosphereComponent* C = Air->GetComponent())
        {
            // Keep the air component at zero density on an airless body so ground self-shadowing stays intact (WP-W9 §5.7).
            if (bAirless)
            {
                C->SetRayleighScatteringScale(0.0f);
                C->SetMieScatteringScale(0.0f);
                C->SetMieAbsorptionScale(0.0f);
                C->SetOtherAbsorptionScale(0.0f);
                C->MultiScatteringFactor = 0.0f;
            }
            else
            {
                C->SetRayleighScatteringScale(0.0331f);
                C->SetMieScatteringScale(0.003996f);
                C->SetMieAbsorptionScale(0.000444f);
                C->SetOtherAbsorptionScale(0.00065f);
                C->MultiScatteringFactor = 1.0f;
            }
            C->MarkRenderStateDirty();
        }
    }
    if (ASkyLight* Sky = SkyLightActor.Get())
    {
        if (USkyLightComponent* C = Sky->GetLightComponent())
        {
            C->SetIntensity(bAirless ? 0.02f : 1.0f);
            C->RecaptureSky();
        }
    }
}

void AUCPlanetHost::UpdateSunRotation()
{
    if (bSunRelativeToPose)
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
    if (ADirectionalLight* Sun = SunActor.Get())
    {
        Sun->SetActorRotation((-SunToDirection).Rotation());
        if (UDirectionalLightComponent* C = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
        {
            C->SetIntensity(SunLux);
        }
    }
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
    return PlanetHandle->Height(0, Arr, OutMm) == UC_OK;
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

double AUCPlanetHost::QueryGroundHeightM(const FVector& UnitDir) const
{
    int32 HeightMm = 0;
    if (!QueryHeightMm(UnitDir, HeightMm)) return 0.0;
    return double(HeightMm) * 0.001;
}

void AUCPlanetHost::ApplyPoseNow()
{
    ActiveLeg.BodyRadiusM = double(LoadParams.RadiusM);
    const FVector PrevPosM = CurrentPose.PositionM;
    const bool bHadPrevPose = !PrevPosM.IsZero();
    auto GroundFn = [this](const FVector& Up) { return QueryGroundHeightM(Up); };
    CurrentPose = UCPlanet::PoseAt(ActiveLeg, ActiveLegTimeS, GroundFn);

    if (bPlayingLeg && ActiveLeg.Keys.Num() >= 2)
    {
        const double EndS = ActiveLeg.Keys.Last().TimeS;
        const double StepS = FMath::Min(0.05, FMath::Max(1e-3, EndS - ActiveLegTimeS));
        if (ActiveLegTimeS < EndS)
        {
            const FUCPlanetPose NextPose = UCPlanet::PoseAt(ActiveLeg, FMath::Min(EndS, ActiveLegTimeS + StepS), GroundFn);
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
    if (ASkyLight* Sky = SkyLightActor.Get())
    {
        Sky->SetActorLocation(CamTransform.GetLocation());
    }
    UpdateSunRotation();
    if (bBakeReady)
    {
        bPosePending = false;
        PoseStartWallS = FPlatformTime::Seconds();
        FirstFullSeconds = -1.0;
        bMeasuredFirstFull = false;
        if (TileFactory)
        {
            if (bPendingResetStats)
            {
                TileFactory->ResetLegStats();
                if (OverflowLog) OverflowLog->Reset();
                bPendingResetStats = false;
            }
            const bool bJumpedFar = !bHadPrevPose || (CurrentPose.PositionM - PrevPosM).Size() > 500.0;
            if (!bPlayingLeg || bJumpedFar) TileFactory->NoteTeleport();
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

    auto GroundFn = [this](const FVector& Up) { return QueryGroundHeightM(Up); };
    CurrentPose = UCPlanet::PoseAt(ActiveLeg, ActiveLegTimeS, GroundFn);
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
    if (ASkyLight* Sky = SkyLightActor.Get())
    {
        Sky->SetActorLocation(CamTransform.GetLocation());
    }
    UpdateSunRotation();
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
                               bool bPlay, bool bResetStats)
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
    if (Params.bHasDirection)
    {
        if (Params.Direction.ContainsNaN() || Params.Direction.SizeSquared() < 1e-12)
        {
            OutError = TEXT("sun direction must be a finite non-zero vector.");
            return false;
        }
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
        bSunRelativeToPose = true;
        if (Params.bHasElevation) SunElevationDeg = Params.ElevationDeg;
        if (Params.bHasAzimuth) SunAzimuthDeg = Params.AzimuthDeg;
    }
    if (Params.bHasLux) SunLux = Params.Lux;
    if (Params.bHasAirless)
    {
        bAirless = Params.bAirless;
        LoadParams.bAirless = bAirless;
        ApplyAirlessSetting();
    }
    UpdateSunRotation();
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
        const double Ms = double(DeltaSeconds) * 1000.0;
        if (RecentFrameMs.Num() < FrameHistorySize) RecentFrameMs.Add(Ms);
        else RecentFrameMs[FrameMsCursor % FrameHistorySize] = Ms;
        ++FrameMsCursor;
    }

    // Keep the sky light at the camera every frame (never at the origin, WP-W9 §5.7).
    if (ASkyLight* Sky = SkyLightActor.Get(); Sky && CameraActor.IsValid())
    {
        Sky->SetActorLocation(CameraActor->GetActorLocation());
    }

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
        GroundMaterial = UCPlanetGround::ResolveMaterial(
            this, GroundContentRoot, OrbitKeyHex, GroundMaterialKind, bOrbitMapsMatched, GroundDetail);

        TileBuilder = MakeShared<FUCPlanetTileBuilder>(this, PlanetHandle, SelectionBody.RadiusM, GroundMaterial.Get());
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

        bBakeReady = true;
        ApplyPoseNow();
        UE_LOGF(LogUCPlanetHost, Display, "PLANET_READY radius_m=%u k=%u levels=%u ground=%ls (%ls) plain_workers=%d nanite_workers=%d",
                BodyInfo.radius_m, BodyInfo.k, BodyInfo.levels, *GroundMaterialKind, *GroundDetail,
                FactoryCfg.PlainWorkers, FactoryCfg.NaniteWorkers);
    }
    if (bBakeFailed || !TileFactory) return;

    // 2. Advance real-time scripted flight leg playback if active.
    if (bPlayingLeg)
    {
        AdvanceLegPlayback(double(DeltaSeconds));
    }
    else
    {
        CurrentVelocityMps = FVector::ZeroVector;
    }

    // 3. Step the tile factory (speed rule, 2 ms install budget, proxy-gated swaps, Nanite queue, early release).
    TileFactory->Step(CurrentPose.PositionM, CurrentVelocityMps, CurrentWallSeconds(), double(DeltaSeconds));

    // 4. Once the 6 root safe bounds are cached, align SkyAtmosphere's bottom sphere 200 m below lowest ground/sea.
    if (!bBottomRadiusUpdated && AirActor.IsValid())
    {
        const FSCPlanetBoundCache& Cache = TileFactory->GetBoundCache();
        double LowestM = double(LoadParams.SeaMm) * 0.001;
        int32 CachedRoots = 0;
        for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
        {
            if (const FSCPlanetHeightBound* B = Cache.Entries.Find(FSCPlanetNode{Face, 0, 0, 0}))
            {
                LowestM = FMath::Min(LowestM, B->MinM);
                ++CachedRoots;
            }
        }
        if (CachedRoots == SCPlanetLattice::FaceCount)
        {
            if (USkyAtmosphereComponent* C = AirActor->GetComponent())
            {
                C->SetBottomRadius(float(FMath::Max(0.1, (SelectionBody.RadiusM + LowestM - 200.0) * 0.001)));
                C->MarkRenderStateDirty();
            }
            bBottomRadiusUpdated = true;
        }
    }

    // 5. Keep frame cap open while loading; record first-full time once settled.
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
    BodyObj->SetBoolField(TEXT("airless"), bAirless);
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
    return O;
}

void AUCPlanetHost::Unload()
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
    if (OverflowLog)
    {
        OverflowLog->Stop();
        OverflowLog.Reset();
    }
    if (PlanetHandle.IsValid())
    {
        PlanetHandle->Cancel();
        PlanetHandle->Close();
        PlanetHandle.Reset();
        if (bHandleCounted)
        {
            GOpenPlanetHandles.fetch_sub(1);
            bHandleCounted = false;
        }
    }

    bBakeReady = false;
    bBakeFailed = false;
    bBottomRadiusUpdated = false;
    bPlayingLeg = false;
    bPendingResetStats = false;
    CurrentVelocityMps = FVector::ZeroVector;
    LoadGeneration = 0;
    PoseGeneration = 0;
    GroundMaterial = nullptr;
    GroundMaterialKind = TEXT("none");
    OrbitKeyHex.Empty();
    bOrbitMapsMatched = false;

    UWorld* World = GetWorld();
    const bool bTearingDown = !World || World->bIsTearingDown;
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
        if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.CachedLightingPreExposure")))
            CVar->Unset(ECVF_SetByTemp, PlanetCVarTag);
        if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Clipmap.LastLevel")))
            CVar->Unset(ECVF_SetByTemp, PlanetCVarTag);
    }

    SpawnedActors.Reset();
    PutBack.Reset();
    CameraActor.Reset();
    OldViewTarget.Reset();
    SunActor.Reset();
    AirActor.Reset();
    SkyLightActor.Reset();
    bSceneInstalled = false;
}

void AUCPlanetHost::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Unload();
    Super::EndPlay(EndPlayReason);
}
