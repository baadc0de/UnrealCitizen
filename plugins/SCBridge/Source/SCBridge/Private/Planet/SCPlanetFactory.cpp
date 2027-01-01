// WP-W9 §5.3, §5.4 (L): FSCPlanetFactory implementation.
#include "Planet/SCPlanetFactory.h"
#include "Misc/ScopeLock.h"
#include <cmath>
#include <limits>

DEFINE_LOG_CATEGORY_STATIC(LogSCPlanetFactory, Log, All);

struct FSCPlanetFactory::FSharedWorkerState
{
    std::atomic<bool> bCancelled{false};

    FCriticalSection PlainMutex;
    TArray<FSCPlanetBuiltPayload> CompletedPlain;

    FCriticalSection NaniteMutex;
    TArray<FSCPlanetNode> NaniteQueue;
    TSet<FSCPlanetNode> NaniteInFlight;
    TArray<FSCPlanetBuiltPayload> CompletedNanite;
    TSet<FSCPlanetNode> CompletedNaniteNodes;
    int32 ActiveNaniteWorkers = 0;
    int32 MaxNaniteWorkers = 4;
};

namespace SCPlanetFactoryUtil
{
double ExpectedTileLifeS(const FSCPlanetBody& Body, const FSCPlanetNode& Node, uint8 FinestAllowedLevel,
                         const FVector& CameraPositionM, const FVector& CameraVelocityMps,
                         const FSCPlanetHeightBound& SafeBound)
{
    const double Speed = CameraVelocityMps.Size();
    if (Speed < 1e-3 || !FMath::IsFinite(Speed))
    {
        return std::numeric_limits<double>::infinity();
    }

    double U0 = 0.0, U1 = 0.0, V0 = 0.0, V1 = 0.0;
    SCPlanetLattice::NodeUVBounds(Node, U0, U1, V0, V1);
    const double EdgeM = SCPlanetLattice::NodeMeanEdgeM(Node.Face, U0, U1, V0, V1, Body.RadiusM);
    const FSCPlanetHeightBound Clean = SafeBound.Sanitized();
    const double RMid = FMath::Max(0.0, Body.RadiusM + 0.5 * (Clean.MinM + Clean.MaxM));
    const FVector CenterM = SCPlanetLattice::NodeCenterDirection(Node) * RMid;

    const FVector VelHat = CameraVelocityMps / Speed;
    const FVector Offset = CenterM - CameraPositionM;
    const double Along = Offset | VelHat;
    const double DistSq = Offset.SizeSquared();
    const double PerpSq = FMath::Max(0.0, DistSq - Along * Along);

    // 1. Time until the camera enters this tile's split sphere (only if the speed rule allows splitting further).
    double TimeToSplit = std::numeric_limits<double>::infinity();
    if (Node.Level < FinestAllowedLevel)
    {
        const double RSplit = (SCPlanetSelection::SplitRatioK + 0.5) * EdgeM;
        const double RSplitSq = RSplit * RSplit;
        if (DistSq <= RSplitSq)
        {
            TimeToSplit = 0.0;
        }
        else if (Along > 0.0 && PerpSq < RSplitSq)
        {
            const double HitDist = FMath::Max(0.0, Along - FMath::Sqrt(RSplitSq - PerpSq));
            TimeToSplit = HitDist / Speed;
        }
    }

    // 2. Time until the camera exits this tile's parent coarsen radius (or horizon for a root tile).
    double TimeToDrop = std::numeric_limits<double>::infinity();
    if (Node.Level > Body.CoarsestLevel)
    {
        const double RDrop = 2.0 * SCPlanetSelection::SplitRatioK * (1.0 + SCPlanetSelection::HysteresisFraction) * EdgeM;
        const double RDropSq = RDrop * RDrop;
        if (PerpSq >= RDropSq)
        {
            TimeToDrop = 0.0;
        }
        else
        {
            const double ExitDist = Along + FMath::Sqrt(RDropSq - PerpSq);
            TimeToDrop = FMath::Max(0.0, ExitDist) / Speed;
        }
    }
    else
    {
        const double CamR = CameraPositionM.Size();
        const double RFloor = FMath::Max(0.0, Body.RadiusM + Body.FallbackBound.Sanitized().MinM);
        const double RHi = FMath::Max(RFloor, Body.RadiusM + Clean.MaxM);
        const double HorizonDist = FMath::Sqrt(FMath::Max(0.0, CamR * CamR - RFloor * RFloor)) +
                                   FMath::Sqrt(FMath::Max(0.0, RHi * RHi - RFloor * RFloor)) + 0.75 * EdgeM;
        const double ExitDist = Along + HorizonDist;
        TimeToDrop = FMath::Max(0.0, ExitDist) / Speed;
    }

    return FMath::Max(0.0, FMath::Min(TimeToSplit, TimeToDrop));
}

void ComputeLayerAtlasSizing(const FSCPlanetBody& Body, const FSCPlanetFactoryConfig& Config,
                             int32& OutMaxResidentTiles, int32& OutExchangeHeadroom)
{
    const int32 Depth = Body.LeafLevel >= Body.CoarsestLevel ? int32(Body.LeafLevel - Body.CoarsestLevel) : 0;
    // Per split level, tiles within radius (K + 0.5) edges split: bounding square side = 2 * ceil(K + 0.5),
    // each split adding 3 net leaves. Cap by exact full-tree leaf count on shallow test bodies.
    const int32 SplitSide = 2 * FMath::CeilToInt(SCPlanetSelection::SplitRatioK + 0.5);
    const int32 PerLevelNet = 3 * SplitSide * SplitSide;
    int32 Resident = int32(SCPlanetLattice::FaceCount) + Depth * PerLevelNet;
    if (Depth <= 10)
    {
        const int64 ExactFull = int64(SCPlanetLattice::FaceCount) << (2 * Depth);
        Resident = int32(FMath::Min<int64>(Resident, ExactFull));
    }
    const int32 OverlapAndDrainFrames = FMath::Max(1, Config.MaxDoubleDrawFrames + FMath::Max(0, Config.LayerSlotReleaseDelayFrames));
    const int32 ColdWorkers = FMath::Max(1, FMath::Max(Config.PlainWorkers, Config.ColdStartPlainWorkers));
    const int32 Exchange = FMath::Max(int32(SCPlanetLattice::FaceCount), 4 * ColdWorkers * OverlapAndDrainFrames);
    OutMaxResidentTiles = FMath::Max(1, Resident);
    OutExchangeHeadroom = FMath::Max(0, Exchange);
}
} // namespace SCPlanetFactoryUtil

void FSCPlanetFactory::FRateWindow::Reset(double InitialRate)
{
    Completions.Reset();
    BusySamples.Reset();
    LastMeasuredRate = InitialRate;
}

void FSCPlanetFactory::FRateWindow::Prune(double NowWallS, double WindowS)
{
    const double Cutoff = NowWallS - FMath::Max(0.05, WindowS);
    int32 DropC = 0;
    while (DropC < Completions.Num() && Completions[DropC] < Cutoff) ++DropC;
    if (DropC > 0) Completions.RemoveAt(0, DropC, EAllowShrinking::No);

    int32 DropB = 0;
    while (DropB < BusySamples.Num() && BusySamples[DropB].WallS < Cutoff) ++DropB;
    if (DropB > 0) BusySamples.RemoveAt(0, DropB, EAllowShrinking::No);
}

void FSCPlanetFactory::FRateWindow::NoteBusy(double NowWallS, double BusyDtS, double WindowS)
{
    Prune(NowWallS, WindowS);
    if (BusyDtS > 0.0 && FMath::IsFinite(BusyDtS))
    {
        BusySamples.Add({NowWallS, FMath::Min(BusyDtS, WindowS)});
    }
    double BusySum = 0.0;
    for (const FBusySample& S : BusySamples) BusySum += S.BusyDtS;
    BusySum = FMath::Min(BusySum, WindowS);
    if (!Completions.IsEmpty() && BusySum >= 0.25)
    {
        LastMeasuredRate = FMath::Clamp(double(Completions.Num()) / BusySum, 0.5, 10000.0);
    }
    else if (Completions.IsEmpty() && BusySum >= 0.5)
    {
        // Workers have been busy for at least 0.5 s without a single completion: cap rate downward conservatively.
        LastMeasuredRate = FMath::Min(LastMeasuredRate, FMath::Max(0.5, 1.0 / BusySum));
    }
}

void FSCPlanetFactory::FRateWindow::NoteCompletion(double NowWallS, double WindowS)
{
    Prune(NowWallS, WindowS);
    Completions.Add(NowWallS);
    double BusySum = 0.0;
    for (const FBusySample& S : BusySamples) BusySum += S.BusyDtS;
    BusySum = FMath::Min(BusySum, WindowS);
    if (BusySum >= 0.25 || (Completions.Num() >= 4 && BusySum > 1e-4))
    {
        LastMeasuredRate = FMath::Clamp(double(Completions.Num()) / BusySum, 0.5, 10000.0);
    }
}

double FSCPlanetFactory::FRateWindow::CurrentRate(double NowWallS, double WindowS, double FallbackRate) const
{
    const double Cutoff = NowWallS - FMath::Max(0.05, WindowS);
    int32 Count = 0;
    for (const double T : Completions)
        if (T >= Cutoff) ++Count;
    double BusySum = 0.0;
    for (const FBusySample& S : BusySamples)
        if (S.WallS >= Cutoff) BusySum += S.BusyDtS;
    BusySum = FMath::Min(BusySum, WindowS);
    if (Count > 0 && (BusySum >= 0.25 || (Count >= 4 && BusySum > 1e-4)))
    {
        return FMath::Clamp(double(Count) / BusySum, 0.5, 10000.0);
    }
    if (Count == 0 && BusySum >= 0.5)
    {
        const double Base = LastMeasuredRate > 0.0 ? LastMeasuredRate : FallbackRate;
        return FMath::Min(Base, FMath::Max(0.5, 1.0 / BusySum));
    }
    return LastMeasuredRate > 0.0 ? LastMeasuredRate : FallbackRate;
}

FSCPlanetFactory::FSCPlanetFactory(const FSCPlanetBody& InBody, ISCPlanetTileBuilder& InBuilder,
                                   const FSCPlanetFactoryConfig& InConfig)
    : Body(InBody)
    , Builder(InBuilder)
    , Config(InConfig)
    , Shared(MakeShared<FSharedWorkerState>())
{
    Config.PlainWorkers = FMath::Max(1, Config.PlainWorkers);
    Config.ColdStartPlainWorkers = FMath::Max(Config.PlainWorkers, Config.ColdStartPlainWorkers);
    Config.NaniteWorkers = FMath::Max(0, Config.NaniteWorkers);
    Shared->MaxNaniteWorkers = Config.NaniteWorkers;

    const double InitPlain = Config.DefaultPlainRateTilesPerSec > 0.0 ? Config.DefaultPlainRateTilesPerSec : 30.0;
    Body.PlainRateTilesPerSec = InitPlain;
    PlainRate.Reset(InitPlain);
    const double InitNanite = Config.NaniteWorkers > 0 ? Config.DefaultNaniteRatePerWorker * double(Config.NaniteWorkers) : 0.0;
    NaniteRate.Reset(InitNanite);

    if (Builder.UsesLayerAtlas())
    {
        int32 MaxResident = 0, ExchangeHeadroom = 0;
        SCPlanetFactoryUtil::ComputeLayerAtlasSizing(Body, Config, MaxResident, ExchangeHeadroom);
        Builder.InitLayerAtlas(MaxResident, ExchangeHeadroom);
    }
}

FSCPlanetFactory::~FSCPlanetFactory()
{
    Shutdown();
}

void FSCPlanetFactory::SetNaniteWorkerCount(int32 Count)
{
    Config.NaniteWorkers = FMath::Max(0, Count);
    bWorkDirty = true;
    if (Shared.IsValid())
    {
        FScopeLock Lock(&Shared->NaniteMutex);
        Shared->MaxNaniteWorkers = Config.NaniteWorkers;
    }
}

void FSCPlanetFactory::SetPlainWorkerCount(int32 Count)
{
    Config.PlainWorkers = FMath::Max(1, Count);
    Config.ColdStartPlainWorkers = FMath::Max(Config.PlainWorkers, Config.ColdStartPlainWorkers);
    bWorkDirty = true;
}

void FSCPlanetFactory::NoteTeleport()
{
    bNeedSelection = true;
    bWorkDirty = true;
    bCoveredOnce = false;
    CatchingUpRoots.Reset();
    FirstRequestedWallS.Reset();
}

