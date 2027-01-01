// WP-W9 §5.4, §5.7-5.9 (J2): simple planet host actor owning one FUCPlanet handle, worker-built plain tiles,
// atomic swaps via SCPlanetSelection::StepSwap, low-sun sky/atmosphere/exposure, and a PoseAt camera.
// Nothing runs when no planet is loaded; Unload/EndPlay joins workers, closes the handle, frees all tiles and restores the world.
#pragma once
#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Dom/JsonObject.h"
#include "GameFramework/Actor.h"
#include "Planet/SCPlanetFactory.h"
#include "Planet/SCPlanetLaunchSettings.h"
#include "Planet/SCPlanetSelection.h"
#include "Planet/UCPlanet.h"
#include "Planet/UCPlanetPose.h"
#include "Planet/UCPlanetTileMesh.h"
#include "SCSky.h"
#include "UCPlanetHost.generated.h"

class ACameraActor;
class APostProcessVolume;
class FUCPlanetOverflowLog;
class FUCPlanetTileBuilder;
class FSCSeaGpu;
struct FSCSeaShorePatch;
class FUCPlanetSeaView;
class FSceneViewFamily;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;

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
    /** Steady plain worker limit (0 uses factory default: 2 steady, 4 cold start). */
    int32 PlainWorkers = 0;
    /** Nanite follow-up worker count (-1 uses uc.Planet.NaniteWorkers / default 4; 0 disables Nanite). */
    int32 NaniteWorkers = -1;
    /** Optional override for WP-W9 §5.4 launch-setting enforcement (default: true in rendering sessions, false under -nullrhi). */
    TOptional<bool> CheckLaunchSettings;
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
    virtual ~AUCPlanetHost() override;

    static AUCPlanetHost* Find(UWorld* World);
    /** Count of open planet handles currently owned by live hosts (0 when unloaded; for leak checks). */
    static int32 OpenHandleCount();

    /** Open the planet handle, prepare the world/sky/camera, and begin baking asynchronously. One-line OutError on refusal. */
    bool Load(const FUCPlanetLoadParams& Params, FString& OutError);
    /** Cancel any bake/workers, join all tasks, close the handle, free all tiles, and restore world/sky/camera. */
    void Unload();

    /** Apply a single pose or leg evaluation through UCPlanet::PoseAt. If still baking, queues until ready.
     *  When bPlay is true and Leg has >= 2 keys, plays the leg in real time across StepHost ticks. */
    bool SetPoseLeg(const FUCPlanetLeg& Leg, double TimeS, double KeyLatDeg, double KeyLonDeg, double KeyHeadingDeg,
                    double KeyPitchDeg, double KeyRollDeg, TOptional<float> FovDeg, FString& OutError,
                    bool bPlay = false, bool bResetStats = false, bool bInRideSea = false);
    /** Configure the sun direction (body-frame or local elevation/azimuth at current pose), lux, or airless mode. */
    bool SetSun(const FUCPlanetSunParams& Params, FString& OutError);
    /** Configure sea wind direction/speed and rain ripple intensity while loaded (/planet/wind). */
    bool SetWind(const FUCPlanetWindParams& Params, FString& OutError);

    /** Advance one host step (called from Tick, and directly from headless unit tests). */
    void StepHost(float DeltaSeconds);

    bool IsLoaded() const;
    bool IsBakeReady() const { return bBakeReady; }
    bool HasBakeFailed() const { return bBakeFailed; }
    bool IsPlayingLeg() const { return bPlayingLeg; }
    FString BakeError() const { return BakeFailureText; }
    /** Monotonic process-wide identifier for the current load (0 when unloaded). */
    uint64 GetLoadId() const { return LoadGeneration; }
    /** Monotonic identifier incremented on every accepted SetPoseLeg call for this load. */
    uint64 GetPoseId() const { return PoseGeneration; }
    uint32 GetBodyK() const { return BodyInfo.k; }
    uint32 GetLeafLevel() const { return BodyInfo.levels > 0 ? BodyInfo.levels - 1 : 0; }
    FString GetGroundMaterialKind() const { return GroundMaterialKind; }
    bool AreOrbitMapsMatched() const { return bOrbitMapsMatched; }
    int32 GetFailedTileCount() const;
    /** True while baking, playing a leg, building/installing tiles, or actionable requests remain. */
    bool IsBusy() const;
    /** True once baked, not playing a leg, all actionable requests/workers/installs/swaps drained, and Drawn == Wanted. */
    bool IsSettled() const;

    struct FDrawnTileInfo
    {
        FSCPlanetNode Node;
        const UStaticMeshComponent* Component = nullptr;
    };
    /** Snapshot all currently drawn host-installed tile components (for the 1 cm gate and inspection). */
    void GetDrawnTiles(TArray<FDrawnTileInfo>& Out) const;
    /** Ground height in mm above the reference sphere. Sea waves use the drawn bed. */
    bool QueryHeightMm(const FVector& UnitDir, int32& OutMm, bool bRender = false) const;
    /** Query raw tile geometry and posts for Node (for the Nanite 1 cm gate). */
    bool QueryTile(const FSCPlanetNode& Node, UcPlanetTile& OutTile, TArray<UcPlanetPost>& OutPosts) const;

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
    int32 GetInstalledTileCountForTest() const;
    int32 GetDiscardedObsoleteCountForTest() const;

    TSharedRef<FJsonObject> StatusJson() const;
    static TSharedRef<FJsonObject> UnloadedStatusJson();

    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void InstallScene();
    void EndForEnvironmentChange();
    friend class FUCPlanetSeaView;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FUCPlanetSeaWindTest;
    friend class FUCPlanetDryBodyTest;
