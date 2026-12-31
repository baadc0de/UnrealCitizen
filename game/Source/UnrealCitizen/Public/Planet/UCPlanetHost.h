// WP-W9 §5.4, §5.7-5.9 (J2): simple planet host actor owning one FUCPlanet handle, worker-built plain tiles,
// atomic swaps via SCPlanetSelection::StepSwap, low-sun sky/atmosphere/exposure, and a PoseAt camera.
// Nothing runs when no planet is loaded; Unload/EndPlay joins workers, closes the handle, frees all tiles and restores the world.
#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "GameFramework/Actor.h"
#include "Planet/SCPlanetSelection.h"
#include "Planet/UCPlanet.h"
#include "Planet/UCPlanetPose.h"
#include "Planet/UCPlanetTileMesh.h"
#include "SCSky.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"
#include "UCPlanetHost.generated.h"

class ACameraActor;
class APostProcessVolume;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UStaticMeshComponent;

/** Load parameters for one planet session (/planet/load). */
struct UNREALCITIZEN_API FUCPlanetLoadParams
{
    uint32 BodyId = 0;
    uint32 RadiusM = 1000000;
    int32 SeaMm = 0;
    double Relief = 1.0;
    uint64 Seed = 1;
    FString PiecesDir;
    /** Empty uses Saved/PlanetCache (second start < 1 s); "none" disables disk caching. */
    FString CacheDir;
    uint32 Threads = 8;
    /** Star latitude for the surface paint rule (radians); matches ground_maps (0.18 rad). */
    double SunLatRad = 0.18;
    bool bCorpus = false;
    bool bAirless = false;
    /** Water can be omitted from an atmospheric body. Airless bodies are always dry. */
    bool bDrawSea = true;
    /** Optional sea wind override; when unset, UCSky::DefaultWind() supplies direction and speed. */
    bool bHasWindDirection = false;
    FVector WindDirection = FVector::ZeroVector;
    bool bHasWindAzimuth = false;
    double WindAzimuthDeg = 0.0;
    bool bHasWindSpeed = false;
    float WindSpeedMps = 0.f;
    float RainIntensity = 0.f;
    bool DrawsSea() const { return bDrawSea && !bAirless && RadiusM + SeaMm * 0.001 > 1.0; }
};

/** Wind and rain parameters for the planet sea (/planet/wind). */
struct UNREALCITIZEN_API FUCPlanetWindParams
{
    bool bHasDirection = false;
    FVector Direction = FVector::ZeroVector;
    bool bHasAzimuth = false;
    double AzimuthDeg = 0.0;
    bool bHasSpeed = false;
    float SpeedMps = 0.f;
    bool bHasRain = false;
    float RainIntensity = 0.f;
    bool bReset = false;
};

/** Sun and atmosphere parameters (/planet/sun). */
struct UNREALCITIZEN_API FUCPlanetSunParams
{
    bool bHasDirection = false;
    FVector Direction = FVector::UpVector;
    bool bHasElevation = false;
    double ElevationDeg = 12.0;
    bool bHasAzimuth = false;
    double AzimuthDeg = 100.0;
    bool bHasLux = false;
    float Lux = 100000.f;
    bool bHasAirless = false;
    bool bAirless = false;
};

UCLASS(NotBlueprintable, Transient)
class UNREALCITIZEN_API AUCPlanetHost : public AActor
{
    GENERATED_BODY()

public:
    AUCPlanetHost();

    static AUCPlanetHost* Find(UWorld* World);
    /** Count of open planet handles currently owned by live hosts (0 when unloaded; for leak checks). */
    static int32 OpenHandleCount();

    /** Open the planet handle, prepare the world/sky/camera, and begin baking asynchronously. One-line OutError on refusal. */
    bool Load(const FUCPlanetLoadParams& Params, FString& OutError);
    /** Cancel any bake/workers, join all tasks, close the handle, free all tiles, and restore world/sky/camera. */
    void Unload();

