// WP-N4 (spike): walking aboard a moving ship with CharacterMovement, the ship held fixed in the Unreal world on the
// walker's client and the rest of the universe moving under a root (docs/04-persistent-universe.md §2.2, brief
// docs/work-packages/WP-N4-walking-aboard-spike.md). AUCWalkSpikeFixture is a TEST FIXTURE: a synthetic station and a
// terrain patch generated in code under one movable universe root, scripted ship motion, a scripted walker, a recorded
// observer and the measurements of the Walking gate. It is spawned only by uc.WalkSpike.Start (or the /walkspike RPC
// routes) while uc.WalkSpike.Enable is 1 (-UCWalkSpike sets it); normal play never creates it. Nothing in it is game
// data: the scenario's hangar is hidden while it runs and shown again when it stops.
#pragma once
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "GameFramework/Actor.h"
#include "UCWalkSpikeModel.h"
#include "UCWalkSpike.generated.h"

class ASCFirstPersonCharacter;
class ASCVehicle;
class UInstancedStaticMeshComponent;
class UStaticMeshComponent;
class UMaterialInterface;

struct FUCWalkSpikeRun;
class FJsonObject;
namespace UCWalkSpike
{
/** The summary of the last finished run (null before one finished). */
TSharedPtr<FJsonObject> LastResult();
/** uc.WalkSpike.Enable: the spike's commands and routes refuse unless it is 1 (-UCWalkSpike sets it). */
bool IsEnabled();
/** Starts a run (the fixture is spawned for it); false with Error when the spike is off or a run is already going. */
bool Start(UWorld* World, const FUCWalkSpikeRun& Run, FString& Error);
void RegisterRpc();
void UnregisterRpc();
} // namespace UCWalkSpike

/** What a run does: the universe's motion and content, the walker's script, how long, where the results go. */
struct FUCWalkSpikeRun
{
    /** control: the ship docked at the station, nothing moves (the matched stationary control); space: departs the
     *  station into open space; terrain: departs a station 200 m above the synthetic terrain and flies over it, passing
     *  the station again every StationRepeatCm. ControlTerrain: the terrain run's content, nothing moving. */
    enum class EMode : uint8 { Control, ControlTerrain, Space, Terrain };
    EMode Mode = EMode::Control;
    /** Ship-relative floor waypoints the walker follows in a loop (cm; the first is where it starts); empty: the walker is
     *  not driven (the RPC script walks it, e.g. the lift, ladder, door and seat checks). */
    struct FWaypoint { FVector2D At; bool bRun = false; bool bJump = false; };
    TArray<FWaypoint> Waypoints;
    double StartFloorZ = 0;   // ship-relative floor height of the first waypoint (cm)
    double Seconds = 600;
    double ShotEveryS = 0;    // a burst of screenshots every so many seconds (0: none)
    int32 ShotBurst = 4;      // shots per burst, ShotBurstTicks apart
    int32 ShotBurstTicks = 10;
    double FixedFps = 60;     // fixed time step for the run (0: real time)
    FString Label = TEXT("run");
    FString OutDir;           // results; empty: <project>/Saved/WalkSpike/<label>
    int32 Seed = 1;
    bool bTerrainCollision = false;
    int32 TerrainN = 48;      // the terrain patch is TerrainN x TerrainN columns
    /** The motion clock starts at T0 (s): a run can start in cruise. FreezeStepS > 0: the universe holds still and jumps
     *  to the motion's pose at T0 + k * FreezeStepS every FreezeStepS (a stationary control at in-flight views). */
    double T0 = 0, FreezeStepS = 0;
    /** Consecutive screenshots of every tick in [ShotFrom, ShotTo] (-1: none). */
    int64 ShotFrom = -1, ShotTo = -1;
    /** Injected errors the comparison must detect (TEST): "transform" moves the held ship 1 mm along X at InjectTick;
     *  "order" applies the walker's steering one tick late from InjectTick on. */
    FString Inject;
    int64 InjectTick = -1;

    static bool ParseMode(const FString& S, EMode& Out);
    static const TCHAR* ModeName(EMode M);
    bool IsMoving() const { return Mode == EMode::Space || Mode == EMode::Terrain; }
    bool HasTerrain() const { return Mode == EMode::Terrain || Mode == EMode::ControlTerrain; }
    /** "x,y[,r][,j];x,y;…": ship-relative cm, r runs to it, j jumps on arrival. */
    static bool ParseWaypoints(const FString& S, TArray<FWaypoint>& Out, FString& Error);
};

/** The post-physics half of the fixture's tick: samples the final capsule pose of the frame (docs/04 §3, TG_PostPhysics). */
USTRUCT()
struct FUCWalkSpikePostTick : public FTickFunction
{
    GENERATED_BODY()
    class AUCWalkSpikeFixture* Fixture = nullptr;
    virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& CompletionGraphEvent) override;
    virtual FString DiagnosticMessage() override { return TEXT("UCWalkSpikePostTick"); }
};
template <> struct TStructOpsTypeTraits<FUCWalkSpikePostTick> : public TStructOpsTypeTraitsBase2<FUCWalkSpikePostTick>
{
    enum { WithCopy = false };
};

UCLASS(Transient, NotPlaceable)
class AUCWalkSpikeFixture : public AActor
{
    GENERATED_BODY()
public:
    AUCWalkSpikeFixture();
    /** Builds the fixture around the scenario's ship and starts the run; false with Error when it cannot. */
    bool Begin(const FUCWalkSpikeRun& Run, FString& Error);
    /** Ends the run early (results are written as for a full run). */
    void Finish(const TCHAR* Why);
    bool IsRunning() const { return bRunning; }
    TSharedRef<class FJsonObject> Status() const;
    const FString& GetLabel() const { return Run.Label; }

    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    void PostPhysicsTick(float DeltaSeconds);