void FSCPlanetFactory::ResetLegStats()
{
    DoubleDrawFrames = 0;
    MaxDoubleDrawFrames = 0;
    HolesSeen = 0;
    LevelJumpViolations = 0;
    LateTiles = 0;
    RequestToDrawTotalMs = 0.0;
    RequestToDrawSamples = 0;
    MaxRequestToDrawMs = 0.0;
    PlainShareSum = 0.0;
    PlainShareSamples = 0;
    PlainInstallTotalMs = 0.0;
    PlainInstallCount = 0;
    NaniteInstallTotalMs = 0.0;
    NaniteInstallCount = 0;
    GtWorstInstallTickMs = 0.0;
    GtWorstTileInstallMs = 0.0;
    PlainBuildTotalMs = 0.0;
    PlainBuildCount = 0;
    NaniteBuildTotalMs = 0.0;
    NaniteBuildCount = 0;
    DiscardedObsoleteCount = 0;
    NaniteDroppedUnwantedCount = 0;
    NaniteSkippedShortLifeCount = 0;
    InstallRefusalCount = 0;
    NaniteMeshesReleasedCount = 0;
    LayerUploadCount = 0;
    LayerUploadTotalMs = 0.0;
    LayerAtlasFallbackCount = 0;
    FullWorkSteps = 0;
    IdleStepsSkipped = 0;
    FirstRequestedWallS.Reset();
}

FSCPlanetNode FSCPlanetFactory::RootOf(const FSCPlanetNode& N) const
{
    const uint32 Shift = N.Level > Body.CoarsestLevel ? uint32(N.Level - Body.CoarsestLevel) : 0u;
    return {N.Face, Body.CoarsestLevel, N.I >> Shift, N.J >> Shift};
}

bool FSCPlanetFactory::DrawnEqualsWanted() const
{
    if (Drawn.Num() != LastSelection.Wanted.Num()) return false;
    for (const FSCPlanetNode& W : LastSelection.Wanted)
    {
        if (!Drawn.Contains(W)) return false;
    }
    return true;
}

bool FSCPlanetFactory::HasActionablePlainRequests() const
{
    for (const FSCPlanetNode& Req : LastSelection.Requests)
    {
        const FTileFailure* Fail = FailedTiles.Find(Req);
        if (!Fail || !Fail->bGivenUp) return true;
    }
    return false;
}

bool FSCPlanetFactory::IsNodeInActiveSwap(const FSCPlanetNode& N) const
{
    for (const FActiveSwap& S : ActiveSwaps)
    {
        if (S.Kind == ESwapKind::NaniteUpgrade)
        {
            if (S.UpgradeNode == N) return true;
        }
        else
        {
            if (S.RetiringNodes.Contains(N) || S.EnteringNodes.Contains(N)) return true;
        }
    }
    return false;
}

bool FSCPlanetFactory::HasActiveSwapInSubtree(const FSCPlanetNode& Ancestor) const
{
    auto IsDescendantOrEq = [&Ancestor](const FSCPlanetNode& N) {
        if (N.Face != Ancestor.Face || N.Level < Ancestor.Level) return false;
        const uint32 Shift = uint32(N.Level - Ancestor.Level);
        return (N.I >> Shift) == Ancestor.I && (N.J >> Shift) == Ancestor.J;
    };
    for (const FActiveSwap& S : ActiveSwaps)
    {
        if (S.Kind == ESwapKind::NaniteUpgrade)
        {
            if (IsDescendantOrEq(S.UpgradeNode)) return true;
        }
        else
        {
            for (const FSCPlanetNode& R : S.RetiringNodes)
                if (IsDescendantOrEq(R)) return true;
            for (const FSCPlanetNode& E : S.EnteringNodes)
                if (IsDescendantOrEq(E)) return true;
        }
    }
    return false;
}

void FSCPlanetFactory::RecordTileFailure(const FSCPlanetNode& Node, double NowWallS)
{
    FTileFailure& Fail = FailedTiles.FindOrAdd(Node);
    ++Fail.Attempts;
    if (Fail.Attempts >= Config.MaxTileRetries)
    {
        if (!Fail.bGivenUp)
        {
            Fail.bGivenUp = true;
            ++GivenUpTileCount;
            UE_LOGF(LogSCPlanetFactory, Warning, "PLANET_TILE_GIVEUP (%u,%u,%u,%u) after %d attempts",
                    Node.Face, Node.Level, Node.I, Node.J, Fail.Attempts);
        }
    }
    else
    {
        const double BackoffS = Config.InitialTileBackoffS * double(1 << (Fail.Attempts - 1));
        Fail.RetryAfterWallS = NowWallS + BackoffS;
    }
}

void FSCPlanetFactory::AddToDrawn(const FSCPlanetNode& Node)
{
    bool bAlready = false;
    Drawn.Add(Node, &bAlready);
    if (!bAlready)
    {
        if (const FBuiltTile* Entry = Built.Find(Node); Entry && Entry->Form == ESCPlanetTileForm::Plain)
        {
            ++DrawnPlainCount;
        }
    }
}

void FSCPlanetFactory::RemoveFromDrawn(const FSCPlanetNode& Node)
{
    if (Drawn.Remove(Node) > 0)
    {
        if (const FBuiltTile* Entry = Built.Find(Node); Entry && Entry->Form == ESCPlanetTileForm::Plain)
        {
            DrawnPlainCount = FMath::Max(0, DrawnPlainCount - 1);
        }
    }
}

void FSCPlanetFactory::ReleaseMeshTracked(uint64& Handle, ESCPlanetTileForm Form, FFrameGtBudget* Budget)
{
    if (Handle == 0) return;
    double Ms = 0.0;
    Builder.ReleaseMesh(Handle, Form, &Ms);
    EstReleaseMs.Add(Ms);
    if (Budget) Budget->Charge(Ms);
    if (Form == ESCPlanetTileForm::Nanite) ++NaniteMeshesReleasedCount;
    Handle = 0;
}

void FSCPlanetFactory::DestroyComponentTracked(uint64& Handle, FFrameGtBudget* Budget)
{
    if (Handle == 0) return;
    double Ms = 0.0;
    Builder.DestroyTileComponent(Handle, &Ms);
    EstDestroyMs.Add(Ms);
    if (Budget) Budget->Charge(Ms);
    Handle = 0;
}

uint64 FSCPlanetFactory::RegisterComponentTracked(const FSCPlanetNode& Node, uint64 MeshHandle,
                                                  ESCPlanetTileForm Form, FFrameGtBudget& Budget,
                                                  int32 LayerSlot, float TileStepM, int32 TileQuads)
{
    double Ms = 0.0;
    const uint64 Comp = Builder.RegisterTileComponent(Node, MeshHandle, Form, &Ms, LayerSlot, TileStepM, TileQuads);
    EstRegisterMs.Add(Ms);
    Budget.Charge(Ms);
    // A new component starts without the edge flags; RefreshCoarseEdgeMasks only writes a tile's flags when they change.
    if (const FBuiltTile* Entry = Built.Find(Node); Entry && Comp != 0 && Entry->CoarseEdgeMask != 0)
    {
        Builder.SetTileCoarseEdges(Comp, Entry->CoarseEdgeMask);
    }
    return Comp;
}

void FSCPlanetFactory::AcquireAndUploadLayerSlot(const FSCPlanetNode& Node, FBuiltTile& Entry, FFrameGtBudget& Budget)
{
    if (!Builder.UsesLayerAtlas() || Entry.LayerPosts.IsEmpty() || Entry.LayerSlot != INDEX_NONE) return;

    const int32 Slot = Builder.AcquireLayerSlot();
    if (Slot == INDEX_NONE)
    {
        // Atlas full: never steal or alias a slot in use; tile falls back to vertex colours and retries when slots return.
        ++LayerAtlasFallbackCount;
        PendingLayerBackfill.Add(Node);
        return;
    }

    double UploadMs = 0.0;
    if (Builder.UploadLayerSlot(Slot, Entry.LayerPosts, &UploadMs))
    {
        Entry.LayerSlot = Slot;
        PendingLayerBackfill.Remove(Node);
        EstLayerUploadMs.Add(UploadMs);
        Budget.Charge(UploadMs);
        LayerUploadTotalMs += UploadMs;
        ++LayerUploadCount;
        GtWorstTileInstallMs = FMath::Max(GtWorstTileInstallMs, UploadMs);
    }
    else
    {
        Builder.ReleaseUnboundLayerSlot(Slot);
        ++LayerAtlasFallbackCount;
        PendingLayerBackfill.Add(Node);
    }
}

void FSCPlanetFactory::QueueLayerSlotRelease(int32& Slot, uint64 RetiredComponentHandle)
{
    if (Slot == INDEX_NONE) return;
    if (RetiredComponentHandle == 0)
    {
        Builder.ReleaseUnboundLayerSlot(Slot);
        Slot = INDEX_NONE;
        return;
    }
    PendingSlotReleases.Add({Slot, RetiredComponentHandle, FMath::Max(0, Config.LayerSlotReleaseDelayFrames)});
    Slot = INDEX_NONE;
    bWorkDirty = true;
}

void FSCPlanetFactory::ProcessPendingSlotReleases(FFrameGtBudget& Budget, bool& bOutDidWork, bool& bOutDeferred)
{
    // First advance frame counters on entries still waiting for frames-in-flight delay.
    for (FPendingSlotRelease& Item : PendingSlotReleases)
    {
        if (Item.FramesRemaining > 0) --Item.FramesRemaining;
    }

    // Drain due releases within the frame GT budget (always allowing at least one piece per frame so it finishes).
    for (int32 I = PendingSlotReleases.Num() - 1; I >= 0; --I)
    {
        FPendingSlotRelease& Item = PendingSlotReleases[I];
        if (Item.FramesRemaining > 0) continue;

        if (!Budget.CanAfford(EstSlotReleaseMs.Expected()))
        {
            bOutDeferred = true;
            break;
        }
        double FenceMs = 0.0;
        const bool bFenceReady = Builder.IsLayerSlotFenceComplete(Item.RetiredComponentHandle, &FenceMs);
        Budget.Charge(FenceMs);
        if (!bFenceReady)
        {
            EstSlotReleaseMs.Add(FenceMs);
            Budget.FinishPiece();
            continue;
        }
        double ReleaseMs = 0.0;
        if (Builder.ReleaseLayerSlot(Item.Slot, Item.RetiredComponentHandle, &ReleaseMs))
        {
            Budget.Charge(ReleaseMs);
            EstSlotReleaseMs.Add(FenceMs + ReleaseMs);
            Budget.FinishPiece();
            PendingSlotReleases.RemoveAtSwap(I, EAllowShrinking::No);
            bOutDidWork = true;
        }
        else
        {
            EstSlotReleaseMs.Add(FenceMs + ReleaseMs);
            Budget.FinishPiece();
        }
    }
}

void FSCPlanetFactory::ProcessLayerSlotBackfill(const FVector& CameraPositionM, FFrameGtBudget& Budget,
                                                bool& bOutDidWork, bool& bOutDeferred)
{
    if (!Builder.UsesLayerAtlas() || PendingLayerBackfill.IsEmpty()) return;
    if (Builder.GetLayerAtlasAllocatedCount() >= Builder.GetLayerAtlasCapacity()) return;

    struct FBackfillCandidate
    {
        FSCPlanetNode Node;
        double DistSqM = 0.0;
    };
    TArray<FBackfillCandidate> Candidates;
    Candidates.Reserve(PendingLayerBackfill.Num());
    for (auto It = PendingLayerBackfill.CreateIterator(); It; ++It)
    {
        const FSCPlanetNode Node = *It;
        const FBuiltTile* Entry = Built.Find(Node);
        if (!Entry || Entry->LayerSlot != INDEX_NONE || Entry->LayerPosts.IsEmpty() || Entry->ComponentHandle == 0)
        {
            It.RemoveCurrent();
            continue;
        }
        if (IsNodeInActiveSwap(Node)) continue; // retry next frame once swap settles
        const double RMid = FMath::Max(0.0, Body.RadiusM + 0.5 * (Entry->HeightRange.MinM + Entry->HeightRange.MaxM));
        const FVector CenterM = SCPlanetLattice::NodeCenterDirection(Node) * RMid;
        Candidates.Add({Node, (CenterM - CameraPositionM).SizeSquared()});
    }
    if (Candidates.IsEmpty()) return;

    Candidates.Sort([](const FBackfillCandidate& A, const FBackfillCandidate& B) {
        return A.DistSqM != B.DistSqM ? A.DistSqM < B.DistSqM : A.Node.Key() < B.Node.Key();
    });

    for (const FBackfillCandidate& Cand : Candidates)
    {
        if (Builder.GetLayerAtlasAllocatedCount() >= Builder.GetLayerAtlasCapacity()) break;
        if (!Budget.CanAfford(EstLayerUploadMs.Expected()))
        {
            bOutDeferred = true;
            break;
        }
        FBuiltTile* Entry = Built.Find(Cand.Node);
        if (!Entry || Entry->LayerSlot != INDEX_NONE || Entry->ComponentHandle == 0) continue;

        const int32 Slot = Builder.AcquireLayerSlot();
        if (Slot == INDEX_NONE) break;

        double UploadMs = 0.0;
        double BindMs = 0.0;
        if (Builder.UploadLayerSlot(Slot, Entry->LayerPosts, &UploadMs) &&
            Builder.BindLayerSlotToComponent(Entry->ComponentHandle, Slot, Entry->TileStepM, Entry->TileQuads, &BindMs))
        {
            Entry->LayerSlot = Slot;
            PendingLayerBackfill.Remove(Cand.Node);
            const double TotalMs = UploadMs + BindMs;
            EstLayerUploadMs.Add(TotalMs);
            Budget.Charge(TotalMs);
            Budget.FinishPiece();
            LayerUploadTotalMs += UploadMs;
            ++LayerUploadCount;
            GtWorstTileInstallMs = FMath::Max(GtWorstTileInstallMs, TotalMs);
            bOutDidWork = true;
        }
        else
        {
            Builder.ReleaseUnboundLayerSlot(Slot);
            Budget.Charge(UploadMs + BindMs);
            Budget.FinishPiece();
            break;
        }
    }
}

