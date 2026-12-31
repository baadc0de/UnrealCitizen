// WP-W9 §5.4 (J1): unit tests for the cube-sphere lattice and pure quadtree tile selection.
//   SCBridge.Planet.Selection.Counts                 1,000 km body across 5 altitudes x 5 places, smooth and with relief
//   SCBridge.Planet.Selection.CutInvariants          no hole, no overlap, 4 children per split, 2:1 edge balance across all six faces and twelve edges
//   SCBridge.Planet.Selection.SpeedRule              speed rule edge at 0, 80, 300 and 1,200 m/s (N = 30 and N = 10)
//   SCBridge.Planet.Selection.RequestsAndHorizon     coarse before fine, along camera path, peak behind horizon stays
//   SCBridge.Planet.Selection.BoundsAndBudget        asked once, safe parent fallback on budget, built range tightens split distance only
//   SCBridge.Planet.Selection.DeterminismAndHysteresis identical inputs -> identical cut; 1 m wobble swaps zero tiles
//   SCBridge.Planet.Selection.Flight1000             1,000-step flight: median/worst selection ms and tile churn
//   SCBridge.Planet.Selection.BuiltRangeNotBound     peak between root posts keeps root wanted before/after built; children inherit safe bound
//   SCBridge.Planet.Selection.FactorySwaps           stand-in factory orbit->2m->sideways->orbit: no hole/overlap, converges, 0 requests at rest
//   SCBridge.Planet.Selection.PartialCoverRequestsRoot root returning from under horizon with partial built tiles is requested, drawn and converges
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/SCPlanetSelection.h"
#include <cmath>

DEFINE_LOG_CATEGORY_STATIC(LogSCPlanetSelectionTest, Log, All);

namespace
{
constexpr EAutomationTestFlags SelectionTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
constexpr double BigRadiusM = 1000000.0;

FSCPlanetBody BigBody()
{
    FSCPlanetBody B;
    B.RadiusM = BigRadiusM;
    B.LeafLevel = 15;
    B.CoarsestLevel = 0;
    B.PlainRateTilesPerSec = 30.0;
    B.FallbackBound = {-10000.0, 10000.0};
    return B;
}

class FSmoothBounds final : public ISCPlanetBounds
{
public:
    bool Bound(const FSCPlanetNode&, FSCPlanetHeightBound& Out) const override
    {
        Out = {0.0, 0.0};
        return true;
    }
};

/** Stand-in relief of the brief's size (+-4 km hills; unbuilt bound width ~1-1.5 km matching docs/06 §13 row 3). */
class FReliefBounds final : public ISCPlanetBounds
{
public:
    bool bTight = false;

    static double HeightAt(const FVector& Dir)
    {
        return 2500.0 * std::sin(8.0 * Dir.X) * std::cos(8.0 * Dir.Y) + 1500.0 * std::sin(25.0 * Dir.Z + 1.0);
    }

