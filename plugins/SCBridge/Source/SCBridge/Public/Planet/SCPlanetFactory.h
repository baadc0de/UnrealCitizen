// WP-W9 §5.3, §5.4 (L): tile factory for a round planet, behind an interface that knows no ucsim.
// Owns:
// - plain worker builds and a 2 s measured plain rate fed into SCPlanetSelection's speed rule;
// - a 2 ms per-frame game-thread install budget, with 1 s back-off on page-budget refusal (parent stays drawn);
// - a Nanite follow-up queue over a one-build-per-step worker launcher (SCRuntimeMesh::Launch in game targets)
//   with settable worker count, expected-life > wait + 2 s gating, unwanted-entry dropping, and immediate early release;
// - proxy-gated atomic swaps (children registered in one frame after ground pipelines are warm; parent retired in the
//   exact frame all four children have proxies; Nanite replaces plain the same way; double-draw frames and holes counted).
#pragma once
#include "CoreMinimal.h"
#include "Planet/SCPlanetSelection.h"
#include "Templates/Function.h"
#include <atomic>

enum class ESCPlanetTileForm : uint8
{
    Plain = 0,
    Nanite = 1,
};

enum class ESCPlanetInstallStatus : uint8
{
    Installed = 0,
    PageBudgetRefused = 1,
    Failed = 2,
};

/** Worker-produced tile payload passed from ISCPlanetTileBuilder build calls to InstallMesh. */
struct SCBRIDGE_API FSCPlanetBuiltPayload
{
    FSCPlanetNode Node;
    ESCPlanetTileForm Form = ESCPlanetTileForm::Plain;
    FSCPlanetHeightBound HeightRange;
    double WorkerBuildMs = 0.0;
    uint32 EstimatedPages = 0;
    FString Error;
    /** Optional worker-packed tile layer posts (4 * PostSide * PostSide IEEE-754 half-floats via PackTileWeights). */
    TArray<uint16> LayerPosts;
    float TileStepM = 0.0f;
    int32 TileQuads = 0;
    /** Opaque builder-owned CPU mesh data; non-null iff build succeeded. Kept intact on PageBudgetRefused for retry. */
    TSharedPtr<void, ESPMode::ThreadSafe> Data;
};

/** Tunable budgets and worker limits for FSCPlanetFactory (defaults match WP-W9 §5.4). */
struct SCBRIDGE_API FSCPlanetFactoryConfig
{
    /** Steady-state concurrent plain worker tasks once the first cut is covered. */
    int32 PlainWorkers = 2;
    /** Concurrent plain worker tasks during cold start / first fill before all visible roots are covered. */
    int32 ColdStartPlainWorkers = 4;
    /** Settable worker count for the Nanite follow-up queue (0 disables Nanite follow-up). */
    int32 NaniteWorkers = 4;
    /** Maximum game-thread time spent installing meshes per frame (ms). */
    double InstallBudgetMs = 2.0;
    /** Wait time (s) before retrying an install refused by the Nanite page budget. */
    double PageBudgetRetryDelayS = 1.0;
    /** Sliding window (s) over which plain and Nanite throughput rates are measured. */
    double RateWindowS = 2.0;
    /** Initial plain rate (tiles/s) before any completions are measured (docs/06 §10: N = 30). */
    double DefaultPlainRateTilesPerSec = 30.0;
    /** Initial per-worker Nanite rate (tiles/s) before any Nanite builds complete (WP-W9 §4 M3: 5.2). */
    double DefaultNaniteRatePerWorker = 5.2;
    /** Minimum extra expected life (s) beyond the Nanite queue's wait before queueing a tile (WP-W9 §5.4: 2 s). */
    double NaniteLifeMarginS = 2.0;
    /** Per-tick safe height bound question budget passed to SCPlanetSelection::Select. */
    int32 MaxBoundQuestionsPerTick = 32;
    /** Consecutive worker/install errors before a tile is given up. */
    int32 MaxTileRetries = 3;
    /** Initial exponential back-off (s) on a failed tile build/install. */
    double InitialTileBackoffS = 0.5;
    /** Allowed frames of double drawing during a proxy-gated swap (WP-W9 §5.4: at most 3). */
    int32 MaxDoubleDrawFrames = 3;
    /** Frames to keep a retired tile's layer-atlas slot reserved after component destruction so no GPU frame in flight can still read it. */
    int32 LayerSlotReleaseDelayFrames = 3;
    /** Request-to-first-drawn latency threshold (s) above which a tile is counted as late (WP-W9 §7: 1 s). */
    double LateTileThresholdS = 1.0;
};

