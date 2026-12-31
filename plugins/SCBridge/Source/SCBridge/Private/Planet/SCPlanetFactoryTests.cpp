// WP-W9 §5.3, §5.4, row L: unit tests for FSCPlanetFactory and SCPlanetLaunchSettings using a deterministic slow
// stand-in builder (no archive, no ucsim, no UWorld, each test well under 1 s).
//   SCBridge.Planet.Factory.ProxyGatedSwap        ground pipelines gate; parent goes in exact frame all 4 children have proxies; <= 3 double-draw frames
//   SCBridge.Planet.Factory.NeighborGuard         four children wait while a drawn neighbour is coarser, then swap with 0 holes / 0 level jumps
//   SCBridge.Planet.Factory.InstallBudgetRefusal  2 ms per-frame install budget; page-budget refusal keeps parent and waits 1 s before retry
//   SCBridge.Planet.Factory.NaniteQueueAndRelease 1 build/step, settable workers, life > wait+2s gate, unwanted drop, proxy swap, immediate early release
//   SCBridge.Planet.Factory.SpeedRuleAndRate      2 s measured plain rate feeds selection's speed rule during a moving flight with 0 holes
//   SCBridge.Planet.Factory.LaunchSettings        required launch CVars pass when present and refuse in one line when missing or too low
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Planet/SCPlanetFactory.h"
#include "Planet/SCPlanetLaunchSettings.h"
#include <cmath>

namespace
{
constexpr EAutomationTestFlags FactoryTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

class FFlatBounds final : public ISCPlanetBounds
{
public:
    bool Bound(const FSCPlanetNode&, FSCPlanetHeightBound& Out) const override
    {
        Out = {0.0, 0.0};
        return true;
    }
};

FSCPlanetBody SmallFactoryBody(uint8 LeafLevel = 4, double RadiusM = 10000.0)
{
    FSCPlanetBody B;
    B.RadiusM = RadiusM;
    B.CoarsestLevel = 0;
    B.LeafLevel = LeafLevel;
    B.PlainRateTilesPerSec = 30.0;
    B.FallbackBound = {-100.0, 100.0};
    return B;
}

/** Deterministic slow stand-in builder: simulates worker build durations, game-thread install ms, deferred proxy
 *  creation (N frames after RegisterComponent), page-budget refusals, one-build-per-step Nanite workers, and
 *  immediate early release ordering (component destroyed before mesh released). */
class FStandInPlanetBuilder final : public ISCPlanetTileBuilder
{
public:
    struct FPlainJob
    {
        FSCPlanetNode Node;
        double FinishAtS = 0.0;
        TUniqueFunction<void(FSCPlanetBuiltPayload&&)> OnDone;
    };

    struct FNaniteWorker
    {
        TUniqueFunction<bool()> StepFn;
        double NextReadyAtS = 0.0;
    };

    struct FCompState
    {
        FSCPlanetNode Node;
        uint64 MeshHandle = 0;
        ESCPlanetTileForm Form = ESCPlanetTileForm::Plain;
        int32 RegisterFrame = 0;
        bool bHasProxy = false;
    };

    struct FMeshState
    {
        FSCPlanetNode Node;
        ESCPlanetTileForm Form = ESCPlanetTileForm::Plain;
        uint32 Pages = 0;
        bool bReleased = false;
    };

    FFlatBounds FlatBounds;
    bool bSupportsNanite = true;
    bool bPipelinesWarm = true;
    double NowS = 0.0;
    int32 FrameIndex = 0;

    double PlainBuildDurationS = 0.02;
    double NaniteBuildDurationS = 0.18;
    double PlainInstallMs = 0.2;
    double NaniteInstallMs = 0.2;
    int32 ProxyDelayFrames = 0;
    uint32 PagesPerNaniteTile = 10;
    uint32 PagePoolLimit = 10000;

    /** Optional per-node install refusal predicate (returns true to refuse with PageBudgetRefused). */
    TFunction<bool(const FSCPlanetNode&, ESCPlanetTileForm)> RefuseInstallFilter;

    // Instrumentation
    TArray<FPlainJob> PendingPlainJobs;
    TArray<FNaniteWorker> ActiveNaniteWorkers;
    int32 MaxConcurrentNaniteWorkers = 0;
    int32 TotalNaniteStepsRun = 0;
    int32 TotalNaniteBuilds = 0;
    int32 MaxBuildsInSingleNaniteStep = 0;
    int32 CurrentStepBuilds = 0;
    TMap<FSCPlanetNode, int32> InstallAttempts;
    int32 DestroyBeforeReleaseViolations = 0;
    int32 ReleasedNaniteMeshes = 0;
    uint32 UsedPages = 0;

    uint64 NextHandle = 1;
    TMap<uint64, FMeshState> Meshes;
    TMap<uint64, FCompState> Components;

