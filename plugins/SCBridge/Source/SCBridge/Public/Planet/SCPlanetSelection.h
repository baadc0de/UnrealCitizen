// WP-W9 §5.4 (J1): pure quadtree tile selection for a round body. Given a camera place and velocity, body parameters,
// the currently built tiles with their own height ranges, and a height-bound provider behind a caller-owned cache,
// produces the wanted leaves of the cut and the build requests (missing wanted leaves plus missing inner nodes needed
// for 4-child swaps, ordered coarse first, then along the camera's path).
// Knows no ucsim and nothing of the game.
#pragma once
#include "CoreMinimal.h"
#include "Planet/SCPlanetLattice.h"

/** Radial height envelope over a node, in metres above the reference sphere. */
struct SCBRIDGE_API FSCPlanetHeightBound
{
    double MinM = 0.0;
    double MaxM = 0.0;

    FSCPlanetHeightBound Sanitized() const
    {
        return MinM <= MaxM ? *this : FSCPlanetHeightBound{MaxM, MinM};
    }
};

/** Safe height-bound oracle (e.g. planet_bound in the game, or a stand-in in tests). */
class SCBRIDGE_API ISCPlanetBounds
{
public:
    virtual ~ISCPlanetBounds() = default;
    /** Least and greatest height over Node in metres above the reference sphere; false if unavailable. */
    virtual bool Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const = 0;
};

/** Caller-owned cache so each node's bound is asked of ISCPlanetBounds at most once. */
struct SCBRIDGE_API FSCPlanetBoundCache
{
    TMap<FSCPlanetNode, FSCPlanetHeightBound> Entries;
    int64 TotalQuestions = 0;

    void Reset()
    {
        Entries.Reset();
        TotalQuestions = 0;
    }
};

/** Static and measured parameters of the round body being selected. */
struct SCBRIDGE_API FSCPlanetBody
{
    double RadiusM = 1000000.0;
    uint8 LeafLevel = 15;
    uint8 CoarsestLevel = 0;
    /** Measured plain-tile build rate N in tiles/s for the speed rule e = 4(2K + 1) v / N (docs/06 §10). */
    double PlainRateTilesPerSec = 30.0;
    /** Safe fallback bound used for a root whose bound has not yet been queried (docs/06 decision 7: +-10 km). */
    FSCPlanetHeightBound FallbackBound = {-10000.0, 10000.0};
};

/** Inputs to one pure selection call. */
struct SCBRIDGE_API FSCPlanetSelectionInput
{
    /** Camera position in metres from the body's centre (binary64). */
    FVector CameraPositionM = FVector::ZeroVector;
    /** Camera velocity in metres/second in the body frame (binary64). */
    FVector CameraVelocityMps = FVector::ZeroVector;
    FSCPlanetBody Body;
    /** Tiles already built, mapped to their own measured [MinM, MaxM] height range. Used only for split distance, never for horizon tests or descendant inheritance. */
    const TMap<FSCPlanetNode, FSCPlanetHeightBound>* Built = nullptr;
    /** Safe height-bound oracle; governs all horizon tests and descendant inheritance (falls back to cache / parent's safe bound / Body.FallbackBound). */
    const ISCPlanetBounds* Bounds = nullptr;
    /** Caller-owned cache updated with newly queried safe bounds; may be null. */
    FSCPlanetBoundCache* BoundCache = nullptr;
    /** Per-call budget of ISCPlanetBounds::Bound questions; when spent, the parent's safe bound is inherited. */
    int32 MaxBoundQuestions = MAX_int32;
};

