// WP-W9 §5.4 (J1): quadtree tile selection on uc-planet's equiangular cube-sphere.
// Design notes:
// - Every split node keeps all four children in the cut ("no node with fewer than four children where it is split"),
//   so the factory's 4-child atomic swap never sees a partial split. Roots at CoarsestLevel wholly under the horizon
//   are dropped; non-root children wholly under the horizon are not split by distance (only if 2:1 balance requires it).
// - Hysteresis is pure: nodes that already have a built descendant (BuiltAncestors) keep their split out to
//   K * (1 + HysteresisFraction) edges, and built roots keep a small horizon slack (1e-4 rad). Cold selection (Built
//   empty) uses the exact K = 1.5 threshold; same inputs always yield the exact same cut.
#include "Planet/SCPlanetSelection.h"
#include <cmath>

namespace
{
constexpr double HorizonHysteresisRad = 1e-4;

struct FWorkNode
{
    FSCPlanetNode Node;
    double U0 = 0.0;
    double U1 = 0.0;
    double V0 = 0.0;
    double V1 = 0.0;
    FSCPlanetHeightBound SafeBound;
    bool bHasBuiltAncestor = false;
    bool bCoveredByBuilt = false;
    int32 Children[4] = {-1, -1, -1, -1};
};

struct FRequestSortItem
{
    uint8 Level = 0;
    double Score = 0.0;
    uint64 Key = 0;
    FSCPlanetNode Node;
};

double MinDistanceToShell(double CamR, double MaxDot, double RLo, double RHi)
{
    const double ROpt = FMath::Clamp(CamR * MaxDot, RLo, RHi);
    const double DistSq = CamR * CamR + ROpt * ROpt - 2.0 * CamR * ROpt * MaxDot;
    return FMath::Sqrt(FMath::Max(0.0, DistSq));
}

double HorizonCosLimit(double CamR, double HorizonFloorRadiusM, double RHi, double AngularSlackRad)
{
    const double C1 = FMath::Clamp(HorizonFloorRadiusM / CamR, 0.0, 1.0);
    const double S1 = FMath::Sqrt(FMath::Max(0.0, 1.0 - C1 * C1));
    double CosLim = C1;
    if (RHi > HorizonFloorRadiusM)
    {
        const double C2 = HorizonFloorRadiusM / RHi;
        const double S2 = FMath::Sqrt(FMath::Max(0.0, 1.0 - C2 * C2));
        CosLim = C1 * C2 - S1 * S2;
    }
    if (AngularSlackRad > 0.0)
    {
        const double Ang = std::acos(FMath::Clamp(CosLim, -1.0, 1.0));
        CosLim = std::cos(FMath::Min(UE_DOUBLE_PI, Ang + AngularSlackRad));
    }
    return CosLim;
}
} // namespace