    const ISCPlanetBounds* Bounds() const override { return &FlatBounds; }
    bool SupportsNanite() const override { return bSupportsNanite; }
    bool ArePipelinesWarm() const override { return bPipelinesWarm; }

    void LaunchPlainBuild(const FSCPlanetNode& Node, TUniqueFunction<void(FSCPlanetBuiltPayload&&)>&& OnDone) override
    {
        PendingPlainJobs.Add({Node, NowS + PlainBuildDurationS, MoveTemp(OnDone)});
    }

    bool LaunchNaniteWorker(TUniqueFunction<bool()>&& Step) override
    {
        ActiveNaniteWorkers.Add({MoveTemp(Step), NowS + NaniteBuildDurationS});
        MaxConcurrentNaniteWorkers = FMath::Max(MaxConcurrentNaniteWorkers, ActiveNaniteWorkers.Num());
        return true;
    }

    FSCPlanetBuiltPayload BuildNaniteOnWorker(const FSCPlanetNode& Node) override
    {
        ++TotalNaniteBuilds;
        ++CurrentStepBuilds;
        MaxBuildsInSingleNaniteStep = FMath::Max(MaxBuildsInSingleNaniteStep, CurrentStepBuilds);
        FSCPlanetBuiltPayload P;
        P.Node = Node;
        P.Form = ESCPlanetTileForm::Nanite;
        P.HeightRange = {0.0, 0.0};
        P.WorkerBuildMs = NaniteBuildDurationS * 1000.0;
        P.EstimatedPages = PagesPerNaniteTile;
        P.Data = MakeShared<int32, ESPMode::ThreadSafe>(1);
        return P;
    }

    void CancelAndJoin() override
    {
        PendingPlainJobs.Reset();
        ActiveNaniteWorkers.Reset();
    }

    ESCPlanetInstallStatus InstallMesh(FSCPlanetBuiltPayload& Payload, uint64& OutMeshHandle,
                                       double& OutInstallMs, FString& OutError) override
    {
        ++InstallAttempts.FindOrAdd(Payload.Node);
        OutInstallMs = Payload.Form == ESCPlanetTileForm::Nanite ? NaniteInstallMs : PlainInstallMs;
        if (RefuseInstallFilter && RefuseInstallFilter(Payload.Node, Payload.Form))
        {
            OutError = TEXT("page budget refused (test filter)");
            return ESCPlanetInstallStatus::PageBudgetRefused;
        }
        if (Payload.Form == ESCPlanetTileForm::Nanite && UsedPages + PagesPerNaniteTile > PagePoolLimit)
        {
            OutError = TEXT("page budget full");
            return ESCPlanetInstallStatus::PageBudgetRefused;
        }
        const uint64 Handle = NextHandle++;
        FMeshState MS;
        MS.Node = Payload.Node;
        MS.Form = Payload.Form;
        MS.Pages = Payload.Form == ESCPlanetTileForm::Nanite ? PagesPerNaniteTile : 0;
        UsedPages += MS.Pages;
        Meshes.Add(Handle, MS);
        OutMeshHandle = Handle;
        return ESCPlanetInstallStatus::Installed;
    }

    uint64 RegisterTileComponent(const FSCPlanetNode& Node, uint64 MeshHandle, ESCPlanetTileForm Form) override
    {
        const uint64 Handle = NextHandle++;
        FCompState CS;
        CS.Node = Node;
        CS.MeshHandle = MeshHandle;
        CS.Form = Form;
        CS.RegisterFrame = FrameIndex;
        CS.bHasProxy = (ProxyDelayFrames == 0);
        Components.Add(Handle, CS);
        return Handle;
    }

    bool HasSceneProxy(uint64 ComponentHandle) const override
    {
        const FCompState* CS = Components.Find(ComponentHandle);
        return CS && CS->bHasProxy;
    }

    void DestroyTileComponent(uint64 ComponentHandle) override
    {
        Components.Remove(ComponentHandle);
    }

    void ReleaseMesh(uint64 MeshHandle, ESCPlanetTileForm Form) override
    {
        // Verify SCRuntimeMesh::Release contract: no living component may still reference this mesh.
        for (const TPair<uint64, FCompState>& Pair : Components)
        {
            if (Pair.Value.MeshHandle == MeshHandle) ++DestroyBeforeReleaseViolations;
        }
        if (FMeshState* MS = Meshes.Find(MeshHandle))
        {
            if (!MS->bReleased)
            {
                UsedPages -= MS->Pages;
                MS->bReleased = true;
                if (Form == ESCPlanetTileForm::Nanite) ++ReleasedNaniteMeshes;
            }
            Meshes.Remove(MeshHandle);
        }
    }

    uint32 UsedNanitePages() const override { return UsedPages; }