/** Host/test abstraction implemented by the game's ucsim+Unreal builder or a fast stand-in builder in unit tests. */
class SCBRIDGE_API ISCPlanetTileBuilder
{
public:
    virtual ~ISCPlanetTileBuilder() = default;

    /** Safe height-bound oracle for SCPlanetSelection::Select (may be null). */
    virtual const ISCPlanetBounds* Bounds() const = 0;

    /** True if this host supports Nanite follow-up builds (true in game targets and stand-in tests; false in editor host). */
    virtual bool SupportsNanite() const = 0;

    /** True once the ground material's pipelines (plain and Nanite) are warm; no tile component registers before this. */
    virtual bool ArePipelinesWarm() const = 0;

    /** Launch an asynchronous plain tile build for Node. Must invoke OnDone once (on a worker or game thread). */
    virtual void LaunchPlainBuild(const FSCPlanetNode& Node, TUniqueFunction<void(FSCPlanetBuiltPayload&&)>&& OnDone) = 0;

    /** Launch a Nanite worker loop (SCRuntimeMesh::Launch in game targets): invokes Step on worker threads with
     *  strictly one build per Step call until Step returns false. Returns false if the launcher refused (e.g. shutdown). */
    virtual bool LaunchNaniteWorker(TUniqueFunction<bool()>&& Step) = 0;

    /** Run one synchronous Nanite build on the calling worker thread (called inside a Step of LaunchNaniteWorker). */
    virtual FSCPlanetBuiltPayload BuildNaniteOnWorker(const FSCPlanetNode& Node) = 0;

    /** Cancel in-flight plain and Nanite builds and wait until every worker callback / Nanite step has finished. */
    virtual void CancelAndJoin() = 0;

    /** Game thread. Install Payload into a mesh handle. On PageBudgetRefused, Payload.Data stays intact for retry. */
    virtual ESCPlanetInstallStatus InstallMesh(FSCPlanetBuiltPayload& Payload, uint64& OutMeshHandle,
                                               double& OutInstallMs, FString& OutError) = 0;

    /** Game thread. True if this builder uses a shared tile layer atlas. */
    virtual bool UsesLayerAtlas() const { return false; }

    /** Game thread. Initialize the shared tile layer atlas from the factory's resident and exchange slot limits. */
    virtual void InitLayerAtlas(int32 /*MaxResidentTiles*/, int32 /*ExchangeHeadroom*/) {}

    /** Game thread. Acquire a free layer-atlas slot, or INDEX_NONE if full (must never alias a slot in use). */
    virtual int32 AcquireLayerSlot() { return INDEX_NONE; }

    /** Game thread. Upload worker-packed layer posts into Slot. Reports GT upload duration in *OutMs (counts as install work). */
    virtual bool UploadLayerSlot(int32 /*Slot*/, TConstArrayView<uint16> /*PackedPosts*/, double* OutMs = nullptr)
    {
        if (OutMs) *OutMs = 0.0;
        return false;
    }

    /** Game thread. True once no render-thread / GPU frame in flight can still read RetiredComponentHandle's slot.
     *  Reports the fence-check duration in *OutMs so it is charged against the frame GT budget. */
    virtual bool IsLayerSlotFenceComplete(uint64 /*RetiredComponentHandle*/, double* OutMs = nullptr) const
    {
        if (OutMs) *OutMs = 0.0;
        return true;
    }

    /** Game thread. Free Slot after RetiredComponentHandle is gone and its GPU fence has completed. */
    virtual bool ReleaseLayerSlot(int32 /*Slot*/, uint64 /*RetiredComponentHandle*/, double* OutMs = nullptr)
    {
        if (OutMs) *OutMs = 0.0;
        return true;
    }

    /** Game thread. Free an acquired slot that was never bound to any component (e.g. failed upload or register). */
    virtual bool ReleaseUnboundLayerSlot(int32 /*Slot*/) { return true; }