void FSCPlanetFactory::RefreshCoarseEdgeMasks()
{
    if (!Builder.UsesLayerAtlas() || Drawn.IsEmpty()) return;

    TSet<uint64> DrawnKeys;
    DrawnKeys.Reserve(Drawn.Num());
    for (const FSCPlanetNode& D : Drawn) DrawnKeys.Add(D.Key());

    auto CoveringLevel = [&](const FSCPlanetNode& Target) -> int32 {
        FSCPlanetNode Cur = Target;
        while (true)
        {
            if (DrawnKeys.Contains(Cur.Key())) return int32(Cur.Level);
            if (Cur.Level <= Body.CoarsestLevel) return -1;
            Cur = Cur.Parent();
        }
    };

    constexpr int32 Cardinal[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    auto MaskFor = [&](const FSCPlanetNode& N) -> uint8 {
        if (N.Level <= Body.CoarsestLevel) return 0;
        uint8 Mask = 0;
        for (int32 Dir = 0; Dir < 4; ++Dir)
        {
            const FSCPlanetNode Nbr = SCPlanetLattice::StepNode(N, Cardinal[Dir][0], Cardinal[Dir][1]);
            const int32 NbrLevel = CoveringLevel(Nbr);
            if (NbrLevel >= 0 && NbrLevel < int32(N.Level)) Mask |= uint8(1u << Dir);
        }
        return Mask;
    };

    for (const FSCPlanetNode& N : Drawn)
    {
        if (FBuiltTile* Entry = Built.Find(N); Entry && Entry->ComponentHandle != 0)
        {
            const uint8 NewMask = MaskFor(N);
            if (NewMask != Entry->CoarseEdgeMask)
            {
                Entry->CoarseEdgeMask = NewMask;
                Builder.SetTileCoarseEdges(Entry->ComponentHandle, NewMask);
            }
        }
    }
    for (const FActiveSwap& Swap : ActiveSwaps)
    {
        if (Swap.Kind == ESwapKind::NaniteUpgrade)
        {
            if (const FBuiltTile* Entry = Built.Find(Swap.UpgradeNode); Entry && Swap.UpgradeNewComp != 0)
            {
                Builder.SetTileCoarseEdges(Swap.UpgradeNewComp, Entry->CoarseEdgeMask);
            }
        }
        else
        {
            for (const FSCPlanetNode& E : Swap.EnteringNodes)
            {
                if (FBuiltTile* Entry = Built.Find(E); Entry && Entry->ComponentHandle != 0)
                {
                    const uint8 NewMask = MaskFor(E);
                    if (NewMask != Entry->CoarseEdgeMask)
                    {
                        Entry->CoarseEdgeMask = NewMask;
                        Builder.SetTileCoarseEdges(Entry->ComponentHandle, NewMask);
                    }
                }
            }
        }
    }
}

void FSCPlanetFactory::RetireAndDropBuiltNode(const FSCPlanetNode& Node, FFrameGtBudget* Budget)
{
    PendingLayerBackfill.Remove(Node);
    FBuiltTile* Entry = Built.Find(Node);
    if (!Entry) return;
    // Always destroy the component's render state BEFORE calling ReleaseMesh (SCRuntimeMesh::Release contract)
    // and queue any owned layer-atlas slot for deferred release after in-flight GPU frames clear.
    const uint64 RetiredComp = Entry->ComponentHandle;
    DestroyComponentTracked(Entry->ComponentHandle, Budget);
    QueueLayerSlotRelease(Entry->LayerSlot, RetiredComp);
    ReleaseMeshTracked(Entry->MeshHandle, Entry->Form, Budget);
    ReleaseMeshTracked(Entry->PendingNaniteMeshHandle, ESCPlanetTileForm::Nanite, Budget);
    Built.Remove(Node);
}

void FSCPlanetFactory::RecordFirstDrawn(const FSCPlanetNode& Node, double NowWallS)
{
    double RequestedAt = 0.0;
    if (FirstRequestedWallS.RemoveAndCopyValue(Node, RequestedAt))
    {
        const double LatencyS = FMath::Max(0.0, NowWallS - RequestedAt);
        const double LatencyMs = LatencyS * 1000.0;
        RequestToDrawTotalMs += LatencyMs;
        ++RequestToDrawSamples;
        MaxRequestToDrawMs = FMath::Max(MaxRequestToDrawMs, LatencyMs);
        if (LatencyS > Config.LateTileThresholdS)
        {
            ++LateTiles;
        }
    }
}

void FSCPlanetFactory::RunSelection(const FVector& CameraPositionM, const FVector& CameraVelocityMps, double NowWallS)
{
    Body.PlainRateTilesPerSec = PlainRate.CurrentRate(NowWallS, Config.RateWindowS, Config.DefaultPlainRateTilesPerSec);

    TMap<FSCPlanetNode, FSCPlanetHeightBound> BuiltRanges;
    BuiltRanges.Reserve(Built.Num());
    for (const TPair<FSCPlanetNode, FBuiltTile>& Pair : Built)
    {
        BuiltRanges.Add(Pair.Key, Pair.Value.HeightRange);
    }

    FSCPlanetSelectionInput SelIn;
    SelIn.CameraPositionM = CameraPositionM;
    SelIn.CameraVelocityMps = CameraVelocityMps;
    SelIn.Body = Body;
    SelIn.Built = &BuiltRanges;
    SelIn.Bounds = Builder.Bounds();
    SelIn.BoundCache = &BoundCache;
    SelIn.MaxBoundQuestions = Config.MaxBoundQuestionsPerTick;

    LastSelection = SCPlanetSelection::Select(SelIn);
    bNeedSelection = LastSelection.BudgetFallbacks > 0;

    // Record first-request timestamps for newly wanted requests (drop timestamps for nodes no longer requested/wanted).
    TSet<FSCPlanetNode> ActiveNeeded;
    ActiveNeeded.Reserve(LastSelection.Wanted.Num() + LastSelection.Requests.Num());
    for (const FSCPlanetNode& W : LastSelection.Wanted) ActiveNeeded.Add(W);
    for (const FSCPlanetNode& R : LastSelection.Requests)
    {
        ActiveNeeded.Add(R);
        if (!FirstRequestedWallS.Contains(R) && !Drawn.Contains(R))
        {
            FirstRequestedWallS.Add(R, NowWallS);
        }
    }
    for (auto It = FirstRequestedWallS.CreateIterator(); It; ++It)
    {
        if (!ActiveNeeded.Contains(It->Key) || Drawn.Contains(It->Key))
        {
            It.RemoveCurrent();
        }
    }
}

bool FSCPlanetFactory::HarvestWorkers(double NowWallS)
{
    bool bAnyHarvested = false;
    TArray<FSCPlanetBuiltPayload> DonePlain;
    {
        FScopeLock Lock(&Shared->PlainMutex);
        DonePlain = MoveTemp(Shared->CompletedPlain);
    }
    for (FSCPlanetBuiltPayload& Item : DonePlain)
    {
        bAnyHarvested = true;
        PlainInFlight.Remove(Item.Node);
        if (Item.Data.IsValid())
        {
            PlainBuildTotalMs += Item.WorkerBuildMs;
            ++PlainBuildCount;
            PendingPlainInstall.Add({MoveTemp(Item), 0.0});
        }
        else if (!Shared->bCancelled.load())
        {
            UE_LOGF(LogSCPlanetFactory, Warning, "PLANET_TILE_FAIL (%u,%u,%u,%u): %ls",
                    Item.Node.Face, Item.Node.Level, Item.Node.I, Item.Node.J, *Item.Error);
            RecordTileFailure(Item.Node, NowWallS);
        }
    }

    TArray<FSCPlanetBuiltPayload> DoneNanite;
    {
        FScopeLock Lock(&Shared->NaniteMutex);
        DoneNanite = MoveTemp(Shared->CompletedNanite);
        Shared->CompletedNaniteNodes.Reset();
    }
    for (FSCPlanetBuiltPayload& Item : DoneNanite)
    {
        bAnyHarvested = true;
        if (Item.Data.IsValid())
        {
            NaniteBuildTotalMs += Item.WorkerBuildMs;
            ++NaniteBuildCount;
            PendingNaniteInstall.Add({MoveTemp(Item), 0.0});
        }
        else if (!Shared->bCancelled.load())
        {
            UE_LOGF(LogSCPlanetFactory, Warning, "PLANET_NANITE_FAIL (%u,%u,%u,%u): %ls",
                    Item.Node.Face, Item.Node.Level, Item.Node.I, Item.Node.J, *Item.Error);
        }
    }
    return bAnyHarvested;
}

void FSCPlanetFactory::ProcessPlainInstalls(double NowWallS, FFrameGtBudget& Budget,
                                            bool& bOutDidWork, bool& bOutDeferred)
{
    if (PendingPlainInstall.IsEmpty()) return;

    TSet<FSCPlanetNode> StillNeededPlain;
    StillNeededPlain.Reserve(LastSelection.Wanted.Num() + LastSelection.Requests.Num());
    for (const FSCPlanetNode& N : LastSelection.Wanted) StillNeededPlain.Add(N);
    for (const FSCPlanetNode& N : LastSelection.Requests) StillNeededPlain.Add(N);

    // Coarse before fine so parents always install before children regardless of worker finish order.
    if (PendingPlainInstall.Num() > 1)
    {
        PendingPlainInstall.Sort([](const FPendingInstall& A, const FPendingInstall& B) {
            return A.Payload.Node.Level != B.Payload.Node.Level
                ? A.Payload.Node.Level < B.Payload.Node.Level
                : A.Payload.Node.Key() < B.Payload.Node.Key();
        });
    }

    bool bBudgetRefusedPlain = false;
    int32 Cursor = 0;
    while (Cursor < PendingPlainInstall.Num())
    {
        const FSCPlanetNode Node = PendingPlainInstall[Cursor].Payload.Node;
        if (Built.Contains(Node))
        {
            PendingPlainInstall.RemoveAt(Cursor, EAllowShrinking::No);
            continue;
        }
        if (!StillNeededPlain.Contains(Node))
        {
            PendingPlainInstall.RemoveAt(Cursor, EAllowShrinking::No);
            ++DiscardedObsoleteCount;
            continue;
        }
        if (bBudgetRefusedPlain || NowWallS < PendingPlainInstall[Cursor].RetryAfterWallS)
        {
            ++Cursor;
            continue;
        }
        if (!Budget.CanAfford(EstPlainInstallMs.Expected()))
        {
            bOutDeferred = true;
            ++Cursor;
            continue;
        }

        uint64 MeshHandle = 0;
        double InstallMs = 0.0;
        FString InstallErr;
        const ESCPlanetInstallStatus Status =
            Builder.InstallMesh(PendingPlainInstall[Cursor].Payload, MeshHandle, InstallMs, InstallErr);
        Budget.Charge(InstallMs);
        Budget.FinishPiece();
        bOutDidWork = true;

        if (Status == ESCPlanetInstallStatus::PageBudgetRefused)
        {
            // Parent stays drawn; do not retry on the next frame (wait 1 s).
            PendingPlainInstall[Cursor].RetryAfterWallS = NowWallS + Config.PageBudgetRetryDelayS;
            ++InstallRefusalCount;
            bBudgetRefusedPlain = true;
            ++Cursor;
            continue;
        }
        if (Status != ESCPlanetInstallStatus::Installed || MeshHandle == 0)
        {
            UE_LOGF(LogSCPlanetFactory, Warning, "PLANET_INSTALL_FAIL (%u,%u,%u,%u): %ls",
                    Node.Face, Node.Level, Node.I, Node.J, *InstallErr);
            PendingPlainInstall.RemoveAt(Cursor, EAllowShrinking::No);
            RecordTileFailure(Node, NowWallS);
            continue;
        }

        const FSCPlanetHeightBound Range = PendingPlainInstall[Cursor].Payload.HeightRange;
        TArray<uint16> LayerPosts = MoveTemp(PendingPlainInstall[Cursor].Payload.LayerPosts);
        const float TileStepM = PendingPlainInstall[Cursor].Payload.TileStepM;
        const int32 TileQuads = PendingPlainInstall[Cursor].Payload.TileQuads;
        PendingPlainInstall.RemoveAt(Cursor, EAllowShrinking::No);
        FailedTiles.Remove(Node);

        FBuiltTile Entry;
        Entry.MeshHandle = MeshHandle;
        Entry.Form = ESCPlanetTileForm::Plain;
        Entry.HeightRange = Range;
        Entry.LayerPosts = MoveTemp(LayerPosts);
        Entry.TileStepM = TileStepM;
        Entry.TileQuads = TileQuads;
        Built.Add(Node, MoveTemp(Entry));

        EstPlainInstallMs.Add(InstallMs);
        PlainInstallTotalMs += InstallMs;
        ++PlainInstallCount;
        GtWorstTileInstallMs = FMath::Max(GtWorstTileInstallMs, InstallMs);
        PlainRate.NoteCompletion(NowWallS, Config.RateWindowS);
        bNeedSelection = true;
        bWorkDirty = true;
    }
}

void FSCPlanetFactory::ProcessNaniteInstalls(double NowWallS, FFrameGtBudget& Budget,
                                             bool& bOutDidWork, bool& bOutDeferred)
{
    if (PendingNaniteInstall.IsEmpty()) return;

    TSet<FSCPlanetNode> StillWantedNanite;
    StillWantedNanite.Reserve(LastSelection.Wanted.Num());
    for (const FSCPlanetNode& N : LastSelection.Wanted) StillWantedNanite.Add(N);

    if (PendingNaniteInstall.Num() > 1)
    {
        PendingNaniteInstall.Sort([](const FPendingInstall& A, const FPendingInstall& B) {
            return A.Payload.Node.Level != B.Payload.Node.Level
                ? A.Payload.Node.Level < B.Payload.Node.Level
                : A.Payload.Node.Key() < B.Payload.Node.Key();
        });
    }

    bool bBudgetRefusedNanite = false;
    int32 Cursor = 0;
    while (Cursor < PendingNaniteInstall.Num())
    {
        const FSCPlanetNode Node = PendingNaniteInstall[Cursor].Payload.Node;
        FBuiltTile* Existing = Built.Find(Node);
        if (!StillWantedNanite.Contains(Node) || !Existing)
        {
            PendingNaniteInstall.RemoveAt(Cursor, EAllowShrinking::No);
            ++NaniteDroppedUnwantedCount;
            ++DiscardedObsoleteCount;
            continue;
        }
        if (Existing->Form == ESCPlanetTileForm::Nanite || Existing->PendingNaniteMeshHandle != 0)
        {
            PendingNaniteInstall.RemoveAt(Cursor, EAllowShrinking::No);
            continue;
        }
        if (bBudgetRefusedNanite || NowWallS < PendingNaniteInstall[Cursor].RetryAfterWallS)
        {
            ++Cursor;
            continue;
        }
        if (!Budget.CanAfford(EstNaniteInstallMs.Expected()))
        {
            bOutDeferred = true;
            ++Cursor;
            continue;
        }

        uint64 MeshHandle = 0;
        double InstallMs = 0.0;
        FString InstallErr;
        const ESCPlanetInstallStatus Status =
            Builder.InstallMesh(PendingNaniteInstall[Cursor].Payload, MeshHandle, InstallMs, InstallErr);
        Budget.Charge(InstallMs);
        Budget.FinishPiece();
        bOutDidWork = true;

        if (Status == ESCPlanetInstallStatus::PageBudgetRefused)
        {
            // Plain tile stays drawn; wait 1 s before retrying.
            PendingNaniteInstall[Cursor].RetryAfterWallS = NowWallS + Config.PageBudgetRetryDelayS;
            ++InstallRefusalCount;
            bBudgetRefusedNanite = true;
            ++Cursor;
            continue;
        }
        if (Status != ESCPlanetInstallStatus::Installed || MeshHandle == 0)
        {
            UE_LOGF(LogSCPlanetFactory, Warning, "PLANET_NANITE_INSTALL_FAIL (%u,%u,%u,%u): %ls",
                    Node.Face, Node.Level, Node.I, Node.J, *InstallErr);
            PendingNaniteInstall.RemoveAt(Cursor, EAllowShrinking::No);
            continue;
        }

        PendingNaniteInstall.RemoveAt(Cursor, EAllowShrinking::No);
        Existing->PendingNaniteMeshHandle = MeshHandle;

        EstNaniteInstallMs.Add(InstallMs);
        NaniteInstallTotalMs += InstallMs;
        ++NaniteInstallCount;
        GtWorstTileInstallMs = FMath::Max(GtWorstTileInstallMs, InstallMs);
        NaniteRate.NoteCompletion(NowWallS, Config.RateWindowS);
        bWorkDirty = true;
    }
}

void FSCPlanetFactory::AdvanceActiveSwaps(const TSet<uint64>& VisibleRoots, double NowWallS, FFrameGtBudget& Budget,
                                          bool& bOutHadOverlap, bool& bOutDidWork, bool& bOutDeferred)
{
    // Oldest first: the first piece of a frame, which may be dearer than the budget, goes to the swap that stood longest.
    for (int32 Idx = 0; Idx < ActiveSwaps.Num(); ++Idx)
    {
        FActiveSwap& Swap = ActiveSwaps[Idx];

        // If the swap's root went under the horizon, tear down both sides as one budgeted piece.
        if (!VisibleRoots.Contains(Swap.RootNode.Key()))
        {
            const double DestroyEst = EstDestroyMs.Expected();
            const double ReleaseEst = EstReleaseMs.Expected();
            const double ExpectedTeardownMs = (Swap.Kind == ESwapKind::NaniteUpgrade)
                ? (2.0 * DestroyEst + ReleaseEst)
                : (double(Swap.EnteringNodes.Num() + Swap.RetiringNodes.Num()) * DestroyEst);
            if (!Budget.CanAfford(ExpectedTeardownMs))
            {
                bOutDeferred = true;
                continue;
            }
            if (Swap.Kind == ESwapKind::NaniteUpgrade)
            {
                const uint64 RetiredNew = Swap.UpgradeNewComp;
                DestroyComponentTracked(Swap.UpgradeNewComp, &Budget);
                ReleaseMeshTracked(Swap.UpgradeNewMesh, ESCPlanetTileForm::Nanite, &Budget);
                if (FBuiltTile* Entry = Built.Find(Swap.UpgradeNode))
                {
                    const uint64 RetiredOld = Entry->ComponentHandle;
                    DestroyComponentTracked(Entry->ComponentHandle, &Budget);
                    QueueLayerSlotRelease(Entry->LayerSlot, RetiredOld != 0 ? RetiredOld : RetiredNew);
                }
                RemoveFromDrawn(Swap.UpgradeNode);
            }
            else
            {
                for (const FSCPlanetNode& E : Swap.EnteringNodes)
                {
                    if (FBuiltTile* Entry = Built.Find(E))
                    {
                        const uint64 RetiredComp = Entry->ComponentHandle;
                        DestroyComponentTracked(Entry->ComponentHandle, &Budget);
                        QueueLayerSlotRelease(Entry->LayerSlot, RetiredComp);
                    }
                }
                for (const FSCPlanetNode& R : Swap.RetiringNodes)
                {
                    if (FBuiltTile* Entry = Built.Find(R))
                    {
                        const uint64 RetiredComp = Entry->ComponentHandle;
                        DestroyComponentTracked(Entry->ComponentHandle, &Budget);
                        QueueLayerSlotRelease(Entry->LayerSlot, RetiredComp);
                    }
                    RemoveFromDrawn(R);
                }
            }
            Budget.FinishPiece();
            ActiveSwaps.RemoveAt(Idx--, EAllowShrinking::No);
            bOutDidWork = true;
            continue;
        }

        if (Swap.Kind == ESwapKind::RootEntry)
        {
            const FSCPlanetNode RootNode = Swap.EnteringNodes[0];
            const FBuiltTile* Entry = Built.Find(RootNode);
            if (Entry && Entry->ComponentHandle != 0 && Builder.HasSceneProxy(Entry->ComponentHandle))
            {
                AddToDrawn(RootNode);
                if (Swap.bNewRootAfterCover)
                {
                    CatchingUpRoots.Add(RootOf(RootNode).Key());
                }
                RecordFirstDrawn(RootNode, NowWallS);
                ActiveSwaps.RemoveAt(Idx--, EAllowShrinking::No);
                bOutDidWork = true;
            }
            // RootEntry has no retiring parent, so it is not double-drawing.
            continue;
        }

        if (Swap.Kind == ESwapKind::NaniteUpgrade)
        {
            if (Builder.HasSceneProxy(Swap.UpgradeNewComp))
            {
                const double ExpectedRetireMs = EstDestroyMs.Expected() + EstReleaseMs.Expected();
                if (!Budget.CanAfford(ExpectedRetireMs))
                {
                    // Budget full: keep both standing until the next frame; never retire plain first.
                    ++Swap.OverlapFrames;
                    MaxDoubleDrawFrames = FMath::Max(MaxDoubleDrawFrames, Swap.OverlapFrames);
                    bOutHadOverlap = true;
                    bOutDeferred = true;
                    continue;
                }
                DestroyComponentTracked(Swap.UpgradeOldComp, &Budget);
                ReleaseMeshTracked(Swap.UpgradeOldMesh, ESCPlanetTileForm::Plain, &Budget);
                Budget.FinishPiece();
                if (FBuiltTile* Entry = Built.Find(Swap.UpgradeNode))
                {
                    if (Drawn.Contains(Swap.UpgradeNode) && Entry->Form == ESCPlanetTileForm::Plain)
                    {
                        DrawnPlainCount = FMath::Max(0, DrawnPlainCount - 1);
                    }
                    Entry->ComponentHandle = Swap.UpgradeNewComp;
                    Entry->MeshHandle = Swap.UpgradeNewMesh;
                    Entry->Form = ESCPlanetTileForm::Nanite;
                }
                ActiveSwaps.RemoveAt(Idx--, EAllowShrinking::No);
                bOutDidWork = true;
            }
            else
            {
                ++Swap.OverlapFrames;
                MaxDoubleDrawFrames = FMath::Max(MaxDoubleDrawFrames, Swap.OverlapFrames);
                bOutHadOverlap = true;
            }
            continue;
        }

        bool bAllProxiesReady = true;
        for (const FSCPlanetNode& E : Swap.EnteringNodes)
        {
            const FBuiltTile* Entry = Built.Find(E);
            if (!Entry || Entry->ComponentHandle == 0 || !Builder.HasSceneProxy(Entry->ComponentHandle))
            {
                bAllProxiesReady = false;
                break;
            }
        }

        if (bAllProxiesReady)
        {
            const double ExpectedRetireMs = double(Swap.RetiringNodes.Num()) * EstDestroyMs.Expected();
            if (!Budget.CanAfford(ExpectedRetireMs))
            {
                // Budget full: keep the whole family standing together until next frame (parent never goes first).
                ++Swap.OverlapFrames;
                MaxDoubleDrawFrames = FMath::Max(MaxDoubleDrawFrames, Swap.OverlapFrames);
                bOutHadOverlap = true;
                bOutDeferred = true;
                continue;
            }
            for (const FSCPlanetNode& R : Swap.RetiringNodes)
            {
                if (FBuiltTile* Entry = Built.Find(R))
                {
                    const uint64 RetiredComp = Entry->ComponentHandle;
                    DestroyComponentTracked(Entry->ComponentHandle, &Budget);
                    QueueLayerSlotRelease(Entry->LayerSlot, RetiredComp);
                }
                RemoveFromDrawn(R);
            }
            Budget.FinishPiece();
            for (const FSCPlanetNode& E : Swap.EnteringNodes)
            {
                AddToDrawn(E);
                RecordFirstDrawn(E, NowWallS);
            }
            ActiveSwaps.RemoveAt(Idx--, EAllowShrinking::No);
            bOutDidWork = true;
        }
        else
        {
            ++Swap.OverlapFrames;
            MaxDoubleDrawFrames = FMath::Max(MaxDoubleDrawFrames, Swap.OverlapFrames);
            bOutHadOverlap = true;
        }
    }
}

void FSCPlanetFactory::LaunchNewSwaps(const TSet<uint64>& VisibleRoots, double NowWallS, FFrameGtBudget& Budget,
                                      bool& bOutHadOverlap, bool& bOutDidWork, bool& bOutDeferred)
{
    if (!Builder.ArePipelinesWarm()) return;

    TSet<uint64> PrevDrawnRoots;
    for (const FSCPlanetNode& D : Drawn) PrevDrawnRoots.Add(RootOf(D).Key());

    TSet<uint64> WantedSet;
    WantedSet.Reserve(LastSelection.Wanted.Num());
    for (const FSCPlanetNode& W : LastSelection.Wanted) WantedSet.Add(W.Key());

    // Loop while synchronous proxy creation immediately commits swaps (capped at MaxLevel + 2 passes so cold start
    // settles in minimal ticks when proxies appear synchronously, while async proxies pause cleanly after one wave).
    constexpr int32 MaxSyncPasses = int32(SCPlanetLattice::MaxLevel) + 2;
    for (int32 Pass = 0; Pass < MaxSyncPasses; ++Pass)
    {
        // Strict ancestors of Drawn nodes: only these can be coarsen candidates (never descendants of Drawn!).
        TSet<uint64> DrawnStrictAncestors;
        DrawnStrictAncestors.Reserve(Drawn.Num());
        for (const FSCPlanetNode& D : Drawn)
        {
            FSCPlanetNode Cur = D;
            while (Cur.Level > Body.CoarsestLevel)
            {
                Cur = Cur.Parent();
                bool bSeen = false;
                DrawnStrictAncestors.Add(Cur.Key(), &bSeen);
                if (bSeen) break;
            }
        }

        // Expose only 1-level refine candidates and valid coarsen/root candidates whose nodes are not in an active swap.
        TSet<FSCPlanetNode> SwappableBuilt;
        SwappableBuilt.Reserve(Built.Num());
        for (const FSCPlanetNode& D : Drawn) SwappableBuilt.Add(D);

        for (const TPair<FSCPlanetNode, FBuiltTile>& Pair : Built)
        {
            const FSCPlanetNode& N = Pair.Key;
            if (Drawn.Contains(N)) continue;
            if (IsNodeInActiveSwap(N)) continue;

            // Root: enters alone, or replaces everything below it once no swap below it is under way
            if (N.Level == Body.CoarsestLevel)
            {
                if (!HasActiveSwapInSubtree(N)) SwappableBuilt.Add(N);
                continue;
            }
            // Direct child of a drawn parent (strictly 1-level refine step)
            const FSCPlanetNode P = N.Parent();
            if (Drawn.Contains(P) && !IsNodeInActiveSwap(P))
            {
                SwappableBuilt.Add(N);
                continue;
            }
            // Built wanted leaf strictly coarser than drawn descendants (coarsen candidate)
            if (WantedSet.Contains(N.Key()) && DrawnStrictAncestors.Contains(N.Key()) && !HasActiveSwapInSubtree(N))
            {
                SwappableBuilt.Add(N);
            }
        }

        TSet<FSCPlanetNode> TrialDrawn = Drawn;
        const FSCPlanetSwapResult SwapRes =
            SCPlanetSelection::StepSwap(Body, LastSelection.Wanted, SwappableBuilt, TrialDrawn);

        if (SwapRes.AddedToDrawn.IsEmpty() && SwapRes.RemovedFromDrawn.IsEmpty())
        {
            break;
        }

        TSet<FSCPlanetNode> AddedSet;
        AddedSet.Reserve(SwapRes.AddedToDrawn.Num());
        for (const FSCPlanetNode& N : SwapRes.AddedToDrawn) AddedSet.Add(N);

        TSet<FSCPlanetNode> RemovedSet;
        RemovedSet.Reserve(SwapRes.RemovedFromDrawn.Num());
        for (const FSCPlanetNode& N : SwapRes.RemovedFromDrawn) RemovedSet.Add(N);

        TSet<FSCPlanetNode> ConsumedAdded;
        TSet<FSCPlanetNode> ConsumedRemoved;
        bool bCommittedAny = false;

        // A. 4-child refine swaps: parent P in RemovedSet whose four children are in AddedSet.
        //    All 4 children belong together and are budgeted and registered as one atomic piece.
        for (const FSCPlanetNode& P : SwapRes.RemovedFromDrawn)
        {
            if (ConsumedRemoved.Contains(P) || IsNodeInActiveSwap(P)) continue;
            bool bFourChildren = true;
            FSCPlanetNode Children[4];
            for (int32 Q = 0; Q < 4; ++Q)
            {
                Children[Q] = P.Child(Q);
                if (!AddedSet.Contains(Children[Q]) || ConsumedAdded.Contains(Children[Q]))
                {
                    bFourChildren = false;
                    break;
                }
            }
            if (!bFourChildren) continue;

            ConsumedRemoved.Add(P);
            for (int32 Q = 0; Q < 4; ++Q) ConsumedAdded.Add(Children[Q]);

            const double ExpectedChildMs = EstRegisterMs.Expected() +
                (Builder.UsesLayerAtlas() ? EstLayerUploadMs.Expected() : 0.0);
            if (!Budget.CanAfford(4.0 * ExpectedChildMs))
            {
                bOutDeferred = true;
                continue;
            }

            bool bAllProxiesNow = true;
            for (int32 Q = 0; Q < 4; ++Q)
            {
                FBuiltTile* ChildEntry = Built.Find(Children[Q]);
                if (ChildEntry && ChildEntry->MeshHandle != 0)
                {
                    if (ChildEntry->ComponentHandle == 0)
                    {
                        const bool bFreshSlot = ChildEntry->LayerSlot == INDEX_NONE;
                        AcquireAndUploadLayerSlot(Children[Q], *ChildEntry, Budget);
                        ChildEntry->ComponentHandle = RegisterComponentTracked(
                            Children[Q], ChildEntry->MeshHandle, ChildEntry->Form, Budget,
                            ChildEntry->LayerSlot, ChildEntry->TileStepM, ChildEntry->TileQuads);
                        if (ChildEntry->ComponentHandle == 0 && bFreshSlot && ChildEntry->LayerSlot != INDEX_NONE)
                        {
                            Builder.ReleaseUnboundLayerSlot(ChildEntry->LayerSlot);
                            ChildEntry->LayerSlot = INDEX_NONE;
                        }
                    }
                    bAllProxiesNow &= Builder.HasSceneProxy(ChildEntry->ComponentHandle);
                }
                else
                {
                    bAllProxiesNow = false;
                }
            }
            Budget.FinishPiece();
            bOutDidWork = true;

            // Retiring the parent is a piece of its own: with proxies and budget it goes now (0 overlap frames),
            // else the family stands together until AdvanceActiveSwaps can afford it.
            const bool bRetireNow = bAllProxiesNow && Budget.CanAfford(EstDestroyMs.Expected());
            if (bRetireNow)
            {
                if (FBuiltTile* ParentEntry = Built.Find(P))
                {
                    const uint64 RetiredComp = ParentEntry->ComponentHandle;
                    DestroyComponentTracked(ParentEntry->ComponentHandle, &Budget);
                    QueueLayerSlotRelease(ParentEntry->LayerSlot, RetiredComp);
                }
                RemoveFromDrawn(P);
                for (int32 Q = 0; Q < 4; ++Q)
                {
                    AddToDrawn(Children[Q]);
                    RecordFirstDrawn(Children[Q], NowWallS);
                }
                Budget.FinishPiece();
                bCommittedAny = true;
            }
            else
            {
                FActiveSwap Pending;
                Pending.Kind = ESwapKind::Refine;
                Pending.RootNode = RootOf(P);
                Pending.RetiringNodes.Add(P);
                for (int32 Q = 0; Q < 4; ++Q) Pending.EnteringNodes.Add(Children[Q]);
                Pending.OverlapFrames = 1;
                MaxDoubleDrawFrames = FMath::Max(MaxDoubleDrawFrames, Pending.OverlapFrames);
                ActiveSwaps.Add(MoveTemp(Pending));
                bOutHadOverlap = true;
                bOutDeferred |= bAllProxiesNow;
            }
        }

        // B. Coarsen swaps: tile W in AddedSet replacing its removed descendants in RemovedSet (one atomic piece).
        for (const FSCPlanetNode& W : SwapRes.AddedToDrawn)
        {
            if (ConsumedAdded.Contains(W) || IsNodeInActiveSwap(W)) continue;
            TArray<FSCPlanetNode> Descendants;
            for (const FSCPlanetNode& R : SwapRes.RemovedFromDrawn)
            {
                if (ConsumedRemoved.Contains(R) || IsNodeInActiveSwap(R)) continue;
                if (R.Face == W.Face && R.Level > W.Level)
                {
                    const uint32 Shift = uint32(R.Level - W.Level);
                    if ((R.I >> Shift) == W.I && (R.J >> Shift) == W.J) Descendants.Add(R);
                }
            }
            if (Descendants.IsEmpty()) continue;

            ConsumedAdded.Add(W);
            for (const FSCPlanetNode& D : Descendants) ConsumedRemoved.Add(D);

            const double ExpectedCoarsenMs = EstRegisterMs.Expected() +
                (Builder.UsesLayerAtlas() ? EstLayerUploadMs.Expected() : 0.0);
            if (!Budget.CanAfford(ExpectedCoarsenMs))
            {
                bOutDeferred = true;
                continue;
            }

            FBuiltTile* WEntry = Built.Find(W);
            if (!WEntry || WEntry->MeshHandle == 0) continue;
            if (WEntry->ComponentHandle == 0)
            {
                const bool bFreshSlot = WEntry->LayerSlot == INDEX_NONE;
                AcquireAndUploadLayerSlot(W, *WEntry, Budget);
                WEntry->ComponentHandle = RegisterComponentTracked(
                    W, WEntry->MeshHandle, WEntry->Form, Budget,
                    WEntry->LayerSlot, WEntry->TileStepM, WEntry->TileQuads);
                if (WEntry->ComponentHandle == 0 && bFreshSlot && WEntry->LayerSlot != INDEX_NONE)
                {
                    Builder.ReleaseUnboundLayerSlot(WEntry->LayerSlot);
                    WEntry->LayerSlot = INDEX_NONE;
                }
            }
            Budget.FinishPiece();
            bOutDidWork = true;

            const bool bProxyNow = Builder.HasSceneProxy(WEntry->ComponentHandle);
            if (bProxyNow && Budget.CanAfford(double(Descendants.Num()) * EstDestroyMs.Expected()))
            {
                for (const FSCPlanetNode& D : Descendants)
                {
                    if (FBuiltTile* DEntry = Built.Find(D))
                    {
                        const uint64 RetiredComp = DEntry->ComponentHandle;
                        DestroyComponentTracked(DEntry->ComponentHandle, &Budget);
                        QueueLayerSlotRelease(DEntry->LayerSlot, RetiredComp);
                    }
                    RemoveFromDrawn(D);
                }
                AddToDrawn(W);
                RecordFirstDrawn(W, NowWallS);
                Budget.FinishPiece();
                bCommittedAny = true;
            }
            else
            {
                FActiveSwap Pending;
                Pending.Kind = ESwapKind::Coarsen;
                Pending.RootNode = RootOf(W);
                Pending.RetiringNodes = MoveTemp(Descendants);
                Pending.EnteringNodes.Add(W);
                Pending.OverlapFrames = 1;
                MaxDoubleDrawFrames = FMath::Max(MaxDoubleDrawFrames, Pending.OverlapFrames);
                ActiveSwaps.Add(MoveTemp(Pending));
                bOutHadOverlap = true;
                bOutDeferred |= bProxyNow;
            }
        }

        // C. Newly visible roots (count as drawn ONLY once their scene proxy stands!) and under-horizon drops.
        for (const FSCPlanetNode& AddNode : SwapRes.AddedToDrawn)
        {
            if (ConsumedAdded.Contains(AddNode) || IsNodeInActiveSwap(AddNode)) continue;
            const double ExpectedRootMs = EstRegisterMs.Expected() +
                (Builder.UsesLayerAtlas() ? EstLayerUploadMs.Expected() : 0.0);
            if (!Budget.CanAfford(ExpectedRootMs))
            {
                bOutDeferred = true;
                continue;
            }
            FBuiltTile* Entry = Built.Find(AddNode);
            if (!Entry || Entry->MeshHandle == 0) continue;
            if (Entry->ComponentHandle == 0)
            {
                const bool bFreshSlot = Entry->LayerSlot == INDEX_NONE;
                AcquireAndUploadLayerSlot(AddNode, *Entry, Budget);
                Entry->ComponentHandle = RegisterComponentTracked(
                    AddNode, Entry->MeshHandle, Entry->Form, Budget,
                    Entry->LayerSlot, Entry->TileStepM, Entry->TileQuads);
                if (Entry->ComponentHandle == 0 && bFreshSlot && Entry->LayerSlot != INDEX_NONE)
                {
                    Builder.ReleaseUnboundLayerSlot(Entry->LayerSlot);
                    Entry->LayerSlot = INDEX_NONE;
                }
            }
            Budget.FinishPiece();
            bOutDidWork = true;

            const bool bNewRootAfterCover = bCoveredOnce && !PrevDrawnRoots.Contains(RootOf(AddNode).Key());
            if (Builder.HasSceneProxy(Entry->ComponentHandle))
            {
                AddToDrawn(AddNode);
                if (bNewRootAfterCover)
                {
                    CatchingUpRoots.Add(RootOf(AddNode).Key());
                }
                RecordFirstDrawn(AddNode, NowWallS);
                bCommittedAny = true;
            }
            else
            {
                FActiveSwap Pending;
                Pending.Kind = ESwapKind::RootEntry;
                Pending.RootNode = RootOf(AddNode);
                Pending.EnteringNodes.Add(AddNode);
                Pending.bNewRootAfterCover = bNewRootAfterCover;
                ActiveSwaps.Add(MoveTemp(Pending));
            }
        }
        for (const FSCPlanetNode& RemNode : SwapRes.RemovedFromDrawn)
        {
            if (ConsumedRemoved.Contains(RemNode) || IsNodeInActiveSwap(RemNode)) continue;
            if (!Budget.CanAfford(EstDestroyMs.Expected()))
            {
                bOutDeferred = true;
                continue;
            }
            if (FBuiltTile* Entry = Built.Find(RemNode))
            {
                const uint64 RetiredComp = Entry->ComponentHandle;
                DestroyComponentTracked(Entry->ComponentHandle, &Budget);
                QueueLayerSlotRelease(Entry->LayerSlot, RetiredComp);
            }
            RemoveFromDrawn(RemNode);
            Budget.FinishPiece();
            bCommittedAny = true;
            bOutDidWork = true;
        }

        if (!bCommittedAny)
        {
            break;
        }
    }
}

void FSCPlanetFactory::ProcessReleases(const TSet<uint64>& VisibleRoots, FFrameGtBudget& Budget,
                                       bool& bOutDidWork, bool& bOutDeferred)
{
    if (Built.IsEmpty()) return;

    // A built node that is neither drawn nor in an active swap is still needed if:
    //  (a) it is a Wanted leaf waiting to enter Drawn, OR
    //  (b) it is a strict ancestor of a Wanted leaf AND Drawn does not already cover its entire area below it
    //      (needed as an inner bridge node for 1-level refine swaps from Drawn down to Wanted).
    // Everything else (retired parents already covered by finer Drawn descendants, retired descendants after
    // coarsening, or tiles on under-horizon faces) is safe to release regardless of queue execution order.
    TSet<uint64> KeepKeys;
    KeepKeys.Reserve(LastSelection.Wanted.Num() * 2);
    for (const FSCPlanetNode& W : LastSelection.Wanted) KeepKeys.Add(W.Key());

    TSet<uint64> DrawnStrictAncestors;
    DrawnStrictAncestors.Reserve(Drawn.Num() * 2);
    for (const FSCPlanetNode& D : Drawn)
    {
        FSCPlanetNode Cur = D;
        while (Cur.Level > Body.CoarsestLevel)
        {
            Cur = Cur.Parent();
            bool bSeen = false;
            DrawnStrictAncestors.Add(Cur.Key(), &bSeen);
            if (bSeen) break;
        }
    }

    // Keep any strict ancestor of a Wanted leaf that is NOT strictly above Drawn (i.e. Drawn has not yet refined
    // below it: either Drawn is at/above it, or its root has not entered Drawn yet).
    TSet<uint64> DrawnKeys;
    DrawnKeys.Reserve(Drawn.Num());
    for (const FSCPlanetNode& D : Drawn) DrawnKeys.Add(D.Key());

    for (const FSCPlanetNode& W : LastSelection.Wanted)
    {
        FSCPlanetNode Cur = W;
        while (Cur.Level > Body.CoarsestLevel)
        {
            Cur = Cur.Parent();
            const uint64 K = Cur.Key();
            if (DrawnStrictAncestors.Contains(K)) break; // Drawn already has finer tiles under Cur
            bool bSeen = false;
            KeepKeys.Add(K, &bSeen);
            if (bSeen) break;
        }
    }

    TArray<FSCPlanetNode> ToDrop;
    for (const TPair<FSCPlanetNode, FBuiltTile>& Pair : Built)
    {
        const FSCPlanetNode& N = Pair.Key;
        if (DrawnKeys.Contains(N.Key()) || IsNodeInActiveSwap(N)) continue;
        if (!VisibleRoots.Contains(RootOf(N).Key()) || !KeepKeys.Contains(N.Key()))
        {
            ToDrop.Add(N);
        }
    }

    for (const FSCPlanetNode& N : ToDrop)
    {
        const FBuiltTile* Entry = Built.Find(N);
        const bool bHasComp = Entry && Entry->ComponentHandle != 0;
        const double ExpectedReleaseMs = (bHasComp ? EstDestroyMs.Expected() : 0.0) + EstReleaseMs.Expected();
        if (!Budget.CanAfford(ExpectedReleaseMs))
        {
            bOutDeferred = true;
            break;
        }
        RetireAndDropBuiltNode(N, &Budget);
        Budget.FinishPiece();
        bOutDidWork = true;
    }
}

void FSCPlanetFactory::LaunchNaniteUpgradeSwaps(double /*NowWallS*/, FFrameGtBudget& Budget, bool& bOutHadOverlap,
                                                bool& bOutDidWork, bool& bOutDeferred)
{
    if (!Builder.ArePipelinesWarm()) return;

    for (const FSCPlanetNode& Node : Drawn)
    {
        if (IsNodeInActiveSwap(Node)) continue;
        FBuiltTile* Entry = Built.Find(Node);
        if (!Entry || Entry->Form != ESCPlanetTileForm::Plain || Entry->PendingNaniteMeshHandle == 0) continue;

        const double ExpectedUpgradeMs = EstRegisterMs.Expected() + EstDestroyMs.Expected() + EstReleaseMs.Expected();
        if (!Budget.CanAfford(ExpectedUpgradeMs))
        {
            bOutDeferred = true;
            break;
        }

        const uint64 NewMesh = Entry->PendingNaniteMeshHandle;
        Entry->PendingNaniteMeshHandle = 0;
        // Plain and Nanite forms of a tile share the same atlas slot (no re-acquire or re-upload).
        const uint64 NewComp = RegisterComponentTracked(
            Node, NewMesh, ESCPlanetTileForm::Nanite, Budget,
            Entry->LayerSlot, Entry->TileStepM, Entry->TileQuads);

        if (Builder.HasSceneProxy(NewComp))
        {
            // Nanite proxy ready on this same frame: retire plain component and release plain mesh immediately.
            DestroyComponentTracked(Entry->ComponentHandle, &Budget);
            ReleaseMeshTracked(Entry->MeshHandle, ESCPlanetTileForm::Plain, &Budget);
            Entry->ComponentHandle = NewComp;
            Entry->MeshHandle = NewMesh;
            Entry->Form = ESCPlanetTileForm::Nanite;
            DrawnPlainCount = FMath::Max(0, DrawnPlainCount - 1);
        }
        else
        {
            FActiveSwap Pending;
            Pending.Kind = ESwapKind::NaniteUpgrade;
            Pending.RootNode = RootOf(Node);
            Pending.UpgradeNode = Node;
            Pending.UpgradeOldComp = Entry->ComponentHandle;
            Pending.UpgradeOldMesh = Entry->MeshHandle;
            Pending.UpgradeNewComp = NewComp;
            Pending.UpgradeNewMesh = NewMesh;
            Pending.OverlapFrames = 1;
            MaxDoubleDrawFrames = FMath::Max(MaxDoubleDrawFrames, Pending.OverlapFrames);
            ActiveSwaps.Add(MoveTemp(Pending));
            bOutHadOverlap = true;
        }
        Budget.FinishPiece();
        bOutDidWork = true;
    }
}

void FSCPlanetFactory::ProcessSwaps(const TSet<uint64>& VisibleRoots, double NowWallS, FFrameGtBudget& Budget,
                                    bool& bOutHadOverlap, bool& bOutDidWork, bool& bOutDeferred)
{
    AdvanceActiveSwaps(VisibleRoots, NowWallS, Budget, bOutHadOverlap, bOutDidWork, bOutDeferred);
    LaunchNewSwaps(VisibleRoots, NowWallS, Budget, bOutHadOverlap, bOutDidWork, bOutDeferred);
    LaunchNaniteUpgradeSwaps(NowWallS, Budget, bOutHadOverlap, bOutDidWork, bOutDeferred);
}

void FSCPlanetFactory::CheckPartitionAndTelemetry(const TSet<uint64>& VisibleRoots, double /*NowWallS*/)
{
    // Track plain share in O(1) using DrawnPlainCount.
    if (!Drawn.IsEmpty())
    {
        PlainShareSum += double(DrawnPlainCount) / double(Drawn.Num());
        ++PlainShareSamples;
    }

    if (VisibleRoots.IsEmpty()) return;

    // Verify exact dyadic area coverage of every visible root by Drawn tiles.
    const uint64 FullRootArea = 1ULL << (2u * uint32(Body.LeafLevel - Body.CoarsestLevel));
    TMap<uint64, uint64> RootAreas;
    RootAreas.Reserve(VisibleRoots.Num());
    for (const uint64 RK : VisibleRoots) RootAreas.Add(RK, 0ULL);

    TSet<uint64> DrawnKeys;
    DrawnKeys.Reserve(Drawn.Num());
    bool bMissingComponent = false;
    for (const FSCPlanetNode& D : Drawn)
    {
        DrawnKeys.Add(D.Key());
        const FBuiltTile* Entry = Built.Find(D);
        if (!Entry || Entry->ComponentHandle == 0)
        {
            bMissingComponent = true;
            continue;
        }
        if (uint64* Area = RootAreas.Find(RootOf(D).Key()))
        {
            *Area += 1ULL << (2u * uint32(Body.LeafLevel - D.Level));
        }
    }

    bool bAllCovered = !bMissingComponent;
    for (const TPair<uint64, uint64>& Pair : RootAreas)
    {
        if (Pair.Value != FullRootArea)
        {
            bAllCovered = false;
            break;
        }
    }

    if (!bCoveredOnce)
    {
        if (bAllCovered) bCoveredOnce = true;
        return;
    }

    if (!bAllCovered)
    {
        ++HolesSeen;
    }

    // Check 2:1 cardinal edge balance on Drawn (allowing only newly-risen cross-face roots to catch up,
    // matching SCPlanetSelectionTests::FStandInPlanetFactory).
    for (auto It = CatchingUpRoots.CreateIterator(); It; ++It)
    {
        if (!VisibleRoots.Contains(*It)) It.RemoveCurrent();
    }
    auto CoveringLevel = [&](const FSCPlanetNode& Target, uint64& OutRootKey) -> int32 {
        FSCPlanetNode Cur = Target;
        while (true)
        {
            if (DrawnKeys.Contains(Cur.Key()))
            {
                OutRootKey = RootOf(Cur).Key();
                return int32(Cur.Level);
            }
            if (Cur.Level <= Body.CoarsestLevel) return -1;
            Cur = Cur.Parent();
        }
    };
    constexpr int32 Cardinal[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    TSet<uint64> StillCatchingUp;
    bool bViolated = false;
    for (const FSCPlanetNode& N : Drawn)
    {
        const uint64 NRoot = RootOf(N).Key();
        for (const auto& D : Cardinal)
        {
            const FSCPlanetNode Nbr = SCPlanetLattice::StepNode(N, D[0], D[1]);
            uint64 MRoot = 0;
            const int32 MLv = CoveringLevel(Nbr, MRoot);
            if (MLv >= 0 && int32(N.Level) - MLv > 1)
            {
                if (NRoot != MRoot && CatchingUpRoots.Contains(MRoot))
                {
                    StillCatchingUp.Add(MRoot);
                    continue;
                }
                bViolated = true;
            }
        }
    }
    CatchingUpRoots = MoveTemp(StillCatchingUp);
    if (bViolated)
    {
        ++LevelJumpViolations;
    }
}

void FSCPlanetFactory::LaunchPlainWorkers(double NowWallS)
{
    const int32 WorkerLimit = bCoveredOnce ? Config.PlainWorkers : Config.ColdStartPlainWorkers;
    if (PlainInFlight.Num() >= WorkerLimit) return;

    TSet<FSCPlanetNode> PendingSet;
    PendingSet.Reserve(PendingPlainInstall.Num());
    for (const FPendingInstall& Item : PendingPlainInstall) PendingSet.Add(Item.Payload.Node);

    for (const FSCPlanetNode& Req : LastSelection.Requests)
    {
        if (PlainInFlight.Num() >= WorkerLimit) break;
        if (Built.Contains(Req) || PlainInFlight.Contains(Req) || PendingSet.Contains(Req)) continue;
        if (const FTileFailure* Fail = FailedTiles.Find(Req))
        {
            if (Fail->bGivenUp || NowWallS < Fail->RetryAfterWallS) continue;
        }

        PlainInFlight.Add(Req);
        TSharedPtr<FSharedWorkerState> State = Shared;
        Builder.LaunchPlainBuild(Req, [State](FSCPlanetBuiltPayload&& Result) {
            FScopeLock Lock(&State->PlainMutex);
            State->CompletedPlain.Add(MoveTemp(Result));
        });
    }
}

void FSCPlanetFactory::UpdateNaniteQueue(const FVector& CameraPositionM, const FVector& CameraVelocityMps, double NowWallS)
{
    if (!Builder.SupportsNanite() || Config.NaniteWorkers <= 0) return;

    TSet<FSCPlanetNode> WantedSet;
    WantedSet.Reserve(LastSelection.Wanted.Num());
    for (const FSCPlanetNode& W : LastSelection.Wanted) WantedSet.Add(W);

    // Pending Nanite installs already waiting on the game thread.
    TSet<FSCPlanetNode> PendingInstallSet;
    PendingInstallSet.Reserve(PendingNaniteInstall.Num());
    for (const FPendingInstall& Item : PendingNaniteInstall) PendingInstallSet.Add(Item.Payload.Node);

    const double FallbackRate = FMath::Max(0.5, Config.DefaultNaniteRatePerWorker * double(Config.NaniteWorkers));
    const double Rate = NaniteRate.CurrentRate(NowWallS, Config.RateWindowS, FallbackRate);

    int32 WorkersToLaunch = 0;
    {
        FScopeLock Lock(&Shared->NaniteMutex);

        // 1. Drop entries nobody wants any more.
        for (int32 I = Shared->NaniteQueue.Num() - 1; I >= 0; --I)
        {
            const FSCPlanetNode& QN = Shared->NaniteQueue[I];
            const FBuiltTile* Entry = Built.Find(QN);
            const bool bStillUseful = WantedSet.Contains(QN) && Entry && Entry->Form == ESCPlanetTileForm::Plain &&
                                      Entry->PendingNaniteMeshHandle == 0;
            if (!bStillUseful)
            {
                Shared->NaniteQueue.RemoveAt(I, EAllowShrinking::No);
                ++NaniteDroppedUnwantedCount;
            }
        }

        TSet<FSCPlanetNode> QueuedSet;
        QueuedSet.Reserve(Shared->NaniteQueue.Num());
        for (const FSCPlanetNode& QN : Shared->NaniteQueue) QueuedSet.Add(QN);

        // 2. Consider drawn plain tiles that are wanted leaves, coarse first (longer-lived tiles first).
        TArray<FSCPlanetNode> Candidates;
        Candidates.Reserve(Drawn.Num());
        for (const FSCPlanetNode& N : Drawn)
        {
            if (!WantedSet.Contains(N)) continue;
            const FBuiltTile* Entry = Built.Find(N);
            if (!Entry || Entry->Form != ESCPlanetTileForm::Plain || Entry->PendingNaniteMeshHandle != 0) continue;
            if (IsNodeInActiveSwap(N) || QueuedSet.Contains(N) || Shared->NaniteInFlight.Contains(N) ||
                Shared->CompletedNaniteNodes.Contains(N) || PendingInstallSet.Contains(N))
            {
                continue;
            }
            Candidates.Add(N);
        }
        Candidates.Sort([](const FSCPlanetNode& A, const FSCPlanetNode& B) {
            return A.Level != B.Level ? A.Level < B.Level : A.Key() < B.Key();
        });

        for (const FSCPlanetNode& Cand : Candidates)
        {
            const double QueueWaitS = double(Shared->NaniteQueue.Num() + Shared->NaniteInFlight.Num() + 1) / FMath::Max(0.1, Rate);
            FSCPlanetHeightBound SafeBound = Body.FallbackBound;
            if (const FSCPlanetHeightBound* Cached = BoundCache.Entries.Find(Cand))
            {
                SafeBound = *Cached;
            }
            else if (const FBuiltTile* Entry = Built.Find(Cand))
            {
                SafeBound = Entry->HeightRange;
            }

            const double LifeS = SCPlanetFactoryUtil::ExpectedTileLifeS(
                Body, Cand, LastSelection.FinestAllowedLevel, CameraPositionM, CameraVelocityMps, SafeBound);
            if (LifeS > QueueWaitS + Config.NaniteLifeMarginS)
            {
                Shared->NaniteQueue.Add(Cand);
                QueuedSet.Add(Cand);
            }
            else
            {
                ++NaniteSkippedShortLifeCount;
            }
        }

        const int32 Deficit = Shared->MaxNaniteWorkers - Shared->ActiveNaniteWorkers;
        if (Deficit > 0 && !Shared->NaniteQueue.IsEmpty())
        {
            WorkersToLaunch = FMath::Min(Deficit, Shared->NaniteQueue.Num());
            Shared->ActiveNaniteWorkers += WorkersToLaunch;
        }
    }

    // 3. Launch Nanite workers outside the lock, strictly ONE build per Step call (SCRuntimeMesh::Launch contract).
    for (int32 W = 0; W < WorkersToLaunch; ++W)
    {
        TSharedPtr<FSharedWorkerState> State = Shared;
        ISCPlanetTileBuilder* BuilderPtr = &Builder;
        const bool bLaunched = Builder.LaunchNaniteWorker([State, BuilderPtr]() -> bool {
            FSCPlanetNode Job;
            {
                FScopeLock Lock(&State->NaniteMutex);
                if (State->bCancelled.load() || State->NaniteQueue.IsEmpty() ||
                    State->ActiveNaniteWorkers > State->MaxNaniteWorkers)
                {
                    --State->ActiveNaniteWorkers;
                    return false;
                }
                Job = State->NaniteQueue[0];
                State->NaniteQueue.RemoveAt(0, EAllowShrinking::No);
                State->NaniteInFlight.Add(Job);
            }

            // Exactly ONE Nanite build per Step invocation.
            FSCPlanetBuiltPayload BuiltPayload = BuilderPtr->BuildNaniteOnWorker(Job);
            BuiltPayload.Node = Job;
            BuiltPayload.Form = ESCPlanetTileForm::Nanite;

            {
                FScopeLock Lock(&State->NaniteMutex);
                State->NaniteInFlight.Remove(Job);
                State->CompletedNanite.Add(MoveTemp(BuiltPayload));
                State->CompletedNaniteNodes.Add(Job);
                if (State->bCancelled.load() || State->NaniteQueue.IsEmpty() ||
                    State->ActiveNaniteWorkers > State->MaxNaniteWorkers)
                {
                    --State->ActiveNaniteWorkers;
                    return false;
                }
                return true;
            }
        });
        if (!bLaunched)
        {
            FScopeLock Lock(&Shared->NaniteMutex);
            --Shared->ActiveNaniteWorkers;
        }
    }
}

void FSCPlanetFactory::Step(const FVector& CameraPositionM, const FVector& CameraVelocityMps,
                            double NowWallS, double DeltaSeconds)
{
    if (bShutdown) return;
    LastStepWallS = NowWallS;

    if (!bHaveCameraState || !CameraPositionM.Equals(LastCameraPosM, 1e-4) ||
        !CameraVelocityMps.Equals(LastCameraVelMps, 1e-4))
    {
        LastCameraPosM = CameraPositionM;
        LastCameraVelMps = CameraVelocityMps;
        bHaveCameraState = true;
        bNeedSelection = true;
        bWorkDirty = true;
    }

    if (!bSawPipelinesWarm && Builder.ArePipelinesWarm())
    {
        bSawPipelinesWarm = true;
        bWorkDirty = true;
    }

    bool bHasCompletedPlain = false;
    {
        FScopeLock Lock(&Shared->PlainMutex);
        bHasCompletedPlain = !Shared->CompletedPlain.IsEmpty();
    }
    bool bHasNaniteWork = !PendingNaniteInstall.IsEmpty();
    bool bNaniteInFlight = false;
    {
        FScopeLock Lock(&Shared->NaniteMutex);
        bNaniteInFlight = !Shared->NaniteInFlight.IsEmpty();
        bHasNaniteWork |= bNaniteInFlight || !Shared->NaniteQueue.IsEmpty() || !Shared->CompletedNanite.IsEmpty();
    }

    const int32 ActiveRetryCount = FailedTiles.Num() - GivenUpTileCount;

    const bool bHasActionableBackfill = Builder.UsesLayerAtlas() && !PendingLayerBackfill.IsEmpty() &&
        Builder.GetLayerAtlasAllocatedCount() < Builder.GetLayerAtlasCapacity();

    // O(1) idle fast path: when selection, built set, swaps, deferred slot releases, backfills, and queues are all unchanged, do nothing O(N).
    if (!bWorkDirty && !bNeedSelection && ActiveSwaps.IsEmpty() && PendingSlotReleases.IsEmpty() &&
        !bHasActionableBackfill && PlainInFlight.IsEmpty() && PendingPlainInstall.IsEmpty() &&
        !bHasCompletedPlain && !bHasNaniteWork && ActiveRetryCount <= 0 && LastSelection.BudgetFallbacks == 0)
    {
        if (!Drawn.IsEmpty())
        {
            PlainShareSum += double(DrawnPlainCount) / double(Drawn.Num());
            ++PlainShareSamples;
        }
        ++IdleStepsSkipped;
        return;
    }

    ++FullWorkSteps;
    const double SafeDt = (DeltaSeconds > 0.0 && FMath::IsFinite(DeltaSeconds)) ? DeltaSeconds : 0.0;

    // Track 2 s busy intervals before harvesting so in-flight work counts toward the current tick.
    const bool bPlainBusy = !PlainInFlight.IsEmpty() || !PendingPlainInstall.IsEmpty() || bHasCompletedPlain;
    PlainRate.NoteBusy(NowWallS, bPlainBusy ? SafeDt : 0.0, Config.RateWindowS);

    const bool bNaniteBusy = bNaniteInFlight || !PendingNaniteInstall.IsEmpty();
    NaniteRate.NoteBusy(NowWallS, bNaniteBusy ? SafeDt : 0.0, Config.RateWindowS);

    FFrameGtBudget Budget;
    Budget.BudgetMs = Config.InstallBudgetMs;
    bool bHadOverlapThisFrame = false;
    bool bSwapChanged = false;
    bool bDeferredByBudget = false;

    // 0. Drain retired layer-atlas slots whose frames-in-flight fence has completed (within the frame GT budget)
    //    so newly freed slots are available to swaps and backfills on this frame.
    bool bSlotReleased = false;
    bool bSlotReleaseDeferred = false;
    ProcessPendingSlotReleases(Budget, bSlotReleased, bSlotReleaseDeferred);

    // 1. Harvest completed plain and Nanite worker builds.
    const bool bHarvested = HarvestWorkers(NowWallS);

    // 2. Refresh selection before installing so obsolete completed tiles are discarded before InstallMesh.
    bool bSelectionFresh = false;
    if (bNeedSelection)
    {
        RunSelection(CameraPositionM, CameraVelocityMps, NowWallS);
        bSelectionFresh = true;
    }

    TSet<uint64> VisibleRoots;
    VisibleRoots.Reserve(SCPlanetLattice::FaceCount);
    for (const FSCPlanetNode& W : LastSelection.Wanted)
    {
        VisibleRoots.Add(RootOf(W).Key());
    }

    // 3. Fair per-frame scheduling across the 4 GT queues (swaps, plain installs, Nanite installs, releases):
    //    the queue that has waited longest gets the first piece of the frame so expensive (>2 ms) pieces never starve.
    constexpr int32 NumQueues = static_cast<int32>(EGtQueue::Count);
    EGtQueue Order[NumQueues] = {
        EGtQueue::Swaps,
        EGtQueue::PlainInstalls,
        EGtQueue::NaniteInstalls,
        EGtQueue::Releases,
    };
    for (int32 A = 0; A < NumQueues; ++A)
    {
        for (int32 B = A + 1; B < NumQueues; ++B)
        {
            const int32 WaitA = QueueWaitFrames[static_cast<int32>(Order[A])];
            const int32 WaitB = QueueWaitFrames[static_cast<int32>(Order[B])];
            if (WaitB > WaitA || (WaitB == WaitA && static_cast<int32>(Order[B]) < static_cast<int32>(Order[A])))
            {
                Swap(Order[A], Order[B]);
            }
        }
    }

    bool bDidWork[NumQueues] = {};
    bool bQueueDeferred[NumQueues] = {};

    for (const EGtQueue Q : Order)
    {
        const int32 QI = static_cast<int32>(Q);
        switch (Q)
        {
        case EGtQueue::Swaps:
            ProcessSwaps(VisibleRoots, NowWallS, Budget, bHadOverlapThisFrame, bDidWork[QI], bQueueDeferred[QI]);
            break;
        case EGtQueue::PlainInstalls:
            ProcessPlainInstalls(NowWallS, Budget, bDidWork[QI], bQueueDeferred[QI]);
            if (bDidWork[QI] && !bSelectionFresh)
            {
                RunSelection(CameraPositionM, CameraVelocityMps, NowWallS);
                bSelectionFresh = true;
                VisibleRoots.Reset();
                for (const FSCPlanetNode& W : LastSelection.Wanted) VisibleRoots.Add(RootOf(W).Key());
            }
            break;
        case EGtQueue::NaniteInstalls:
            ProcessNaniteInstalls(NowWallS, Budget, bDidWork[QI], bQueueDeferred[QI]);
            break;
        case EGtQueue::Releases:
            ProcessReleases(VisibleRoots, Budget, bDidWork[QI], bQueueDeferred[QI]);
            break;
        default:
            break;
        }
    }

    // If plain or Nanite installs completed during this frame and budget remains, allow newly enabled swaps to launch
    // in the same frame without re-running AdvanceActiveSwaps or stealing the frame's first-piece guarantee.
    if (Budget.PiecesDone > 0 && Budget.SpentMs < Budget.BudgetMs &&
        (bDidWork[static_cast<int32>(EGtQueue::PlainInstalls)] || bDidWork[static_cast<int32>(EGtQueue::NaniteInstalls)]))
    {
        bool bFollowupWork = false;
        bool bFollowupDeferred = false;
        LaunchNewSwaps(VisibleRoots, NowWallS, Budget, bHadOverlapThisFrame, bFollowupWork, bFollowupDeferred);
        LaunchNaniteUpgradeSwaps(NowWallS, Budget, bHadOverlapThisFrame, bFollowupWork, bFollowupDeferred);
        if (bFollowupWork) bDidWork[static_cast<int32>(EGtQueue::Swaps)] = true;
        if (bFollowupDeferred) bQueueDeferred[static_cast<int32>(EGtQueue::Swaps)] = true;
    }

    // Refresh selection if bound budget had fallbacks and selection has not run yet this frame.
    if (!bSelectionFresh && (bNeedSelection || HasActionablePlainRequests() || LastSelection.BudgetFallbacks > 0 ||
                             (GivenUpTileCount == 0 && !DrawnEqualsWanted())))
    {
        RunSelection(CameraPositionM, CameraVelocityMps, NowWallS);
        VisibleRoots.Reset();
        for (const FSCPlanetNode& W : LastSelection.Wanted) VisibleRoots.Add(RootOf(W).Key());
    }

    // A queue with work left over waits until it goes first in a frame; smaller work that it did meanwhile does not count,
    // or its dearest piece would never have its turn.
    for (int32 QI = 0; QI < NumQueues; ++QI)
    {
        const bool bWentFirst = QI == static_cast<int32>(Order[0]);
        QueueWaitFrames[QI] = bQueueDeferred[QI] && !bWentFirst ? QueueWaitFrames[QI] + 1 : 0;
        bDeferredByBudget |= bQueueDeferred[QI];
    }
    bSwapChanged = bDidWork[static_cast<int32>(EGtQueue::Swaps)] || bDidWork[static_cast<int32>(EGtQueue::Releases)];
    if (bSwapChanged)
    {
        RefreshCoarseEdgeMasks();
    }

    // Retry layer-atlas binding on any drawn tiles that fell back to vertex colours when the atlas was full,
    // nearest first, inside the remaining frame GT budget.
    bool bBackfillWork = false;
    bool bBackfillDeferred = false;
    ProcessLayerSlotBackfill(CameraPositionM, Budget, bBackfillWork, bBackfillDeferred);
    bDeferredByBudget |= bSlotReleaseDeferred || bBackfillDeferred;

    if (bHadOverlapThisFrame)
    {
        ++DoubleDrawFrames;
    }
    if (Budget.SpentMs > 0.0)
    {
        GtWorstInstallTickMs = FMath::Max(GtWorstInstallTickMs, Budget.SpentMs);
    }

    // 8. Verify partition integrity (holes, 2:1 balance) and accumulate telemetry.
    CheckPartitionAndTelemetry(VisibleRoots, NowWallS);

    // 9. Launch plain workers for highest-priority unbuilt requests.
    LaunchPlainWorkers(NowWallS);

    // 10. Prune unwanted Nanite entries, enqueue long-lived plain tiles, and launch Nanite workers.
    UpdateNaniteQueue(CameraPositionM, CameraVelocityMps, NowWallS);

    // Clear dirty flag once settled and no deferred or queued work remains.
    bool bStillHasNanite = !PendingNaniteInstall.IsEmpty();
    {
        FScopeLock Lock(&Shared->NaniteMutex);
        bStillHasNanite |= !Shared->NaniteQueue.IsEmpty() || !Shared->NaniteInFlight.IsEmpty() ||
                           !Shared->CompletedNanite.IsEmpty();
    }
    const bool bStillNeedsBackfill = Builder.UsesLayerAtlas() && !PendingLayerBackfill.IsEmpty() &&
        Builder.GetLayerAtlasAllocatedCount() < Builder.GetLayerAtlasCapacity();
    if (!bDeferredByBudget && !bNeedSelection && !bSwapChanged && !bHarvested && !bSlotReleased && !bBackfillWork &&
        !bStillNeedsBackfill && ActiveSwaps.IsEmpty() && PendingSlotReleases.IsEmpty() && PlainInFlight.IsEmpty() &&
        PendingPlainInstall.IsEmpty() && !bStillHasNanite && bSawPipelinesWarm && LastSelection.BudgetFallbacks == 0 &&
        !HasActionablePlainRequests() && (GivenUpTileCount > 0 || DrawnEqualsWanted()))
    {
        bWorkDirty = false;
    }
}

void FSCPlanetFactory::Shutdown()
{
    if (bShutdown) return;
    bShutdown = true;

    if (Shared.IsValid())
    {
        Shared->bCancelled.store(true);
        {
            FScopeLock Lock(&Shared->NaniteMutex);
            Shared->NaniteQueue.Reset();
        }
    }

    Builder.CancelAndJoin();

    if (Shared.IsValid())
    {
        {
            FScopeLock Lock(&Shared->PlainMutex);
            Shared->CompletedPlain.Reset();
        }
        {
            FScopeLock Lock(&Shared->NaniteMutex);
            Shared->CompletedNanite.Reset();
            Shared->CompletedNaniteNodes.Reset();
            Shared->NaniteInFlight.Reset();
        }
    }

    // Tear down any pending Nanite-upgrade components/meshes first (their entering components are not in Built).
    for (FActiveSwap& Swap : ActiveSwaps)
    {
        if (Swap.Kind == ESwapKind::NaniteUpgrade)
        {
            DestroyComponentTracked(Swap.UpgradeNewComp, nullptr);
            ReleaseMeshTracked(Swap.UpgradeNewMesh, ESCPlanetTileForm::Nanite, nullptr);
        }
    }
    ActiveSwaps.Reset();

    TArray<FSCPlanetNode> AllBuilt;
    Built.GetKeys(AllBuilt);
    for (const FSCPlanetNode& N : AllBuilt)
    {
        RetireAndDropBuiltNode(N, nullptr);
    }
    Built.Reset();
    if (!PendingSlotReleases.IsEmpty())
    {
        Builder.FlushLayerAtlasForShutdown();
        for (const FPendingSlotRelease& Item : PendingSlotReleases)
        {
            Builder.ReleaseLayerSlot(Item.Slot, Item.RetiredComponentHandle, nullptr);
        }
        PendingSlotReleases.Reset();
    }
    PendingLayerBackfill.Reset();
    Drawn.Reset();
    DrawnPlainCount = 0;
    CatchingUpRoots.Reset();
    PlainInFlight.Reset();
    PendingPlainInstall.Reset();
    PendingNaniteInstall.Reset();
    FailedTiles.Reset();
    FirstRequestedWallS.Reset();
    BoundCache.Reset();
    LastSelection = FSCPlanetSelection();
    GivenUpTileCount = 0;
    bCoveredOnce = false;
    for (int32& W : QueueWaitFrames) W = 0;
}

bool FSCPlanetFactory::IsBusy() const
{
    if (bShutdown) return false;
    if (!Builder.ArePipelinesWarm() || bNeedSelection || !ActiveSwaps.IsEmpty()) return true;
    if (!PlainInFlight.IsEmpty() || !PendingPlainInstall.IsEmpty() || HasActionablePlainRequests()) return true;
    return GivenUpTileCount == 0 && !DrawnEqualsWanted();
}

bool FSCPlanetFactory::IsSettled() const
{
    if (bShutdown || !Builder.ArePipelinesWarm() || bNeedSelection || !ActiveSwaps.IsEmpty()) return false;
    if (!PlainInFlight.IsEmpty() || !PendingPlainInstall.IsEmpty() || HasActionablePlainRequests()) return false;
    return GivenUpTileCount > 0 || DrawnEqualsWanted();
}

bool FSCPlanetFactory::HasPendingNaniteWork() const
{
    if (bShutdown) return false;
    if (!PendingNaniteInstall.IsEmpty()) return true;
    for (const FActiveSwap& S : ActiveSwaps)
    {
        if (S.Kind == ESwapKind::NaniteUpgrade) return true;
    }
    for (const TPair<FSCPlanetNode, FBuiltTile>& Pair : Built)
    {
        if (Pair.Value.PendingNaniteMeshHandle != 0) return true;
    }
    if (Shared.IsValid())
    {
        FScopeLock Lock(&Shared->NaniteMutex);
        if (!Shared->NaniteQueue.IsEmpty() || !Shared->NaniteInFlight.IsEmpty() || !Shared->CompletedNanite.IsEmpty())
        {
            return true;
        }
    }
    return false;
}

void FSCPlanetFactory::GetDrawnTiles(TArray<FSCPlanetDrawnTile>& Out) const
{
    Out.Reset();
    Out.Reserve(Drawn.Num());
    for (const FSCPlanetNode& Node : Drawn)
    {
        if (const FBuiltTile* Entry = Built.Find(Node); Entry && Entry->ComponentHandle != 0)
        {
            Out.Add({Node, Entry->MeshHandle, Entry->ComponentHandle, Entry->Form, Entry->HeightRange, Entry->LayerSlot});
        }
    }
}

FSCPlanetFactoryStats FSCPlanetFactory::Stats() const
{
    FSCPlanetFactoryStats S;
    S.PlainRateTilesPerSec = Body.PlainRateTilesPerSec;
    const double FallbackNanite = Config.NaniteWorkers > 0 ? Config.DefaultNaniteRatePerWorker * double(Config.NaniteWorkers) : 0.0;
    S.NaniteRateTilesPerSec = NaniteRate.LastMeasuredRate > 0.0 ? NaniteRate.LastMeasuredRate : FallbackNanite;
    S.CameraSpeedMps = LastCameraVelMps.Size();
    S.FinestAllowedLevel = LastSelection.FinestAllowedLevel;

    S.TilesWanted = LastSelection.Wanted.Num();
    S.TilesDrawn = Drawn.Num();
    for (const FSCPlanetNode& D : Drawn)
    {
        if (const FBuiltTile* Entry = Built.Find(D))
        {
            if (Entry->Form == ESCPlanetTileForm::Nanite) ++S.TilesDrawnNanite;
            else ++S.TilesDrawnPlain;
        }
    }
    S.TilesBuilt = Built.Num();
    S.TilesFailed = GivenUpTileCount;

    int32 ActionablePlain = 0;
    for (const FSCPlanetNode& Req : LastSelection.Requests)
    {
        const FTileFailure* Fail = FailedTiles.Find(Req);
        if (!Fail || !Fail->bGivenUp) ++ActionablePlain;
    }
    S.PlainRequests = ActionablePlain;
    S.PlainInFlight = PlainInFlight.Num();
    S.PlainPendingInstall = PendingPlainInstall.Num();
    S.TilesWaiting = FMath::Max(ActionablePlain, S.PlainInFlight + S.PlainPendingInstall);

    if (Shared.IsValid())
    {
        FScopeLock Lock(&Shared->NaniteMutex);
        S.NaniteQueued = Shared->NaniteQueue.Num();
        S.NaniteInFlight = Shared->NaniteInFlight.Num();
    }
    S.NanitePendingInstall = PendingNaniteInstall.Num();
    S.NaniteWorkers = Config.NaniteWorkers;

    S.ActiveSwaps = ActiveSwaps.Num();
    S.bPipelinesWarm = Builder.ArePipelinesWarm();
    S.bCoveredOnce = bCoveredOnce;

    S.DoubleDrawFrames = DoubleDrawFrames;
    S.MaxDoubleDrawFrames = MaxDoubleDrawFrames;
    S.HolesSeen = HolesSeen;
    S.LevelJumpViolations = LevelJumpViolations;
    S.LateTiles = LateTiles;

    // Count currently pending requests that have already exceeded the late threshold.
    if (LastStepWallS > 0.0)
    {
        for (const TPair<FSCPlanetNode, double>& Pair : FirstRequestedWallS)
        {
            if (LastStepWallS - Pair.Value > Config.LateTileThresholdS) ++S.LateTilesPending;
        }
    }
    S.MaxRequestToDrawMs = MaxRequestToDrawMs;
    S.MeanRequestToDrawMs = RequestToDrawSamples > 0 ? (RequestToDrawTotalMs / double(RequestToDrawSamples)) : 0.0;

    S.PlainShare = S.TilesDrawn > 0 ? (double(S.TilesDrawnPlain) / double(S.TilesDrawn)) : 0.0;
    S.PlainShareMean = PlainShareSamples > 0 ? (PlainShareSum / double(PlainShareSamples)) : S.PlainShare;

    const int64 TotalInstalled = PlainInstallCount + NaniteInstallCount;
    S.GtMsPerTile = TotalInstalled > 0 ? ((PlainInstallTotalMs + NaniteInstallTotalMs) / double(TotalInstalled)) : 0.0;
    S.GtMsPerPlainTile = PlainInstallCount > 0 ? (PlainInstallTotalMs / double(PlainInstallCount)) : 0.0;
    S.GtMsPerNaniteTile = NaniteInstallCount > 0 ? (NaniteInstallTotalMs / double(NaniteInstallCount)) : 0.0;
    S.GtWorstInstallTickMs = GtWorstInstallTickMs;
    S.GtWorstTileInstallMs = GtWorstTileInstallMs;
    S.PlainBuildMsMean = PlainBuildCount > 0 ? (PlainBuildTotalMs / double(PlainBuildCount)) : 0.0;
    S.NaniteBuildMsMean = NaniteBuildCount > 0 ? (NaniteBuildTotalMs / double(NaniteBuildCount)) : 0.0;

    S.TilesInstalledPlain = PlainInstallCount;
    S.TilesInstalledNanite = NaniteInstallCount;
    S.DiscardedObsolete = DiscardedObsoleteCount;
    S.NaniteDroppedUnwanted = NaniteDroppedUnwantedCount;
    S.NaniteSkippedShortLife = NaniteSkippedShortLifeCount;
    S.InstallRefusals = InstallRefusalCount;
    S.NaniteMeshesReleased = NaniteMeshesReleasedCount;
    S.NanitePagesUsed = Builder.UsedNanitePages();
    S.LayerAtlasCapacity = Builder.GetLayerAtlasCapacity();
    S.LayerAtlasAllocated = Builder.GetLayerAtlasAllocatedCount();
    S.LayerAtlasPendingRelease = PendingSlotReleases.Num();
    S.LayerAtlasMemoryBytes = Builder.GetLayerAtlasMemoryBytes();
    S.LayerUploads = LayerUploadCount;
    S.LayerAtlasFallbacks = LayerAtlasFallbackCount;
    S.LayerUploadMsMean = LayerUploadCount > 0 ? (LayerUploadTotalMs / double(LayerUploadCount)) : 0.0;
    S.FullWorkSteps = FullWorkSteps;
    S.IdleStepsSkipped = IdleStepsSkipped;
    return S;
}