    /** Advance simulated wall clock by DtS, complete ready worker builds, and promote delayed proxies. */
    void AdvanceFrame(double DtS)
    {
        NowS += DtS;
        ++FrameIndex;

        for (TPair<uint64, FCompState>& Pair : Components)
        {
            if (!Pair.Value.bHasProxy && (FrameIndex - Pair.Value.RegisterFrame) >= ProxyDelayFrames)
            {
                Pair.Value.bHasProxy = true;
            }
        }

        // Complete due plain jobs.
        for (int32 I = PendingPlainJobs.Num() - 1; I >= 0; --I)
        {
            if (PendingPlainJobs[I].FinishAtS <= NowS + 1e-9)
            {
                FPlainJob Job = MoveTemp(PendingPlainJobs[I]);
                PendingPlainJobs.RemoveAtSwap(I, EAllowShrinking::No);
                FSCPlanetBuiltPayload P;
                P.Node = Job.Node;
                P.Form = ESCPlanetTileForm::Plain;
                P.HeightRange = {0.0, 0.0};
                P.WorkerBuildMs = PlainBuildDurationS * 1000.0;
                P.Data = MakeShared<int32, ESPMode::ThreadSafe>(1);
                Job.OnDone(MoveTemp(P));
            }
        }

        // Run due Nanite worker steps (each step does strictly ONE build, then reschedules if Step returns true).
        for (int32 I = ActiveNaniteWorkers.Num() - 1; I >= 0; --I)
        {
            if (ActiveNaniteWorkers[I].NextReadyAtS <= NowS + 1e-9)
            {
                CurrentStepBuilds = 0;
                ++TotalNaniteStepsRun;
                const bool bKeepGoing = ActiveNaniteWorkers[I].StepFn();
                if (bKeepGoing)
                {
                    ActiveNaniteWorkers[I].NextReadyAtS = NowS + NaniteBuildDurationS;
                }
                else
                {
                    ActiveNaniteWorkers.RemoveAtSwap(I, EAllowShrinking::No);
                }
            }
        }
    }

    bool IsNodeRegistered(const FSCPlanetNode& N) const
    {
        for (const TPair<uint64, FCompState>& Pair : Components)
            if (Pair.Value.Node == N) return true;
        return false;
    }

    int32 RegisteredChildCount(const FSCPlanetNode& Parent) const
    {
        int32 Count = 0;
        for (int32 Q = 0; Q < 4; ++Q)
            if (IsNodeRegistered(Parent.Child(Q))) ++Count;
        return Count;
    }

    bool AllChildrenHaveProxies(const FSCPlanetNode& Parent) const
    {
        for (int32 Q = 0; Q < 4; ++Q)
        {
            bool bFoundProxy = false;
            for (const TPair<uint64, FCompState>& Pair : Components)
            {
                if (Pair.Value.Node == Parent.Child(Q) && Pair.Value.bHasProxy)
                {
                    bFoundProxy = true;
                    break;
                }
            }
            if (!bFoundProxy) return false;
        }
        return true;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryProxySwapTest, "SCBridge.Planet.Factory.ProxyGatedSwap", FactoryTestFlags)
bool FSCPlanetFactoryProxySwapTest::RunTest(const FString&)
{
    FStandInPlanetBuilder Builder;
    Builder.bSupportsNanite = false;
    Builder.bPipelinesWarm = false;   // start with cold ground pipelines
    Builder.PlainBuildDurationS = 0.032; // slow stand-in plain builder
    Builder.ProxyDelayFrames = 2;     // proxies arrive 2 frames after RegisterComponent

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 4;
    Cfg.ColdStartPlainWorkers = 4;
    Cfg.InstallBudgetMs = 2.0;

    const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
    FSCPlanetFactory Factory(Body, Builder, Cfg);

    // Low over Face 0 (+X): wants root {0,0,0,0} refined to level 1 and level 2.
    const FVector CamPos(Body.RadiusM + 2000.0, 0.0, 0.0);

    // 1. While ground pipelines are cold, tiles build & install, but ZERO components register.
    for (int32 K = 0; K < 10; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
    }
    TestTrue(TEXT("tiles installed while waiting for warm pipelines"), Factory.Stats().TilesBuilt > 0);
    TestEqual(TEXT("zero components registered before ground pipelines are warm"), Builder.Components.Num(), 0);
    TestFalse(TEXT("factory not settled while pipelines cold"), Factory.IsSettled());

    // 2. Warm pipelines: verify parent {0,0,0,0} stays registered while its 4 children await proxies,
    //    and disappears in the EXACT frame all 4 children have proxies (with <= 3 frames of double drawing).
    Builder.bPipelinesWarm = true;
    const FSCPlanetNode Root0{0, 0, 0, 0};
    bool bSawOverlapWithParent = false;
    bool bParentRetiredOnExactProxyFrame = false;

    for (int32 K = 0; K < 80; ++K)
    {
        Builder.AdvanceFrame(0.016);
        const bool bParentBefore = Builder.IsNodeRegistered(Root0);
        const int32 ChildrenBefore = Builder.RegisteredChildCount(Root0);
        const bool bAllFourProxiesBefore = (ChildrenBefore == 4) && Builder.AllChildrenHaveProxies(Root0);

        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);

        const bool bParentAfter = Builder.IsNodeRegistered(Root0);
        const int32 ChildrenAfter = Builder.RegisteredChildCount(Root0);

        if (bParentAfter && ChildrenAfter == 4)
        {
            bSawOverlapWithParent = true;
            // While parent is still drawn alongside its 4 children, not all 4 children may already have proxies.
            TestFalse(TEXT("parent not kept once all 4 children have proxies"), Builder.AllChildrenHaveProxies(Root0));
        }
        if (bParentBefore && bAllFourProxiesBefore && !bParentAfter && ChildrenAfter == 4)
        {
            bParentRetiredOnExactProxyFrame = true;
        }
        if (Factory.IsSettled()) break;
    }