    /** Game thread. Bind a newly acquired layer slot onto an already-registered component (no new component). */
    virtual bool BindLayerSlotToComponent(uint64 /*ComponentHandle*/, int32 /*LayerSlot*/,
                                          float /*TileStepM*/, int32 /*TileQuads*/, double* OutMs = nullptr)
    {
        if (OutMs) *OutMs = 0.0;
        return false;
    }

    /** Game thread. Update the 4-bit coarser-neighbour edge mask (CPD 6) on an already-registered component. */
    virtual void SetTileCoarseEdges(uint64 /*ComponentHandle*/, uint8 /*CoarseEdgeMask*/) {}

    /** Game thread. Flush GPU reads before freeing remaining slots on Shutdown. */
    virtual void FlushLayerAtlasForShutdown() {}

    /** Game thread. Live atlas capacity, allocated count, and GPU memory footprint (bytes). */
    virtual int32 GetLayerAtlasCapacity() const { return 0; }
    virtual int32 GetLayerAtlasAllocatedCount() const { return 0; }
    virtual int64 GetLayerAtlasMemoryBytes() const { return 0; }

    /** Game thread. Create and register a component for Node using MeshHandle and LayerSlot (INDEX_NONE = vertex-color fallback).
     *  Returns a non-zero ComponentHandle. */
    virtual uint64 RegisterTileComponent(const FSCPlanetNode& Node, uint64 MeshHandle, ESCPlanetTileForm Form,
                                         double* OutMs = nullptr, int32 LayerSlot = INDEX_NONE,
                                         float TileStepM = 0.0f, int32 TileQuads = 0) = 0;

    /** Game thread. True once ComponentHandle has an active scene proxy (drawn by the renderer). */
    virtual bool HasSceneProxy(uint64 ComponentHandle) const = 0;

    /** Game thread. Unregister and destroy ComponentHandle (always called before ReleaseMesh). */
    virtual void DestroyTileComponent(uint64 ComponentHandle, double* OutMs = nullptr) = 0;

    /** Game thread. Immediately release a retired mesh's resources (calls SCRuntimeMesh::Release for Nanite). */
    virtual void ReleaseMesh(uint64 MeshHandle, ESCPlanetTileForm Form, double* OutMs = nullptr) = 0;

    /** Game thread. Root pages currently held by living runtime Nanite meshes (0 if unsupported). */
    virtual uint32 UsedNanitePages() const { return 0; }
};

/** Live and cumulative telemetry reported by FSCPlanetFactory (exposed through /planet/status). */
struct SCBRIDGE_API FSCPlanetFactoryStats
{
    double PlainRateTilesPerSec = 30.0;
    double NaniteRateTilesPerSec = 0.0;
    double CameraSpeedMps = 0.0;
    uint8 FinestAllowedLevel = 0;

    int32 TilesWanted = 0;
    int32 TilesDrawn = 0;
    int32 TilesDrawnPlain = 0;
    int32 TilesDrawnNanite = 0;
    int32 TilesBuilt = 0;
    int32 TilesWaiting = 0;
    int32 TilesFailed = 0;

    int32 PlainRequests = 0;
    int32 PlainInFlight = 0;
    int32 PlainPendingInstall = 0;
    int32 NaniteQueued = 0;
    int32 NaniteInFlight = 0;
    int32 NanitePendingInstall = 0;
    int32 NaniteWorkers = 0;

    int32 ActiveSwaps = 0;
    bool bPipelinesWarm = false;
    bool bCoveredOnce = false;

    int64 DoubleDrawFrames = 0;
    int32 MaxDoubleDrawFrames = 0;
    int64 HolesSeen = 0;
    int64 LevelJumpViolations = 0;
    int64 LateTiles = 0;
    int32 LateTilesPending = 0;
    double MaxRequestToDrawMs = 0.0;
    double MeanRequestToDrawMs = 0.0;

    double PlainShare = 0.0;
    double PlainShareMean = 0.0;

    double GtMsPerTile = 0.0;
    double GtMsPerPlainTile = 0.0;
    double GtMsPerNaniteTile = 0.0;
    double GtWorstInstallTickMs = 0.0;
    double GtWorstTileInstallMs = 0.0;
    double PlainBuildMsMean = 0.0;
    double NaniteBuildMsMean = 0.0;