namespace SCPlanetSelection
{
uint8 SpeedRuleFinestLevel(const FSCPlanetBody& Body, double SpeedMps, double RatioK)
{
    if (Body.CoarsestLevel >= Body.LeafLevel) return Body.CoarsestLevel;
    if (SpeedMps <= 0.0) return Body.LeafLevel;
    if (Body.PlainRateTilesPerSec <= 0.0) return Body.CoarsestLevel;
    const double MinEdgeM = 4.0 * (2.0 * RatioK + 1.0) * SpeedMps / Body.PlainRateTilesPerSec;
    for (int32 Level = int32(Body.LeafLevel); Level >= int32(Body.CoarsestLevel); --Level)
    {
        if (SCPlanetLattice::NominalEdgeM(Body.RadiusM, uint8(Level)) >= MinEdgeM)
        {
            return uint8(Level);
        }
    }
    return Body.CoarsestLevel;
}

bool IsNodeAboveHorizon(const FVector& CameraPositionM, double HorizonFloorRadiusM, uint8 Face, double U0, double U1, double V0, double V1,
                        double MaxHeightM, double RadiusM, double AngularSlackRad)
{
    const double CamR = CameraPositionM.Size();
    if (CamR <= HorizonFloorRadiusM || CamR <= 1e-9) return true;
    const FVector CamDir = CameraPositionM / CamR;
    const double RHi = FMath::Max(0.0, RadiusM + MaxHeightM);
    const double CosLim = HorizonCosLimit(CamR, HorizonFloorRadiusM, RHi, AngularSlackRad);
    return SCPlanetLattice::MaxDotOnNode(CamDir, Face, U0, U1, V0, V1) >= CosLim;
}

FSCPlanetSelection Select(const FSCPlanetSelectionInput& Input)
{
    FSCPlanetSelection Out;
    const FSCPlanetBody& Body = Input.Body;
    if (Body.RadiusM <= 0.0 || Body.CoarsestLevel > Body.LeafLevel || Body.LeafLevel > SCPlanetLattice::MaxLevel)
    {
        return Out;
    }

    const double SpeedMps = Input.CameraVelocityMps.Size();
    Out.FinestAllowedLevel = SpeedRuleFinestLevel(Body, SpeedMps, SplitRatioK);

    const double CamR = Input.CameraPositionM.Size();
    const bool bHasCamDir = CamR > 1e-9;
    const FVector CamDir = bHasCamDir ? (Input.CameraPositionM / CamR) : FVector::XAxisVector;
    const FSCPlanetHeightBound SafeFallback = Body.FallbackBound.Sanitized();
    const int32 MaxQuestions = FMath::Max(0, Input.MaxBoundQuestions);

    // Build sets of strict ancestors and roots of already-built tiles for pure, stateless hysteresis.
    TSet<uint64> BuiltAncestors;
    TSet<uint64> BuiltRoots;
    if (Input.Built && !Input.Built->IsEmpty())
    {
        BuiltAncestors.Reserve(Input.Built->Num());
        BuiltRoots.Reserve(16);
        for (const TPair<FSCPlanetNode, FSCPlanetHeightBound>& Pair : *Input.Built)
        {
            const FSCPlanetNode& N = Pair.Key;
            if (!N.IsValid() || N.Level < Body.CoarsestLevel) continue;
            if (N.Level == Body.CoarsestLevel)
            {
                BuiltRoots.Add(N.Key());
                continue;
            }
            FSCPlanetNode Cur = N;
            while (Cur.Level > Body.CoarsestLevel)
            {
                Cur = Cur.Parent();
                const uint64 K = Cur.Key();
                if (Cur.Level == Body.CoarsestLevel) BuiltRoots.Add(K);
                bool bAlready = false;
                BuiltAncestors.Add(K, &bAlready);
                if (bAlready)
                {
                    // Still make sure the root is recorded even if an intermediate ancestor was already inserted.
                    const uint32 Shift = uint32(Cur.Level - Body.CoarsestLevel);
                    BuiltRoots.Add(FSCPlanetNode{Cur.Face, Body.CoarsestLevel, Cur.I >> Shift, Cur.J >> Shift}.Key());
                    break;
                }
            }
        }
    }

    // Safe height bound from cache / oracle / parent's safe bound. Never replaced by a built tile's 65 x 65 post range.
    auto ResolveSafeBound = [&](const FSCPlanetNode& Node, const FSCPlanetHeightBound& ParentSafeBound) -> FSCPlanetHeightBound {
        if (Input.BoundCache)
        {
            if (const FSCPlanetHeightBound* Cached = Input.BoundCache->Entries.Find(Node))
            {
                return Cached->Sanitized();
            }
        }
        if (Input.Bounds && Out.BoundQuestions < MaxQuestions)
        {
            FSCPlanetHeightBound Queried;
            ++Out.BoundQuestions;
            if (Input.BoundCache) ++Input.BoundCache->TotalQuestions;
            if (Input.Bounds->Bound(Node, Queried))
            {
                const FSCPlanetHeightBound Clean = Queried.Sanitized();
                if (Input.BoundCache) Input.BoundCache->Entries.Add(Node, Clean);
                return Clean;
            }
        }
        ++Out.BudgetFallbacks;
        return ParentSafeBound;
    };

    // Enumerate all roots at CoarsestLevel, nearest to the camera first so tight question budgets resolve the camera's
    // own face before far faces.
    const uint32 RootSide = 1u << Body.CoarsestLevel;
    TArray<FWorkNode> RootCandidates;
    RootCandidates.Reserve(int32(SCPlanetLattice::FaceCount * RootSide * RootSide));
    for (uint8 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
    {
        for (uint32 J = 0; J < RootSide; ++J)
        {
            for (uint32 I = 0; I < RootSide; ++I)
            {
                FWorkNode R;
                R.Node = {Face, Body.CoarsestLevel, I, J};
                SCPlanetLattice::NodeUVBounds(R.Node, R.U0, R.U1, R.V0, R.V1);
                RootCandidates.Add(R);
            }
        }
    }
    if (bHasCamDir && RootCandidates.Num() > 1)
    {
        RootCandidates.Sort([&CamDir](const FWorkNode& A, const FWorkNode& B) {
            const double DA = SCPlanetLattice::MaxDotOnNode(CamDir, A.Node.Face, A.U0, A.U1, A.V0, A.V1);
            const double DB = SCPlanetLattice::MaxDotOnNode(CamDir, B.Node.Face, B.U0, B.U1, B.V0, B.V1);
            if (DA != DB) return DA > DB;
            return A.Node.Key() < B.Node.Key();
        });
    }

    // Resolve root safe bounds and determine the horizon occluding sphere from the lowest ground on the body.
    double HorizonFloorM = SafeFallback.MinM;
    bool bHaveRootMin = false;
    for (FWorkNode& Root : RootCandidates)
    {
        Root.SafeBound = ResolveSafeBound(Root.Node, SafeFallback);
        Root.bHasBuiltAncestor = false;
        HorizonFloorM = bHaveRootMin ? FMath::Min(HorizonFloorM, Root.SafeBound.MinM) : Root.SafeBound.MinM;
        bHaveRootMin = true;
    }
    const double HorizonFloorRadiusM = FMath::Max(0.0, Body.RadiusM + HorizonFloorM);

    // Arena of nodes in the active cut; keep indices (never pointers/references across pushes).
    TArray<FWorkNode> Arena;
    Arena.Reserve(1024);
    int32 FaceRoots[SCPlanetLattice::FaceCount] = {-1, -1, -1, -1, -1, -1};
    TMap<uint64, int32> RootMap;
    if (Body.CoarsestLevel > 0) RootMap.Reserve(RootCandidates.Num());

    TArray<int32> SplitQueue;
    SplitQueue.Reserve(1024);

    for (const FWorkNode& Root : RootCandidates)
    {
        const double Slack = BuiltRoots.Contains(Root.Node.Key()) ? HorizonHysteresisRad : 0.0;
        const bool bVisible = !bHasCamDir || CamR <= HorizonFloorRadiusM ||
            SCPlanetLattice::MaxDotOnNode(CamDir, Root.Node.Face, Root.U0, Root.U1, Root.V0, Root.V1) >=
                HorizonCosLimit(CamR, HorizonFloorRadiusM, FMath::Max(0.0, Body.RadiusM + Root.SafeBound.MaxM), Slack);
        if (!bVisible) continue;
        const int32 Idx = Arena.Add(Root);
        if (Body.CoarsestLevel == 0) FaceRoots[Root.Node.Face] = Idx;
        else RootMap.Add(Root.Node.Key(), Idx);
        SplitQueue.Add(Idx);
    }

    auto SplitWorkNode = [&](int32 ParentIdx) {
        const FSCPlanetNode ParentNode = Arena[ParentIdx].Node;
        const double U0 = Arena[ParentIdx].U0;
        const double U1 = Arena[ParentIdx].U1;
        const double V0 = Arena[ParentIdx].V0;
        const double V1 = Arena[ParentIdx].V1;
        const FSCPlanetHeightBound ParentSafeBound = Arena[ParentIdx].SafeBound;
        const bool bChildHasBuiltAncestor = Arena[ParentIdx].bHasBuiltAncestor || (Input.Built && Input.Built->Contains(ParentNode));
        const int64 N2 = int64(1) << (ParentNode.Level + 1);
        const double UM = SCPlanetLattice::Coord(2 * int64(ParentNode.I) + 1, N2);
        const double VM = SCPlanetLattice::Coord(2 * int64(ParentNode.J) + 1, N2);
        const double Us[3] = {U0, UM, U1};
        const double Vs[3] = {V0, VM, V1};

        int32 ChildIndices[4];
        for (int32 Q = 0; Q < 4; ++Q)
        {
            const int32 Di = Q & 1;
            const int32 Dj = (Q >> 1) & 1;
            FWorkNode Child;
            Child.Node = ParentNode.Child(Q);
            Child.U0 = Us[Di];
            Child.U1 = Us[Di + 1];
            Child.V0 = Vs[Dj];
            Child.V1 = Vs[Dj + 1];
            Child.SafeBound = ResolveSafeBound(Child.Node, ParentSafeBound);
            Child.bHasBuiltAncestor = bChildHasBuiltAncestor;
            ChildIndices[Q] = Arena.Add(Child);
        }
        for (int32 Q = 0; Q < 4; ++Q) Arena[ParentIdx].Children[Q] = ChildIndices[Q];
    };

    // Breadth-first (coarse-first) split pass so a limited bound budget resolves coarser levels before finer ones.
    for (int32 Head = 0; Head < SplitQueue.Num(); ++Head)
    {
        const int32 Idx = SplitQueue[Head];
        const FSCPlanetNode Node = Arena[Idx].Node;
        if (Node.Level >= Out.FinestAllowedLevel) continue;

        const double U0 = Arena[Idx].U0, U1 = Arena[Idx].U1, V0 = Arena[Idx].V0, V1 = Arena[Idx].V1;
        const FSCPlanetHeightBound SafeBound = Arena[Idx].SafeBound;
        const double SafeRHi = FMath::Max(0.0, Body.RadiusM + SafeBound.MaxM);
        const bool bRefined = BuiltAncestors.Contains(Node.Key());

        const double MaxDot = bHasCamDir ? SCPlanetLattice::MaxDotOnNode(CamDir, Node.Face, U0, U1, V0, V1) : 1.0;
        if (bHasCamDir && CamR > HorizonFloorRadiusM)
        {
            const double Slack = bRefined ? HorizonHysteresisRad : 0.0;
            if (MaxDot < HorizonCosLimit(CamR, HorizonFloorRadiusM, SafeRHi, Slack))
            {
                // Keep under-horizon children as unsplit leaves so their split parent retains all four children.
                continue;
            }
        }

        // A built tile's own height range may tighten split distance only; never horizon or descendant bounds.
        FSCPlanetHeightBound DistBound = SafeBound;
        if (Input.Built)
        {
            if (const FSCPlanetHeightBound* BuiltRange = Input.Built->Find(Node))
            {
                DistBound = BuiltRange->Sanitized();
            }
        }
        const double RLo = FMath::Max(0.0, Body.RadiusM + DistBound.MinM);
        const double RHi = FMath::Max(RLo, Body.RadiusM + DistBound.MaxM);
        const double DistM = bHasCamDir ? MinDistanceToShell(CamR, MaxDot, RLo, RHi) : RLo;
        const double EdgeM = SCPlanetLattice::NodeMeanEdgeM(Node.Face, U0, U1, V0, V1, Body.RadiusM);
        const double KEff = bRefined ? SplitRatioK * (1.0 + HysteresisFraction) : SplitRatioK;
        if (DistM < KEff * EdgeM)
        {
            SplitWorkNode(Idx);
            for (int32 Q = 0; Q < 4; ++Q) SplitQueue.Add(Arena[Idx].Children[Q]);
        }
    }

    // 2:1 edge-neighbour balance across all six faces and twelve edges (single-pass queue); tiles that touch only at a
    // single point are not balanced, because skirts act along edges.
    auto FindRootIndex = [&](const FSCPlanetNode& Target) -> int32 {
        if (Body.CoarsestLevel == 0) return FaceRoots[Target.Face];
        const uint32 Shift = uint32(Target.Level - Body.CoarsestLevel);
        const uint64 Key = FSCPlanetNode{Target.Face, Body.CoarsestLevel, Target.I >> Shift, Target.J >> Shift}.Key();
        const int32* Found = RootMap.Find(Key);
        return Found ? *Found : -1;
    };

    auto DescendToLeaf = [&](int32 StartIdx, const FSCPlanetNode& Target) -> int32 {
        int32 Cur = StartIdx;
        while (Arena[Cur].Children[0] >= 0 && Arena[Cur].Node.Level < Target.Level)
        {
            const uint32 Bit = uint32(Target.Level - 1 - Arena[Cur].Node.Level);
            const int32 Q = int32(((Target.I >> Bit) & 1u) | (((Target.J >> Bit) & 1u) << 1));
            Cur = Arena[Cur].Children[Q];
        }
        return Cur;
    };

    TArray<int32> BalanceQueue;
    BalanceQueue.Reserve(Arena.Num());
    for (int32 Idx = 0; Idx < Arena.Num(); ++Idx)
    {
        if (Arena[Idx].Children[0] < 0 && Arena[Idx].Node.Level >= Body.CoarsestLevel + 2)
        {
            BalanceQueue.Add(Idx);
        }
    }

    constexpr int32 Cardinal[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (int32 Head = 0; Head < BalanceQueue.Num(); ++Head)
    {
        const int32 Idx = BalanceQueue[Head];
        if (Arena[Idx].Children[0] >= 0) continue; // already split by an earlier neighbour
        const FSCPlanetNode N = Arena[Idx].Node;
        for (const auto& D : Cardinal)
        {
            const FSCPlanetNode Neighbor = SCPlanetLattice::StepNode(N, D[0], D[1]);
            const int32 RootIdx = FindRootIndex(Neighbor);
            if (RootIdx < 0) continue; // neighbour root was dropped under the horizon
            int32 LeafIdx = DescendToLeaf(RootIdx, Neighbor);
            while (Arena[LeafIdx].Node.Level + 1 < N.Level)
            {
                SplitWorkNode(LeafIdx);
                for (int32 Q = 0; Q < 4; ++Q)
                {
                    const int32 ChildIdx = Arena[LeafIdx].Children[Q];
                    if (Arena[ChildIdx].Node.Level >= Body.CoarsestLevel + 2)
                    {
                        BalanceQueue.Add(ChildIdx);
                    }
                }
                LeafIdx = DescendToLeaf(LeafIdx, Neighbor);
            }
        }
    }

    // Bottom-up coverage: a node is covered iff it is built or all four of its children are covered.
    // Below an unbuilt wanted leaf, descend into Built only where BuiltAncestors says built descendants exist.
    if (Input.Built && !Input.Built->IsEmpty())
    {
        auto IsCoveredBelow = [&](auto&& Self, const FSCPlanetNode& Node) -> bool {
            if (Input.Built->Contains(Node)) return true;
            if (!BuiltAncestors.Contains(Node.Key())) return false;
            for (int32 Q = 0; Q < 4; ++Q)
            {
                if (!Self(Self, Node.Child(Q))) return false;
            }
            return true;
        };

        for (int32 Idx = Arena.Num() - 1; Idx >= 0; --Idx)
        {
            FWorkNode& W = Arena[Idx];
            if (Input.Built->Contains(W.Node))
            {
                W.bCoveredByBuilt = true;
            }
            else if (W.Children[0] >= 0)
            {
                W.bCoveredByBuilt = Arena[W.Children[0]].bCoveredByBuilt && Arena[W.Children[1]].bCoveredByBuilt &&
                                    Arena[W.Children[2]].bCoveredByBuilt && Arena[W.Children[3]].bCoveredByBuilt;
            }
            else if (BuiltAncestors.Contains(W.Node.Key()))
            {
                W.bCoveredByBuilt = IsCoveredBelow(IsCoveredBelow, W.Node);
            }
        }
    }

    // Collect wanted leaves and build requests (missing leaves + missing inner nodes needed for swaps; coarse first,
    // then along the camera's path).
    const double ForwardBias = SpeedMps > 1e-3 ? 0.5 * FMath::Min(1.0, SpeedMps) : 0.0;
    const FVector VelHat = SpeedMps > 1e-3 ? (Input.CameraVelocityMps / SpeedMps) : FVector::ZeroVector;

    Out.Wanted.Reserve(Arena.Num());
    TArray<FRequestSortItem> Pending;
    Pending.Reserve(Arena.Num());

    for (const FWorkNode& W : Arena)
    {
        const bool bIsLeaf = W.Children[0] < 0;
        if (bIsLeaf) Out.Wanted.Add(W.Node);
        if (Input.Built && Input.Built->Contains(W.Node)) continue;
        if (!bIsLeaf)
        {
            // Skip unbuilt inner nodes whose whole area is covered by built tiles below with no built ancestor.
            if (W.bCoveredByBuilt && !W.bHasBuiltAncestor) continue;
        }
        const double RMid = FMath::Max(0.0, Body.RadiusM + 0.5 * (W.SafeBound.MinM + W.SafeBound.MaxM));
        const FVector CenterM = SCPlanetLattice::NodeCenterDirection(W.Node) * RMid;
        const FVector Offset = CenterM - Input.CameraPositionM;
        const double Dist = Offset.Size();
        const double Score = Dist - ForwardBias * (Offset | VelHat);
        Pending.Add({W.Node.Level, Score, W.Node.Key(), W.Node});
    }

    Out.Wanted.Sort([](const FSCPlanetNode& A, const FSCPlanetNode& B) { return A.Key() < B.Key(); });
    Pending.Sort([](const FRequestSortItem& A, const FRequestSortItem& B) {
        if (A.Level != B.Level) return A.Level < B.Level;
        if (A.Score != B.Score) return A.Score < B.Score;
        return A.Key < B.Key;
    });
    Out.Requests.Reserve(Pending.Num());
    for (const FRequestSortItem& Item : Pending) Out.Requests.Add(Item.Node);

    return Out;
}

FSCPlanetSwapResult StepSwap(const FSCPlanetBody& Body, const TArray<FSCPlanetNode>& Wanted,
                             const TSet<FSCPlanetNode>& BuiltNodes, TSet<FSCPlanetNode>& InOutDrawn)
{
    FSCPlanetSwapResult Result;
    if (Body.CoarsestLevel > Body.LeafLevel || Body.LeafLevel > SCPlanetLattice::MaxLevel)
    {
        return Result;
    }

    const TSet<FSCPlanetNode> PrevDrawn = InOutDrawn;

    auto RootOf = [&Body](const FSCPlanetNode& N) -> FSCPlanetNode {
        const uint32 Shift = uint32(N.Level - Body.CoarsestLevel);
        return {N.Face, Body.CoarsestLevel, N.I >> Shift, N.J >> Shift};
    };

    TSet<uint64> WantedSet;
    WantedSet.Reserve(Wanted.Num());
    TSet<uint64> WantedInnerSet;
    WantedInnerSet.Reserve(Wanted.Num());
    TSet<uint64> VisibleRoots;
    for (const FSCPlanetNode& W : Wanted)
    {
        if (!W.IsValid() || W.Level < Body.CoarsestLevel) continue;
        WantedSet.Add(W.Key());
        FSCPlanetNode Cur = W;
        while (Cur.Level > Body.CoarsestLevel)
        {
            Cur = Cur.Parent();
            WantedInnerSet.Add(Cur.Key());
        }
        VisibleRoots.Add(Cur.Key());
    }

    // 1. Drop drawn tiles whose root went under the horizon.
    for (auto It = InOutDrawn.CreateIterator(); It; ++It)
    {
        if (It->Level < Body.CoarsestLevel || !VisibleRoots.Contains(RootOf(*It).Key()))
        {
            It.RemoveCurrent();
        }
    }

    // 2. Enter any newly visible built root into Drawn if that root is not yet covered.
    TSet<uint64> CoveredRoots;
    for (const FSCPlanetNode& D : InOutDrawn) CoveredRoots.Add(RootOf(D).Key());
    for (const uint64 RK : VisibleRoots)
    {
        if (CoveredRoots.Contains(RK)) continue;
        const FSCPlanetNode Root{uint8((RK >> 53) & 7u), uint8((RK >> 48) & 31u), uint32((RK >> 24) & 0xFFFFFFu), uint32(RK & 0xFFFFFFu)};
        if (BuiltNodes.Contains(Root))
        {
            InOutDrawn.Add(Root);
            CoveredRoots.Add(RK);
        }
    }

    TSet<uint64> DrawnKeys;
    DrawnKeys.Reserve(InOutDrawn.Num() * 2 + 16);
    for (const FSCPlanetNode& D : InOutDrawn) DrawnKeys.Add(D.Key());

    // 3. Refine swaps: a drawn inner node of the wanted tree goes when all four direct children are built and no
    //    drawn cardinal edge neighbour is strictly coarser than the parent.
    constexpr int32 Cardinal[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    bool bRefined = true;
    while (bRefined)
    {
        bRefined = false;
        TArray<FSCPlanetNode> Candidates;
        for (const FSCPlanetNode& P : InOutDrawn)
        {
            if (!WantedInnerSet.Contains(P.Key())) continue;
            bool bAllBuilt = true;
            for (int32 Q = 0; Q < 4; ++Q) bAllBuilt &= BuiltNodes.Contains(P.Child(Q));
            if (bAllBuilt) Candidates.Add(P);
        }
        Candidates.Sort([](const FSCPlanetNode& A, const FSCPlanetNode& B) {
            return A.Level != B.Level ? A.Level < B.Level : A.Key() < B.Key();
        });
        for (const FSCPlanetNode& P : Candidates)
        {
            if (!DrawnKeys.Contains(P.Key())) continue;
            bool bBlocked = false;
            for (const auto& D : Cardinal)
            {
                FSCPlanetNode Cur = SCPlanetLattice::StepNode(P, D[0], D[1]);
                while (Cur.Level > Body.CoarsestLevel)
                {
                    Cur = Cur.Parent();
                    if (DrawnKeys.Contains(Cur.Key()))
                    {
                        bBlocked = true;
                        break;
                    }
                }
                if (bBlocked) break;
            }
            if (bBlocked)
            {
                ++Result.RefineGuardWaits;
                continue;
            }
            InOutDrawn.Remove(P);
            DrawnKeys.Remove(P.Key());
            for (int32 Q = 0; Q < 4; ++Q)
            {
                const FSCPlanetNode C = P.Child(Q);
                InOutDrawn.Add(C);
                DrawnKeys.Add(C.Key());
            }
            ++Result.RefineSwaps;
            bRefined = true;
        }
    }

    // 4. Coarsen swaps: built wanted leaves replace their drawn descendants only when no drawn cardinal edge neighbour
    //    would then be more than one level finer. Evaluated as a simultaneous wave (greatest valid subset) so adjacent
    //    coarsening tiles never deadlock when jumping multiple levels.
    TMap<uint64, TArray<FSCPlanetNode>> ReadyDescendants;
    TArray<FSCPlanetNode> ReadyList;
    for (const FSCPlanetNode& W : Wanted)
    {
        if (!BuiltNodes.Contains(W) || DrawnKeys.Contains(W.Key())) continue;
        TArray<FSCPlanetNode> Descendants;
        for (const FSCPlanetNode& D : InOutDrawn)
        {
            if (D.Face == W.Face && D.Level > W.Level)
            {
                const uint32 Shift = uint32(D.Level - W.Level);
                if ((D.I >> Shift) == W.I && (D.J >> Shift) == W.J) Descendants.Add(D);
            }
        }
        if (!Descendants.IsEmpty())
        {
            ReadyDescendants.Add(W.Key(), MoveTemp(Descendants));
            ReadyList.Add(W);
        }
    }

    if (!ReadyList.IsEmpty())
    {
        // True when TrialKeys has a drawn tile touching W along a cardinal edge at level >= W.Level + 2.
        auto HasFinerThanPlusOneNeighbor = [&](const FSCPlanetNode& W, const TSet<uint64>& TrialKeys) -> bool {
            if (W.Level >= SCPlanetLattice::MaxLevel) return false;
            for (const auto& D : Cardinal)
            {
                const FSCPlanetNode Nbr = SCPlanetLattice::StepNode(W, D[0], D[1]);
                if (!CoveredRoots.Contains(RootOf(Nbr).Key())) continue;
                bool bCoveredAtOrAbove = false;
                FSCPlanetNode Cur = Nbr;
                while (true)
                {
                    if (TrialKeys.Contains(Cur.Key()))
                    {
                        bCoveredAtOrAbove = true;
                        break;
                    }
                    if (Cur.Level <= Body.CoarsestLevel) break;
                    Cur = Cur.Parent();
                }
                if (bCoveredAtOrAbove) continue;
                // Nbr is partitioned by strict descendants in TrialKeys: check its two level-(L+1) children that touch W.
                for (int32 Q = 0; Q < 4; ++Q)
                {
                    const FSCPlanetNode C = Nbr.Child(Q);
                    bool bTouchesW = false;
                    for (const auto& CD : Cardinal)
                    {
                        if (SCPlanetLattice::StepNode(C, CD[0], CD[1]).Parent() == W)
                        {
                            bTouchesW = true;
                            break;
                        }
                    }
                    if (bTouchesW && !TrialKeys.Contains(C.Key()))
                    {
                        // C itself is further split in TrialKeys -> drawn neighbour along this edge has level >= L + 2.
                        return true;
                    }
                }
            }
            return false;
        };

        TSet<uint64> Accepted;
        Accepted.Reserve(ReadyList.Num());
        TSet<uint64> TrialKeys = DrawnKeys;
        for (const FSCPlanetNode& W : ReadyList)
        {
            const uint64 WK = W.Key();
            Accepted.Add(WK);
            for (const FSCPlanetNode& D : ReadyDescendants[WK]) TrialKeys.Remove(D.Key());
            TrialKeys.Add(WK);
        }

        bool bPruned = true;
        while (bPruned && !Accepted.IsEmpty())
        {
            bPruned = false;
            for (const FSCPlanetNode& W : ReadyList)
            {
                const uint64 WK = W.Key();
                if (!Accepted.Contains(WK)) continue;
                if (HasFinerThanPlusOneNeighbor(W, TrialKeys))
                {
                    Accepted.Remove(WK);
                    TrialKeys.Remove(WK);
                    for (const FSCPlanetNode& D : ReadyDescendants[WK]) TrialKeys.Add(D.Key());
                    ++Result.CoarsenGuardWaits;
                    bPruned = true;
                }
            }
        }

        for (const FSCPlanetNode& W : ReadyList)
        {
            const uint64 WK = W.Key();
            if (!Accepted.Contains(WK)) continue;
            for (const FSCPlanetNode& D : ReadyDescendants[WK])
            {
                InOutDrawn.Remove(D);
                DrawnKeys.Remove(D.Key());
            }
            InOutDrawn.Add(W);
            DrawnKeys.Add(WK);
            ++Result.CoarsenSwaps;
        }
    }

    // 5. Net Drawn deltas.
    for (const FSCPlanetNode& D : InOutDrawn)
    {
        if (!PrevDrawn.Contains(D)) Result.AddedToDrawn.Add(D);
    }
    for (const FSCPlanetNode& D : PrevDrawn)
    {
        if (!InOutDrawn.Contains(D)) Result.RemovedFromDrawn.Add(D);
    }
    Result.AddedToDrawn.Sort([](const FSCPlanetNode& A, const FSCPlanetNode& B) { return A.Key() < B.Key(); });
    Result.RemovedFromDrawn.Sort([](const FSCPlanetNode& A, const FSCPlanetNode& B) { return A.Key() < B.Key(); });

    // 6. Drop from Built anything neither drawn, nor wanted, nor an inner node needed for an active swap.
    TSet<uint64> DrawnAncestors;
    DrawnAncestors.Reserve(InOutDrawn.Num());
    for (const FSCPlanetNode& D : InOutDrawn)
    {
        FSCPlanetNode Cur = D;
        while (Cur.Level > Body.CoarsestLevel)
        {
            Cur = Cur.Parent();
            bool bSeen = false;
            DrawnAncestors.Add(Cur.Key(), &bSeen);
            if (bSeen) break;
        }
    }
    auto HasDrawnAncestor = [&](const FSCPlanetNode& N) -> bool {
        FSCPlanetNode Cur = N;
        while (Cur.Level > Body.CoarsestLevel)
        {
            Cur = Cur.Parent();
            if (DrawnKeys.Contains(Cur.Key())) return true;
        }
        return false;
    };
    for (const FSCPlanetNode& N : BuiltNodes)
    {
        const uint64 NK = N.Key();
        const bool bKeep = DrawnKeys.Contains(NK) || WantedSet.Contains(NK) ||
                           (WantedInnerSet.Contains(NK) && (HasDrawnAncestor(N) || !DrawnAncestors.Contains(NK)));
        if (!bKeep) Result.DroppedFromBuilt.Add(N);
    }
    Result.DroppedFromBuilt.Sort([](const FSCPlanetNode& A, const FSCPlanetNode& B) { return A.Key() < B.Key(); });

    return Result;
}
} // namespace SCPlanetSelection