/** Output of one selection call. */
struct SCBRIDGE_API FSCPlanetSelection
{
    /** Wanted leaves of the quadtree cut, in deterministic key order. Every split parent has all four children, and
     *  edge-sharing neighbours differ by at most one level (single-point neighbours are not balanced, because skirts act along edges). */
    TArray<FSCPlanetNode> Wanted;
    /** Build requests, ordered coarse first, then along the camera's path: every missing wanted leaf, plus every missing
     *  inner node of the wanted tree except those whose whole area is covered by built tiles below them and that have
     *  no built ancestor. Empty at rest once wanted leaves are built and their ancestors retired. */
    TArray<FSCPlanetNode> Requests;
    /** Number of ISCPlanetBounds::Bound queries made during this call. */
    int32 BoundQuestions = 0;
    /** Number of nodes that fell back to their parent's (or body's) bound because the budget was spent or no oracle answered. */
    int32 BudgetFallbacks = 0;
    /** Finest level permitted by the speed rule for this call's speed and plain rate. */
    uint8 FinestAllowedLevel = 0;
};

/** Output of one atomic swap step (WP-W9 §5.4 Swap). Shared by the game's planet host and selection tests. */
struct SCBRIDGE_API FSCPlanetSwapResult
{
    /** Tiles newly added to Drawn during this step (net delta). */
    TArray<FSCPlanetNode> AddedToDrawn;
    /** Tiles removed from Drawn during this step (net delta). */
    TArray<FSCPlanetNode> RemovedFromDrawn;
    /** Tiles dropped from Built because they are neither drawn, nor wanted, nor needed for an active swap. */
    TArray<FSCPlanetNode> DroppedFromBuilt;
    int32 RefineSwaps = 0;
    int32 CoarsenSwaps = 0;
    int32 RefineGuardWaits = 0;
    int32 CoarsenGuardWaits = 0;
};

namespace SCPlanetSelection
{
/** Distance-to-edge split ratio (WP-W9 §5.4, docs/06 §10). */
constexpr double SplitRatioK = 1.5;

/** Relative hysteresis band on already-refined nodes (those with a descendant in Built): a refined node stays split
 *  until its distance exceeds K * (1 + HysteresisFraction) edges, keeping 1 m back-and-forth motion swap-free. */
constexpr double HysteresisFraction = 0.03;

/** Finest tile level permitted by the speed rule e = 4(2K + 1) v / N, rounded up to a tile edge (docs/06 §10). */
SCBRIDGE_API uint8 SpeedRuleFinestLevel(const FSCPlanetBody& Body, double SpeedMps, double RatioK = SplitRatioK);

/** True when any point on the node's top surface (RadiusM + MaxHeightM) rises above the horizon of HorizonFloorRadiusM
 *  seen from CameraPositionM. */
SCBRIDGE_API bool IsNodeAboveHorizon(const FVector& CameraPositionM, double HorizonFloorRadiusM, uint8 Face, double U0, double U1, double V0, double V1,
                                     double MaxHeightM, double RadiusM, double AngularSlackRad = 0.0);

/** Compute the wanted quadtree leaves and ordered build requests for one camera state. */
SCBRIDGE_API FSCPlanetSelection Select(const FSCPlanetSelectionInput& Input);

/** Apply WP-W9 §5.4 Swap rules to InOutDrawn for the current Wanted cut and BuiltNodes set:
 *  - drops drawn tiles whose root went under the horizon and inserts newly visible built roots;
 *  - refines a drawn inner node into its four direct built children only if no drawn edge neighbour is coarser;
 *  - coarsens built wanted leaves over their drawn descendants only when no drawn edge neighbour would then be more
 *    than one level finer (evaluated as a simultaneous wave so adjacent coarsening tiles never deadlock);
 *  - reports BuiltNodes entries to drop (neither drawn, nor wanted, nor needed for an active swap). */
SCBRIDGE_API FSCPlanetSwapResult StepSwap(const FSCPlanetBody& Body, const TArray<FSCPlanetNode>& Wanted,
                                          const TSet<FSCPlanetNode>& BuiltNodes, TSet<FSCPlanetNode>& InOutDrawn);
} // namespace SCPlanetSelection