    const FSCPlanetFactoryStats St = Factory.Stats();
    TestTrue(TEXT("factory settled cleanly"), Factory.IsSettled());
    TestTrue(TEXT("saw 4 children registered alongside parent while waiting for proxies"), bSawOverlapWithParent);
    TestTrue(TEXT("parent went in the exact frame all four children had proxies"), bParentRetiredOnExactProxyFrame);
    TestEqual(TEXT("exact 2-frame proxy delay -> max double-draw frames == 2"), St.MaxDoubleDrawFrames, 2);
    TestTrue(TEXT("double-draw frames <= 3"), St.MaxDoubleDrawFrames <= 3);
    TestEqual(TEXT("zero holes seen"), St.HolesSeen, int64(0));
    TestEqual(TEXT("zero 2:1 level jump violations"), St.LevelJumpViolations, int64(0));

    Factory.Shutdown();
    TestEqual(TEXT("zero components left after shutdown"), Builder.Components.Num(), 0);
    TestEqual(TEXT("zero meshes left after shutdown"), Builder.Meshes.Num(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryNeighborGuardTest, "SCBridge.Planet.Factory.NeighborGuard", FactoryTestFlags)
bool FSCPlanetFactoryNeighborGuardTest::RunTest(const FString&)
{
    FStandInPlanetBuilder Builder;
    Builder.bSupportsNanite = false;
    Builder.PlainBuildDurationS = 0.016;
    Builder.ProxyDelayFrames = 1;

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 8;
    Cfg.ColdStartPlainWorkers = 8;
    Cfg.InstallBudgetMs = 4.0;

    // Camera near the Face 0 (+X) / Face 2 (+Y) shared edge so level 2 wants to refine beside Face 2's level 0 root.
    const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 3, 10000.0);
    FSCPlanetFactory Factory(Body, Builder, Cfg);
    const FVector CamPos = SCPlanetLattice::DirectionUV(0, 0.92, 0.0) * (Body.RadiusM + 1200.0);

    // Hold Face 2's level-1 children back by refusing their installs while Face 0 builds level 1 & level 2.
    bool bBlockFace2Level1 = true;
    Builder.RefuseInstallFilter = [&bBlockFace2Level1](const FSCPlanetNode& N, ESCPlanetTileForm) {
        return bBlockFace2Level1 && N.Face == 2 && N.Level >= 1;
    };

    for (int32 K = 0; K < 30; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
    }

    // While Face 2 is still drawn at level 0, NO Face 0 tile touching Face 2's edge (u = +1 -> I == (1<<Level)-1)
    // may refine to level 2 (that would create a 2 -> 0 jump across the face edge).
    TArray<FSCPlanetDrawnTile> DrawnWhileBlocked;
    Factory.GetDrawnTiles(DrawnWhileBlocked);
    bool bFace2AtLevel0 = false;
    for (const FSCPlanetDrawnTile& T : DrawnWhileBlocked)
    {
        if (T.Node.Face == 2 && T.Node.Level == 0) bFace2AtLevel0 = true;
        if (T.Node.Face == 0 && T.Node.Level >= 2)
        {
            const uint32 MaxI = (1u << T.Node.Level) - 1u;
            TestFalse(TEXT("Face 0 edge children wait while Face 2 neighbour is coarser (level 0)"), T.Node.I == MaxI);
        }
    }
    TestTrue(TEXT("Face 2 root drawn at level 0 while blocked"), bFace2AtLevel0);
    TestEqual(TEXT("zero 2:1 level jump violations while neighbour held coarse"), Factory.Stats().LevelJumpViolations, int64(0));
    TestEqual(TEXT("zero holes while neighbour held coarse"), Factory.Stats().HolesSeen, int64(0));

    // Unblock Face 2 and advance past the 1 s retry delay: everything refines and settles cleanly.
    bBlockFace2Level1 = false;
    for (int32 K = 0; K < 120; ++K)
    {
        Builder.AdvanceFrame(0.02);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.02);
        if (Factory.IsSettled()) break;
    }

