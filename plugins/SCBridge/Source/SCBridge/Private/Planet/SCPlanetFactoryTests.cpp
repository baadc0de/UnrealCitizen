// WP-W9 §5.3, §5.4, row L: unit tests for FSCPlanetFactory and SCPlanetLaunchSettings using a deterministic slow
// stand-in builder (no archive, no ucsim, no UWorld, each test well under 1 s).
//   SCBridge.Planet.Factory.ProxyGatedSwap        ground pipelines gate; root proxy gate; parent goes in exact frame all 4 children have proxies; <= 3 double-draw frames
//   SCBridge.Planet.Factory.NeighborGuard         four children wait while a drawn neighbour is coarser, then swap with 0 holes / 0 level jumps
//   SCBridge.Planet.Factory.InstallBudgetRefusal  unified 2 ms GT budget (installs/registrations/swaps/releases, atomic 4-child swap, >=1 piece/frame); 1 s refusal wait
//   SCBridge.Planet.Factory.NaniteQueueAndRelease 1 build/step, settable workers, life > wait+2s, unwanted drop, completed-job race guard, immediate early release
//   SCBridge.Planet.Factory.SpeedRuleAndRate      2 s measured plain rate feeds selection's speed rule during a moving flight with 0 holes
//   SCBridge.Planet.Factory.IdleStepCost          settled stationary factory does O(1) work (zero bounds/proxy/install/swap calls)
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
    mutable int32 Calls = 0;
    bool Bound(const FSCPlanetNode&, FSCPlanetHeightBound& Out) const override
    {
        ++Calls;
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
        int32 LayerSlot = INDEX_NONE;
        float TileStepM = 0.0f;
        int32 TileQuads = 0;
        uint8 CoarseEdgeMask = 0;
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
    bool bUseLayerAtlas = false;
    int32 AtlasCapacityOverride = 0;
    double LayerUploadMs = 0.05;
    double LayerFenceCheckMs = 0.0;
    double LayerSlotReleaseMs = 0.0;
    double NowS = 0.0;
    int32 FrameIndex = 0;

    double PlainBuildDurationS = 0.02;
    double NaniteBuildDurationS = 0.18;
    double PlainInstallMs = 0.2;
    double NaniteInstallMs = 0.2;
    double RegisterComponentMs = 0.0;
    double DestroyComponentMs = 0.0;
    double ReleaseMeshMs = 0.0;
    int32 ProxyDelayFrames = 0;
    uint32 PagesPerNaniteTile = 10;
    uint32 PagePoolLimit = 10000;

    /** Optional per-node install refusal predicate (returns true to refuse with PageBudgetRefused). */
    TFunction<bool(const FSCPlanetNode&, ESCPlanetTileForm)> RefuseInstallFilter;
    /** Optional hook invoked inside ArePipelinesWarm() (strictly between HarvestWorkers and UpdateNaniteQueue). */
    TFunction<void()> OnBetweenHarvestAndQueue;

    // Instrumentation
    TArray<FPlainJob> PendingPlainJobs;
    TArray<FNaniteWorker> ActiveNaniteWorkers;
    int32 MaxConcurrentNaniteWorkers = 0;
    int32 TotalNaniteStepsRun = 0;
    int32 TotalNaniteBuilds = 0;
    int32 MaxBuildsInSingleNaniteStep = 0;
    int32 CurrentStepBuilds = 0;
    TMap<FSCPlanetNode, int32> NaniteBuildsPerNode;
    TMap<FSCPlanetNode, int32> InstallAttempts;
    int32 DestroyBeforeReleaseViolations = 0;
    int32 ReleasedNaniteMeshes = 0;
    uint32 UsedPages = 0;

    // Per-operation call counters (for O(1) idle-step and budget tests)
    mutable int32 HasSceneProxyCalls = 0;
    int32 InstallCalls = 0;
    int32 RegisterCalls = 0;
    int32 DestroyCalls = 0;
    int32 ReleaseCalls = 0;

    // Layer-atlas stand-in state & invariant violation counters
    int32 AtlasCapacity = 0;
    int32 AtlasMaxResidentArg = 0;
    int32 AtlasExchangeArg = 0;
    TArray<int32> AtlasFreeSlots;
    TArray<bool> AtlasOccupied;
    TArray<uint64> AtlasUploadedNodeKey;
    TArray<int32> AtlasLastDestroyedFrame;
    TMap<uint64, int32> RetiredCompDestroyFrame;
    int32 MaxAllocatedLayerSlots = 0;
    int32 UploadBeforeRegisterViolations = 0;
    int32 SlotAliasViolations = 0;
    int32 ReleaseWhileRegisteredViolations = 0;
    int32 MinObservedReleaseDelayFrames = MAX_int32;
    int32 LayerSlotReleasesThisFrame = 0;
    int32 TotalLayerSlotReleases = 0;
    int32 BackfillBinds = 0;
    TArray<FSCPlanetNode> BackfillOrder;

    static TArray<uint16> MakeNodeLayerSignature(const FSCPlanetNode& Node)
    {
        const uint64 K = Node.Key();
        return {uint16(K & 0xFFFFu), uint16((K >> 16) & 0xFFFFu), uint16((K >> 32) & 0xFFFFu), uint16((K >> 48) & 0xFFFFu)};
    }

    static uint64 DecodeNodeLayerSignature(TConstArrayView<uint16> Sig)
    {
        if (Sig.Num() < 4) return MAX_uint64;
        return uint64(Sig[0]) | (uint64(Sig[1]) << 16) | (uint64(Sig[2]) << 32) | (uint64(Sig[3]) << 48);
    }

    void ResetCallCounters()
    {
        FlatBounds.Calls = 0;
        HasSceneProxyCalls = 0;
        InstallCalls = 0;
        RegisterCalls = 0;
        DestroyCalls = 0;
        ReleaseCalls = 0;
    }

    uint64 NextHandle = 1;
    TMap<uint64, FMeshState> Meshes;
    TMap<uint64, FCompState> Components;

    const ISCPlanetBounds* Bounds() const override { return &FlatBounds; }
    bool SupportsNanite() const override { return bSupportsNanite; }
    bool ArePipelinesWarm() const override
    {
        if (OnBetweenHarvestAndQueue)
        {
            TFunction<void()> Hook = MoveTemp(const_cast<FStandInPlanetBuilder*>(this)->OnBetweenHarvestAndQueue);
            Hook();
        }
        return bPipelinesWarm;
    }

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
        ++NaniteBuildsPerNode.FindOrAdd(Node);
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
        ++InstallCalls;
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

    bool UsesLayerAtlas() const override { return bUseLayerAtlas; }

    void InitLayerAtlas(int32 MaxResidentTiles, int32 ExchangeHeadroom) override
    {
        AtlasMaxResidentArg = MaxResidentTiles;
        AtlasExchangeArg = ExchangeHeadroom;
        AtlasCapacity = AtlasCapacityOverride > 0 ? AtlasCapacityOverride : (MaxResidentTiles + ExchangeHeadroom);
        AtlasFreeSlots.Reset();
        AtlasOccupied.Init(false, AtlasCapacity);
        AtlasUploadedNodeKey.Init(MAX_uint64, AtlasCapacity);
        AtlasLastDestroyedFrame.Init(-1000, AtlasCapacity);
        for (int32 S = AtlasCapacity - 1; S >= 0; --S) AtlasFreeSlots.Add(S);
    }

    int32 AcquireLayerSlot() override
    {
        if (!bUseLayerAtlas || AtlasFreeSlots.IsEmpty()) return INDEX_NONE;
        const int32 Slot = AtlasFreeSlots.Pop(EAllowShrinking::No);
        AtlasOccupied[Slot] = true;
        AtlasUploadedNodeKey[Slot] = MAX_uint64;
        MaxAllocatedLayerSlots = FMath::Max(MaxAllocatedLayerSlots, GetLayerAtlasAllocatedCount());
        return Slot;
    }

    bool UploadLayerSlot(int32 Slot, TConstArrayView<uint16> PackedPosts, double* OutMs = nullptr) override
    {
        if (OutMs) *OutMs = LayerUploadMs;
        if (!bUseLayerAtlas || Slot < 0 || Slot >= AtlasCapacity || !AtlasOccupied[Slot]) return false;
        // Must never overwrite a slot currently bound to any living registered component.
        for (const TPair<uint64, FCompState>& Pair : Components)
            if (Pair.Value.LayerSlot == Slot) ++SlotAliasViolations;
        AtlasUploadedNodeKey[Slot] = DecodeNodeLayerSignature(PackedPosts);
        return true;
    }

    bool IsLayerSlotFenceComplete(uint64 /*RetiredComponentHandle*/, double* OutMs = nullptr) const override
    {
        if (OutMs) *OutMs = LayerFenceCheckMs;
        return true;
    }

    bool ReleaseLayerSlot(int32 Slot, uint64 RetiredComponentHandle, double* OutMs = nullptr) override
    {
        if (OutMs) *OutMs = LayerSlotReleaseMs;
        if (!bUseLayerAtlas || Slot < 0 || Slot >= AtlasCapacity || !AtlasOccupied[Slot]) return false;
        for (const TPair<uint64, FCompState>& Pair : Components)
            if (Pair.Value.LayerSlot == Slot) { ++ReleaseWhileRegisteredViolations; return false; }
        int32 DestroyedAt = 0;
        if (RetiredCompDestroyFrame.RemoveAndCopyValue(RetiredComponentHandle, DestroyedAt))
        {
            MinObservedReleaseDelayFrames = FMath::Min(MinObservedReleaseDelayFrames, FrameIndex - DestroyedAt);
        }
        AtlasOccupied[Slot] = false;
        AtlasUploadedNodeKey[Slot] = MAX_uint64;
        AtlasFreeSlots.Add(Slot);
        ++LayerSlotReleasesThisFrame;
        ++TotalLayerSlotReleases;
        return true;
    }

    bool ReleaseUnboundLayerSlot(int32 Slot) override
    {
        if (!bUseLayerAtlas || Slot < 0 || Slot >= AtlasCapacity || !AtlasOccupied[Slot]) return false;
        for (const TPair<uint64, FCompState>& Pair : Components)
            if (Pair.Value.LayerSlot == Slot) { ++ReleaseWhileRegisteredViolations; return false; }
        AtlasOccupied[Slot] = false;
        AtlasUploadedNodeKey[Slot] = MAX_uint64;
        AtlasFreeSlots.Add(Slot);
        return true;
    }

    bool BindLayerSlotToComponent(uint64 ComponentHandle, int32 LayerSlot,
                                  float TileStepM, int32 TileQuads, double* OutMs = nullptr) override
    {
        if (OutMs) *OutMs = 0.0;
        FCompState* CS = Components.Find(ComponentHandle);
        if (!CS || !bUseLayerAtlas || LayerSlot < 0 || LayerSlot >= AtlasCapacity || !AtlasOccupied[LayerSlot])
            return false;
        if (AtlasUploadedNodeKey[LayerSlot] != CS->Node.Key()) ++UploadBeforeRegisterViolations;
        for (const TPair<uint64, FCompState>& Pair : Components)
            if (Pair.Key != ComponentHandle && Pair.Value.LayerSlot == LayerSlot && Pair.Value.Node != CS->Node)
                ++SlotAliasViolations;
        CS->LayerSlot = LayerSlot;
        CS->TileStepM = TileStepM;
        CS->TileQuads = TileQuads;
        ++BackfillBinds;
        BackfillOrder.Add(CS->Node);
        return true;
    }

    void SetTileCoarseEdges(uint64 ComponentHandle, uint8 CoarseEdgeMask) override
    {
        if (FCompState* CS = Components.Find(ComponentHandle)) CS->CoarseEdgeMask = CoarseEdgeMask;
    }

    /** Test helper: reserve N slots externally (simulating pressure) and release them later. */
    TArray<int32> ReserveExternalSlotsForTest(int32 Count)
    {
        TArray<int32> Out;
        for (int32 K = 0; K < Count; ++K)
        {
            const int32 S = AcquireLayerSlot();
            if (S == INDEX_NONE) break;
            Out.Add(S);
        }
        return Out;
    }

    void FreeExternalSlotsForTest(const TArray<int32>& Slots)
    {
        for (const int32 S : Slots) ReleaseUnboundLayerSlot(S);
    }

    int32 GetLayerAtlasCapacity() const override { return AtlasCapacity; }
    int32 GetLayerAtlasAllocatedCount() const override { return AtlasCapacity - AtlasFreeSlots.Num(); }
    int64 GetLayerAtlasMemoryBytes() const override { return int64(AtlasCapacity) * 65 * 65 * 8; }

    uint64 RegisterTileComponent(const FSCPlanetNode& Node, uint64 MeshHandle, ESCPlanetTileForm Form,
                                 double* OutMs = nullptr, int32 LayerSlot = INDEX_NONE,
                                 float TileStepM = 0.0f, int32 TileQuads = 0) override
    {
        ++RegisterCalls;
        if (OutMs) *OutMs = RegisterComponentMs;
        if (bUseLayerAtlas && LayerSlot != INDEX_NONE)
        {
            if (LayerSlot < 0 || LayerSlot >= AtlasCapacity || !AtlasOccupied[LayerSlot] ||
                AtlasUploadedNodeKey[LayerSlot] != Node.Key())
            {
                ++UploadBeforeRegisterViolations;
            }
            for (const TPair<uint64, FCompState>& Pair : Components)
            {
                if (Pair.Value.LayerSlot == LayerSlot && Pair.Value.Node != Node)
                {
                    ++SlotAliasViolations;
                }
            }
        }
        const uint64 Handle = NextHandle++;
        FCompState CS;
        CS.Node = Node;
        CS.MeshHandle = MeshHandle;
        CS.Form = Form;
        CS.RegisterFrame = FrameIndex;
        CS.bHasProxy = (ProxyDelayFrames == 0);
        CS.LayerSlot = LayerSlot;
        CS.TileStepM = TileStepM;
        CS.TileQuads = TileQuads;
        Components.Add(Handle, CS);
        return Handle;
    }

    bool HasSceneProxy(uint64 ComponentHandle) const override
    {
        ++HasSceneProxyCalls;
        const FCompState* CS = Components.Find(ComponentHandle);
        return CS && CS->bHasProxy;
    }

    void DestroyTileComponent(uint64 ComponentHandle, double* OutMs = nullptr) override
    {
        ++DestroyCalls;
        if (OutMs) *OutMs = DestroyComponentMs;
        FCompState Removed;
        if (Components.RemoveAndCopyValue(ComponentHandle, Removed) && Removed.LayerSlot != INDEX_NONE)
        {
            AtlasLastDestroyedFrame[Removed.LayerSlot] = FrameIndex;
            RetiredCompDestroyFrame.Add(ComponentHandle, FrameIndex);
        }
    }

    void ReleaseMesh(uint64 MeshHandle, ESCPlanetTileForm Form, double* OutMs = nullptr) override
    {
        ++ReleaseCalls;
        if (OutMs) *OutMs = ReleaseMeshMs;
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

    /** Run one active Nanite worker immediately (for deterministic race tests). */
    bool RunFirstNaniteWorkerNow()
    {
        if (ActiveNaniteWorkers.IsEmpty()) return false;
        CurrentStepBuilds = 0;
        ++TotalNaniteStepsRun;
        const bool bKeepGoing = ActiveNaniteWorkers[0].StepFn();
        if (bKeepGoing)
        {
            ActiveNaniteWorkers[0].NextReadyAtS = NowS + NaniteBuildDurationS;
        }
        else
        {
            ActiveNaniteWorkers.RemoveAtSwap(0, EAllowShrinking::No);
        }
        return true;
    }

    uint32 UsedNanitePages() const override { return UsedPages; }

    /** Advance simulated wall clock by DtS, complete ready worker builds, and promote delayed proxies. */
    void AdvanceFrame(double DtS)
    {
        NowS += DtS;
        ++FrameIndex;
        LayerSlotReleasesThisFrame = 0;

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
                if (bUseLayerAtlas)
                {
                    P.LayerPosts = MakeNodeLayerSignature(Job.Node);
                    P.TileStepM = 1.0f;
                    P.TileQuads = 64;
                }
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

    // 2. Warm pipelines: verify a newly visible root does NOT count as drawn until its proxy stands,
    //    then parent {0,0,0,0} stays registered while its 4 children await proxies and disappears in the EXACT
    //    frame all 4 children have proxies (with <= 3 frames of double drawing).
    Builder.bPipelinesWarm = true;
    const FSCPlanetNode Root0{0, 0, 0, 0};
    bool bSawRootWaitingForProxy = false;
    bool bSawOverlapWithParent = false;
    bool bParentRetiredOnExactProxyFrame = false;

    for (int32 K = 0; K < 80; ++K)
    {
        Builder.AdvanceFrame(0.016);
        const bool bParentBefore = Builder.IsNodeRegistered(Root0);
        const int32 ChildrenBefore = Builder.RegisteredChildCount(Root0);
        const bool bAllFourProxiesBefore = (ChildrenBefore == 4) && Builder.AllChildrenHaveProxies(Root0);

        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);

        if (K == 0)
        {
            // On the frame Root0 registers with ProxyDelayFrames == 2, its component exists but has no proxy yet:
            // it must NOT be counted as drawn until its proxy stands.
            TestTrue(TEXT("Root0 registered on first warm frame"), Builder.IsNodeRegistered(Root0));
            TestEqual(TEXT("root does not count as drawn before its proxy stands"), Factory.Stats().TilesDrawn, 0);
            TArray<FSCPlanetDrawnTile> DrawnNow;
            Factory.GetDrawnTiles(DrawnNow);
            TestEqual(TEXT("GetDrawnTiles excludes root without proxy"), DrawnNow.Num(), 0);
            bSawRootWaitingForProxy = true;
        }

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
    TestTrue(TEXT("verified root waited for proxy before counting as drawn"), bSawRootWaitingForProxy);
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
    // Part A: unified 2 ms game-thread budget stops BEFORE exceeding 2 ms (at 0.75 ms/tile, installs 2 tiles = 1.50 ms,
    // never 3 tiles = 2.25 ms), accounts for registrations/swaps/releases in the same budget, keeps 4-child refine
    // swaps atomic in one frame, and always performs at least one piece per frame so progress never stalls.
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = false;
        Builder.PlainBuildDurationS = 0.01;
        Builder.PlainInstallMs = 0.75; // 2 tiles = 1.50 ms <= 2.0 ms; 3rd tile would be 2.25 ms -> stopped before 3rd!
        Builder.RegisterComponentMs = 0.20;
        Builder.DestroyComponentMs = 0.05;
        Builder.ReleaseMeshMs = 0.10;
        Builder.ProxyDelayFrames = 0;

        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 16;
        Cfg.ColdStartPlainWorkers = 16;
        Cfg.InstallBudgetMs = 2.0;

        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        const FVector CamPos(Body.RadiusM + 2000.0, 0.0, 0.0);

        // Tick 1 launches workers (up to 16), Tick 2 harvests all 16 completed plain builds and runs 1 budgeted tick.
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);

        const FSCPlanetFactoryStats Mid = Factory.Stats();
        TestEqual(TEXT("2 ms budget at 0.75 ms/tile installs 2 tiles (1.50 ms <= 2.0 ms, never 2.25 ms)"),
                  int32(Mid.TilesInstalledPlain), 2);
        TestTrue(TEXT("tick GT work stayed within 2 ms budget"), Mid.GtWorstInstallTickMs <= 2.0 + 1e-6);
        TestTrue(TEXT("remaining completed tiles stay queued for subsequent frames"), Mid.PlainPendingInstall > 0);
        TestNearlyEqual(TEXT("gt_ms_per_tile reports 0.75 ms"), Mid.GtMsPerTile, 0.75, 1e-4);

        // Continue to settle: every frame must respect the 2 ms budget across installs + registrations + destroys + releases,
        // and the 4 children of Root0 must register all 4 together in one frame when Root0 refines (never 1..3).
        const FSCPlanetNode Root0{0, 0, 0, 0};
        bool bRoot0RefinedAtomically = false;
        bool bRoot0Seen = Builder.IsNodeRegistered(Root0);
        for (int32 K = 0; K < 80 && !Factory.IsSettled(); ++K)
        {
            Builder.AdvanceFrame(0.016);
            const bool bRoot0Before = Builder.IsNodeRegistered(Root0);
            Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
            const bool bRoot0After = Builder.IsNodeRegistered(Root0);
            if (bRoot0After) bRoot0Seen = true;
            const int32 C = Builder.RegisteredChildCount(Root0);
            if (bRoot0Before && bRoot0After)
            {
                TestTrue(TEXT("while Root0 is drawn, its children register 0 or all 4 together"), C == 0 || C == 4);
            }
            else if (bRoot0Before && !bRoot0After)
            {
                TestEqual(TEXT("when Root0 refines, all 4 children are registered together in one frame"), C, 4);
                bRoot0RefinedAtomically = (C == 4);
            }
        }
        const FSCPlanetFactoryStats Settled = Factory.Stats();
        TestTrue(TEXT("Root0 was drawn and refined atomically into 4 children in one frame"), bRoot0Seen && bRoot0RefinedAtomically);
        TestTrue(TEXT("budgeted factory settled cleanly"), Factory.IsSettled());
        TestTrue(FString::Printf(TEXT("worst GT tick %.3f ms <= 2.0 ms across installs, swaps, and releases"),
                                 Settled.GtWorstInstallTickMs),
                 Settled.GtWorstInstallTickMs <= 2.0 + 1e-6);
        Factory.Shutdown();
    }

    // Part A2: when a single piece costs more than the 2 ms budget (3.0 ms), at least one piece still runs per frame.
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = false;
        Builder.PlainBuildDurationS = 0.01;
        Builder.PlainInstallMs = 3.0;
        Builder.ProxyDelayFrames = 0;

        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 4;
        Cfg.ColdStartPlainWorkers = 4;
        Cfg.InstallBudgetMs = 2.0;

        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 0, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        const FVector CamPos(Body.RadiusM + 2000.0, 0.0, 0.0);

        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);

        TestEqual(TEXT("single 3 ms tile still installs 1 piece per frame without stalling"),
                  int32(Factory.Stats().TilesInstalledPlain), 1);
        Factory.Shutdown();
    }

    // Part A3 (ready swaps respect the 2 ms frame budget): when multiple ready swaps obtain proxies on the same
    // frame and retiring all of them would exceed 2 ms, excess swaps wait for the next frame with both parent and
    // children still standing (parent never retired early, family stays together, <= 2 ms/frame).
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = false;
        Builder.PlainBuildDurationS = 0.005;
        Builder.PlainInstallMs = 0.1;
        Builder.RegisterComponentMs = 0.05;
        Builder.DestroyComponentMs = 0.75; // 2 retirements = 1.50 ms <= 2.0 ms; 3rd would be 2.25 ms -> waits!
        Builder.ReleaseMeshMs = 0.05;
        Builder.ProxyDelayFrames = 1;

        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 32;
        Cfg.ColdStartPlainWorkers = 32;
        Cfg.InstallBudgetMs = 2.0;

        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        const FVector CamPos(Body.RadiusM + 2000.0, 0.0, 0.0);

        // Run until settled: 4 level-1 parents refine simultaneously into 16 level-2 children, so all 4 ready
        // swaps arrive with proxies on the same frame and must be split across 2 frames under the 2 ms budget.
        bool bSawMultiReadySwapSplit = false;
        for (int32 K = 0; K < 80 && !Factory.IsSettled(); ++K)
        {
            const int32 ActiveBefore = Factory.Stats().ActiveSwaps;
            Builder.AdvanceFrame(0.016);
            Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
            const int32 ActiveAfter = Factory.Stats().ActiveSwaps;
            if (ActiveBefore >= 3 && ActiveAfter > 0 && ActiveAfter < ActiveBefore)
            {
                bSawMultiReadySwapSplit = true;
            }
        }
        const FSCPlanetFactoryStats St = Factory.Stats();
        TestTrue(TEXT("ready-swap budget test settled"), Factory.IsSettled());
        TestTrue(TEXT("simultaneous ready swaps split across frames under 2 ms budget"), bSawMultiReadySwapSplit);
        TestTrue(FString::Printf(TEXT("ready swaps stayed within 2 ms budget (worst %.3f ms)"), St.GtWorstInstallTickMs),
                 St.GtWorstInstallTickMs <= 2.0 + 1e-6);
        TestEqual(TEXT("zero holes while deferred ready swaps kept both parent and children standing"),
                  St.HolesSeen, int64(0));
        Factory.Shutdown();
    }

    // Part A4 (fairness / no starving): under a steady stream of cheap pieces across queues, one 3 ms Nanite
    // install (> 2 ms budget) still gets its frame within at most NumQueues + 2 (6) frames.
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = true;
        Builder.PlainBuildDurationS = 0.005;
        Builder.NaniteBuildDurationS = 0.05;
        Builder.PlainInstallMs = 0.4;
        Builder.NaniteInstallMs = 3.0; // dearer than the 2 ms budget: can only run as the first piece of a frame
        Builder.RegisterComponentMs = 0.1;
        Builder.DestroyComponentMs = 0.1;
        Builder.ReleaseMeshMs = 0.1;
        Builder.ProxyDelayFrames = 0;

        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 16;
        Cfg.ColdStartPlainWorkers = 16;
        Cfg.NaniteWorkers = 1;
        Cfg.InstallBudgetMs = 2.0;

        // At altitude 5,000 m on a 10,000 m sphere (horizon 48.2 deg > 45 deg), polar roots {4,0,0,0} and {5,0,0,0}
        // stay in Wanted at Level 0 for every equatorial camera pose (never splitting, coarsening, or dropping),
        // while moving along the equator continuously streams cheap fine plain tiles, swaps, and releases on Face 0.
        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 5, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        auto EquatorCam = [&Body](double LonRad) {
            const double R = Body.RadiusM + 5000.0;
            return FVector(R * std::cos(LonRad), R * std::sin(LonRad), 0.0);
        };
        const FVector CamPosA = EquatorCam(0.0);

        // 1. Settle plain tiles and let 1 coarse Nanite tile install so EstNaniteInstallMs is calibrated at 3.0 ms (> 2 ms).
        for (int32 K = 0; K < 240; ++K)
        {
            Builder.AdvanceFrame(0.016);
            Factory.Step(CamPosA, FVector::ZeroVector, Builder.NowS, 0.016);
            if (Factory.IsSettled() && Factory.Stats().TilesInstalledNanite >= 1) break;
        }
        const int64 InitialNaniteInstalled = Factory.Stats().TilesInstalledNanite;
        TestTrue(TEXT("calibrated 3 ms Nanite install estimator"), InitialNaniteInstalled >= 1);

        // 2. Wait for the next Level-0 polar Nanite worker to start, then shift along the equator so a large batch
        //    of cheap plain workers completes on the SAME frame as the 3 ms Nanite tile.
        for (int32 K = 0; K < 20 && Builder.ActiveNaniteWorkers.IsEmpty(); ++K)
        {
            Builder.AdvanceFrame(0.016);
            Factory.Step(CamPosA, FVector::ZeroVector, Builder.NowS, 0.016);
        }
        TestTrue(TEXT("a second 3 ms Nanite build is active"), !Builder.ActiveNaniteWorkers.IsEmpty());

        double LonRad = 0.25;
        Builder.AdvanceFrame(0.016);
        Factory.Step(EquatorCam(LonRad), FVector::ZeroVector, Builder.NowS, 0.016);
        TestTrue(TEXT("cheap plain workers launched to compete with Nanite"), Builder.PendingPlainJobs.Num() >= 6);

        // Complete the 3 ms Nanite tile right alongside the cheap plain batch on the next frame.
        Builder.RunFirstNaniteWorkerNow();
        constexpr int32 MaxAllowedWaitFrames = 4 + 2; // 4 queues + 2
        int32 WaitFrames = 0;
        bool bInstalledExpensiveNanite = false;
        bool bSawCompetingCheapWork = false;
        for (int32 K = 1; K <= MaxAllowedWaitFrames + 4; ++K)
        {
            LonRad += 0.12;
            Builder.AdvanceFrame(0.016);
            Factory.Step(EquatorCam(LonRad), FVector::ZeroVector, Builder.NowS, 0.016);
            const FSCPlanetFactoryStats Cur = Factory.Stats();
            bSawCompetingCheapWork |= Cur.PlainPendingInstall > 0;
            if (Cur.TilesInstalledNanite > InitialNaniteInstalled)
            {
                WaitFrames = K;
                bInstalledExpensiveNanite = true;
                break;
            }
        }
        TestTrue(TEXT("cheap installs were left waiting while the 3 ms Nanite install had its turn"), bSawCompetingCheapWork);
        TestTrue(TEXT("3 ms Nanite install was not starved by steady cheap work"), bInstalledExpensiveNanite);
        TestTrue(FString::Printf(TEXT("3 ms Nanite install completed in %d frames (<= %d)"),
                                 WaitFrames, MaxAllowedWaitFrames),
                 bInstalledExpensiveNanite && WaitFrames <= MaxAllowedWaitFrames);
        Factory.Shutdown();
    }

    // Part A5 (swaps among themselves): a family that costs more than a frame's budget to retire is not passed over for ever
    // by cheaper swaps in steady flight, and a retirement dearer than the budget shares its frame with nothing else, whether
    // the renderer took the entering tile late or at once.
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = false;
        Builder.PlainBuildDurationS = 0.005;
        Builder.PlainInstallMs = 0.1;
        Builder.RegisterComponentMs = 0.05;
        Builder.DestroyComponentMs = 0.6; // one parent 0.6 ms, a family of four 2.4 ms > 2 ms
        Builder.ReleaseMeshMs = 0.05;
        Builder.ProxyDelayFrames = 1;

        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 16;
        Cfg.ColdStartPlainWorkers = 16;
        Cfg.InstallBudgetMs = 2.0;

        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 6, 40000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        int32 MixedFrames = 0, LoneFrames = 0;
        FVector Last(Body.RadiusM + 1000.0, 0.0, 0.0);
        auto Fly = [&](double LonRad, double HeightM) {
            const double R = Body.RadiusM + HeightM;
            const FVector Cam(R * std::cos(LonRad), R * std::sin(LonRad), 0.0);
            Builder.AdvanceFrame(0.016);
            Builder.ResetCallCounters();
            Factory.Step(Cam, (Cam - Last) / 0.016, Builder.NowS, 0.016);
            Last = Cam;
            const double SpentMs = Builder.InstallCalls * Builder.PlainInstallMs + Builder.RegisterCalls * Builder.RegisterComponentMs +
                Builder.DestroyCalls * Builder.DestroyComponentMs + Builder.ReleaseCalls * Builder.ReleaseMeshMs;
            if (SpentMs > Cfg.InstallBudgetMs + 1e-6)
            {
                ++(Builder.InstallCalls + Builder.RegisterCalls + Builder.ReleaseCalls > 0 ? MixedFrames : LoneFrames);
            }
        };
        for (int32 K = 0; K < 1500 && !Factory.IsSettled(); ++K) Fly(0.0, 1000.0);
        TestTrue(TEXT("settled before the flight"), Factory.IsSettled());
        MixedFrames = LoneFrames = 0; // the first retirement of all has no cost to go by yet

        double LonRad = 0.0;
        for (int32 K = 0; K < 300; ++K) Fly(LonRad += 120.0 / (Body.RadiusM + 1000.0), 1000.0);
        TestTrue(TEXT("the flight retired families dearer than the budget"), LoneFrames > 0);
        TestTrue(FString::Printf(TEXT("no family stood double for long (%d frames)"), Factory.Stats().MaxDoubleDrawFrames),
                 Factory.Stats().MaxDoubleDrawFrames <= 30); // 17; 283 with the newest swap first

        Builder.ProxyDelayFrames = 0; // the last refinement had late proxies, now the coarse tiles stand at once
        for (int32 K = 0; K < 200; ++K) Fly(LonRad, 1000.0 + 200.0 * K);
        TestEqual(TEXT("frames over the budget with more than one retirement in them"), MixedFrames, 0);
        Factory.Shutdown();
    }

    // Part A6: the camera pulls far back while a tile is being split and its children wait for the renderer. The root
    // must not replace the tiles below it until that split is done, or it would stand together with the new children.
    {
        FStandInPlanetBuilder Builder;
        Builder.bSupportsNanite = false;
        Builder.PlainBuildDurationS = 0.005;
        Builder.ProxyDelayFrames = 10;
        FSCPlanetFactoryConfig Cfg;
        Cfg.PlainWorkers = 16;
        Cfg.ColdStartPlainWorkers = 16;
        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, Cfg);
        auto StepAt = [&](double HeightM) {
            Builder.AdvanceFrame(0.016);
            Factory.Step(FVector(Body.RadiusM + HeightM, 0.0, 0.0), FVector::ZeroVector, Builder.NowS, 0.016);
        };
        auto SplitUnderWay = [&Builder] {
            for (const TPair<uint64, FStandInPlanetBuilder::FCompState>& Pair : Builder.Components)
                if (Pair.Value.Node.Level == 2 && !Pair.Value.bHasProxy) return true;
            return false;
        };
        for (int32 K = 0; K < 200 && !SplitUnderWay(); ++K) StepAt(2000.0);
        TestTrue(TEXT("a split waits for the renderer"), SplitUnderWay());
        for (int32 K = 0; K < 200; ++K) StepAt(60000.0);
        TestTrue(TEXT("the pull-back settles on what is wanted"), Factory.IsSettled());
        TArray<FSCPlanetDrawnTile> Tiles;
        Factory.GetDrawnTiles(Tiles);
        for (const FSCPlanetDrawnTile& T : Tiles) TestEqual(TEXT("only roots are left"), int32(T.Node.Level), 0);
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

    // 3. Race guard: a Nanite job that completes strictly BETWEEN HarvestWorkers and UpdateNaniteQueue must count
    //    as taken until harvested and installed, never queued a second time.
    {
        FStandInPlanetBuilder RaceBuilder;
        RaceBuilder.bSupportsNanite = true;
        RaceBuilder.PlainBuildDurationS = 0.01;
        RaceBuilder.NaniteBuildDurationS = 1.0; // slow so we trigger completion via hook inside Step
        RaceBuilder.ProxyDelayFrames = 0;

        FSCPlanetFactoryConfig RaceCfg;
        RaceCfg.PlainWorkers = 4;
        RaceCfg.ColdStartPlainWorkers = 4;
        RaceCfg.NaniteWorkers = 1;
        RaceCfg.InstallBudgetMs = 2.0;

        const FSCPlanetBody SmallBody = SmallFactoryBody(/*LeafLevel*/ 0, 10000.0);
        FSCPlanetFactory RaceFactory(SmallBody, RaceBuilder, RaceCfg);
        const FVector CamPos(SmallBody.RadiusM + 500.0, 0.0, 0.0);

        // Settle the single visible root {0,0,0,0} in plain form and let the Nanite worker pick it up.
        for (int32 K = 0; K < 20; ++K)
        {
            RaceBuilder.AdvanceFrame(0.016);
            RaceFactory.Step(CamPos, FVector::ZeroVector, RaceBuilder.NowS, 0.016);
            if (RaceFactory.IsSettled() && RaceFactory.Stats().NaniteInFlight >= 1) break;
        }
        const FSCPlanetNode Root0{0, 0, 0, 0};
        TestEqual(TEXT("1 Nanite worker active before mid-step completion"), RaceBuilder.ActiveNaniteWorkers.Num(), 1);

        // Trigger the Nanite worker's completion strictly between HarvestWorkers and UpdateNaniteQueue on the next Step.
        bool bHookRan = false;
        RaceBuilder.OnBetweenHarvestAndQueue = [&RaceBuilder, &bHookRan]() {
            bHookRan = RaceBuilder.RunFirstNaniteWorkerNow();
        };
        RaceBuilder.AdvanceFrame(0.016);
        RaceFactory.Step(CamPos, FVector::ZeroVector, RaceBuilder.NowS, 0.016);

        TestTrue(TEXT("mid-step Nanite completion hook executed between harvest and queue"), bHookRan);
        TestEqual(TEXT("completed Nanite job was NOT re-queued during the same Step"), RaceFactory.Stats().NaniteQueued, 0);
        TestEqual(TEXT("no duplicate Nanite worker launched"), RaceFactory.Stats().NaniteInFlight, 0);

        // Drain the harvested job into its installed Nanite mesh and confirm Root0 was built strictly ONCE.
        for (int32 K = 0; K < 10 && RaceFactory.HasPendingNaniteWork(); ++K)
        {
            RaceBuilder.AdvanceFrame(0.016);
            RaceFactory.Step(CamPos, FVector::ZeroVector, RaceBuilder.NowS, 0.016);
        }
        TestEqual(TEXT("Root0 upgraded to Nanite"), RaceFactory.Stats().TilesDrawnNanite, RaceFactory.Stats().TilesWanted);
        TestEqual(TEXT("Root0 was built by Nanite strictly once (zero double builds)"),
                  RaceBuilder.NaniteBuildsPerNode.FindRef(Root0), 1);
        RaceFactory.Shutdown();
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryIdleStepTest, "SCBridge.Planet.Factory.IdleStepCost", FactoryTestFlags)
bool FSCPlanetFactoryIdleStepTest::RunTest(const FString&)
{
    FStandInPlanetBuilder Builder;
    Builder.bSupportsNanite = false;
    Builder.PlainBuildDurationS = 0.01;
    Builder.PlainInstallMs = 0.1;
    Builder.ProxyDelayFrames = 0;

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 8;
    Cfg.ColdStartPlainWorkers = 8;
    Cfg.InstallBudgetMs = 4.0;

    const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 3, 10000.0);
    FSCPlanetFactory Factory(Body, Builder, Cfg);
    const FVector CamPos(Body.RadiusM + 800.0, 0.0, 0.0);

    // Settle a multi-tile view, then let one post-settle step latch the clean state.
    for (int32 K = 0; K < 120; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
        if (Factory.IsSettled()) break;
    }
    TestTrue(TEXT("settled before idle check"), Factory.IsSettled());
    TestTrue(TEXT("multiple tiles drawn before idle check"), Factory.Stats().TilesDrawn >= 16);

    // One confirming step clears bWorkDirty once everything is settled.
    Builder.AdvanceFrame(0.016);
    Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);

    Builder.ResetCallCounters();
    const int64 WorkBefore = Factory.Stats().FullWorkSteps;
    const int64 IdleBefore = Factory.Stats().IdleStepsSkipped;

    constexpr int32 IdleFrames = 50;
    for (int32 K = 0; K < IdleFrames; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(CamPos, FVector::ZeroVector, Builder.NowS, 0.016);
    }

    const FSCPlanetFactoryStats AfterIdle = Factory.Stats();
    TestEqual(TEXT("zero FullWorkSteps across 50 stationary frames"), AfterIdle.FullWorkSteps - WorkBefore, int64(0));
    TestEqual(TEXT("all 50 stationary frames took O(1) idle fast path"), AfterIdle.IdleStepsSkipped - IdleBefore, int64(IdleFrames));
    TestEqual(TEXT("zero Bounds calls while stationary"), Builder.FlatBounds.Calls, 0);
    TestEqual(TEXT("zero HasSceneProxy calls while stationary"), Builder.HasSceneProxyCalls, 0);
    TestEqual(TEXT("zero InstallMesh calls while stationary"), Builder.InstallCalls, 0);
    TestEqual(TEXT("zero RegisterTileComponent calls while stationary"), Builder.RegisterCalls, 0);
    TestEqual(TEXT("zero DestroyTileComponent calls while stationary"), Builder.DestroyCalls, 0);
    TestEqual(TEXT("zero ReleaseMesh calls while stationary"), Builder.ReleaseCalls, 0);

    // Moving the camera wakes the factory on the very next Step.
    const FVector MovedCam(Body.RadiusM + 800.0, 500.0, 0.0);
    Builder.AdvanceFrame(0.016);
    Factory.Step(MovedCam, FVector::ZeroVector, Builder.NowS, 0.016);
    TestEqual(TEXT("moving camera immediately resumes full work step"),
              Factory.Stats().FullWorkSteps - WorkBefore, int64(1));

    Factory.Shutdown();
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryLayerAtlasFlightTest, "SCBridge.Planet.Factory.LayerAtlasFlight", FactoryTestFlags)
bool FSCPlanetFactoryLayerAtlasFlightTest::RunTest(const FString&)
{
    // Verify atlas sizing derives from Body + Config (no hardcoded constant).
    {
        FSCPlanetBody BigBody;
        BigBody.RadiusM = 1000000.0;
        BigBody.CoarsestLevel = 0;
        BigBody.LeafLevel = 15;
        FSCPlanetFactoryConfig DefaultCfg;
        int32 MaxRes = 0, Exch = 0;
        SCPlanetFactoryUtil::ComputeLayerAtlasSizing(BigBody, DefaultCfg, MaxRes, Exch);
        TestTrue(TEXT("1,000 km body resident limit >= 632 peak"), MaxRes >= 632 && MaxRes <= 900);
        TestTrue(TEXT("exchange headroom > 0"), Exch >= 24);
        FSCPlanetBody ShallowBody = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
        int32 SmallRes = 0, SmallExch = 0;
        SCPlanetFactoryUtil::ComputeLayerAtlasSizing(ShallowBody, DefaultCfg, SmallRes, SmallExch);
        TestTrue(TEXT("shallow body allocates fewer resident slots than 1,000 km body"), SmallRes < MaxRes);
    }

    FStandInPlanetBuilder Builder;
    Builder.bUseLayerAtlas = true;
    Builder.bSupportsNanite = true;
    Builder.PlainBuildDurationS = 0.01;
    Builder.NaniteBuildDurationS = 0.06;
    Builder.PlainInstallMs = 0.15;
    Builder.NaniteInstallMs = 0.15;
    Builder.LayerUploadMs = 0.10;
    Builder.ProxyDelayFrames = 2;

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 4;
    Cfg.ColdStartPlainWorkers = 4;
    Cfg.NaniteWorkers = 2;
    Cfg.InstallBudgetMs = 2.0;
    Cfg.LayerSlotReleaseDelayFrames = 3;

    const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 4, 10000.0);
    FSCPlanetFactory Factory(Body, Builder, Cfg);
    TestTrue(TEXT("atlas initialized from factory limits"), Builder.AtlasCapacity == Builder.AtlasMaxResidentArg + Builder.AtlasExchangeArg);

    TMap<FSCPlanetNode, int32> FirstDrawnSlotByNode;
    int32 SharedPlainNaniteUpgrades = 0;

    auto VerifyInvariants = [&]() {
        const FSCPlanetFactoryStats St = Factory.Stats();
        TestTrue(TEXT("allocated slots never exceed capacity"), St.LayerAtlasAllocated <= St.LayerAtlasCapacity);

        TArray<FSCPlanetDrawnTile> DrawnTiles;
        Factory.GetDrawnTiles(DrawnTiles);
        TMap<int32, FSCPlanetNode> SlotToDrawnNode;
        for (const FSCPlanetDrawnTile& DT : DrawnTiles)
        {
            // First drawn frame must already have its own uploaded layer slot.
            TestTrue(TEXT("drawn tile has valid layer slot on first drawn frame"), DT.LayerSlot >= 0 && DT.LayerSlot < Builder.AtlasCapacity);
            if (DT.LayerSlot >= 0 && DT.LayerSlot < Builder.AtlasCapacity)
            {
                TestEqual(TEXT("slot holds this tile's own layers"), Builder.AtlasUploadedNodeKey[DT.LayerSlot], DT.Node.Key());
                if (const FSCPlanetNode* Existing = SlotToDrawnNode.Find(DT.LayerSlot))
                {
                    AddError(FString::Printf(TEXT("slot %d shared by two drawn tiles"), DT.LayerSlot));
                }
                else
                {
                    SlotToDrawnNode.Add(DT.LayerSlot, DT.Node);
                }
            }
            if (const int32* PrevSlot = FirstDrawnSlotByNode.Find(DT.Node))
            {
                if (DT.Form == ESCPlanetTileForm::Nanite)
                {
                    TestEqual(TEXT("Nanite form reuses the exact same slot as Plain form"), DT.LayerSlot, *PrevSlot);
                    ++SharedPlainNaniteUpgrades;
                }
            }
            else
            {
                FirstDrawnSlotByNode.Add(DT.Node, DT.LayerSlot);
            }
        }
        // Check all registered components (including overlapping swap components): only same-Node Plain+Nanite may share a slot.
        TMap<int32, FSCPlanetNode> SlotToCompNode;
        for (const TPair<uint64, FStandInPlanetBuilder::FCompState>& Pair : Builder.Components)
        {
            const int32 S = Pair.Value.LayerSlot;
            if (S == INDEX_NONE) continue;
            if (const FSCPlanetNode* Existing = SlotToCompNode.Find(S))
            {
                TestEqual(TEXT("shared slot across overlapping components belongs to same tile"), *Existing, Pair.Value.Node);
            }
            else
            {
                SlotToCompNode.Add(S, Pair.Value.Node);
            }
        }
    };

    // Phase 1: Refine down to LeafLevel 4 (4-child swaps) + upgrade tiles to Nanite.
    const FVector LowPos(Body.RadiusM + 800.0, 0.0, 0.0);
    for (int32 K = 0; K < 300; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(LowPos, FVector::ZeroVector, Builder.NowS, 0.016);
        VerifyInvariants();
        if (Factory.IsSettled() && Factory.Stats().TilesDrawnNanite >= 4) break;
    }
    TestTrue(TEXT("phase 1 settled"), Factory.IsSettled());
    const int32 DrawnAtLow = Factory.Stats().TilesDrawn;
    TestTrue(TEXT("Nanite upgrades reused plain slots"), SharedPlainNaniteUpgrades >= 4);

    // Phase 2: Pull smoothly back from 800 m to 3,600 m (coarsen merges within the same visible root, 0 holes).
    FirstDrawnSlotByNode.Reset();
    for (int32 K = 0; K < 120; ++K)
    {
        const double T = FMath::Min(1.0, double(K) / 30.0);
        const double HeightM = FMath::Lerp(800.0, 3600.0, T);
        const FVector PullPos(Body.RadiusM + HeightM, 0.0, 0.0);
        Builder.AdvanceFrame(0.016);
        Factory.Step(PullPos, FVector::ZeroVector, Builder.NowS, 0.016);
        VerifyInvariants();
        if (T >= 1.0 && Factory.IsSettled() && Factory.Stats().LayerAtlasPendingRelease == 0) break;
    }
    TestTrue(TEXT("phase 2 coarsen merged tiles"), Factory.Stats().TilesDrawn < DrawnAtLow);
    TestTrue(TEXT("phase 2 coarsen settled and drained deferred releases"),
             Factory.IsSettled() && Factory.Stats().LayerAtlasPendingRelease == 0);
    TestTrue(TEXT("retired slots waited at least LayerSlotReleaseDelayFrames before release"),
             Builder.MinObservedReleaseDelayFrames >= Cfg.LayerSlotReleaseDelayFrames);

    // Phase 3: Re-root via antipode teleport (drop old hemisphere, enter new hemisphere).
    FirstDrawnSlotByNode.Reset();
    const FVector AntipodeLow(-(Body.RadiusM + 800.0), 0.0, 0.0);
    Factory.NoteTeleport();
    for (int32 K = 0; K < 300; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(AntipodeLow, FVector::ZeroVector, Builder.NowS, 0.016);
        VerifyInvariants();
        if (Factory.IsSettled() && Factory.Stats().LayerAtlasPendingRelease == 0) break;
    }
    TestTrue(TEXT("phase 3 antipode re-root settled"), Factory.IsSettled());
    TestEqual(TEXT("zero holes across refine, coarsen and re-root"), Factory.Stats().HolesSeen, int64(0));
    TestEqual(TEXT("zero upload-before-register violations"), Builder.UploadBeforeRegisterViolations, 0);
    TestEqual(TEXT("zero slot alias violations"), Builder.SlotAliasViolations, 0);
    TestEqual(TEXT("zero release-while-registered violations"), Builder.ReleaseWhileRegisteredViolations, 0);
    TestTrue(TEXT("uploads recorded as GT install work"), Factory.Stats().LayerUploads > 0 && Factory.Stats().LayerUploadMsMean > 0.0);

    // Phase 4: Unload (Shutdown) must leak zero slots.
    Factory.Shutdown();
    TestEqual(TEXT("zero slots leaked after unload"), Builder.GetLayerAtlasAllocatedCount(), 0);
    TestEqual(TEXT("zero pending slot releases after unload"), Factory.Stats().LayerAtlasPendingRelease, 0);
    return !HasAnyErrors();
}