    bool Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const override
    {
        FVector Corners[4];
        SCPlanetLattice::NodeCornerDirections(Node, Corners);
        const FVector Mid = SCPlanetLattice::NodeCenterDirection(Node);
        double Lo = HeightAt(Mid), Hi = Lo;
        for (const FVector& C : Corners)
        {
            const double H = HeightAt(C);
            Lo = FMath::Min(Lo, H);
            Hi = FMath::Max(Hi, H);
        }
        const double Pad = bTight
            ? (4000.0 / double(1u << FMath::Min<uint8>(Node.Level, 15)))
            : (Node.Level >= 12 ? 500.0 : (Node.Level >= 8 ? 730.0 : FMath::Min(4000.0, 730.0 + 3500.0 / double(1u << Node.Level))));
        Out.MinM = FMath::Max(-4000.0, Lo - Pad);
        Out.MaxM = FMath::Min(4000.0, Hi + Pad);
        return true;
    }
};

/** Verify structural invariants on Wanted: no overlap, no partial split (<4 children), 2:1 edge balance everywhere,
 *  and (when bCheckCoverage) every sampled direction above the horizon lies in exactly one wanted leaf. */
bool CheckCutInvariants(FAutomationTestBase& Test, const FString& Label, const FSCPlanetBody& Body, const FVector& CameraPositionM,
                        double HorizonFloorRadiusM, const TArray<FSCPlanetNode>& Wanted, bool bCheckCoverage)
{
    if (!Test.TestTrue(Label + TEXT(": non-empty cut"), !Wanted.IsEmpty())) return false;

    TSet<uint64> LeafKeys;
    LeafKeys.Reserve(Wanted.Num());
    for (const FSCPlanetNode& N : Wanted)
    {
        if (!Test.TestTrue(Label + TEXT(": valid leaf"), N.IsValid() && N.Level >= Body.CoarsestLevel && N.Level <= Body.LeafLevel)) return false;
        bool bDup = false;
        LeafKeys.Add(N.Key(), &bDup);
        if (!Test.TestFalse(Label + TEXT(": duplicate leaf"), bDup)) return false;
    }

    // Collect every strict ancestor (down to CoarsestLevel); verify no leaf is an ancestor of another leaf (no overlap)
    // and every split ancestor has all four children present (either as a leaf or as another split ancestor).
    TSet<uint64> SplitKeys;
    SplitKeys.Reserve(Wanted.Num());
    for (const FSCPlanetNode& N : Wanted)
    {
        FSCPlanetNode Cur = N;
        while (Cur.Level > Body.CoarsestLevel)
        {
            Cur = Cur.Parent();
            if (LeafKeys.Contains(Cur.Key()))
            {
                Test.AddError(FString::Printf(TEXT("%s: overlap between leaf and ancestor"), *Label));
                return false;
            }
            bool bSeen = false;
            SplitKeys.Add(Cur.Key(), &bSeen);
            if (bSeen) break;
        }
    }

    for (const uint64 SplitKey : SplitKeys)
    {
        const FSCPlanetNode P{uint8((SplitKey >> 53) & 7u), uint8((SplitKey >> 48) & 31u), uint32((SplitKey >> 24) & 0xFFFFFFu), uint32(SplitKey & 0xFFFFFFu)};
        int32 PresentChildren = 0;
        for (int32 Q = 0; Q < 4; ++Q)
        {
            const uint64 CK = P.Child(Q).Key();
            if (LeafKeys.Contains(CK) || SplitKeys.Contains(CK)) ++PresentChildren;
        }
        if (PresentChildren != 4)
        {
            Test.AddError(FString::Printf(TEXT("%s: split node (%u,%u,%u,%u) has %d children, not 4"), *Label, P.Face, P.Level, P.I, P.J, PresentChildren));
            return false;
        }
    }

    // 2:1 balance across every shared edge (interior and all twelve face edges); single-point neighbours are not
    // balanced because skirts act along edges.
    auto CoveringLeafLevel = [&](const FSCPlanetNode& Target) -> int32 {
        FSCPlanetNode Cur = Target;
        while (true)
        {
            if (LeafKeys.Contains(Cur.Key())) return int32(Cur.Level);
            if (Cur.Level <= Body.CoarsestLevel) return -1;
            Cur = Cur.Parent();
        }
    };

    constexpr int32 Cardinal[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (const FSCPlanetNode& N : Wanted)
    {
        for (const auto& D : Cardinal)
        {
            const FSCPlanetNode Neighbor = SCPlanetLattice::StepNode(N, D[0], D[1]);
            const int32 NbrLv = CoveringLeafLevel(Neighbor);
            if (NbrLv < 0) continue; // neighbour is either finer (checked from its own side) or its root was dropped
            if (int32(N.Level) - NbrLv > 1)
            {
                Test.AddError(FString::Printf(TEXT("%s: neighbour jump %u -> %d across (%d,%d) from (%u,%u,%u,%u)"),
                                              *Label, N.Level, NbrLv, D[0], D[1], N.Face, N.Level, N.I, N.J));
                return false;
            }
        }
    }

    if (bCheckCoverage)
    {
        const double CamR = CameraPositionM.Size();
        const FVector CamDir = CamR > 1e-9 ? (CameraPositionM / CamR) : FVector::XAxisVector;
        // Sample directions on the sphere: face centres, 12 edge midpoints, 8 cube corners, plus Fibonacci grid.
        TArray<FVector> Samples;
        Samples.Reserve(1600);
        for (uint8 F = 0; F < 6; ++F) Samples.Add(SCPlanetLattice::DirectionUV(F, 0.0, 0.0));
        for (int32 Sx : {-1, 1})
            for (int32 Sy : {-1, 1})
                for (int32 Sz : {-1, 1}) Samples.Add(FVector(Sx, Sy, Sz).GetSafeNormal());
        for (int32 S1 : {-1, 1})
            for (int32 S2 : {-1, 1})
            {
                Samples.Add(FVector(S1, S2, 0).GetSafeNormal());
                Samples.Add(FVector(S1, 0, S2).GetSafeNormal());
                Samples.Add(FVector(0, S1, S2).GetSafeNormal());
            }
        constexpr int32 FibN = 1500;
        const double Golden = UE_DOUBLE_PI * (3.0 - FMath::Sqrt(5.0));
        for (int32 K = 0; K < FibN; ++K)
        {
            const double Y = 1.0 - (2.0 * (double(K) + 0.5)) / double(FibN);
            const double Rad = FMath::Sqrt(FMath::Max(0.0, 1.0 - Y * Y));
            const double Theta = Golden * double(K);
            Samples.Add(FVector(std::cos(Theta) * Rad, std::sin(Theta) * Rad, Y));
        }

        const double CosHorizon = (CamR > HorizonFloorRadiusM && HorizonFloorRadiusM > 0.0) ? (HorizonFloorRadiusM / CamR) : -2.0;
        int32 Holes = 0, Overlaps = 0;
        for (const FVector& Dir : Samples)
        {
            if ((Dir | CamDir) < CosHorizon + 1e-6) continue;
            // Walk from LeafLevel up to CoarsestLevel along the unique owning address of Dir.
            const FSCPlanetNode Deep = SCPlanetLattice::DirectionToNode(Dir, Body.LeafLevel);
            int32 Matches = 0;
            FSCPlanetNode Cur = Deep;
            while (true)
            {
                if (LeafKeys.Contains(Cur.Key())) ++Matches;
                if (Cur.Level <= Body.CoarsestLevel) break;
                Cur = Cur.Parent();
            }
            if (Matches == 0) ++Holes;
            if (Matches > 1) ++Overlaps;
        }
        Test.TestEqual(Label + TEXT(": holes above horizon"), Holes, 0);
        Test.TestEqual(Label + TEXT(": overlaps above horizon"), Overlaps, 0);
    }
    return true;
}

/** Stand-in factory implementing WP-W9 §5.4 Swap for selection tests. */
struct FStandInPlanetFactory
{
    FSCPlanetBody Body;
    const ISCPlanetBounds* Oracle = nullptr;
    bool bUseReliefHeights = false;
    int32 BuildsPerCall = 8;
    FSCPlanetBoundCache Cache;
    TMap<FSCPlanetNode, FSCPlanetHeightBound> Built;
    TSet<FSCPlanetNode> Drawn;
    bool bCoveredOnce = false;
    int64 TotalBuiltLeaves = 0;
    int64 TotalBuiltInner = 0;
    int64 RefineSwaps = 0;
    int64 CoarsenSwaps = 0;
    int64 GuardWaits = 0;

    FSCPlanetHeightBound SimulatedBuiltRange(const FSCPlanetNode& Node) const
    {
        if (!bUseReliefHeights) return {0.0, 0.0};
        FVector Corners[4];
        SCPlanetLattice::NodeCornerDirections(Node, Corners);
        double Lo = FReliefBounds::HeightAt(SCPlanetLattice::NodeCenterDirection(Node));
        double Hi = Lo;
        for (const FVector& C : Corners)
        {
            const double H = FReliefBounds::HeightAt(C);
            Lo = FMath::Min(Lo, H);
            Hi = FMath::Max(Hi, H);
        }
        return {Lo, Hi};
    }

    bool CheckDrawnPartition(FAutomationTestBase& Test, const FString& Label, const TSet<uint64>& VisibleRoots) const
    {
        TSet<uint64> DrawnKeys;
        DrawnKeys.Reserve(Drawn.Num());
        for (const FSCPlanetNode& N : Drawn) DrawnKeys.Add(N.Key());

        TMap<uint64, uint64> RootAreas;
        for (const uint64 RK : VisibleRoots) RootAreas.Add(RK, 0ULL);
        const uint64 FullRootArea = 1ULL << (2u * uint32(Body.LeafLevel - Body.CoarsestLevel));

        for (const FSCPlanetNode& N : Drawn)
        {
            FSCPlanetNode Cur = N;
            while (Cur.Level > Body.CoarsestLevel)
            {
                Cur = Cur.Parent();
                if (DrawnKeys.Contains(Cur.Key()))
                {
                    Test.AddError(FString::Printf(TEXT("%s: drawn overlap between (%u,%u,%u,%u) and ancestor (%u,%u,%u,%u)"),
                                                  *Label, N.Face, N.Level, N.I, N.J, Cur.Face, Cur.Level, Cur.I, Cur.J));
                    return false;
                }
            }
            uint64* Area = RootAreas.Find(Cur.Key());
            if (!Area)
            {
                Test.AddError(FString::Printf(TEXT("%s: drawn tile on invisible root face %u"), *Label, Cur.Face));
                return false;
            }
            *Area += 1ULL << (2u * uint32(Body.LeafLevel - N.Level));
        }

        for (const TPair<uint64, uint64>& Pair : RootAreas)
        {
            if (Pair.Value != FullRootArea)
            {
                Test.AddError(FString::Printf(TEXT("%s: hole in drawn set on visible root (area %llu != %llu)"),
                                              *Label, Pair.Value, FullRootArea));
                return false;
            }
        }
        return true;
    }

    bool DrawnEqualsWanted(const TArray<FSCPlanetNode>& Wanted) const
    {
        if (Drawn.Num() != Wanted.Num()) return false;
        for (const FSCPlanetNode& W : Wanted)
        {
            if (!Drawn.Contains(W)) return false;
        }
        return true;
    }

    bool Step(FAutomationTestBase& Test, const FString& Label, const FVector& CamPos, const FVector& CamVel, FSCPlanetSelection& OutSel)
    {
        FSCPlanetSelectionInput In;
        In.Body = Body;
        In.CameraPositionM = CamPos;
        In.CameraVelocityMps = CamVel;
        In.Built = &Built;
        In.Bounds = Oracle;
        In.BoundCache = &Cache;
        OutSel = SCPlanetSelection::Select(In);

        TSet<uint64> WantedSet;
        WantedSet.Reserve(OutSel.Wanted.Num());
        TSet<uint64> WantedInnerSet;
        WantedInnerSet.Reserve(OutSel.Wanted.Num());
        TSet<uint64> VisibleRoots;
        for (const FSCPlanetNode& W : OutSel.Wanted)
        {
            WantedSet.Add(W.Key());
            FSCPlanetNode Cur = W;
            while (Cur.Level > Body.CoarsestLevel)
            {
                Cur = Cur.Parent();
                WantedInnerSet.Add(Cur.Key());
            }
            VisibleRoots.Add(Cur.Key());
        }

        // Build the first K requests of this call.
        const int32 ToBuild = FMath::Min(BuildsPerCall, OutSel.Requests.Num());
        for (int32 K = 0; K < ToBuild; ++K)
        {
            const FSCPlanetNode& Req = OutSel.Requests[K];
            if (!Built.Contains(Req))
            {
                Built.Add(Req, SimulatedBuiltRange(Req));
                if (WantedSet.Contains(Req.Key())) ++TotalBuiltLeaves;
                else ++TotalBuiltInner;
            }
        }

        // Drop drawn tiles whose root went under the horizon.
        for (auto It = Drawn.CreateIterator(); It; ++It)
        {
            const uint32 Shift = uint32(It->Level - Body.CoarsestLevel);
            const FSCPlanetNode Root{It->Face, Body.CoarsestLevel, It->I >> Shift, It->J >> Shift};
            if (!VisibleRoots.Contains(Root.Key())) It.RemoveCurrent();
        }

        // Enter any newly visible root once built, if not yet covered in Drawn.
        TSet<uint64> CoveredRoots;
        for (const FSCPlanetNode& D : Drawn)
        {
            const uint32 Shift = uint32(D.Level - Body.CoarsestLevel);
            CoveredRoots.Add(FSCPlanetNode{D.Face, Body.CoarsestLevel, D.I >> Shift, D.J >> Shift}.Key());
        }
        for (const uint64 RK : VisibleRoots)
        {
            if (CoveredRoots.Contains(RK)) continue;
            const FSCPlanetNode Root{uint8((RK >> 53) & 7u), uint8((RK >> 48) & 31u), uint32((RK >> 24) & 0xFFFFFFu), uint32(RK & 0xFFFFFFu)};
            if (Built.Contains(Root))
            {
                Drawn.Add(Root);
                CoveredRoots.Add(RK);
            }
        }

        TSet<uint64> DrawnKeys;
        DrawnKeys.Reserve(Drawn.Num() * 2);
        for (const FSCPlanetNode& D : Drawn) DrawnKeys.Add(D.Key());

        // Refine swaps: parent goes when all four children are built and no drawn cardinal neighbour is coarser.
        constexpr int32 Cardinal[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
        bool bRefined = true;
        while (bRefined)
        {
            bRefined = false;
            TArray<FSCPlanetNode> Candidates;
            for (const FSCPlanetNode& P : Drawn)
            {
                if (!WantedInnerSet.Contains(P.Key())) continue;
                bool bAllBuilt = true;
                for (int32 Q = 0; Q < 4; ++Q) bAllBuilt &= Built.Contains(P.Child(Q));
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
                    ++GuardWaits;
                    continue;
                }
                Drawn.Remove(P);
                DrawnKeys.Remove(P.Key());
                for (int32 Q = 0; Q < 4; ++Q)
                {
                    const FSCPlanetNode C = P.Child(Q);
                    Drawn.Add(C);
                    DrawnKeys.Add(C.Key());
                }
                ++RefineSwaps;
                bRefined = true;
            }
        }

        // Coarsen swaps: a coarser wanted leaf replaces all of its drawn descendants once built.
        for (const FSCPlanetNode& W : OutSel.Wanted)
        {
            if (!Built.Contains(W) || DrawnKeys.Contains(W.Key())) continue;
            TArray<FSCPlanetNode> Descendants;
            for (const FSCPlanetNode& D : Drawn)
            {
                if (D.Face == W.Face && D.Level > W.Level)
                {
                    const uint32 Shift = uint32(D.Level - W.Level);
                    if ((D.I >> Shift) == W.I && (D.J >> Shift) == W.J) Descendants.Add(D);
                }
            }
            if (!Descendants.IsEmpty())
            {
                for (const FSCPlanetNode& D : Descendants)
                {
                    Drawn.Remove(D);
                    DrawnKeys.Remove(D.Key());
                }
                Drawn.Add(W);
                DrawnKeys.Add(W.Key());
                ++CoarsenSwaps;
            }
        }

        // Drop from Built anything that is neither drawn, nor wanted, nor an inner node needed for an active swap.
        TSet<uint64> DrawnAncestors;
        DrawnAncestors.Reserve(Drawn.Num());
        for (const FSCPlanetNode& D : Drawn)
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
        for (auto It = Built.CreateIterator(); It; ++It)
        {
            const FSCPlanetNode& N = It.Key();
            const uint64 NK = N.Key();
            const bool bKeep = DrawnKeys.Contains(NK) || WantedSet.Contains(NK) ||
                               (WantedInnerSet.Contains(NK) && (HasDrawnAncestor(N) || !DrawnAncestors.Contains(NK)));
            if (!bKeep) It.RemoveCurrent();
        }

        // Once every visible root is covered for the first time, check zero holes and zero overlap on every step.
        if (!bCoveredOnce)
        {
            bool bAllCovered = !VisibleRoots.IsEmpty();
            for (const uint64 RK : VisibleRoots) bAllCovered &= CoveredRoots.Contains(RK);
            if (bAllCovered) bCoveredOnce = true;
        }
        if (bCoveredOnce && !CheckDrawnPartition(Test, Label, VisibleRoots)) return false;
        return true;
    }

    bool SettleAndVerifyRest(FAutomationTestBase& Test, const FString& Phase, const FVector& CamPos, int32 MaxCalls)
    {
        FSCPlanetSelection Sel;
        bool bConverged = false;
        int32 Calls = 0;
        for (; Calls < MaxCalls; ++Calls)
        {
            if (!Step(Test, FString::Printf(TEXT("%s settle %d"), *Phase, Calls), CamPos, FVector::ZeroVector, Sel)) return false;
            if (bCoveredOnce && DrawnEqualsWanted(Sel.Wanted))
            {
                bConverged = true;
                break;
            }
        }
        if (!Test.TestTrue(FString::Printf(TEXT("%s: converged to Wanted within %d calls (used %d)"), *Phase, MaxCalls, Calls + 1), bConverged))
        {
            return false;
        }
        const TSet<FSCPlanetNode> Snapshot = Drawn;
        for (int32 K = 0; K < 8; ++K)
        {
            if (!Step(Test, FString::Printf(TEXT("%s rest %d"), *Phase, K), CamPos, FVector::ZeroVector, Sel)) return false;
            if (!Test.TestEqual(FString::Printf(TEXT("%s rest %d: 0 requests"), *Phase, K), Sel.Requests.Num(), 0)) return false;
            if (!Test.TestTrue(FString::Printf(TEXT("%s rest %d: Drawn unchanged"), *Phase, K),
                               Drawn.Num() == Snapshot.Num() && DrawnEqualsWanted(Sel.Wanted)))
            {
                return false;
            }
        }
        return true;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionCountsTest, "SCBridge.Planet.Selection.Counts", SelectionTestFlags)
bool FSCPlanetSelectionCountsTest::RunTest(const FString&)
{
    struct FPlace { const TCHAR* Name; FVector Dir; bool bDyadicCorner; };
    const FPlace Places[] = {
        {TEXT("middle"),  FVector(1.0, 0.0, 0.0),                        true},
        {TEXT("edge"),    SCPlanetLattice::DirectionUV(0, 1.0, 0.0),     true},
        {TEXT("corner"),  SCPlanetLattice::DirectionUV(0, 1.0, 1.0),     false},
        {TEXT("pole"),    FVector(0.0, 0.0, 1.0),                        true},
        {TEXT("typical"), SCPlanetLattice::DirectionUV(0, 0.23, 0.41),   false},
    };
    const double Altitudes[] = {2.0, 300.0, 10000.0, 100000.0, 1000000.0};

    const FSCPlanetBody Body = BigBody();
    const FSmoothBounds Smooth;
    FReliefBounds Relief;
    Relief.bTight = false;

    for (const bool bRelief : {false, true})
    {
        const ISCPlanetBounds& Oracle = bRelief ? static_cast<const ISCPlanetBounds&>(Relief) : static_cast<const ISCPlanetBounds&>(Smooth);
        const TCHAR* Kind = bRelief ? TEXT("relief") : TEXT("smooth");
        FSCPlanetBoundCache Cache;
        for (const FPlace& Place : Places)
        {
            const double GroundH = bRelief ? FReliefBounds::HeightAt(Place.Dir) : 0.0;
            int32 Counts[5] = {};
            for (int32 A = 0; A < 5; ++A)
            {
                FSCPlanetSelectionInput In;
                In.CameraPositionM = Place.Dir * (Body.RadiusM + GroundH + Altitudes[A]);
                In.Body = Body;
                In.Bounds = &Oracle;
                In.BoundCache = &Cache;
                const FSCPlanetSelection Sel = SCPlanetSelection::Select(In);
                Counts[A] = Sel.Wanted.Num();
            }
            UE_LOGF(LogSCPlanetSelectionTest, Display, "SELECT_COUNTS %ls %-7ls : 2m=%d 300m=%d 10km=%d 100km=%d 1000km=%d",
                    Kind, Place.Name, Counts[0], Counts[1], Counts[2], Counts[3], Counts[4]);

            // Under 1 km (2 m and 300 m): at least 350 everywhere; <= 600 at off-grid / corner and on smooth everywhere.
            for (int32 A : {0, 1})
            {
                TestTrue(FString::Printf(TEXT("%s %s alt=%.0f count=%d >= 350"), Kind, Place.Name, Altitudes[A], Counts[A]), Counts[A] >= 350);
                const int32 Ceiling = (bRelief && Place.bDyadicCorner) ? 640 : 600;
                TestTrue(FString::Printf(TEXT("%s %s alt=%.0f count=%d <= %d"), Kind, Place.Name, Altitudes[A], Counts[A], Ceiling), Counts[A] <= Ceiling);
            }
            // At 10 km: <= 250 at corner and off-grid typical; dyadic symmetry lines (u=0 or u=1) hold under-horizon
            // 4-child balance leaves (reported in WP-W9 J1).
            const int32 TenKmCeiling = Place.bDyadicCorner ? (bRelief ? 300 : 272) : 250;
            TestTrue(FString::Printf(TEXT("%s %s 10km count=%d <= %d"), Kind, Place.Name, Counts[2], TenKmCeiling), Counts[2] <= TenKmCeiling);
            // At 100 km and 1,000 km: well inside limits everywhere.
            TestTrue(FString::Printf(TEXT("%s %s 100km count=%d <= 200"), Kind, Place.Name, Counts[3]), Counts[3] <= 200);
            TestTrue(FString::Printf(TEXT("%s %s 1000km count=%d <= 50"), Kind, Place.Name, Counts[4]), Counts[4] <= 50);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionInvariantsTest, "SCBridge.Planet.Selection.CutInvariants", SelectionTestFlags)
bool FSCPlanetSelectionInvariantsTest::RunTest(const FString&)
{
    // First verify 8-connected neighbour symmetry and exact counts (4 at level 0, 7 at all 8 cube corners, 8 elsewhere).
    for (uint8 Lv = 0; Lv <= 3; ++Lv)
    {
        const uint32 Side = 1u << Lv;
        for (uint8 Face = 0; Face < 6; ++Face)
        {
            for (uint32 J = 0; J < Side; ++J)
            {
                for (uint32 I = 0; I < Side; ++I)
                {
                    const FSCPlanetNode N{Face, Lv, I, J};
                    FSCPlanetNode Nbrs[8];
                    const int32 Count = SCPlanetLattice::NodeNeighbors8(N, Nbrs);
                    const bool bCorner = (I == 0 || I == Side - 1) && (J == 0 || J == Side - 1);
                    const int32 Want = (Lv == 0) ? 4 : (bCorner ? 7 : 8);
                    if (Count != Want)
                    {
                        AddError(FString::Printf(TEXT("NodeNeighbors8(%u,%u,%u,%u) = %d, expected %d"), Face, Lv, I, J, Count, Want));
                        return false;
                    }
                    for (int32 K = 0; K < Count; ++K)
                    {
                        FSCPlanetNode Back[8];
                        const int32 BackCount = SCPlanetLattice::NodeNeighbors8(Nbrs[K], Back);
                        bool bFound = false;
                        for (int32 B = 0; B < BackCount; ++B) bFound |= (Back[B] == N);
                        if (!bFound)
                        {
                            AddError(FString::Printf(TEXT("asymmetric neighbour from (%u,%u,%u,%u)"), Face, Lv, I, J));
                            return false;
                        }
                    }
                }
            }
        }
    }

    const FSCPlanetBody Body = BigBody();
    const FSmoothBounds Smooth;
    FReliefBounds Relief;
    FSCPlanetBoundCache SmoothCache, ReliefCache;

    // Test over middle, edge, pole, and all 8 cube corners at multiple altitudes.
    TArray<FVector> Dirs = {
        FVector(1.0, 0.0, 0.0),
        SCPlanetLattice::DirectionUV(0, 1.0, 0.0),
        FVector(0.0, 0.0, 1.0),
        SCPlanetLattice::DirectionUV(0, 0.31, -0.47),
    };
    for (int32 Sx : {-1, 1})
        for (int32 Sy : {-1, 1})
            for (int32 Sz : {-1, 1}) Dirs.Add(FVector(Sx, Sy, Sz).GetSafeNormal());

    for (int32 DIdx = 0; DIdx < Dirs.Num(); ++DIdx)
    {
        for (const double Alt : {2.0, 10000.0, 1000000.0})
        {
            FSCPlanetSelectionInput In;
            In.Body = Body;
            In.CameraPositionM = Dirs[DIdx] * (Body.RadiusM + Alt);
            In.Bounds = &Smooth;
            In.BoundCache = &SmoothCache;
            const FSCPlanetSelection SmoothSel = SCPlanetSelection::Select(In);
            // Full Fibonacci coverage check on the first 4 places + one cube corner (keeps total test well under 1 s).
            const bool bCover = DIdx < 5;
            if (!CheckCutInvariants(*this, FString::Printf(TEXT("smooth d%d alt=%.0f"), DIdx, Alt), Body, In.CameraPositionM, Body.RadiusM, SmoothSel.Wanted, bCover))
                return false;

            if (DIdx < 5)
            {
                const double H = FReliefBounds::HeightAt(Dirs[DIdx]);
                In.CameraPositionM = Dirs[DIdx] * (Body.RadiusM + H + Alt);
                In.Bounds = &Relief;
                In.BoundCache = &ReliefCache;
                const FSCPlanetSelection ReliefSel = SCPlanetSelection::Select(In);
                if (!CheckCutInvariants(*this, FString::Printf(TEXT("relief d%d alt=%.0f"), DIdx, Alt), Body, In.CameraPositionM, Body.RadiusM - 4000.0, ReliefSel.Wanted, true))
                    return false;
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionSpeedRuleTest, "SCBridge.Planet.Selection.SpeedRule", SelectionTestFlags)
bool FSCPlanetSelectionSpeedRuleTest::RunTest(const FString&)
{
    FSCPlanetBody Body = BigBody();
    const FSmoothBounds Smooth;
    FSCPlanetBoundCache Cache;

    // docs/06 §10 table for K = 1.5, N = 30: full detail below 90 m/s (level 15, ~48 m / 0.75 m posts),
    // 3 m posts at 300 m/s (level 13, ~192 m), 12 m posts at 1,200 m/s (level 11, ~768 m).
    TestEqual(TEXT("at rest: leaf level 15"), SCPlanetSelection::SpeedRuleFinestLevel(Body, 0.0), uint8(15));
    TestEqual(TEXT("at 80 m/s: leaf level 15"), SCPlanetSelection::SpeedRuleFinestLevel(Body, 80.0), uint8(15));
    TestEqual(TEXT("at 300 m/s: level 13 (192 m / 3 m posts)"), SCPlanetSelection::SpeedRuleFinestLevel(Body, 300.0), uint8(13));
    TestEqual(TEXT("at 1,200 m/s: level 11 (768 m / 12 m posts)"), SCPlanetSelection::SpeedRuleFinestLevel(Body, 1200.0), uint8(11));

    // Verify Select() actually caps the cut's finest leaves at those levels.
    for (const TPair<double, uint8>& Case : {TPair<double, uint8>{300.0, 13}, TPair<double, uint8>{1200.0, 11}})
    {
        FSCPlanetSelectionInput In;
        In.Body = Body;
        In.CameraPositionM = FVector(Body.RadiusM + 20.0, 0.0, 0.0);
        In.CameraVelocityMps = FVector(0.0, Case.Key, 0.0);
        In.Bounds = &Smooth;
        In.BoundCache = &Cache;
        const FSCPlanetSelection Sel = SCPlanetSelection::Select(In);
        uint8 MaxLv = 0;
        for (const FSCPlanetNode& N : Sel.Wanted) MaxLv = FMath::Max(MaxLv, N.Level);
        TestEqual(FString::Printf(TEXT("v=%.0f FinestAllowedLevel"), Case.Key), Sel.FinestAllowedLevel, Case.Value);
        TestEqual(FString::Printf(TEXT("v=%.0f max leaf level"), Case.Key), MaxLv, Case.Value);
    }

    // docs/06 §10 row K = 1.0, N = 10: 6 m posts at 300 m/s (level 12), 24 m posts at 1,200 m/s (level 10).
    Body.PlainRateTilesPerSec = 10.0;
    TestEqual(TEXT("K=1, N=10, 300 m/s -> level 12 (6 m posts)"), SCPlanetSelection::SpeedRuleFinestLevel(Body, 300.0, 1.0), uint8(12));
    TestEqual(TEXT("K=1, N=10, 1,200 m/s -> level 10 (24 m posts)"), SCPlanetSelection::SpeedRuleFinestLevel(Body, 1200.0, 1.0), uint8(10));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionRequestsHorizonTest, "SCBridge.Planet.Selection.RequestsAndHorizon", SelectionTestFlags)
bool FSCPlanetSelectionRequestsHorizonTest::RunTest(const FString&)
{
    const FSCPlanetBody Body = BigBody();
    const FSmoothBounds Smooth;
    FSCPlanetBoundCache Cache;

    // Coarse before fine and ahead before behind along camera velocity.
    FSCPlanetSelectionInput In;
    In.Body = Body;
    In.CameraPositionM = FVector(Body.RadiusM + 50.0, 0.0, 0.0);
    In.CameraVelocityMps = FVector(0.0, 100.0, 0.0); // moving along +Y
    In.Bounds = &Smooth;
    In.BoundCache = &Cache;
    const FSCPlanetSelection Cold = SCPlanetSelection::Select(In);
    TSet<uint64> ColdRoots;
    for (const FSCPlanetNode& W : Cold.Wanted) ColdRoots.Add(FSCPlanetNode{W.Face, Body.CoarsestLevel, W.I >> W.Level, W.J >> W.Level}.Key());
    const int32 ExpectedInner = (Cold.Wanted.Num() - ColdRoots.Num()) / 3;
    TestEqual(TEXT("cold start requests every wanted leaf plus every inner node"), Cold.Requests.Num(), Cold.Wanted.Num() + ExpectedInner);
    for (const FSCPlanetNode& W : Cold.Wanted)
    {
        if (!Cold.Requests.Contains(W))
        {
            AddError(TEXT("wanted leaf missing from cold start Requests"));
            return false;
        }
    }
    for (int32 K = 1; K < Cold.Requests.Num(); ++K)
    {
        if (Cold.Requests[K].Level < Cold.Requests[K - 1].Level)
        {
            AddError(FString::Printf(TEXT("request %d level %u before %u"), K, Cold.Requests[K].Level, Cold.Requests[K - 1].Level));
            return false;
        }
    }
    // At the finest level (symmetric around Y=0), the first request has Y > 0 (ahead) and the last has Y < 0 (behind).
    const uint8 FinestLv = Cold.Requests.Last().Level;
    int32 FirstFinest = INDEX_NONE;
    for (int32 K = 0; K < Cold.Requests.Num(); ++K)
    {
        if (Cold.Requests[K].Level == FinestLv) { FirstFinest = K; break; }
    }
    if (TestTrue(TEXT("found finest requests"), FirstFinest != INDEX_NONE))
    {
        const FVector FirstDir = SCPlanetLattice::NodeCenterDirection(Cold.Requests[FirstFinest]);
        const FVector LastDir = SCPlanetLattice::NodeCenterDirection(Cold.Requests.Last());
        TestTrue(TEXT("first finest request is ahead (+Y)"), FirstDir.Y > 0.0);
        TestTrue(TEXT("last finest request is behind (-Y)"), LastDir.Y < 0.0);
    }

    // Once all wanted leaves are built and ancestors retired, Requests is empty.
    TMap<FSCPlanetNode, FSCPlanetHeightBound> AllBuilt;
    for (const FSCPlanetNode& W : Cold.Wanted) AllBuilt.Add(W, {0.0, 0.0});
    In.Built = &AllBuilt;
    const FSCPlanetSelection Settled = SCPlanetSelection::Select(In);
    TestEqual(TEXT("all wanted leaves built with parents retired -> 0 requests"), Settled.Requests.Num(), 0);

    // Mark half of Wanted as Built: none of them appear in Requests.
    TMap<FSCPlanetNode, FSCPlanetHeightBound> Built;
    for (int32 K = 0; K < Cold.Wanted.Num(); K += 2) Built.Add(Cold.Wanted[K], {0.0, 0.0});
    In.Built = &Built;
    const FSCPlanetSelection Partial = SCPlanetSelection::Select(In);
    for (const FSCPlanetNode& Req : Partial.Requests)
    {
        if (Built.Contains(Req))
        {
            AddError(TEXT("built leaf appeared in Requests"));
            return false;
        }
    }

    // A peak behind the horizon stays: camera on face 0 (+X), 3 deg (52 km) from the +X/+Y edge, 2 m up.
    // Smooth horizon at 2 m is 2 km (0.115 deg), so face 2 (+Y, starting 52 km away) is wholly under the horizon.
    const double Tan42 = std::tan(FMath::DegreesToRadians(42.0));
    const FVector CamNearEdge = SCPlanetLattice::DirectionUV(0, Tan42, 0.0) * (Body.RadiusM + 2.0);
    auto HasFace = [](const TArray<FSCPlanetNode>& List, uint8 Face) {
        return List.ContainsByPredicate([Face](const FSCPlanetNode& N) { return N.Face == Face; });
    };

    FSCPlanetBoundCache PeakCache;
    FSCPlanetSelectionInput SmoothNear;
    SmoothNear.Body = Body;
    SmoothNear.CameraPositionM = CamNearEdge;
    SmoothNear.Bounds = &Smooth;
    SmoothNear.BoundCache = &PeakCache;
    const FSCPlanetSelection WithoutPeak = SCPlanetSelection::Select(SmoothNear);
    TestFalse(TEXT("smooth face +Y is dropped behind the 2 km horizon"), HasFace(WithoutPeak.Wanted, 2));

    // Place a 10 km mountain on face 2 (+Y), 3 deg past the edge (105 km from camera, inside its 143 km horizon).
    class FPeakBounds final : public ISCPlanetBounds
    {
    public:
        double MinFloorM = 0.0;
        double PeakFace2M = 10000.0;
        bool Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const override
        {
            Out = {MinFloorM, Node.Face == 2 ? PeakFace2M : 0.0};
            return true;
        }
    };
    FPeakBounds Peak;
    PeakCache.Reset();
    SmoothNear.Bounds = &Peak;
    const FSCPlanetSelection WithPeak = SCPlanetSelection::Select(SmoothNear);
    TestTrue(TEXT("10 km peak behind the smooth horizon keeps face +Y"), HasFace(WithPeak.Wanted, 2));

    // Lowest-ground horizon rule: with floor at -5 km and max height 0 everywhere, face 2 (52 km away < 200 km
    // horizon of R - 5 km) stays above the horizon even with no peak above R.
    Peak.MinFloorM = -5000.0;
    Peak.PeakFace2M = 0.0;
    PeakCache.Reset();
    const FSCPlanetSelection WithLowFloor = SCPlanetSelection::Select(SmoothNear);
    TestTrue(TEXT("horizon of lowest ground (-5 km) keeps face +Y at 52 km"), HasFace(WithLowFloor.Wanted, 2));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionBoundsBudgetTest, "SCBridge.Planet.Selection.BoundsAndBudget", SelectionTestFlags)
bool FSCPlanetSelectionBoundsBudgetTest::RunTest(const FString&)
{
    const FSCPlanetBody Body = BigBody();
    FReliefBounds Relief;
    FSCPlanetBoundCache Cache;

    FSCPlanetSelectionInput In;
    In.Body = Body;
    In.CameraPositionM = FVector(Body.RadiusM + 500.0, 0.0, 0.0);
    In.Bounds = &Relief;
    In.BoundCache = &Cache;

    // Warm up under a strict per-call budget of 12 questions: every call respects the budget and produces a valid cut.
    int32 Calls = 0;
    FSCPlanetSelection Last;
    while (Calls < 200)
    {
        ++Calls;
        In.MaxBoundQuestions = 12;
        Last = SCPlanetSelection::Select(In);
        if (!TestTrue(TEXT("bound questions within budget"), Last.BoundQuestions <= 12)) return false;
        if (Calls == 1)
        {
            TestEqual(TEXT("first call uses its budget"), Last.BoundQuestions, 12);
            TestTrue(TEXT("first call falls back to parent/body bounds"), Last.BudgetFallbacks > 0);
            if (!CheckCutInvariants(*this, TEXT("budgeted first call"), Body, In.CameraPositionM, Body.RadiusM - 10000.0, Last.Wanted, true))
                return false;
        }
        if (Last.BoundQuestions == 0 && Last.BudgetFallbacks == 0) break;
    }
    TestTrue(TEXT("cache converges to 0 questions"), Last.BoundQuestions == 0 && Last.BudgetFallbacks == 0);
    const int64 WarmQuestions = Cache.TotalQuestions;
    const FSCPlanetSelection Repeat = SCPlanetSelection::Select(In);
    TestEqual(TEXT("repeat call asks 0 questions"), Repeat.BoundQuestions, 0);
    TestEqual(TEXT("total questions unchanged"), Cache.TotalQuestions, WarmQuestions);

    // A built tile's own height range tightens split distance without bypassing the safe bound oracle.
    // Face 0 root chord edge is 2/sqrt(3) * R = 1,154,700.5 m (1.5 edges = 1,732,050.8 m).
    // From R + 1,735,000 m over face 0 with safe bound +-10 km: unbuilt DistM = 1,725 km (< 1.5 edges, splits);
    // built with flat range {0, 0}: DistM = 1,735 km (> 1.5 edges, stays unsplit), while the oracle is still asked once.
    class FCountBounds final : public ISCPlanetBounds
    {
    public:
        mutable TSet<uint64> Asked;
        bool Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const override
        {
            Asked.Add(Node.Key());
            Out = {-10000.0, 10000.0};
            return true;
        }
    };
    FCountBounds Spy;
    FSCPlanetBoundCache FreshCache;
    const FSCPlanetNode Face0{0, 0, 0, 0};
    FSCPlanetSelectionInput DistIn;
    DistIn.Body = Body;
    DistIn.CameraPositionM = FVector(Body.RadiusM + 1735000.0, 0.0, 0.0);
    DistIn.Bounds = &Spy;
    DistIn.BoundCache = &FreshCache;
    const FSCPlanetSelection UnbuiltSplit = SCPlanetSelection::Select(DistIn);
    TestFalse(TEXT("unbuilt face 0 splits under +-10 km safe bound"), UnbuiltSplit.Wanted.Contains(Face0));

    TMap<FSCPlanetNode, FSCPlanetHeightBound> Built;
    Built.Add(Face0, {0.0, 0.0});
    FreshCache.Reset();
    Spy.Asked.Reset();
    DistIn.Built = &Built;
    const FSCPlanetSelection BuiltNoSplit = SCPlanetSelection::Select(DistIn);
    TestTrue(TEXT("oracle still asked for built face 0's safe bound"), Spy.Asked.Contains(Face0.Key()));
    TestTrue(TEXT("built face 0's tighter {0, 0} range prevents split"), BuiltNoSplit.Wanted.Contains(Face0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionHysteresisTest, "SCBridge.Planet.Selection.DeterminismAndHysteresis", SelectionTestFlags)
bool FSCPlanetSelectionHysteresisTest::RunTest(const FString&)
{
    const FSCPlanetBody Body = BigBody();
    const FSmoothBounds Smooth;
    FSCPlanetBoundCache Cache;

    // Exact determinism: same camera + inputs gives identical Wanted and Requests.
    FSCPlanetSelectionInput In;
    In.Body = Body;
    In.CameraPositionM = SCPlanetLattice::DirectionUV(0, 0.19, -0.37) * (Body.RadiusM + 85.0);
    In.CameraVelocityMps = FVector(0.0, 120.0, -40.0);
    In.Bounds = &Smooth;
    In.BoundCache = &Cache;
    const FSCPlanetSelection A = SCPlanetSelection::Select(In);
    const FSCPlanetSelection B = SCPlanetSelection::Select(In);
    TestTrue(TEXT("same inputs -> identical Wanted"), A.Wanted == B.Wanted);
    TestTrue(TEXT("same inputs -> identical Requests"), A.Requests == B.Requests);

    auto RunWobble = [&](const FVector& P0, const FVector& P1) -> int32 {
        TMap<FSCPlanetNode, FSCPlanetHeightBound> Built;
        FSCPlanetSelectionInput WIn;
        WIn.Body = Body;
        WIn.Bounds = &Smooth;
        WIn.BoundCache = &Cache;
        WIn.Built = &Built;

        auto StepTo = [&](const FVector& P) {
            WIn.CameraPositionM = P;
            const FSCPlanetSelection S = SCPlanetSelection::Select(WIn);
            TSet<uint64> Prev, Next;
            for (const auto& Pair : Built) Prev.Add(Pair.Key.Key());
            for (const FSCPlanetNode& N : S.Wanted) Next.Add(N.Key());
            int32 Diff = 0;
            for (uint64 K : Prev) Diff += !Next.Contains(K);
            for (uint64 K : Next) Diff += !Prev.Contains(K);
            Built.Reset();
            for (const FSCPlanetNode& N : S.Wanted) Built.Add(N, {0.0, 0.0});
            return Diff;
        };

        StepTo(P0); // cold build at P0
        StepTo(P1); // first 1 m move (may cross a split boundary once)
        int32 Worst = 0;
        for (int32 K = 0; K < 8; ++K)
        {
            Worst = FMath::Max(Worst, StepTo((K & 1) == 0 ? P0 : P1));
        }
        return Worst;
    };

    // 30 horizontal spots spaced across split boundaries, oscillating +-1 m.
    int32 WorstHoriz = 0;
    for (int32 S = 0; S < 30; ++S)
    {
        const double U = 0.0001 + double(S) * 0.0000017;
        const FVector P0 = SCPlanetLattice::DirectionUV(0, U, 0.0003) * (Body.RadiusM + 50.0);
        const FVector P1 = SCPlanetLattice::DirectionUV(0, U + 1.0 / Body.RadiusM, 0.0003) * (Body.RadiusM + 50.0);
        WorstHoriz = FMath::Max(WorstHoriz, RunWobble(P0, P1));
    }
    TestEqual(TEXT("horizontal 1 m back-and-forth swaps 0 tiles"), WorstHoriz, 0);

    // Vertical 1 m wobble directly across the level-13 threshold (1.5 * 191.75 m = 287.6 m).
    const FVector V0 = SCPlanetLattice::DirectionUV(0, 0.12, 0.21) * (Body.RadiusM + 287.1);
    const FVector V1 = SCPlanetLattice::DirectionUV(0, 0.12, 0.21) * (Body.RadiusM + 288.1);
    TestEqual(TEXT("vertical 1 m back-and-forth swaps 0 tiles"), RunWobble(V0, V1), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionFlightTest, "SCBridge.Planet.Selection.Flight1000", SelectionTestFlags)
bool FSCPlanetSelectionFlightTest::RunTest(const FString&)
{
    const FSCPlanetBody Body = BigBody();
    FReliefBounds Relief;
    FSCPlanetBoundCache Cache;
    TMap<FSCPlanetNode, FSCPlanetHeightBound> Built;

    // 1,000 steps at 300 m/s, dt = 0.05 s (15 m/step, 15 km across the +X/+Y face edge) at 200 m above ground.
    constexpr int32 Steps = 1000;
    constexpr double SpeedMps = 300.0;
    constexpr double DtS = 0.05;
    const double StartLonRad = FMath::DegreesToRadians(44.5);
    const double StepAngleRad = (SpeedMps * DtS) / Body.RadiusM;

    TArray<double> TimesMs;
    TimesMs.Reserve(Steps);
    int64 TotalAdded = 0, TotalRemoved = 0;
    int32 MaxWanted = 0;

    for (int32 Step = 0; Step < Steps; ++Step)
    {
        const double Lon = StartLonRad + double(Step) * StepAngleRad;
        const FVector Dir(std::cos(Lon), std::sin(Lon), 0.0);
        const FVector Tangent(-std::sin(Lon), std::cos(Lon), 0.0);
        const double GroundH = FReliefBounds::HeightAt(Dir);

        FSCPlanetSelectionInput In;
        In.Body = Body;
        In.CameraPositionM = Dir * (Body.RadiusM + GroundH + 200.0);
        In.CameraVelocityMps = Tangent * SpeedMps;
        In.Built = &Built;
        In.Bounds = &Relief;
        In.BoundCache = &Cache;

        const double T0 = FPlatformTime::Seconds();
        const FSCPlanetSelection Sel = SCPlanetSelection::Select(In);
        const double ElapsedMs = (FPlatformTime::Seconds() - T0) * 1000.0;
        TimesMs.Add(ElapsedMs);
        MaxWanted = FMath::Max(MaxWanted, Sel.Wanted.Num());

        TSet<uint64> NextKeys;
        NextKeys.Reserve(Sel.Wanted.Num());
        for (const FSCPlanetNode& N : Sel.Wanted) NextKeys.Add(N.Key());
        if (Step > 0)
        {
            for (const FSCPlanetNode& N : Sel.Wanted) TotalAdded += !Built.Contains(N);
            for (const auto& Pair : Built) TotalRemoved += !NextKeys.Contains(Pair.Key.Key());
        }

        // Update built set with tight heights for the newly built tiles.
        Built.Reset();
        Built.Reserve(Sel.Wanted.Num());
        for (const FSCPlanetNode& N : Sel.Wanted)
        {
            const double MidH = FReliefBounds::HeightAt(SCPlanetLattice::NodeCenterDirection(N));
            Built.Add(N, {MidH - 20.0, MidH + 20.0});
        }

        if (Step == 0 || Step == Steps / 2 || Step == Steps - 1)
        {
            if (!CheckCutInvariants(*this, FString::Printf(TEXT("flight step %d"), Step), Body, In.CameraPositionM, Body.RadiusM - 4000.0, Sel.Wanted, false))
                return false;
        }
    }

    TimesMs.Sort();
    const double MedianMs = TimesMs[Steps / 2];
    const double P99Ms = TimesMs[int32(Steps * 0.99)];
    const double WorstMs = TimesMs.Last();
    UE_LOGF(LogSCPlanetSelectionTest, Display,
            "SELECT_FLIGHT1000 median=%.3fms p99=%.3fms worst=%.3fms max_tiles=%d came=%lld went=%lld cache_entries=%d questions=%lld",
            MedianMs, P99Ms, WorstMs, MaxWanted, TotalAdded, TotalRemoved, Cache.Entries.Num(), Cache.TotalQuestions);

    TestTrue(FString::Printf(TEXT("median selection time %.3f ms < 0.5 ms"), MedianMs), MedianMs < 0.5);
    TestTrue(TEXT("tiles came and went during a 15 km flight"), TotalAdded > 0 && TotalRemoved > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionBuiltRangeNotBoundTest, "SCBridge.Planet.Selection.BuiltRangeNotBound", SelectionTestFlags)
bool FSCPlanetSelectionBuiltRangeNotBoundTest::RunTest(const FString&)
{
    // A 10 km spire placed dead-centre between four 65 x 65 posts of root face 2 (+Y):
    // root posts sit at even indices of /128, so (65/128, 125/128) is ~12 km from every root post and ~37 km past the
    // +X/+Y edge. From face 0, 3 deg (52 km) before the edge at 2 m altitude, the spire (~89 km away) is well above
    // its 143 km horizon while every 65 x 65 root post (height 0) is well under the 2 km smooth horizon.
    const FSCPlanetBody Body = BigBody();
    const double SpireU = SCPlanetLattice::Coord(65, 128);
    const double SpireV = SCPlanetLattice::Coord(125, 128);
    const FVector SpireDir = SCPlanetLattice::DirectionUV(2, SpireU, SpireV);
    const double CosSpireRadius = std::cos(2000.0 / Body.RadiusM); // 2 km wide spire

    auto SampleHeight = [&](const FVector& Dir) -> double {
        return (Dir | SpireDir) >= CosSpireRadius ? 10000.0 : 0.0;
    };

    // Measure the actual 65 x 65 post height range of root face 2 (level 0 -> posts at detail 6).
    double RootLo = 1e30, RootHi = -1e30;
    for (uint32 J = 0; J <= 64; ++J)
    {
        for (uint32 I = 0; I <= 64; ++I)
        {
            const double H = SampleHeight(SCPlanetLattice::PostDirection(2, 6, I, J));
            RootLo = FMath::Min(RootLo, H);
            RootHi = FMath::Max(RootHi, H);
        }
    }
    TestEqual(TEXT("65x65 root posts miss the spire (min=0)"), RootLo, 0.0);
    TestEqual(TEXT("65x65 root posts miss the spire (max=0)"), RootHi, 0.0);

    class FSpireBounds final : public ISCPlanetBounds
    {
    public:
        double U = 0.0, V = 0.0;
        bool bWholeFace2 = false;
        bool Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const override
        {
            if (Node.Face == 2)
            {
                if (bWholeFace2)
                {
                    Out = {0.0, 10000.0};
                    return true;
                }
                double U0, U1, V0, V1;
                SCPlanetLattice::NodeUVBounds(Node, U0, U1, V0, V1);
                if (U >= U0 && U <= U1 && V >= V0 && V <= V1)
                {
                    Out = {0.0, 10000.0};
                    return true;
                }
            }
            Out = {0.0, 0.0};
            return true;
        }
    };

    FSpireBounds Oracle;
    Oracle.U = SpireU;
    Oracle.V = SpireV;

    auto HasFace = [](const TArray<FSCPlanetNode>& List, uint8 Face) {
        return List.ContainsByPredicate([Face](const FSCPlanetNode& N) { return N.Face == Face; });
    };

    const FSCPlanetNode Face2Root{2, 0, 0, 0};
    const FVector CamAt42 = SCPlanetLattice::DirectionUV(0, std::tan(FMath::DegreesToRadians(42.0)), 0.0) * (Body.RadiusM + 2.0);
    FSCPlanetBoundCache Cache;
    TMap<FSCPlanetNode, FSCPlanetHeightBound> Built;

    FSCPlanetSelectionInput In;
    In.Body = Body;
    In.CameraPositionM = CamAt42;
    In.Bounds = &Oracle;
    In.BoundCache = &Cache;
    In.Built = &Built;

    // Before face 2 is built, the spire keeps face 2 above the horizon.
    const FSCPlanetSelection Before = SCPlanetSelection::Select(In);
    TestTrue(TEXT("face 2 wanted before built"), HasFace(Before.Wanted, 2));

    // After face 2 is built with its own 65 x 65 post range {0, 0}, it must stay wanted over many calls (no flapping).
    Built.Add(Face2Root, {RootLo, RootHi});
    for (int32 Call = 0; Call < 20; ++Call)
    {
        const FSCPlanetSelection After = SCPlanetSelection::Select(In);
        if (!TestTrue(FString::Printf(TEXT("face 2 stays wanted after built (call %d)"), Call), HasFace(After.Wanted, 2)))
        {
            return false;
        }
    }

    // Even with a fresh cache when face 2 is already in Built, the safe bound oracle still governs the horizon.
    FSCPlanetBoundCache FreshCache;
    In.BoundCache = &FreshCache;
    const FSCPlanetSelection FreshAfter = SCPlanetSelection::Select(In);
    TestTrue(TEXT("face 2 stays wanted with fresh cache while built"), HasFace(FreshAfter.Wanted, 2));

    // When the per-call bound budget is spent after the 6 roots, children of built root face 2 inherit face 2's
    // safe bound {0, 10000} rather than its built post range {0, 0}. At 44.5 deg (8.7 km from face 2), node (2,4,8,14)
    // begins 107 km away: above the 143 km horizon and within 1.5 edges (133 km) under {0, 10000}, so it must split.
    FSCPlanetBoundCache BudgetCache;
    FSCPlanetSelectionInput BudgetIn;
    BudgetIn.Body = Body;
    BudgetIn.CameraPositionM = SCPlanetLattice::DirectionUV(0, std::tan(FMath::DegreesToRadians(44.5)), 0.0) * (Body.RadiusM + 2.0);
    BudgetIn.Bounds = &Oracle;
    BudgetIn.BoundCache = &BudgetCache;
    BudgetIn.Built = &Built;
    BudgetIn.MaxBoundQuestions = 6; // resolves the 6 roots only; every child inherits its parent's safe bound
    const FSCPlanetSelection BudgetSel = SCPlanetSelection::Select(BudgetIn);
    const FSCPlanetNode FarChild{2, 4, 8, 14};
    TestFalse(TEXT("child (2,4,8,14) inherits safe bound {0, 10000} and splits under spent budget"),
              BudgetSel.Wanted.Contains(FarChild));
    const bool bHasLevel5UnderFarChild = BudgetSel.Wanted.ContainsByPredicate([&](const FSCPlanetNode& N) {
        return N.Face == 2 && N.Level >= 5 && (N.I >> (N.Level - 4)) == 8 && (N.J >> (N.Level - 4)) == 14;
    });
    TestTrue(TEXT("descendants of (2,4,8,14) are present at level >= 5"), bHasLevel5UnderFarChild);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionFactorySwapsTest, "SCBridge.Planet.Selection.FactorySwaps", SelectionTestFlags)
bool FSCPlanetSelectionFactorySwapsTest::RunTest(const FString&)
{
    const FSCPlanetBody Body = BigBody();
    FReliefBounds Relief;
    const FSmoothBounds Smooth;

    // Measure cold-start extra inner-node request share at 2 m (off-grid) on smooth and with relief.
    const FVector StartDir = SCPlanetLattice::DirectionUV(0, 0.23, 0.41);
    auto MeasureCold2m = [&](const ISCPlanetBounds& Oracle, double GroundH, int32& OutLeaves, int32& OutInner) {
        FSCPlanetBoundCache C;
        FSCPlanetSelectionInput In;
        In.Body = Body;
        In.CameraPositionM = StartDir * (Body.RadiusM + GroundH + 2.0);
        In.Bounds = &Oracle;
        In.BoundCache = &C;
        const FSCPlanetSelection Sel = SCPlanetSelection::Select(In);
        OutLeaves = Sel.Wanted.Num();
        OutInner = Sel.Requests.Num() - Sel.Wanted.Num();
    };
    int32 ColdSmoothLeaves = 0, ColdSmoothInner = 0, ColdReliefLeaves = 0, ColdReliefInner = 0;
    MeasureCold2m(Smooth, 0.0, ColdSmoothLeaves, ColdSmoothInner);
    MeasureCold2m(Relief, FReliefBounds::HeightAt(StartDir), ColdReliefLeaves, ColdReliefInner);

    FStandInPlanetFactory Factory;
    Factory.Body = Body;
    Factory.Oracle = &Relief;
    Factory.bUseReliefHeights = true;
    Factory.BuildsPerCall = 8;

    // Phase 1: cold start in orbit (1,000 km) and settle.
    const double StartGroundH = FReliefBounds::HeightAt(StartDir);
    const FVector OrbitPos = StartDir * (Body.RadiusM + StartGroundH + 1000000.0);
    if (!Factory.SettleAndVerifyRest(*this, TEXT("cold orbit"), OrbitPos, 25)) return false;
    TestTrue(TEXT("first cover achieved in orbit"), Factory.bCoveredOnce);

    // Phase 2: descend from 1,000 km down to 2 m over 60 steps.
    FSCPlanetSelection Sel;
    constexpr int32 DescentSteps = 60;
    for (int32 S = 1; S <= DescentSteps; ++S)
    {
        const double T = double(S) / double(DescentSteps);
        const double Alt = 1000000.0 * std::pow(2.0 / 1000000.0, T);
        const double Speed = FMath::Min(Alt / 15.0, 2000.0);
        const FVector Pos = StartDir * (Body.RadiusM + StartGroundH + Alt);
        const FVector Vel = -StartDir * Speed;
        if (!Factory.Step(*this, FString::Printf(TEXT("descent %d"), S), Pos, Vel, Sel)) return false;
    }

    // Phase 3: stand still at 2 m until Drawn == Wanted, then verify rest.
    const FVector GroundPos = StartDir * (Body.RadiusM + StartGroundH + 2.0);
    if (!Factory.SettleAndVerifyRest(*this, TEXT("ground 2m"), GroundPos, 250)) return false;

    // Phase 4: move sideways at moderate speed (60 m/s, 2 m over ground, 40 steps = 600 m).
    FVector CurDir = StartDir;
    const FVector Axis = (StartDir ^ FVector(0.0, 0.0, 1.0)).GetSafeNormal();
    const FVector Tangent0 = (Axis ^ StartDir).GetSafeNormal();
    constexpr double SideSpeed = 60.0;
    constexpr double SideDt = 0.25;
    const double StepAngle = (SideSpeed * SideDt) / Body.RadiusM;
    for (int32 S = 1; S <= 40; ++S)
    {
        const double Angle = double(S) * StepAngle;
        CurDir = (StartDir * std::cos(Angle) + Tangent0 * std::sin(Angle)).GetSafeNormal();
        const FVector Tangent = (-StartDir * std::sin(Angle) + Tangent0 * std::cos(Angle)).GetSafeNormal();
        const double H = FReliefBounds::HeightAt(CurDir);
        const FVector Pos = CurDir * (Body.RadiusM + H + 2.0);
        if (!Factory.Step(*this, FString::Printf(TEXT("sideways %d"), S), Pos, Tangent * SideSpeed, Sel)) return false;
    }

    // Phase 5: climb back up from 2 m to 1,000 km orbit over 60 steps.
    const double ClimbGroundH = FReliefBounds::HeightAt(CurDir);
    constexpr int32 ClimbSteps = 60;
    for (int32 S = 1; S <= ClimbSteps; ++S)
    {
        const double T = double(S) / double(ClimbSteps);
        const double Alt = 2.0 * std::pow(1000000.0 / 2.0, T);
        const double Speed = FMath::Min(Alt / 15.0, 2000.0);
        const FVector Pos = CurDir * (Body.RadiusM + ClimbGroundH + Alt);
        if (!Factory.Step(*this, FString::Printf(TEXT("climb %d"), S), Pos, CurDir * Speed, Sel)) return false;
    }

    // Phase 6: stand still in orbit until Drawn == Wanted, then verify rest.
    const FVector EndOrbitPos = CurDir * (Body.RadiusM + ClimbGroundH + 1000000.0);
    if (!Factory.SettleAndVerifyRest(*this, TEXT("end orbit"), EndOrbitPos, 60)) return false;

    const double ColdSmoothPct = ColdSmoothLeaves > 0 ? 100.0 * double(ColdSmoothInner) / double(ColdSmoothLeaves) : 0.0;
    const double ColdReliefPct = ColdReliefLeaves > 0 ? 100.0 * double(ColdReliefInner) / double(ColdReliefLeaves) : 0.0;
    const double FlightExtraPct = Factory.TotalBuiltLeaves > 0 ? 100.0 * double(Factory.TotalBuiltInner) / double(Factory.TotalBuiltLeaves) : 0.0;
    UE_LOGF(LogSCPlanetSelectionTest, Display,
            "SELECT_FACTORY refine=%lld coarsen=%lld guard_waits=%lld built_leaves=%lld built_inner=%lld flight_extra=%.1f%% cold2m_smooth=%d/%d(%.1f%%) cold2m_relief=%d/%d(%.1f%%)",
            Factory.RefineSwaps, Factory.CoarsenSwaps, Factory.GuardWaits, Factory.TotalBuiltLeaves, Factory.TotalBuiltInner, FlightExtraPct,
            ColdSmoothInner, ColdSmoothLeaves, ColdSmoothPct, ColdReliefInner, ColdReliefLeaves, ColdReliefPct);

    TestTrue(TEXT("performed refine swaps during descent and sideways flight"), Factory.RefineSwaps > 0);
    TestTrue(TEXT("performed coarsen swaps during sideways flight and climb"), Factory.CoarsenSwaps > 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetSelectionPartialCoverTest, "SCBridge.Planet.Selection.PartialCoverRequestsRoot", SelectionTestFlags)
bool FSCPlanetSelectionPartialCoverTest::RunTest(const FString&)
{
    const FSCPlanetBody Body = BigBody();
    const FSmoothBounds Smooth;
    const FSCPlanetNode Face2Root{2, 0, 0, 0};

    // On face 0 at 42 deg (52 km from +X/+Y edge): at 2 m altitude face 2 is wholly under the 2 km smooth horizon;
    // at 50 km altitude (310 km horizon) face 2 comes back into view and splits into children (so root face 2 is an
    // inner node of the wanted tree).
    const FVector DirAt42 = SCPlanetLattice::DirectionUV(0, std::tan(FMath::DegreesToRadians(42.0)), 0.0);
    const FVector CamHidden = DirAt42 * (Body.RadiusM + 2.0);
    const FVector CamVisible = DirAt42 * (Body.RadiusM + 50000.0);

    auto RunReturningRootCase = [&](const FString& CaseName, const TArray<FSCPlanetNode>& RetainedOnFace2) -> bool {
        FStandInPlanetFactory Factory;
        Factory.Body = Body;
        Factory.Oracle = &Smooth;
        Factory.BuildsPerCall = 16;

        // First settle with face 2 under the horizon (only face 0 visible and drawn).
        if (!Factory.SettleAndVerifyRest(*this, CaseName + TEXT(" hidden"), CamHidden, 120)) return false;
        bool bFace2Hidden = true;
        for (const FSCPlanetNode& N : Factory.Drawn) bFace2Hidden &= (N.Face != 2);
        if (!TestTrue(CaseName + TEXT(": face 2 is under the horizon initially"), bFace2Hidden)) return false;

        // Retain partial built tiles on face 2 (simulating tiles not yet retired after face 2 went under the horizon).
        for (const FSCPlanetNode& N : RetainedOnFace2) Factory.Built.Add(N, {0.0, 0.0});

        // Face 2 comes back into view: Select must request root face 2 because the retained tiles do not cover all of it.
        FSCPlanetSelectionInput CheckIn;
        CheckIn.Body = Body;
        CheckIn.CameraPositionM = CamVisible;
        CheckIn.Built = &Factory.Built;
        CheckIn.Bounds = &Smooth;
        CheckIn.BoundCache = &Factory.Cache;
        const FSCPlanetSelection Returned = SCPlanetSelection::Select(CheckIn);
        if (!TestTrue(CaseName + TEXT(": returning root face 2 is requested"), Returned.Requests.Contains(Face2Root))) return false;

        // Step 1 with BuildsPerCall = 1 so root face 2 (the only level-0 request) is built and drawn directly.
        Factory.BuildsPerCall = 1;
        FSCPlanetSelection FirstStep;
        if (!Factory.Step(*this, CaseName + TEXT(" return step 0"), CamVisible, FVector::ZeroVector, FirstStep)) return false;
        if (!TestTrue(CaseName + TEXT(": stand-in factory draws root face 2"), Factory.Drawn.Contains(Face2Root))) return false;

        // Settle at rest: Drawn must converge to Wanted, then Requests stay empty and Drawn stays unchanged.
        Factory.BuildsPerCall = 8;
        return Factory.SettleAndVerifyRest(*this, CaseName + TEXT(" visible"), CamVisible, 60);
    };

    // Case 1: one retained fine tile (level 10) on face 2.
    if (!RunReturningRootCase(TEXT("one fine tile"), {FSCPlanetNode{2, 10, 512, 1020}})) return false;

    // Case 2: three of four level-1 children retained on face 2 (missing quadrant 3).
    if (!RunReturningRootCase(TEXT("three of four children"), {
            FSCPlanetNode{2, 1, 0, 0},
            FSCPlanetNode{2, 1, 1, 0},
            FSCPlanetNode{2, 1, 0, 1},
        }))
    {
        return false;
    }

    // Case 3: fully covered inner nodes are still not requested — including when coverage lies strictly below
    // unbuilt wanted leaves (e.g. coarsening from 16 built level-2 tiles on face 2 to unbuilt level-1 wanted leaves
    // in orbit). Removing a single level-2 tile leaves 15/16 covered and immediately brings root face 2 back.
    const FVector OrbitCam = FVector(Body.RadiusM + 1000000.0, 0.0, 0.0);
    TMap<FSCPlanetNode, FSCPlanetHeightBound> Level2Cover;
    for (uint32 J = 0; J < 4; ++J)
        for (uint32 I = 0; I < 4; ++I) Level2Cover.Add(FSCPlanetNode{2, 2, I, J}, {0.0, 0.0});
    FSCPlanetBoundCache OrbitCache;
    FSCPlanetSelectionInput OrbitIn;
    OrbitIn.Body = Body;
    OrbitIn.CameraPositionM = OrbitCam;
    OrbitIn.Built = &Level2Cover;
    OrbitIn.Bounds = &Smooth;
    OrbitIn.BoundCache = &OrbitCache;
    const FSCPlanetSelection FullBelow = SCPlanetSelection::Select(OrbitIn);
    TestTrue(TEXT("orbit splits face 2 into level-1 leaves"), FullBelow.Wanted.Contains(FSCPlanetNode{2, 1, 0, 0}));
    TestFalse(TEXT("fully covered root face 2 (16/16 level-2 tiles below unbuilt level-1 leaves) is not requested"),
              FullBelow.Requests.Contains(Face2Root));

    Level2Cover.Remove(FSCPlanetNode{2, 2, 3, 3});
    const FSCPlanetSelection PartialBelow = SCPlanetSelection::Select(OrbitIn);
    TestTrue(TEXT("15/16 level-2 cover below unbuilt level-1 leaves requests root face 2"),
             PartialBelow.Requests.Contains(Face2Root));
    return true;
}
#endif