    TestTrue(TEXT("factory settles once neighbour refines"), Factory.IsSettled());
    TestEqual(TEXT("zero 2:1 violations after settling"), Factory.Stats().LevelJumpViolations, int64(0));
    TestEqual(TEXT("zero holes after settling"), Factory.Stats().HolesSeen, int64(0));
    Factory.Shutdown();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryInstallBudgetRefusalTest, "SCBridge.Planet.Factory.InstallBudgetRefusal", FactoryTestFlags)
bool FSCPlanetFactoryInstallBudgetRefusalTest::RunTest(const FString&)
{
    // Part A: 2 ms game-thread install budget installs only what fits in 2 ms per tick (not a fixed count of 8).
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = false;
        Builder.PlainBuildDurationS = 0.01;
        Builder.PlainInstallMs = 0.75; // 3 tiles = 2.25 ms -> stops after 3 tiles per frame, never 8!
        Builder.ProxyDelayFrames = 0;

        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 16;
        Cfg.ColdStartPlainWorkers = 16;
        Cfg.InstallBudgetMs = 2.0;

        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        const FVector CamPos(Body.RadiusM + 2000.0, 0.0, 0.0);

        // Tick 1 launches workers (up to 16), Tick 2 harvests all 16 completed plain builds and runs 1 install budget tick.
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);