    int64 TilesInstalledPlain = 0;
    int64 TilesInstalledNanite = 0;
    int64 DiscardedObsolete = 0;
    int64 NaniteDroppedUnwanted = 0;
    int64 NaniteSkippedShortLife = 0;
    int64 InstallRefusals = 0;
    int64 NaniteMeshesReleased = 0;
    uint32 NanitePagesUsed = 0;
    int32 LayerAtlasCapacity = 0;
    int32 LayerAtlasAllocated = 0;
    int32 LayerAtlasPendingRelease = 0;
    int64 LayerAtlasMemoryBytes = 0;
    int64 LayerUploads = 0;
    int64 LayerAtlasFallbacks = 0;
    double LayerUploadMsMean = 0.0;
    int64 FullWorkSteps = 0;
    int64 IdleStepsSkipped = 0;
};

/** Drawn tile descriptor returned by FSCPlanetFactory::GetDrawnTiles. */
struct SCBRIDGE_API FSCPlanetDrawnTile
{
    FSCPlanetNode Node;
    uint64 MeshHandle = 0;
    uint64 ComponentHandle = 0;
    ESCPlanetTileForm Form = ESCPlanetTileForm::Plain;
    FSCPlanetHeightBound HeightRange;
    int32 LayerSlot = INDEX_NONE;
};

namespace SCPlanetFactoryUtil
{
/** Expected remaining lifetime (seconds) of Node before the camera splits it (when Node.Level < FinestAllowedLevel)
 *  or leaves its parent's coarsen radius / root horizon. Returns +inf when camera speed is near zero. */
SCBRIDGE_API double ExpectedTileLifeS(const FSCPlanetBody& Body, const FSCPlanetNode& Node, uint8 FinestAllowedLevel,
                                      const FVector& CameraPositionM, const FVector& CameraVelocityMps,
                                      const FSCPlanetHeightBound& SafeBound);

/** Derive the shared tile layer atlas's resident and exchange slot counts from Body, SCPlanetSelection::SplitRatioK,
 *  and Config's swap/release limits (no separate magic capacity constant). */
SCBRIDGE_API void ComputeLayerAtlasSizing(const FSCPlanetBody& Body, const FSCPlanetFactoryConfig& Config,
                                          int32& OutMaxResidentTiles, int32& OutExchangeHeadroom);
} // namespace SCPlanetFactoryUtil

/** Planet tile factory managing plain workers, Nanite follow-up queue, install budget, and proxy-gated swaps. */
class SCBRIDGE_API FSCPlanetFactory
{
public:
    FSCPlanetFactory(const FSCPlanetBody& InBody, ISCPlanetTileBuilder& InBuilder,
                     const FSCPlanetFactoryConfig& InConfig = FSCPlanetFactoryConfig());
    ~FSCPlanetFactory();

    FSCPlanetFactory(const FSCPlanetFactory&) = delete;
    FSCPlanetFactory& operator=(const FSCPlanetFactory&) = delete;

    /** Update the Nanite worker limit at run time (0 disables new Nanite builds). */
    void SetNaniteWorkerCount(int32 Count);
    /** Update the steady-state plain worker limit at run time (>= 1). */
    void SetPlainWorkerCount(int32 Count);
    /** Notify the factory that the camera teleported (forces fresh selection and resets cold-start coverage gate). */
    void NoteTeleport();
    /** Force selection to re-run on the next Step (e.g. after a small pose change without teleporting). */
    void MarkSelectionDirty() { bNeedSelection = true; bWorkDirty = true; }
    /** Reset per-leg telemetry (holes, late tiles, double-draw frames, plain share, install ms) without dropping tiles. */
    void ResetLegStats();

    /** Advance one game-thread factory step at NowWallS (monotonic seconds) and frame step DeltaSeconds. */
    void Step(const FVector& CameraPositionM, const FVector& CameraVelocityMps, double NowWallS, double DeltaSeconds);

    /** Cancel all workers, join them, destroy every component, and immediately release every mesh. */
    void Shutdown();

    /** True while selection is pending, plain tiles are building/installing, or proxy-gated swaps are active. */
    bool IsBusy() const;
    /** True once pipelines are warm, plain work and active swaps are drained, and Drawn equals Wanted (or only given-up tiles remain). */
    bool IsSettled() const;
    /** True while any Nanite follow-up entry is queued, building, or awaiting install/swap. */
    bool HasPendingNaniteWork() const;