    /** The live fixture of a world (none when no run was started). */
    static AUCWalkSpikeFixture* Find(const UWorld* World);

private:
    FUCWalkSpikeRun Run;
    bool bRunning = false, bFinishPending = false;
    FString EndReason;
    TWeakObjectPtr<ASCVehicle> Ship;
    TWeakObjectPtr<ASCFirstPersonCharacter> Walker;
    FTransform ShipWorld;          // the ship's Unreal transform, held fixed for the run
    FTransform ShipStart;          // the ship's pose in the universe at T = 0
    FTransform StationUniverse;    // the station frame in the universe (moves only when the terrain run repeats it)
    FVector DockLocal = FVector::ZeroVector; // the station frame's origin in the ship's frame when docked (cm)
    UCWalkSpike::FShipMotion Motion;

    UPROPERTY() TObjectPtr<USceneComponent> Universe;
    UPROPERTY() TObjectPtr<USceneComponent> Station;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Deck;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Terrain;
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> StationParts;
    FUCWalkSpikePostTick PostTick;

    // Hidden while the run lasts (the scenario's hangar and what stands in it), restored to the state it was found in.
    struct FHiddenActor
    {
        TWeakObjectPtr<AActor> Actor;
        bool bCollision = true;
        TArray<TPair<TWeakObjectPtr<class ULightComponent>, bool>> Lights; // each light's visibility before
    };
    TArray<FHiddenActor> Hidden;

    // Terrain streaming (TEST FIXTURE): NX rows along the flight, NY columns across, recycled as the ship passes.
    int32 NX = 48, NY = 48;
    static constexpr int32 RebaseRows = 16;
    static constexpr double TileCm = 10000;
    int64 TerrainCentreRow = TNumericLimits<int64>::Min(), TerrainBaseRow = TNumericLimits<int64>::Min();
    int64 TerrainRowsRecycled = 0, TerrainRebases = 0;
    int64 StationRepeat = 0;
    void BuildStation(UMaterialInterface* Material);
    void BuildTerrain(UMaterialInterface* Material);
    void StreamTerrain(double ShipX);
    FTransform TerrainInstance(int64 Row, int64 Col) const;
    void PlaceStationFor(double ShipX);
    double StationAltitudeCm() const;
    FTransform ShipInUniverse(double T) const { return Motion.Local(T) * ShipStart; }
    FTransform FrameInUniverse(UCWalkSpike::EFrame F, double T) const;

    void HideScene();
    void ShowScene();
    void Steer();
    UCWalkSpike::EFrame FrameUnder() const;
    TWeakObjectPtr<const UPrimitiveComponent> LastFloor;
    bool bLastOnFloor = false;
    void Shoot();
    void WriteResults();

    // Clock and counters.
    int64 TickIndex = -1;          // ticks of the run (the first measured tick is 0)
    int32 SettleTicks = 0;         // ticks before tick 0: the walker placed and on its floor
    double SimT = 0;
    double LastWall = 0;
    bool bFixedWas = false;
    double FixedDeltaWas = 0;
    bool bDynResPaused = false;
    int32 Waypoint = 0;
    double WaypointSince = 0;
    int64 WaypointsReached = 0, WaypointTimeouts = 0, Jumps = 0, Laps = 0;
    double ShipDriftMaxCm = 0;
    int32 ShotSeries = 0;
    double NextShotT = 0;
    int32 BurstLeft = 0, BurstWait = 0;

    // Per-tick costs of this frame (filled in Tick, recorded in PostPhysicsTick).
    double RootUs = 0, StreamUs = 0, WallMs = 0;

    // The frame switch and the observers.
    UCWalkSpike::FFrameTracker Frames;
    UCWalkSpike::FDelayChannel ChannelA, ChannelB;
    UCWalkSpike::FObserver ObserverA, ObserverB;
    UCWalkSpike::FObserver ObserverH; // channel A's samples, Hermite interpolation with the samples' velocities
    struct FTruth { UCWalkSpike::EFrame Frame; uint32 Epoch; uint32 Gen; double T; FVector Local; double Yaw; };
    TArray<FTruth> Truth; // by tick
    /** The sender's pose at time T, from the ticks around it (interpolated within one frame, epoch and generation). */
    bool TruthAt(double T, FTruth& Out) const;
    TArray<int64> Teleports;   // ticks at which the pose jumped (the discontinuity generation incremented)
    uint32 Gen = 0;
    FVector PrevWorld = FVector::ZeroVector;
    /** The motion clock of this tick (T0, freezing). */
    double MotionT() const;
    double ShownMotionT = -1;  // freezing: the motion time last shown, and the tick it jumped there
    int64 PoseJumpTick = -100000;
    // Steering one tick late (Inject "order").
    double PendingYaw = 0;
    FVector PendingInput = FVector::ZeroVector;
    bool bPendingRun = false, bHavePending = false;
    // Observer errors: continuous traversal, and the display ticks next to a setup teleport (kept apart).
    TArray<double> ErrA, ErrASamples, ErrB, YawErrA, ErrH, ErrHSamples, ErrTeleportA, ErrTeleportH, Root, Stream, Wall, Game, Render, Gpu;
    int32 ObsErrorTicks = 0;

    FString TicksCsv, FramesCsv;
    TArray<FString> Shots;
};