        const FSCPlanetFactoryStats Mid = Factory.Stats();
        TestEqual(TEXT("2 ms budget at 0.75 ms/tile installs 3 tiles in one tick (not 8)"), int32(Mid.TilesInstalledPlain), 3);
        TestTrue(TEXT("remaining completed tiles stay queued for subsequent frames"), Mid.PlainPendingInstall > 0);
        TestNearlyEqual(TEXT("gt_ms_per_tile reports 0.75 ms"), Mid.GtMsPerTile, 0.75, 1e-4);
        Factory.Shutdown();
    }

    // Part B: page-budget refusal keeps the parent drawn, does NOT retry on the next frame, and retries after 1 s.
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = false;
        Builder.PlainBuildDurationS = 0.01;
        Builder.PlainInstallMs = 0.2;
        Builder.ProxyDelayFrames = 0;

        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 4;
        Cfg.ColdStartPlainWorkers = 4;
        Cfg.InstallBudgetMs = 2.0;
        Cfg.PageBudgetRetryDelayS = 1.0;

        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 1, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        const FVector CamPos(Body.RadiusM + 3000.0, 0.0, 0.0);

        const FSCPlanetNode RefusedChild{0, 1, 0, 0};
        const FSCPlanetNode ParentRoot{0, 0, 0, 0};
        bool bRefuse = true;
        Builder.RefuseInstallFilter = [&bRefuse, RefusedChild](const FSCPlanetNode& N, ESCPlanetTileForm) {
            return bRefuse && N == RefusedChild;
        };

        // Run until ParentRoot is drawn and RefusedChild has suffered its first page-budget refusal.
        for (int32 K = 0; K < 30; ++K)
        {
            Builder.AdvanceFrame(0.016);
            Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
            if (Builder.InstallAttempts.FindRef(RefusedChild) >= 1) break;
        }
        TestEqual(TEXT("RefusedChild tried once and refused"), Builder.InstallAttempts.FindRef(RefusedChild), 1);
        TestTrue(TEXT("parent stays drawn while child install is refused"), Builder.IsNodeRegistered(ParentRoot));
        TestEqual(TEXT("zero holes while child refused"), Factory.Stats().HolesSeen, int64(0));
        TestTrue(TEXT("refusal counted in stats"), Factory.Stats().InstallRefusals >= 1);

        // Next frame (0.016 s later) and 0.5 s later: MUST NOT retry yet!
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
        TestEqual(TEXT("refused install is NOT retried on the next frame"), Builder.InstallAttempts.FindRef(RefusedChild), 1);

        for (int32 K = 0; K < 30; ++K)
        {
            Builder.AdvanceFrame(0.016);
            Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
        }
        TestEqual(TEXT("refused install still waiting before 1 s expires"), Builder.InstallAttempts.FindRef(RefusedChild), 1);
        TestTrue(TEXT("parent still drawn before 1 s retry"), Builder.IsNodeRegistered(ParentRoot));

        // Open page budget and advance past 1.0 s: retries, installs, swaps cleanly!
        bRefuse = false;
        for (int32 K = 0; K < 40; ++K)
        {
            Builder.AdvanceFrame(0.02);
            Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.02);
            if (Factory.IsSettled()) break;
        }
        TestTrue(TEXT("settled after 1 s retry succeeds"), Factory.IsSettled());
        TestEqual(TEXT("RefusedChild retried once after 1 s and succeeded"), Builder.InstallAttempts.FindRef(RefusedChild), 2);
        TestFalse(TEXT("parent retired after 4 children installed"), Builder.IsNodeRegistered(ParentRoot));
        TestEqual(TEXT("zero holes across refusal and recovery"), Factory.Stats().HolesSeen, int64(0));
        Factory.Shutdown();
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryNaniteQueueTest, "SCBridge.Planet.Factory.NaniteQueueAndRelease", FactoryTestFlags)
bool FSCPlanetFactoryNaniteQueueTest::RunTest(const FString&)
{
    // 1. Expected-life gate math: at 300 m/s on a 1,000 km body, a 192 m finest tile right under/behind the camera
    //    lives < 2 s (rejected), while a 6,144 m coarse side tile lives > 30 s (accepted), and v=0 has infinite life.
    {
        FSCPlanetBody Big;
        Big.RadiusM = 1000000.0;
        Big.LeafLevel = 15;
        Big.CoarsestLevel = 0;
        const FVector CamPos(Big.RadiusM + 200.0, 0.0, 0.0);
        const FVector Vel300(0.0, 300.0, 0.0);
        const FSCPlanetNode UnderCam = SCPlanetLattice::DirectionToNode(FVector(1.0, 0.0, 0.0), 13);
        const double LifeUnder = SCPlanetFactoryUtil::ExpectedTileLifeS(Big, UnderCam, 13, CamPos, Vel300, {0.0, 0.0});
        TestTrue(FString::Printf(TEXT("192 m tile directly under 300 m/s camera lives %.2f s (< 2.5 s)"), LifeUnder),
                 LifeUnder > 1.0 && LifeUnder < 2.5);

        const double LifeRest = SCPlanetFactoryUtil::ExpectedTileLifeS(Big, UnderCam, 13, CamPos, FVector::ZeroVector, {0.0, 0.0});
        TestTrue(TEXT("at rest, expected life is infinite"), !FMath::IsFinite(LifeRest));

        const FSCPlanetNode CoarseSide = SCPlanetLattice::DirectionToNode(FVector(1.0, 0.0, 0.015).GetSafeNormal(), 8);
        const double LifeCoarse = SCPlanetFactoryUtil::ExpectedTileLifeS(Big, CoarseSide, 13, CamPos, Vel300, {0.0, 0.0});
        TestTrue(FString::Printf(TEXT("6 km coarse side tile at 300 m/s lives %.1f s (> 20 s)"), LifeCoarse), LifeCoarse > 20.0);
    }

    // 2. Nanite queue with settable worker count (2), 1 build per step, proxy-gated Nanite->Plain swap,
    //    unwanted entry drop on camera jump, and immediate early release (component destroyed before ReleaseMesh).
    FStandInPlanetBuilder Builder;
    Builder.bSupportsNanite = true;
    Builder.PlainBuildDurationS = 0.01;
    Builder.NaniteBuildDurationS = 0.18;
    Builder.ProxyDelayFrames = 2;
    Builder.PagesPerNaniteTile = 10;

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 4;
    Cfg.ColdStartPlainWorkers = 4;
    Cfg.NaniteWorkers = 2; // settable worker count
    Cfg.InstallBudgetMs = 2.0;

    const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
    FSCPlanetFactory Factory(Body, Builder, Cfg);
    const FVector CamPosA(Body.RadiusM + 2000.0, 0.0, 0.0);

    // Settle plain tiles first at rest (v = 0 -> all drawn plain tiles qualify for Nanite).
    for (int32 K = 0; K < 40; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPosA, FVector::ZeroVector, Builder.NowS, 0.016);
        if (Factory.IsSettled()) break;
    }
    TestTrue(TEXT("plain tiles settled"), Factory.IsSettled());
    const int32 WantedCount = Factory.Stats().TilesWanted;
    TestTrue(TEXT("Nanite queue filled for stationary plain tiles"),
             Factory.Stats().NaniteQueued + Factory.Stats().NaniteInFlight > 0);
    TestTrue(TEXT("worker count respected (<= 2)"), Builder.MaxConcurrentNaniteWorkers <= 2);

    // Advance enough for a few Nanite tiles to finish and upgrade via proxy swap, while most are still queued.
    for (int32 K = 0; K < 35; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPosA, FVector::ZeroVector, Builder.NowS, 0.016);
    }
    const FSCPlanetFactoryStats MidSt = Factory.Stats();
    TestTrue(TEXT("at least 2 Nanite tiles upgraded"), MidSt.TilesDrawnNanite >= 2);
    TestTrue(TEXT("still queued Nanite tiles remaining before jump"), MidSt.NaniteQueued > 0);
    TestEqual(TEXT("strictly 1 build per Nanite Launch step"), Builder.MaxBuildsInSingleNaniteStep, 1);
    TestEqual(TEXT("Nanite worker count hit configured limit of 2"), Builder.MaxConcurrentNaniteWorkers, 2);
    TestTrue(TEXT("Nanite pages held > 0"), Builder.UsedNanitePages() >= uint32(MidSt.TilesDrawnNanite) * 10u);
    TestTrue(TEXT("double-draw frames <= 3 during Nanite upgrade swap"), MidSt.MaxDoubleDrawFrames <= 3);

    // Jump camera to the antipode (-X): Face 0 tiles are dropped (early release!) and queued Nanite entries dropped!
    const uint32 PagesBeforeJump = Builder.UsedNanitePages();
    const int32 ReleasedBeforeJump = Builder.ReleasedNaniteMeshes;
    const FVector CamPosAntipode(-(Body.RadiusM + 2000.0), 0.0, 0.0);
    Factory.NoteTeleport();
    Builder.AdvanceFrame(0.016);
    Factory.Step(CamPosAntipode, FVector::ZeroVector, Builder.NowS, 0.016);

    const FSCPlanetFactoryStats AfterJump = Factory.Stats();
    TestTrue(TEXT("unwanted Nanite queue entries dropped immediately on jump"), AfterJump.NaniteDroppedUnwanted > 0);
    TestTrue(TEXT("retired Nanite meshes released immediately (early release)"),
             Builder.ReleasedNaniteMeshes > ReleasedBeforeJump && Builder.UsedNanitePages() < PagesBeforeJump);
    TestEqual(TEXT("every ReleaseMesh happened strictly after DestroyTileComponent"), Builder.DestroyBeforeReleaseViolations, 0);

    // Raise worker count to 4 and finish upgrading the antipode view to Nanite.
    Factory.SetNaniteWorkerCount(4);
    for (int32 K = 0; K < 250; ++K)
    {
        Builder.AdvanceFrame(0.05);
        Factory.Step(CamPosAntipode, FVector::ZeroVector, Builder.NowS, 0.05);
        if (Factory.IsSettled() && !Factory.HasPendingNaniteWork()) break;
    }
    const FSCPlanetFactoryStats FinalSt = Factory.Stats();
    TestEqual(TEXT("all wanted tiles upgraded to Nanite at rest"), FinalSt.TilesDrawnNanite, FinalSt.TilesWanted);
    TestEqual(TEXT("plain share == 0 once fully upgraded to Nanite"), FinalSt.TilesDrawnPlain, 0);
    TestTrue(TEXT("raising Nanite worker count to 4 actually used > 2 workers"), Builder.MaxConcurrentNaniteWorkers > 2 && Builder.MaxConcurrentNaniteWorkers <= 4);
    TestEqual(TEXT("strictly 1 build per step throughout"), Builder.MaxBuildsInSingleNaniteStep, 1);

    Factory.Shutdown();
    TestEqual(TEXT("0 Nanite pages leaked after Shutdown"), Builder.UsedNanitePages(), 0u);
    TestEqual(TEXT("0 component-before-release violations"), Builder.DestroyBeforeReleaseViolations, 0);
    (void)WantedCount;
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactorySpeedRuleTest, "SCBridge.Planet.Factory.SpeedRuleAndRate", FactoryTestFlags)
bool FSCPlanetFactorySpeedRuleTest::RunTest(const FString&)
{
    // Slow stand-in plain builder: 1 worker taking 0.10 s/tile -> true plain rate ~10 tiles/s over 2 s.
    // On a 1,000 km body at 300 m/s, N=30 allows level 13, whereas N=10 caps to level 11 (K=1.5: 4*4*300/10 = 480 m -> level 11 ~767 m).
    FStandInPlanetBuilder Builder;
    Builder.bSupportsNanite = false;
    Builder.PlainBuildDurationS = 0.10;
    Builder.PlainInstallMs = 0.15;
    Builder.ProxyDelayFrames = 0;

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 1;
    Cfg.ColdStartPlainWorkers = 1;
    Cfg.InstallBudgetMs = 2.0;
    Cfg.RateWindowS = 2.0;
    Cfg.DefaultPlainRateTilesPerSec = 30.0;

    FSCPlanetBody Body;
    Body.RadiusM = 1000000.0;
    Body.CoarsestLevel = 0;
    Body.LeafLevel = 15;
    Body.FallbackBound = {-1000.0, 1000.0};

    FSCPlanetFactory Factory(Body, Builder, Cfg);

    // First settle high enough that initial roots cover the planet quickly (at 200 m, cold start with 1 slow worker
    // builds roots first, then refines smoothly).
    const double R = Body.RadiusM + 200.0;
    double LonRad = 0.0;
    const double SpeedMps = 300.0;
    const double AngularRate = SpeedMps / R;

    // Warm up for 4 s at 300 m/s (250 frames at 16 ms) so the 2 s rate window fills with ~20 completions (~10 tiles/s).
    for (int32 K = 0; K < 250; ++K)
    {
        const double Dt = 0.016;
        Builder.AdvanceFrame(Dt);
        LonRad += AngularRate * Dt;
        const FVector Pos(R * std::cos(LonRad), -R * std::sin(LonRad), 0.0);
        const FVector Vel(-SpeedMps * std::sin(LonRad), -SpeedMps * std::cos(LonRad), 0.0);
        Factory.Step(Pos, Vel, Builder.NowS, Dt);
    }

    const FSCPlanetFactoryStats St = Factory.Stats();
    TestTrue(FString::Printf(TEXT("measured 2 s plain rate %.2f tiles/s is near 10/s (between 7 and 14)"), St.PlainRateTilesPerSec),
             St.PlainRateTilesPerSec >= 7.0 && St.PlainRateTilesPerSec <= 14.0);
    TestNearlyEqual(TEXT("camera speed reported as 300 m/s"), St.CameraSpeedMps, 300.0, 1.0);
    // With N ~ 10 and v = 300 m/s, speed rule must cap FinestAllowedLevel strictly below N=30's level 13 (expect 11).
    TestTrue(FString::Printf(TEXT("speed rule capped FinestAllowedLevel=%u < 13 for slow 10/s builder"), St.FinestAllowedLevel),
             St.FinestAllowedLevel <= 11);
    TestTrue(TEXT("planet covered during flight"), St.bCoveredOnce);
    TestEqual(TEXT("zero holes during moving flight"), St.HolesSeen, int64(0));
    TestEqual(TEXT("zero 2:1 level violations during moving flight"), St.LevelJumpViolations, int64(0));

    Factory.Shutdown();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetLaunchSettingsTest, "SCBridge.Planet.Factory.LaunchSettings", FactoryTestFlags)