    const FSCPlanetSelection& GetLastSelection() const { return LastSelection; }
    const FSCPlanetBoundCache& GetBoundCache() const { return BoundCache; }
    const FSCPlanetBody& GetBody() const { return Body; }
    int32 GetGivenUpTileCount() const { return GivenUpTileCount; }
    int64 GetDiscardedObsoleteCount() const { return DiscardedObsoleteCount; }

    /** Snapshot currently drawn tiles (their active component and mesh handles). */
    void GetDrawnTiles(TArray<FSCPlanetDrawnTile>& Out) const;
    /** Compute current live and cumulative statistics. */
    FSCPlanetFactoryStats Stats() const;

private:
    struct FBuiltTile
    {
        uint64 MeshHandle = 0;
        uint64 ComponentHandle = 0;
        ESCPlanetTileForm Form = ESCPlanetTileForm::Plain;
        FSCPlanetHeightBound HeightRange;
        /** Installed Nanite upgrade waiting to start or finish a NaniteUpgrade swap on this tile. */
        uint64 PendingNaniteMeshHandle = 0;
        /** Worker-packed layer posts kept until this tile is dropped from Built (supports re-upload if re-registered). */
        TArray<uint16> LayerPosts;
        float TileStepM = 0.0f;
        int32 TileQuads = 0;
        /** Active layer-atlas slot shared by Plain and Nanite forms of this tile (INDEX_NONE = unregistered/sea/fallback). */
        int32 LayerSlot = INDEX_NONE;
        /** Cached 4-bit coarser-neighbour edge mask written to CPD 6 (1=-X, 2=+X, 4=-Y, 8=+Y). */
        uint8 CoarseEdgeMask = 0;
    };

    struct FPendingSlotRelease
    {
        int32 Slot = INDEX_NONE;
        uint64 RetiredComponentHandle = 0;
        int32 FramesRemaining = 0;
    };

    struct FPendingInstall
    {
        FSCPlanetBuiltPayload Payload;
        double RetryAfterWallS = 0.0;
    };

    struct FTileFailure
    {
        int32 Attempts = 0;
        double RetryAfterWallS = 0.0;
        bool bGivenUp = false;
    };

    enum class ESwapKind : uint8
    {
        Refine = 0,
        Coarsen = 1,
        NaniteUpgrade = 2,
        RootEntry = 3,
    };

    struct FActiveSwap
    {
        ESwapKind Kind = ESwapKind::Refine;
        FSCPlanetNode RootNode;
        /** Nodes being retired once all Entering components have proxies. */
        TArray<FSCPlanetNode> RetiringNodes;
        /** Nodes entering Drawn once all Entering components have proxies. */
        TArray<FSCPlanetNode> EnteringNodes;
        /** For NaniteUpgrade only: the single tile node and its new component/mesh handles. */
        FSCPlanetNode UpgradeNode;
        uint64 UpgradeOldComp = 0;
        uint64 UpgradeOldMesh = 0;
        uint64 UpgradeNewComp = 0;
        uint64 UpgradeNewMesh = 0;
        int32 OverlapFrames = 0;
        /** For RootEntry: true if this root rose from under the horizon after initial planet coverage. */
        bool bNewRootAfterCover = false;
    };

    /** Rolling mean of the last 8 measured game-thread costs (ms) for one operation kind. */
    struct FRollingMs
    {
        static constexpr int32 Cap = 8;
        double Samples[Cap] = {};
        int32 Count = 0;
        int32 Cursor = 0;

        void Add(double Ms)
        {
            const double Clean = (Ms > 0.0 && FMath::IsFinite(Ms)) ? Ms : 0.0;
            Samples[Cursor] = Clean;
            Cursor = (Cursor + 1) % Cap;
            if (Count < Cap) ++Count;
        }

        double Expected() const
        {
            if (Count == 0) return 0.0;
            double Sum = 0.0;
            for (int32 I = 0; I < Count; ++I) Sum += Samples[I];
            return Sum / double(Count);
        }
    };

    /** Single per-frame game-thread budget shared by installs, registrations, swaps, destroys, and releases. */
    struct FFrameGtBudget
    {
        double BudgetMs = 2.0;
        double SpentMs = 0.0;
        int32 PiecesDone = 0;