    /** Apply a single pose or leg evaluation through UCPlanet::PoseAt. If still baking, queues until ready. */
    bool SetPoseLeg(const FUCPlanetLeg& Leg, double TimeS, double KeyLatDeg, double KeyLonDeg, double KeyHeadingDeg,
                    double KeyPitchDeg, double KeyRollDeg, TOptional<float> FovDeg, FString& OutError);
    /** Configure the sun direction (body-frame or local elevation/azimuth at current pose), lux, or airless mode. */
    bool SetSun(const FUCPlanetSunParams& Params, FString& OutError);
    /** Configure sea wind direction/speed and rain ripple intensity while loaded (/planet/wind). */
    bool SetWind(const FUCPlanetWindParams& Params, FString& OutError);

    /** Advance one host step (called from Tick, and directly from headless unit tests). */
    void StepHost(float DeltaSeconds);

    bool IsLoaded() const;
    bool IsBakeReady() const { return bBakeReady; }
    bool HasBakeFailed() const { return bBakeFailed; }
    FString BakeError() const { return BakeFailureText; }
    /** Monotonic process-wide identifier for the current load (0 when unloaded). */
    uint64 GetLoadId() const { return LoadGeneration; }
    /** Monotonic identifier incremented on every accepted SetPoseLeg call for this load. */
    uint64 GetPoseId() const { return PoseGeneration; }
    uint32 GetBodyK() const { return BodyInfo.k; }
    uint32 GetLeafLevel() const { return BodyInfo.levels > 0 ? BodyInfo.levels - 1 : 0; }
    FString GetGroundMaterialKind() const { return GroundMaterialKind; }
    bool AreOrbitMapsMatched() const { return bOrbitMapsMatched; }
    int32 GetFailedTileCount() const { return GivenUpTileCount; }
    /** True while baking, building/installing tiles, or actionable requests remain. */
    bool IsBusy() const;
    /** True once baked, all actionable requests/workers/installs drained, and Drawn equals Wanted (or only given-up tiles remain). */
    bool IsSettled() const;

    struct FDrawnTileInfo
    {
        FSCPlanetNode Node;
        const UStaticMeshComponent* Component = nullptr;
    };
    /** Snapshot all currently drawn host-installed tile components (for the 1 cm gate and inspection). */
    void GetDrawnTiles(TArray<FDrawnTileInfo>& Out) const;
    /** Query exact ground height in mm above the reference sphere under a body-frame unit direction. */
    bool QueryHeightMm(const FVector& UnitDir, int32& OutMm) const;

    /** Test support: override the prepared planet content root (default "/Game/SC/Planet"). */
    void SetGroundContentRootForTest(const FString& Root);
    /** Test support: inject deterministic worker tile failures for matching nodes. */
    void SetTileFailFilterForTest(TFunction<bool(const FSCPlanetNode&)> Filter);
    /** Test support: advance the host's retry back-off clock without sleeping. */
    void AdvanceClockForTest(double DeltaSeconds);
    /** Test support: wait for all currently launched worker tasks to finish without stepping the host. */
    void WaitForInFlightTasksForTest();
    int32 GetWorkerLaunchCountForTest(const FSCPlanetNode& Node) const;
    bool WasNodeInstalledForTest(const FSCPlanetNode& Node) const;
    int32 GetInstalledTileCountForTest() const { return InstalledTileCount; }
    int32 GetDiscardedObsoleteCountForTest() const { return DiscardedObsoleteCount; }

    TSharedRef<FJsonObject> StatusJson() const;
    static TSharedRef<FJsonObject> UnloadedStatusJson();

    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    struct FBuiltTile
    {
        TStrongObjectPtr<UStaticMesh> Mesh;
        FUCPlanetTilePlacement Placement;
        TObjectPtr<UStaticMeshComponent> Component = nullptr;
    };

    struct FCompletedTile
    {
        FSCPlanetNode Node;
        FUCPlanetTilePlacement Placement;
        TUniquePtr<FSCPlainMeshData> PlainData;
        FString Error;
    };

    struct FTileFailure
    {
        int32 Attempts = 0;
        double RetryAfterWallS = 0.0;
        bool bGivenUp = false;
    };

    struct FWorkerState;