bool FSCPlanetLaunchSettingsTest::RunTest(const FString&)
{
    TMap<FString, int32> Vars;
    auto Reader = [&Vars](const TCHAR* Name, int32& Out) -> bool {
        if (const int32* Found = Vars.Find(Name))
        {
            Out = *Found;
            return true;
        }
        return false;
    };

    // 1. All missing -> refused in one single line naming all three CVars and -ini.
    FString Err;
    FSCPlanetLaunchSettingsSnapshot Snap;
    TestFalse(TEXT("all missing refused"), SCPlanetLaunchSettings::CheckWithReader(Reader, Err, &Snap));
    TestFalse(TEXT("snapshot ok=false"), Snap.bOk);
    TestTrue(TEXT("refusal is single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));
    TestTrue(TEXT("refusal names NumInitialRootPages"), Err.Contains(TEXT("r.Nanite.Streaming.NumInitialRootPages")));
    TestTrue(TEXT("refusal names MaxNodes"), Err.Contains(TEXT("r.Nanite.MaxNodes")));
    TestTrue(TEXT("refusal names MaxPhysicalPages"), Err.Contains(TEXT("r.Shadow.Virtual.MaxPhysicalPages")));
    TestTrue(TEXT("refusal includes -ini hint"), Err.Contains(TEXT("-ini:Engine:")));

    // 2. Engine defaults (too low) -> refused in one line.
    Vars.Add(TEXT("r.Nanite.Streaming.NumInitialRootPages"), 2048);
    Vars.Add(TEXT("r.Nanite.MaxNodes"), 2097152);
    Vars.Add(TEXT("r.Shadow.Virtual.MaxPhysicalPages"), 2048);
    TestFalse(TEXT("engine defaults refused"), SCPlanetLaunchSettings::CheckWithReader(Reader, Err, &Snap));
    TestEqual(TEXT("snapshot read back 2048 root pages"), Snap.InitialRootPages, 2048);
    TestTrue(TEXT("default refusal is single line"), !Err.IsEmpty() && !Err.Contains(TEXT("\n")));

    // 3. One missing/low at a time -> refused.
    Vars[TEXT("r.Nanite.Streaming.NumInitialRootPages")] = 8192;
    Vars[TEXT("r.Nanite.MaxNodes")] = 4194304;
    TestFalse(TEXT("low shadow pages refused"), SCPlanetLaunchSettings::CheckWithReader(Reader, Err, &Snap));
    TestTrue(TEXT("only shadow pages named"), Err.Contains(TEXT("r.Shadow.Virtual.MaxPhysicalPages")) && !Err.Contains(TEXT("MaxNodes=2097152")));

    // 4. All three at or above required minimums -> accepted.
    Vars[TEXT("r.Shadow.Virtual.MaxPhysicalPages")] = 8192;
    Vars.Add(TEXT("r.Shadow.Virtual.Clipmap.LastLevel"), 25);
    TestTrue(TEXT("valid launch settings accepted"), SCPlanetLaunchSettings::CheckWithReader(Reader, Err, &Snap));
    TestTrue(TEXT("snapshot ok=true"), Snap.bOk);
    TestTrue(TEXT("empty error on success"), Err.IsEmpty());
    TestEqual(TEXT("read back root pages"), Snap.InitialRootPages, 8192);
    TestEqual(TEXT("read back max nodes"), Snap.MaxNodes, 4194304);
    TestEqual(TEXT("read back shadow pages"), Snap.MaxShadowPhysicalPages, 8192);
    TestEqual(TEXT("read back clipmap last level"), Snap.ShadowClipmapLastLevel, 25);
    return !HasAnyErrors();
}
#endif