#endif
    uint64 ClockTick() const;
    uint64 LiveClockTick() const;
    void SampleSeaWind(uint64 Tick);
    void UpdateSunRotation(uint64 Tick);
    void UpdateSea(uint64 Tick);
    void UpdateSeaTextures(uint64 Tick, const FSceneViewFamily* Family = nullptr);
    TSharedPtr<const FSCSeaShorePatch> UpdateShorePatch(const FVector& EyeM, double SeaRadiusM);
    void SetShoreMaterialPatch(TSharedPtr<const FSCSeaShorePatch> Patch);
    void ApplyShoreMaterialPatch(UMaterialInstanceDynamic& Material) const;
    FVector LocalHorizontalFromAzimuth(double AzimuthDeg) const;
    void RefreshAir();
    void ResolveGroundMaterial(FString& Detail);
    void RebuildTileFactory();
    void ApplyPoseNow(bool bSmoothMove = false);
    void AdvanceLegPlayback(double DeltaSeconds);
    double CurrentWallSeconds() const;
    double QueryGroundHeightM(const FVector& UnitDir, bool bRender = false) const;
    double QuerySurfaceHeightM(const FVector& UnitDir, uint64 Tick) const;
    double MedianFrameMs() const;

    TSharedPtr<FUCPlanet> PlanetHandle;
    TSharedPtr<FUCPlanetTileBuilder> TileBuilder;
    TUniquePtr<FSCPlanetFactory> TileFactory;
    TSharedPtr<FUCPlanetOverflowLog> OverflowLog;
    FSCPlanetLaunchSettingsSnapshot LaunchSettingsSnapshot;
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

    // Test hooks and simulated clock
    TFunction<bool(const FSCPlanetNode&)> TileFailFilterForTest;
    double TestClockOffsetS = 0.0;

    // Camera / PoseAt state
    FUCPlanetLeg ActiveLeg;
    double ActiveLegTimeS = 0.0;
    bool bPlayingLeg = false;
    bool bRideSea = false;
    bool bPendingResetStats = false;
    FVector CurrentVelocityMps = FVector::ZeroVector;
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
    uint64 LastLiveTick = 0;
    mutable double CaptureStartedS = -1.0;
    mutable uint64 CaptureStartTick = 0;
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
    TSharedPtr<FSCSeaGpu> SeaGpu;
    TSharedPtr<const FSCSeaShorePatch> ShorePatch;
    TSharedPtr<const FSCSeaShorePatch> MaterialShorePatch;
    float MaterialShoreInfluence = 0.f;
    TFuture<TSharedPtr<const FSCSeaShorePatch>> PendingShorePatch;
    TSharedPtr<FUCPlanetSeaView, ESPMode::ThreadSafe> SeaView;
    uint64 LastSeaRenderFrame = 0;
    FVector RenderedSeaWind = FVector::ForwardVector;
    uint64 LastShoreRenderFrame = MAX_uint64;
    FLinearColor RenderedShoreState = FLinearColor::Black;
    FLinearColor PreviousShoreState = FLinearColor::Black;
    float SeaFadeStartM[3] = {220.f, 120.f, 60.f};
    float SeaFadeEndM[3] = {380.f, 210.f, 110.f};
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
    UPROPERTY(Transient) TObjectPtr<UTexture2D> ShoreExposureTexture;
    TWeakObjectPtr<ACameraActor> CameraActor;
    TWeakObjectPtr<AActor> OldViewTarget;
    TArray<TWeakObjectPtr<AActor>> SpawnedActors;
    TArray<TFunction<void()>> PutBack;
};