        bool CanAfford(double ExpectedMs) const
        {
            // Always allow at least one piece per frame so progress never stalls.
            if (PiecesDone == 0) return true;
            return (SpentMs + FMath::Max(0.0, ExpectedMs)) <= BudgetMs + 1e-9;
        }

        void Charge(double ActualMs)
        {
            if (ActualMs > 0.0 && FMath::IsFinite(ActualMs)) SpentMs += ActualMs;
        }

        void FinishPiece()
        {
            ++PiecesDone;
        }
    };

    struct FRateWindow
    {
        struct FBusySample { double WallS = 0.0; double BusyDtS = 0.0; };
        TArray<double> Completions;
        TArray<FBusySample> BusySamples;
        double LastMeasuredRate = 0.0;

        void Reset(double InitialRate);
        void Prune(double NowWallS, double WindowS);
        void NoteBusy(double NowWallS, double BusyDtS, double WindowS);
        void NoteCompletion(double NowWallS, double WindowS);
        double CurrentRate(double NowWallS, double WindowS, double FallbackRate) const;
    };

    struct FSharedWorkerState;

    FSCPlanetNode RootOf(const FSCPlanetNode& N) const;
    bool DrawnEqualsWanted() const;
    bool HasActionablePlainRequests() const;
    bool IsNodeInActiveSwap(const FSCPlanetNode& N) const;
    bool HasActiveSwapInSubtree(const FSCPlanetNode& Ancestor) const;
    enum class EGtQueue : uint8
    {
        Swaps = 0,
        PlainInstalls = 1,
        NaniteInstalls = 2,
        Releases = 3,
        Count = 4,
    };

    void RecordTileFailure(const FSCPlanetNode& Node, double NowWallS);
    void AddToDrawn(const FSCPlanetNode& Node);
    void RemoveFromDrawn(const FSCPlanetNode& Node);
    void RunSelection(const FVector& CameraPositionM, const FVector& CameraVelocityMps, double NowWallS);
    bool HarvestWorkers(double NowWallS);
    void ProcessPlainInstalls(double NowWallS, FFrameGtBudget& Budget, bool& bOutDidWork, bool& bOutDeferred);
    void ProcessNaniteInstalls(double NowWallS, FFrameGtBudget& Budget, bool& bOutDidWork, bool& bOutDeferred);
    void AdvanceActiveSwaps(const TSet<uint64>& VisibleRoots, double NowWallS, FFrameGtBudget& Budget,
                            bool& bOutHadOverlap, bool& bOutDidWork, bool& bOutDeferred);
    void LaunchNewSwaps(const TSet<uint64>& VisibleRoots, double NowWallS, FFrameGtBudget& Budget,
                        bool& bOutHadOverlap, bool& bOutDidWork, bool& bOutDeferred);
    void LaunchNaniteUpgradeSwaps(double NowWallS, FFrameGtBudget& Budget, bool& bOutHadOverlap,
                                  bool& bOutDidWork, bool& bOutDeferred);
    void ProcessSwaps(const TSet<uint64>& VisibleRoots, double NowWallS, FFrameGtBudget& Budget,
                      bool& bOutHadOverlap, bool& bOutDidWork, bool& bOutDeferred);
    void ProcessReleases(const TSet<uint64>& VisibleRoots, FFrameGtBudget& Budget,
                         bool& bOutDidWork, bool& bOutDeferred);
    void RetireAndDropBuiltNode(const FSCPlanetNode& Node, FFrameGtBudget* Budget);
    void CheckPartitionAndTelemetry(const TSet<uint64>& VisibleRoots, double NowWallS);
    void LaunchPlainWorkers(double NowWallS);
    void UpdateNaniteQueue(const FVector& CameraPositionM, const FVector& CameraVelocityMps, double NowWallS);
    void AcquireAndUploadLayerSlot(const FSCPlanetNode& Node, FBuiltTile& Entry, FFrameGtBudget& Budget);
    void QueueLayerSlotRelease(int32& Slot, uint64 RetiredComponentHandle);
    void ProcessPendingSlotReleases(FFrameGtBudget& Budget, bool& bOutDidWork, bool& bOutDeferred);
    void ProcessLayerSlotBackfill(const FVector& CameraPositionM, FFrameGtBudget& Budget,
                                  bool& bOutDidWork, bool& bOutDeferred);
    void RefreshCoarseEdgeMasks();
    void RecordFirstDrawn(const FSCPlanetNode& Node, double NowWallS);
    void ReleaseMeshTracked(uint64& Handle, ESCPlanetTileForm Form, FFrameGtBudget* Budget);
    void DestroyComponentTracked(uint64& Handle, FFrameGtBudget* Budget);
    uint64 RegisterComponentTracked(const FSCPlanetNode& Node, uint64 MeshHandle, ESCPlanetTileForm Form,
                                    FFrameGtBudget& Budget, int32 LayerSlot = INDEX_NONE,
                                    float TileStepM = 0.0f, int32 TileQuads = 0);

