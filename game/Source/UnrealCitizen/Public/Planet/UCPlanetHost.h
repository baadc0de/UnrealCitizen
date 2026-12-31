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
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"
#include "UCPlanetHost.generated.h"

class ACameraActor;
class ADirectionalLight;
class APostProcessVolume;
class ASkyAtmosphere;
class ASkyLight;
class UMaterialInterface;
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
    bool bCorpus = false;
    bool bAirless = false;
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

    /** Advance one host step (called from Tick, and directly from headless unit tests). */
    void StepHost(float DeltaSeconds);

    bool IsLoaded() const;
    bool IsBakeReady() const { return bBakeReady; }
    bool HasBakeFailed() const { return bBakeFailed; }
    FString BakeError() const { return BakeFailureText; }
    /** True while baking, building/installing tiles, or Drawn != Wanted. */
    bool IsBusy() const;
    /** True once baked, all requests/workers/installs drained, and Drawn equals Wanted. */
    bool IsSettled() const;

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

    struct FWorkerState;

    void InstallSceneAndSky();
    void ApplyAirlessSetting();
    void UpdateSunRotation();
    void ApplyPoseNow();
    double QueryGroundHeightM(const FVector& UnitDir) const;
    double MedianFrameMs() const;
    bool DrawnEqualsWanted() const;
    void DestroyTileEntry(FBuiltTile& Entry);

    TSharedPtr<FWorkerState> Workers;
    TArray<UE::Tasks::FTask> ActiveTasks;
    bool bHandleCounted = false;

    FUCPlanetLoadParams LoadParams;
    UcPlanetStatus LastBakeStatus{};
    UcPlanetBodyInfo BodyInfo{};
    FSCPlanetBody SelectionBody;
    bool bBakeReady = false;
    bool bBakeFailed = false;
    FString BakeFailureText;
    bool bBottomRadiusUpdated = false;

    FSCPlanetBoundCache BoundCache;
    FSCPlanetSelection LastSelection;
    TMap<FSCPlanetNode, FBuiltTile> Built;
    TSet<FSCPlanetNode> Drawn;
    TSet<FSCPlanetNode> InFlight;
    TArray<FCompletedTile> PendingInstall;
    bool bNeedSelection = true;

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
    bool bSunRelativeToPose = true;
    double SunElevationDeg = 12.0;
    double SunAzimuthDeg = 100.0;
    FVector SunToDirection = FVector::UpVector;
    float SunLux = 100000.f;
    bool bAirless = false;
    bool bSceneInstalled = false;

    // Timing & measurement
    double PoseStartWallS = 0.0;
    double FirstFullSeconds = -1.0;
    bool bMeasuredFirstFull = false;
    TArray<double> RecentFrameMs;
    int32 FrameMsCursor = 0;

    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> GroundMaterial;
    TWeakObjectPtr<ACameraActor> CameraActor;
    TWeakObjectPtr<AActor> OldViewTarget;
    TWeakObjectPtr<ADirectionalLight> SunActor;
    TWeakObjectPtr<ASkyAtmosphere> AirActor;
    TWeakObjectPtr<ASkyLight> SkyLightActor;
    TArray<TWeakObjectPtr<AActor>> SpawnedActors;
    TArray<TFunction<void()>> PutBack;
};