    void InstallScene();
    void EndForEnvironmentChange();
    uint64 ClockTick() const;
    void UpdateSunRotation(uint64 Tick);
    void UpdateSea(uint64 Tick, bool bAdvanceFrame);
    FVector LocalHorizontalFromAzimuth(double AzimuthDeg) const;
    void RefreshAir();
    void ResolveGroundMaterial(FString& Detail);
    void ApplyPoseNow();
    double CurrentWallSeconds() const;
    double QueryGroundHeightM(const FVector& UnitDir) const;
    double MedianFrameMs() const;
    bool DrawnEqualsWanted() const;
    bool HasActionableRequests() const;
    void RecordTileFailure(const FSCPlanetNode& Node, double NowWallS);
    void RunSelection(TSet<FSCPlanetNode>& OutBuiltNodeSet);
    void DestroyTileEntry(FBuiltTile& Entry);
    void ClearTiles();

    TSharedPtr<FWorkerState> Workers;
    TArray<UE::Tasks::FTask> ActiveTasks;
    bool bHandleCounted = false;
    uint64 LoadGeneration = 0;
    uint64 PoseGeneration = 0;

    FUCPlanetLoadParams LoadParams;
    UcPlanetStatus LastBakeStatus{};
    UcPlanetBodyInfo BodyInfo{};
    FSCPlanetBody SelectionBody;
    bool bBakeReady = false;
    bool bBakeFailed = false;
    FString BakeFailureText;
    FString GroundContentRoot;
    FString GroundMaterialKind = TEXT("none");
    FString OrbitKeyHex;
    bool bOrbitMapsMatched = false;

    FSCPlanetBoundCache BoundCache;
    FSCPlanetSelection LastSelection;
    TMap<FSCPlanetNode, FBuiltTile> Built;
    TSet<FSCPlanetNode> Drawn;
    TSet<FSCPlanetNode> InFlight;
    TArray<FCompletedTile> PendingInstall;
    TMap<FSCPlanetNode, FTileFailure> FailedTiles;
    int32 GivenUpTileCount = 0;
    bool bNeedSelection = true;

    // Test hooks and counters
    TFunction<bool(const FSCPlanetNode&)> TileFailFilterForTest;
    double TestClockOffsetS = 0.0;
    TMap<FSCPlanetNode, int32> WorkerLaunchCounts;
    TSet<FSCPlanetNode> InstalledNodesForTest;
    int32 InstalledTileCount = 0;
    int32 DiscardedObsoleteCount = 0;

    // Camera / PoseAt state
    FUCPlanetLeg ActiveLeg;
    double ActiveLegTimeS = 0.0;
    double LastLatDeg = 0.0;
    double LastLonDeg = 0.0;
    double LastHeadingDeg = 0.0;
    double LastPitchDeg = -90.0;
    double LastRollDeg = 0.0;
    float CameraFovDeg = 60.f;
    bool bPosePending = true;
    FUCPlanetPose CurrentPose;

    // Sun & sky state
    FSCSky Sky;
    FSCSkyBody SkyBody;
    UcSkyBody SunBody{};
    uint64 SunStartTick = 0;
    double SunElapsedS = 0.0;
    bool bSunOverride = false;
    bool bSunRelativeToPose = false;
    double SunElevationDeg = 12.0;
    double SunAzimuthDeg = 100.0;
    FVector SunToDirection = FVector::UpVector;
    float SunLux = 100000.f;
    bool bWindOverride = false;
    FVector WindDirection = FVector::ForwardVector;
    float WindSpeedMps = 0.f;
    float RainIntensity = 0.f;
    bool bBodyRainActive = false;
    bool bHasLastSeaFrame = false;
    float LastWavePhase = 0.f;
    float PrevWavePhase = 0.f;
    FVector LastWindDirection = FVector::ForwardVector;
    FVector PrevWindDirection = FVector::ForwardVector;
    float LastWindSpeedMps = 0.f;
    float PrevWindSpeedMps = 0.f;
    float SeaFadeStartM = 60.f;
    float SeaFadeEndM = 110.f;
    bool bSceneInstalled = false;
    FDelegateHandle EnvironmentRequestedHandle;

    // Timing & measurement
    double PoseStartWallS = 0.0;
    double FirstFullSeconds = -1.0;
    bool bMeasuredFirstFull = false;
    TArray<double> RecentFrameMs;
    int32 FrameMsCursor = 0;

    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> GroundMaterial;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> SeaMaterial;
    TWeakObjectPtr<ACameraActor> CameraActor;
    TWeakObjectPtr<AActor> OldViewTarget;
    TArray<TWeakObjectPtr<AActor>> SpawnedActors;
    TArray<TFunction<void()>> PutBack;
};