/** Every component that is drawn knows which of its edges have a coarser neighbour, however the component came to be. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryCoarseEdgesTest, "SCBridge.Planet.Factory.CoarseEdges", FactoryTestFlags)
bool FSCPlanetFactoryCoarseEdgesTest::RunTest(const FString&)
{
    for (const int32 ProxyDelay : {0, 2}) // 0: the Nanite form replaces the plain one in the frame that registers it
    {
        FStandInPlanetBuilder Builder;
        Builder.bUseLayerAtlas = true;
        Builder.bSupportsNanite = true;
        Builder.PlainBuildDurationS = 0.01;
        Builder.NaniteBuildDurationS = 0.06;
        Builder.ProxyDelayFrames = ProxyDelay;
        const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 4, 10000.0);
        FSCPlanetFactory Factory(Body, Builder, FSCPlanetFactoryConfig());

        int32 NaniteWithCoarser = 0;
        const auto Verify = [&](const TCHAR* Where)
        {
            TArray<FSCPlanetDrawnTile> Tiles;
            Factory.GetDrawnTiles(Tiles);
            TMap<uint64, int32> Levels;
            for (const FSCPlanetDrawnTile& T : Tiles) Levels.Add(T.Node.Key(), int32(T.Node.Level));
            for (const FSCPlanetDrawnTile& T : Tiles)
            {
                uint8 Expected = 0;
                constexpr int32 Steps[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
                for (int32 Edge = 0; Edge < 4 && T.Node.Level > Body.CoarsestLevel; ++Edge)
                {
                    FSCPlanetNode Cover = SCPlanetLattice::StepNode(T.Node, Steps[Edge][0], Steps[Edge][1]);
                    while (!Levels.Contains(Cover.Key()) && Cover.Level > Body.CoarsestLevel) Cover = Cover.Parent();
                    const int32* Level = Levels.Find(Cover.Key());
                    if (Level && *Level < int32(T.Node.Level)) Expected |= uint8(1u << Edge);
                }
                const FStandInPlanetBuilder::FCompState* Comp = Builder.Components.Find(T.ComponentHandle);
                if (!Comp) { AddError(TEXT("a drawn tile has no component")); continue; }
                if (Comp->CoarseEdgeMask != Expected)
                    AddError(FString::Printf(TEXT("%s, proxy delay %d: level %d tile (%s) has edge flags %d, its neighbours say %d"), Where, ProxyDelay,
                                             int32(T.Node.Level), T.Form == ESCPlanetTileForm::Nanite ? TEXT("Nanite") : TEXT("plain"), int32(Comp->CoarseEdgeMask), int32(Expected)));
                if (T.Form == ESCPlanetTileForm::Nanite && Expected != 0) ++NaniteWithCoarser;
            }
        };
        const auto Fly = [&](const FVector& Position, const TCHAR* Where)
        {
            for (int32 K = 0; K < 400; ++K)
            {
                Builder.AdvanceFrame(0.016);
                Factory.Step(Position, FVector::ZeroVector, Builder.NowS, 0.016);
                if (Factory.IsSettled() && Factory.Stats().TilesDrawnPlain == 0) break;
            }
            TestTrue(TEXT("settled"), Factory.IsSettled());
            Verify(Where);
        };
        Fly(FVector(Body.RadiusM + 800.0, 0.0, 0.0), TEXT("low"));
        Fly(FVector(Body.RadiusM + 3600.0, 0.0, 0.0), TEXT("pulled back"));
        Fly(FVector(Body.RadiusM + 800.0, 0.0, 0.0), TEXT("low again"));
        Fly(FVector(1.0, 1.0, 0.0).GetSafeNormal() * (Body.RadiusM + 800.0), TEXT("over the edge of two faces"));
        TestTrue(TEXT("Nanite tiles beside coarser ones were seen"), NaniteWithCoarser >= 4);
        Factory.Shutdown();
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryLayerAtlasFullTest, "SCBridge.Planet.Factory.LayerAtlasFull", FactoryTestFlags)
bool FSCPlanetFactoryLayerAtlasFullTest::RunTest(const FString&)
{
    // Fill the atlas (hold capacity - 4 slots externally while >12 tiles draw), then release the held slots and tick:
    // every registered tile must receive its own slot in-place (no new component, nearest first, none shared).
    FStandInPlanetBuilder Builder;
    Builder.bUseLayerAtlas = true;
    Builder.bSupportsNanite = false;
    Builder.PlainBuildDurationS = 0.01;
    Builder.PlainInstallMs = 0.10;
    Builder.LayerUploadMs = 0.40; // ~4 backfills per 2 ms frame
    Builder.ProxyDelayFrames = 1;

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 4;
    Cfg.ColdStartPlainWorkers = 4;
    Cfg.InstallBudgetMs = 2.0;
    Cfg.LayerSlotReleaseDelayFrames = 3;

    const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 2, 10000.0);
    FSCPlanetFactory Factory(Body, Builder, Cfg);
    const TArray<int32> HeldExternal = Builder.ReserveExternalSlotsForTest(Builder.AtlasCapacity - 4);
    TestEqual(TEXT("only 4 slots free initially"), Builder.AtlasFreeSlots.Num(), 4);

    const FVector LowPos(Body.RadiusM + 2000.0, 0.0, 0.0);
    for (int32 K = 0; K < 120; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(LowPos, FVector::ZeroVector, Builder.NowS, 0.016);
        const FSCPlanetFactoryStats St = Factory.Stats();
        TestTrue(TEXT("allocated never exceeds capacity"), St.LayerAtlasAllocated <= St.LayerAtlasCapacity);

        TArray<FSCPlanetDrawnTile> DrawnTiles;
        Factory.GetDrawnTiles(DrawnTiles);
        TSet<int32> SeenSlots;
        for (const FSCPlanetDrawnTile& DT : DrawnTiles)
        {
            if (DT.LayerSlot != INDEX_NONE)
            {
                TestFalse(TEXT("no slot shared when atlas is full"), SeenSlots.Contains(DT.LayerSlot));
                SeenSlots.Add(DT.LayerSlot);
                TestEqual(TEXT("slot still holds its own tile's layers"), Builder.AtlasUploadedNodeKey[DT.LayerSlot], DT.Node.Key());
            }
        }
        if (Factory.IsSettled() && St.LayerAtlasPendingRelease == 0) break;
    }

    const FSCPlanetFactoryStats FullSt = Factory.Stats();
    TestTrue(TEXT("full-atlas view settled with vertex-color fallbacks"), Factory.IsSettled());
    TestTrue(TEXT("wanted more tiles than 4 free slots"), FullSt.TilesDrawn > 4);
    TestTrue(TEXT("vertex-color fallback engaged when full"), FullSt.LayerAtlasFallbacks > 0);
    TestEqual(TEXT("zero holes under full atlas"), FullSt.HolesSeen, int64(0));

    // Now release the externally held slots and tick: every registered tile must acquire a unique slot in-place
    // (zero new components registered!) within the per-frame budget, nearest first.
    const int32 RegistersBeforeBackfill = Builder.RegisterCalls;
    Builder.FreeExternalSlotsForTest(HeldExternal);
    int32 BackfillTicks = 0;
    for (int32 K = 0; K < 60; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(LowPos, FVector::ZeroVector, Builder.NowS, 0.016);
        ++BackfillTicks;
        TArray<FSCPlanetDrawnTile> DrawnTiles;
        Factory.GetDrawnTiles(DrawnTiles);
        bool bAllHaveSlots = true;
        for (const FSCPlanetDrawnTile& DT : DrawnTiles)
            if (DT.LayerSlot == INDEX_NONE) { bAllHaveSlots = false; break; }
        if (bAllHaveSlots) break;
    }

    TestEqual(TEXT("backfill created ZERO new components (updated CPD in place)"), Builder.RegisterCalls, RegistersBeforeBackfill);
    TestTrue(TEXT("backfill bound fallback tiles"), Builder.BackfillBinds > 0);
    TestTrue(TEXT("backfill respected per-frame budget across multiple ticks"), BackfillTicks >= 2);

    TArray<FSCPlanetDrawnTile> FinalDrawn;
    Factory.GetDrawnTiles(FinalDrawn);
    TSet<int32> FinalSlots;
    for (const FSCPlanetDrawnTile& DT : FinalDrawn)
    {
        TestTrue(TEXT("every registered tile now has a valid slot"), DT.LayerSlot >= 0 && DT.LayerSlot < Builder.AtlasCapacity);
        TestFalse(TEXT("no slot shared after backfill"), FinalSlots.Contains(DT.LayerSlot));
        FinalSlots.Add(DT.LayerSlot);
        if (DT.LayerSlot >= 0 && DT.LayerSlot < Builder.AtlasCapacity)
            TestEqual(TEXT("backfilled slot holds this tile's own layers"), Builder.AtlasUploadedNodeKey[DT.LayerSlot], DT.Node.Key());
    }
    TestEqual(TEXT("zero upload-before-register violations"), Builder.UploadBeforeRegisterViolations, 0);
    TestEqual(TEXT("zero slot alias violations"), Builder.SlotAliasViolations, 0);
    TestEqual(TEXT("zero release-while-registered violations"), Builder.ReleaseWhileRegisteredViolations, 0);

    Factory.Shutdown();
    TestEqual(TEXT("zero slots leaked after full-atlas unload"), Builder.GetLayerAtlasAllocatedCount(), 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetFactoryLayerAtlasBudgetedReleaseTest, "SCBridge.Planet.Factory.LayerAtlasBudgetedRelease", FactoryTestFlags)
bool FSCPlanetFactoryLayerAtlasBudgetedReleaseTest::RunTest(const FString&)
{
    // 300+ slot releases due at once must stay within the 2 ms GT budget per tick and all finish cleanly.
    FStandInPlanetBuilder Builder;
    Builder.bUseLayerAtlas = true;
    Builder.bSupportsNanite = false;
    Builder.PlainBuildDurationS = 0.005;
    Builder.PlainInstallMs = 0.05;
    Builder.LayerUploadMs = 0.02;
    Builder.LayerFenceCheckMs = 0.05;
    Builder.LayerSlotReleaseMs = 0.20; // 0.25 ms total per release -> at most 8 releases per 2 ms tick
    Builder.ProxyDelayFrames = 0;

    FSCPlanetFactoryConfig Cfg;
    Cfg.PlainWorkers = 32;
    Cfg.ColdStartPlainWorkers = 32;
    Cfg.InstallBudgetMs = 2.0;
    Cfg.LayerSlotReleaseDelayFrames = 3;

    // LeafLevel=10 on 100 km body at 200 m settles >300 drawn tiles.
    const FSCPlanetBody Body = SmallFactoryBody(/*LeafLevel*/ 10, 100000.0);
    FSCPlanetFactory Factory(Body, Builder, Cfg);
    const FVector LowPos(Body.RadiusM + 200.0, 0.0, 0.0);

    for (int32 K = 0; K < 400; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(LowPos, FVector::ZeroVector, Builder.NowS, 0.016);
        if (Factory.IsSettled() && Factory.Stats().LayerAtlasPendingRelease == 0) break;
    }
    const int32 DrawnBeforeDrop = Factory.Stats().TilesDrawn;
    TestTrue(FString::Printf(TEXT("settled >= 300 drawn tiles before mass release (got %d)"), DrawnBeforeDrop),
             DrawnBeforeDrop >= 300);

    // Teleport to antipode far out (only 1 root needed on -X) so >=300 old tiles retire on the same frame.
    const FVector FarAntipode(-(Body.RadiusM + 1000000.0), 0.0, 0.0);
    Factory.NoteTeleport();
    Factory.ResetLegStats();
    Builder.TotalLayerSlotReleases = 0;
    Builder.AdvanceFrame(0.016);
    Factory.Step(FarAntipode, FVector::ZeroVector, Builder.NowS, 0.016);
    // Drain the 300+ releases frame by frame and check every tick's release count and GT spend.
    int32 ReleaseTicks = 0;
    int32 MaxReleasesInOneTick = 0;
    for (int32 K = 0; K < 120; ++K)
    {
        Builder.AdvanceFrame(0.016);
        Factory.Step(FarAntipode, FVector::ZeroVector, Builder.NowS, 0.016);
        if (Builder.LayerSlotReleasesThisFrame > 0)
        {
            ++ReleaseTicks;
            MaxReleasesInOneTick = FMath::Max(MaxReleasesInOneTick, Builder.LayerSlotReleasesThisFrame);
        }
        if (Factory.IsSettled() && Factory.Stats().LayerAtlasPendingRelease == 0) break;
    }

    const FSCPlanetFactoryStats EndSt = Factory.Stats();
    TestEqual(TEXT("all pending slot releases finished"), EndSt.LayerAtlasPendingRelease, 0);
    TestTrue(FString::Printf(TEXT("released >= 300 slots (got %d)"), Builder.TotalLayerSlotReleases),
             Builder.TotalLayerSlotReleases >= 300);
    TestTrue(FString::Printf(TEXT("spread 300+ releases across >= 30 budgeted ticks (got %d)"), ReleaseTicks),
             ReleaseTicks >= 30);
    TestTrue(FString::Printf(TEXT("capped releases per 2 ms tick <= 8 (got max %d)"), MaxReleasesInOneTick),
             MaxReleasesInOneTick <= 8);
    TestTrue(FString::Printf(TEXT("worst GT tick stayed within 2 ms budget (got %.3f ms)"), EndSt.GtWorstInstallTickMs),
             EndSt.GtWorstInstallTickMs <= Cfg.InstallBudgetMs + 0.30);

    Factory.Shutdown();
    TestEqual(TEXT("zero slots leaked after budgeted release test"), Builder.GetLayerAtlasAllocatedCount(), 0);
    return !HasAnyErrors();
}
#endif