    FSCPlanetBody Body;
    ISCPlanetTileBuilder& Builder;
    FSCPlanetFactoryConfig Config;
    TSharedPtr<FSharedWorkerState> Shared;

    FSCPlanetBoundCache BoundCache;
    FSCPlanetSelection LastSelection;
    TMap<FSCPlanetNode, FBuiltTile> Built;
    TSet<FSCPlanetNode> Drawn;
    TSet<uint64> CatchingUpRoots;
    TSet<FSCPlanetNode> PlainInFlight;
    TArray<FPendingInstall> PendingPlainInstall;
    TArray<FPendingInstall> PendingNaniteInstall;
    TMap<FSCPlanetNode, FTileFailure> FailedTiles;
    TArray<FActiveSwap> ActiveSwaps;
    TArray<FPendingSlotRelease> PendingSlotReleases;
    TSet<FSCPlanetNode> PendingLayerBackfill;
    TMap<FSCPlanetNode, double> FirstRequestedWallS;

    FRateWindow PlainRate;
    FRateWindow NaniteRate;

    FVector LastCameraPosM = FVector::ZeroVector;
    FVector LastCameraVelMps = FVector::ZeroVector;
    double LastStepWallS = 0.0;
    bool bHaveCameraState = false;
    bool bNeedSelection = true;
    bool bWorkDirty = true;
    bool bSawPipelinesWarm = false;
    bool bCoveredOnce = false;
    bool bShutdown = false;

    int32 GivenUpTileCount = 0;
    int32 DrawnPlainCount = 0;

    FRollingMs EstPlainInstallMs;
    FRollingMs EstNaniteInstallMs;
    FRollingMs EstLayerUploadMs;
    FRollingMs EstSlotReleaseMs;
    FRollingMs EstRegisterMs;
    FRollingMs EstDestroyMs;
    FRollingMs EstReleaseMs;
    int32 QueueWaitFrames[static_cast<int32>(EGtQueue::Count)] = {0, 0, 0, 0};

    int64 FullWorkSteps = 0;
    int64 IdleStepsSkipped = 0;

    // Telemetry accumulators (resettable per leg via ResetLegStats)
    int64 DoubleDrawFrames = 0;
    int32 MaxDoubleDrawFrames = 0;
    int64 HolesSeen = 0;
    int64 LevelJumpViolations = 0;
    int64 LateTiles = 0;
    double RequestToDrawTotalMs = 0.0;
    int64 RequestToDrawSamples = 0;
    double MaxRequestToDrawMs = 0.0;

    double PlainShareSum = 0.0;
    int64 PlainShareSamples = 0;

    double PlainInstallTotalMs = 0.0;
    int64 PlainInstallCount = 0;
    double NaniteInstallTotalMs = 0.0;
    int64 NaniteInstallCount = 0;
    double GtWorstInstallTickMs = 0.0;
    double GtWorstTileInstallMs = 0.0;
    double PlainBuildTotalMs = 0.0;
    int64 PlainBuildCount = 0;
    double NaniteBuildTotalMs = 0.0;
    int64 NaniteBuildCount = 0;

    int64 DiscardedObsoleteCount = 0;
    int64 NaniteDroppedUnwantedCount = 0;
    int64 NaniteSkippedShortLifeCount = 0;
    int64 InstallRefusalCount = 0;
    int64 NaniteMeshesReleasedCount = 0;
    int64 LayerUploadCount = 0;
    double LayerUploadTotalMs = 0.0;
    int64 LayerAtlasFallbackCount = 0;
};
