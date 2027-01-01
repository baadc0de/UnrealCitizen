// WP-W9 §5.3, §5.4 (L): FUCPlanetTileBuilder and FUCPlanetOverflowLog implementation.
#include "Planet/UCPlanetTileBuilder.h"
#include "Planet/UCPlanetSea.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "RenderingThread.h"
#include "SCMeshes.h"
#include "SCRpcJson.h"
#include "SCTerrainTile.h"
#if UE_WITH_PSO_PRECACHING
#include "PSOPrecacheEnabled.h"
#include "PSOPrecacheMaterial.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshComponentHelper.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogUCPlanetTileBuilder, Log, All);

namespace
{
struct FPlainBuildBox
{
    TUniquePtr<FSCPlainMeshData> PlainData;
    FUCPlanetTilePlacement Placement;
};

#if SC_WITH_MESH_BUILDER
struct FNaniteBuildBox
{
    TUniquePtr<FSCRuntimeMeshData> NaniteData;
    FUCPlanetTilePlacement Placement;
    int32 MaterialSlots = 1;
};
#endif
} // namespace

void FUCPlanetOverflowLog::Start()
{
    if (bRegistered || !GLog) return;
    Reset();
    GLog->AddOutputDevice(this);
    bRegistered = true;
}

void FUCPlanetOverflowLog::Stop()
{
    if (!bRegistered) return;
    if (GLog) GLog->RemoveOutputDevice(this);
    bRegistered = false;
}

void FUCPlanetOverflowLog::Reset()
{
    FScopeLock Lock(&Mutex);
    Messages.Reset();
}

TArray<FString> FUCPlanetOverflowLog::Snapshot() const
{
    FScopeLock Lock(&Mutex);
    TArray<FString> Out = Messages.Array();
    Out.Sort();
    return Out;
}

void FUCPlanetOverflowLog::Serialize(const TCHAR* Message, ELogVerbosity::Type Level, const FName& Category)
{
    if (Level > ELogVerbosity::Warning || !Message) return;
    if (!FCString::Stristr(Message, TEXT("overflow"))) return;
    FScopeLock Lock(&Mutex);
    Messages.Add(Category.ToString() + TEXT(": ") + Message);
}

bool FUCPlanetTileBuilder::FBoundsAdapter::Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const
{
    if (!Planet) return false;
    int32 Mm[2] = {0, 0};
    if (Planet->Bound(BodyIndex, Node.Face, Node.Level, Node.I, Node.J, Mm) != UC_OK) return false;
    Out.MinM = double(Mm[0]) * 0.001;
    Out.MaxM = double(Mm[1]) * 0.001;
    if (SeaLevelM.IsSet())
    {
        const double MaxWaveM = double(UCPlanetSea::MaxWpoDisplacementCm) * 0.01;
        Out.MaxM = FMath::Max(Out.MaxM, *SeaLevelM + MaxWaveM);
    }
    return true;
}

FUCPlanetPipelineWarmup::~FUCPlanetPipelineWarmup()
{
    Reset();
}

void FUCPlanetPipelineWarmup::Reset()
{
    Events.Reset();
#if UE_WITH_PSO_PRECACHING
    if (!RequestIDs.IsEmpty())
    {
        ReleasePSOPrecacheData(RequestIDs);
        RequestIDs.Reset();
    }
#endif
    DummyMesh.Reset();
    bStarted = false;
    bWarm = false;
}

void FUCPlanetPipelineWarmup::StartWithEventsForTest(FGraphEventArray InEvents)
{
    Reset();
    Events = MoveTemp(InEvents);
    bStarted = true;
    bWarm = false;
    IsReady();
}

void FUCPlanetPipelineWarmup::Start(AActor* Owner, UMaterialInterface* GroundMaterial, UMaterialInterface* SeaMaterial)
{
    Reset();
    bStarted = true;
#if UE_WITH_PSO_PRECACHING
    if (!Owner || !GroundMaterial || GUsingNullRHI || !FApp::CanEverRender() || !IsComponentPSOPrecachingEnabled())
    {
        bWarm = true;
        return;
    }

    // Build a tiny 1-quad plain planet tile with the exact vertex format (3 UV channels, vertex colour,
    // full-precision tangents & UVs) to collect both plain (FLocalVertexFactory) and Nanite (FNaniteVertexFactory)
    // PSOs for GroundMaterial (and SeaMaterial when present) before any real tile registers (WP-W9 §5.4).
    FSCTerrainTile Tiny;
    Tiny.Quads = 1;
    Tiny.StepMm = 1000;
    Tiny.SkirtMm = 250;
    Tiny.bUV0FromCentre = true;
    const int32 Posts = Tiny.Stride() * Tiny.Stride();
    Tiny.Heights.Init(0, Posts);
    Tiny.Weights.Init(FColor(255, 0, 0, 0), Posts);
    Tiny.Cover.Init(FVector2f(0.5f, 0.5f), Posts);
    Tiny.Climate.Init(FVector2f(0.5f, 0.5f), Posts);

    FSCDerivedMesh Derived;
    FString Err;
    if (!SCTerrainTile::Describe(Tiny, Derived, Err))
    {
        bWarm = true;
        return;
    }
    TUniquePtr<FSCPlainMeshData> Plain = FSCMeshes::BuildPlain(Derived, Err);
    if (!Plain)
    {
        bWarm = true;
        return;
    }
    FSCMeshBuildStats Stats;
    UStaticMesh* Mesh = FSCMeshes::InstallPlain(*Plain, Owner, NAME_None, {GroundMaterial}, Stats, Err);
    if (!Mesh)
    {
        bWarm = true;
        return;
    }
    DummyMesh = TStrongObjectPtr<UStaticMesh>(Mesh);

    FMaterialInterfacePSOPrecacheParamsList Params;
    auto CollectFor = [&](UMaterialInterface* Mat) {
        if (!Mat) return;
        UStaticMeshComponent* Probe = NewObject<UStaticMeshComponent>(Owner, NAME_None, RF_Transient);
        Probe->SetStaticMesh(Mesh);
        SCTerrainTile::SetUpPlanet(*Probe, Mat, 0, 0, 0);
        Probe->SetMaterial(0, Mat);

        FPSOPrecacheParams Base;
        Probe->SetupPrecachePSOParams(Base);
        FStaticMeshComponentHelper::CollectPSOPrecacheData(*Probe, Base, Params);
        FStaticMeshComponentHelper::CollectPSOPrecacheDataImpl(
            *Probe, &FNaniteVertexFactory::StaticType, Base,
            [](const FStaticMeshLODResources&, int32, bool, FVertexDeclarationElementList&) {}, Params);
    };
    CollectFor(GroundMaterial);
    CollectFor(SeaMaterial);

    PrecacheMaterialPSOs(Params, RequestIDs, Events);
    if (!RequestIDs.IsEmpty())
    {
        BoostPSOPriority(EPSOPrecachePriority::High, RequestIDs);
    }
    bWarm = false;
    const bool bReadyNow = IsReady();
    UE_LOGF(LogUCPlanetTileBuilder, Display, "PLANET_PSO_WARMUP requests=%d events=%d warm=%d",
            RequestIDs.Num(), Events.Num(), bReadyNow ? 1 : 0);
#else
    (void)Owner;
    (void)GroundMaterial;
    (void)SeaMaterial;
    bWarm = true;
#endif
}

bool FUCPlanetPipelineWarmup::IsReady()
{
    if (!bStarted) return false;
    if (bWarm) return true;
    for (const FGraphEventRef& Ev : Events)
    {
        if (Ev && !Ev->IsComplete()) return false;
    }
    bWarm = true;
    DummyMesh.Reset();
    return true;
}

FUCPlanetTileBuilder::FUCPlanetTileBuilder(AActor* InOwner, TSharedPtr<FUCPlanet> InPlanet, double InBodyRadiusM,
                                           UMaterialInterface* InGroundMaterial, UMaterialInterface* InSeaMaterial,
                                           TOptional<int32> InSeaMm, uint8 InLeafLevel, bool bInUseLayerAtlas)
    : Owner(InOwner)
    , Planet(MoveTemp(InPlanet))
    , BodyRadiusM(InBodyRadiusM)
    , SeaMm(InSeaMm)
    , LeafLevel(InLeafLevel)
    , bUseLayerAtlas(bInUseLayerAtlas)
    , GroundMaterial(InGroundMaterial)
    , SeaMaterial(InSeaMaterial)
    , bCancelled(MakeShared<std::atomic<bool>>(false))
#if SC_WITH_MESH_BUILDER
    , NaniteCancel(MakeShared<FSCRuntimeMeshCancel>())
    , LiveNaniteWorkers(MakeShared<std::atomic<int32>>(0))
#endif
    , PipelineWarmup(MakeUnique<FUCPlanetPipelineWarmup>())
{
    BoundsAdapter.Planet = Planet.Get();
    BoundsAdapter.BodyIndex = 0;
    if (SeaMm.IsSet()) BoundsAdapter.SeaLevelM = double(*SeaMm) * 0.001;
#if SC_WITH_MESH_BUILDER
    SCRuntimeMesh::Prepare();
#endif
    StartWarmingPipelines();
}

FUCPlanetTileBuilder::~FUCPlanetTileBuilder()
{
    CancelAndJoin();
}

void FUCPlanetTileBuilder::StartWarmingPipelines()
{
    if (PipelineWarmup) PipelineWarmup->Start(Owner.Get(), GroundMaterial.Get(), SeaMaterial.Get());
}

const ISCPlanetBounds* FUCPlanetTileBuilder::Bounds() const
{
    return Planet.IsValid() ? &BoundsAdapter : nullptr;
}

bool FUCPlanetTileBuilder::SupportsNanite() const
{
#if SC_WITH_MESH_BUILDER
    return true;
#else
    return false;
#endif
}

bool FUCPlanetTileBuilder::ArePipelinesWarm() const
{
    return !PipelineWarmup || PipelineWarmup->IsReady();
}

void FUCPlanetTileBuilder::LaunchPlainBuild(const FSCPlanetNode& Node,
                                            TUniqueFunction<void(FSCPlanetBuiltPayload&&)>&& OnDone)
{
    ActivePlainTasks.RemoveAllSwap([](const UE::Tasks::FTask& T) { return T.IsCompleted(); });
    ++WorkerLaunchCounts.FindOrAdd(Node);

    const bool bForceFail = TileFailFilterForTest && TileFailFilterForTest(Node);
    TSharedPtr<FUCPlanet> PlanetRef = Planet;
    TSharedPtr<std::atomic<bool>> CancelRef = bCancelled;
    const double RadiusM = BodyRadiusM;
    const TOptional<int32> TileSeaMm = SeaMm;
    const bool bPackLayers = bUseLayerAtlas;

    UE::Tasks::FTask Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
        [PlanetRef, CancelRef, RadiusM, TileSeaMm, bPackLayers, Node, bForceFail, Callback = MoveTemp(OnDone)]() mutable {
            const double StartS = FPlatformTime::Seconds();
            FSCPlanetBuiltPayload Payload;
            Payload.Node = Node;
            Payload.Form = ESCPlanetTileForm::Plain;

            if (bForceFail)
            {
                Payload.Error = TEXT("injected tile failure");
            }
            else if (PlanetRef.IsValid() && !CancelRef->load())
            {
                UcPlanetTile UcTile = UCSim::Record<UcPlanetTile>();
                TArray<UcPlanetPost> Posts;
                const uint32 Rc = PlanetRef->Tile(0, Node.Face, Node.Level, Node.I, Node.J, UcTile, Posts);
                if (Rc == UC_OK && !CancelRef->load())
                {
                    FSCDerivedMesh Derived;
                    FUCPlanetTilePlacement Placement;
                    TArray<uint16> PackedLayers;
                    if (UCPlanetTileMesh::Describe(UcTile, Posts, RadiusM, Derived, Placement, Payload.Error, TileSeaMm, false,
                                                   bPackLayers ? &PackedLayers : nullptr) &&
                        !CancelRef->load())
                    {
                        TUniquePtr<FSCPlainMeshData> PlainData = FSCMeshes::BuildPlain(Derived, Payload.Error);
                        if (PlainData)
                        {
                            if (PlainData->MaterialSlots > 1) UCPlanetSea::SetSectionFlags(*PlainData);
                            Payload.HeightRange = {Placement.MinHeightM, Placement.MaxHeightM};
                            Payload.LayerPosts = MoveTemp(PackedLayers);
                            Payload.TileStepM = Placement.StepM;
                            Payload.TileQuads = Placement.Quads;
                            TSharedPtr<FPlainBuildBox, ESPMode::ThreadSafe> Box =
                                MakeShared<FPlainBuildBox, ESPMode::ThreadSafe>();
                            Box->PlainData = MoveTemp(PlainData);
                            Box->Placement = Placement;
                            Payload.Data = StaticCastSharedPtr<void>(Box);
                        }
                    }
                }
                else if (Rc != UC_OK)
                {
                    Payload.Error = FString::Printf(TEXT("planet_tile failed (code %u)"), Rc);
                }
            }
            Payload.WorkerBuildMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
            Callback(MoveTemp(Payload));
        });
    ActivePlainTasks.Add(MoveTemp(Task));
}

bool FUCPlanetTileBuilder::LaunchNaniteWorker(TUniqueFunction<bool()>&& Step)
{
#if SC_WITH_MESH_BUILDER
    if (bCancelled->load()) return false;
    struct FLiveWorkerGuard
    {
        TSharedPtr<std::atomic<int32>> Counter;
        explicit FLiveWorkerGuard(TSharedPtr<std::atomic<int32>> InCounter) : Counter(MoveTemp(InCounter))
        {
            if (Counter) Counter->fetch_add(1);
        }
        ~FLiveWorkerGuard()
        {
            if (Counter) Counter->fetch_sub(1);
        }
    };
    TSharedPtr<FLiveWorkerGuard> Guard = MakeShared<FLiveWorkerGuard>(LiveNaniteWorkers);
    TSharedPtr<std::atomic<bool>> CancelRef = bCancelled;
    // Guard decrements LiveNaniteWorkers whenever the lambda is destroyed, including on engine shutdown (GExiting)
    // where SCRuntimeMesh::Launch resets Step without invoking it again.
    return SCRuntimeMesh::Launch([Step = MoveTemp(Step), Guard, CancelRef]() mutable -> bool {
        if (CancelRef->load()) return false;
        return Step() && !CancelRef->load();
    });
#else
    (void)Step;
    return false;
#endif
}

FSCPlanetBuiltPayload FUCPlanetTileBuilder::BuildNaniteOnWorker(const FSCPlanetNode& Node)
{
    FSCPlanetBuiltPayload Payload;
    Payload.Node = Node;
    Payload.Form = ESCPlanetTileForm::Nanite;
#if SC_WITH_MESH_BUILDER
    const double StartS = FPlatformTime::Seconds();
    if (Planet.IsValid() && !bCancelled->load() && !NaniteCancel->IsCancelled())
    {
        UcPlanetTile UcTile = UCSim::Record<UcPlanetTile>();
        TArray<UcPlanetPost> Posts;
        const uint32 Rc = Planet->Tile(0, Node.Face, Node.Level, Node.I, Node.J, UcTile, Posts);
        if (Rc == UC_OK && !bCancelled->load() && !NaniteCancel->IsCancelled())
        {
            FSCDerivedMesh Derived;
            FUCPlanetTilePlacement Placement;
            if (UCPlanetTileMesh::Describe(UcTile, Posts, BodyRadiusM, Derived, Placement, Payload.Error, SeaMm, true) &&
                !bCancelled->load() && !NaniteCancel->IsCancelled())
            {
                const FString Label = FString::Printf(TEXT("PlanetTile_%u_%u_%u_%u"),
                                                      Node.Face, Node.Level, Node.I, Node.J);
                const int32 SlotCount = FMath::Max(1, Derived.MaterialNames.Num());
                TUniquePtr<FSCRuntimeMeshData> NaniteData =
                    FSCMeshes::BuildRuntimeNanite(Derived, Label, Payload.Error, NaniteCancel.Get());
                if (NaniteData)
                {
                    Payload.HeightRange = {Placement.MinHeightM, Placement.MaxHeightM};
                    Payload.EstimatedPages = uint32(FMath::Max(0, NaniteData->Stats.Pages));
                    TSharedPtr<FNaniteBuildBox, ESPMode::ThreadSafe> Box =
                        MakeShared<FNaniteBuildBox, ESPMode::ThreadSafe>();
                    Box->NaniteData = MoveTemp(NaniteData);
                    Box->Placement = Placement;
                    Box->MaterialSlots = SlotCount;
                    Payload.Data = StaticCastSharedPtr<void>(Box);
                }
            }
        }
        else if (Rc != UC_OK)
        {
            Payload.Error = FString::Printf(TEXT("planet_tile failed (code %u)"), Rc);
        }
    }
    Payload.WorkerBuildMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
#else
    Payload.Error = TEXT("runtime Nanite builder unavailable in editor host");
#endif
    return Payload;
}

void FUCPlanetTileBuilder::CancelAndJoin()
{
    if (bCancelled.IsValid()) bCancelled->store(true);
#if SC_WITH_MESH_BUILDER
    if (NaniteCancel.IsValid()) NaniteCancel->Cancel();
#endif
    if (!ActivePlainTasks.IsEmpty())
    {
        UE::Tasks::Wait(ActivePlainTasks);
        ActivePlainTasks.Reset();
    }
#if SC_WITH_MESH_BUILDER
    if (LiveNaniteWorkers.IsValid())
    {
        while (LiveNaniteWorkers->load() > 0)
        {
            FPlatformProcess::Sleep(0.001f);
        }
    }
#endif
}

ESCPlanetInstallStatus FUCPlanetTileBuilder::InstallMesh(FSCPlanetBuiltPayload& Payload, uint64& OutMeshHandle,
                                                         double& OutInstallMs, FString& OutError)
{
    OutMeshHandle = 0;
    OutInstallMs = 0.0;
    AActor* OwnerActor = Owner.Get();
    if (!OwnerActor || !Payload.Data.IsValid())
    {
        OutError = TEXT("missing owner or tile payload");
        return ESCPlanetInstallStatus::Failed;
    }

    const double StartS = FPlatformTime::Seconds();
    if (Payload.Form == ESCPlanetTileForm::Plain)
    {
        FPlainBuildBox* Box = static_cast<FPlainBuildBox*>(Payload.Data.Get());
        if (!Box || !Box->PlainData)
        {
            OutError = TEXT("empty plain mesh data");
            return ESCPlanetInstallStatus::Failed;
        }
        FSCMeshBuildStats Stats;
        UMaterialInterface* Materials[] = {GroundMaterial.Get(), SeaMaterial.Get(), SeaMaterial.Get()};
        const int32 SlotCount = FMath::Clamp(Box->PlainData->MaterialSlots, 1, 3);
        UStaticMesh* Mesh = FSCMeshes::InstallPlain(
            *Box->PlainData, OwnerActor, NAME_None, MakeArrayView(Materials, SlotCount), Stats, OutError);
        OutInstallMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
        if (!Mesh) return ESCPlanetInstallStatus::Failed;

        const uint64 Handle = NextHandle++;
        FMeshRecord Rec;
        Rec.Mesh = TStrongObjectPtr<UStaticMesh>(Mesh);
        Rec.Placement = Box->Placement;
        Rec.Form = ESCPlanetTileForm::Plain;
        Meshes.Add(Handle, MoveTemp(Rec));
        InstalledNodesForTest.Add(Payload.Node);
        ++InstalledTileCount;
        OutMeshHandle = Handle;
        return ESCPlanetInstallStatus::Installed;
    }

#if SC_WITH_MESH_BUILDER
    FNaniteBuildBox* Box = static_cast<FNaniteBuildBox*>(Payload.Data.Get());
    if (!Box || !Box->NaniteData || !Box->NaniteData->Render)
    {
        OutError = TEXT("empty Nanite mesh data");
        return ESCPlanetInstallStatus::Failed;
    }
    UMaterialInterface* Materials[] = {GroundMaterial.Get(), SeaMaterial.Get(), SeaMaterial.Get()};
    const int32 SlotCount = FMath::Clamp(Box->MaterialSlots, 1, 3);
    UStaticMesh* Mesh = SCRuntimeMesh::Install(*Box->NaniteData, OwnerActor, MakeArrayView(Materials, SlotCount), OutError);
    OutInstallMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
    if (!Mesh)
    {
        // SCRuntimeMesh::Install leaves Data.Render intact when refusing on the page budget (SCRuntimeMesh.h).
        if (Box->NaniteData->Render != nullptr && OutError.Contains(TEXT("Nanite pages")))
        {
            return ESCPlanetInstallStatus::PageBudgetRefused;
        }
        return ESCPlanetInstallStatus::Failed;
    }
    for (int32 Slot = 0; Slot < Mesh->GetStaticMaterials().Num(); ++Slot)
    {
        Mesh->GetStaticMaterials()[Slot].MaterialSlotName = FName(*FString::Printf(TEXT("Slot_%d"), Slot));
    }
    const uint64 Handle = NextHandle++;
    FMeshRecord Rec;
    Rec.Mesh = TStrongObjectPtr<UStaticMesh>(Mesh);
    Rec.Placement = Box->Placement;
    Rec.Form = ESCPlanetTileForm::Nanite;
    Meshes.Add(Handle, MoveTemp(Rec));
    OutMeshHandle = Handle;
    return ESCPlanetInstallStatus::Installed;
#else
    OutError = TEXT("runtime Nanite install unavailable in editor host");
    return ESCPlanetInstallStatus::Failed;
#endif
}

void FUCPlanetTileBuilder::InitLayerAtlas(int32 MaxResidentTiles, int32 ExchangeHeadroom)
{
    if (!bUseLayerAtlas) return;
    constexpr int32 PostSide = int32(UC_PLANET_TILE_SIDE) - 2; // 65
    if (!LayerAtlas.Init(PostSide, MaxResidentTiles, ExchangeHeadroom, Owner.Get(), /*bKeepCpuMirror*/ false))
    {
        bUseLayerAtlas = false;
        return;
    }
    if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(GroundMaterial.Get()))
    {
        LayerAtlas.BindMaterial(*MID);
    }
    UE_LOGF(LogUCPlanetTileBuilder, Display, "PLANET_LAYER_ATLAS capacity=%d (%dx%d posts=%d) vram_mib=%.2f",
            LayerAtlas.GetCapacity(), LayerAtlas.GetCols(), LayerAtlas.GetRows(), PostSide,
            double(LayerAtlas.GetMemoryBytes()) / (1024.0 * 1024.0));
}

int32 FUCPlanetTileBuilder::AcquireLayerSlot()
{
    return bUseLayerAtlas ? LayerAtlas.Acquire() : INDEX_NONE;
}

bool FUCPlanetTileBuilder::UploadLayerSlot(int32 Slot, TConstArrayView<uint16> PackedPosts, double* OutMs)
{
    if (OutMs) *OutMs = 0.0;
    if (!bUseLayerAtlas) return false;
    const double StartS = FPlatformTime::Seconds();
    const bool bOk = LayerAtlas.Upload(Slot, PackedPosts);
    if (OutMs) *OutMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
    return bOk;
}

bool FUCPlanetTileBuilder::IsLayerSlotFenceComplete(uint64 RetiredComponentHandle, double* OutMs) const
{
    const double StartS = FPlatformTime::Seconds();
    const FRetiredComponent* Found = RetiredComponents.Find(RetiredComponentHandle);
    const bool bReady = !Found || Found->Fence.IsFenceComplete();
    if (OutMs) *OutMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
    return bReady;
}

bool FUCPlanetTileBuilder::ReleaseLayerSlot(int32 Slot, uint64 RetiredComponentHandle, double* OutMs)
{
    if (OutMs) *OutMs = 0.0;
    if (!bUseLayerAtlas) return true;
    const double StartS = FPlatformTime::Seconds();
    FRetiredComponent Ret;
    const bool bHadRet = RetiredComponents.RemoveAndCopyValue(RetiredComponentHandle, Ret);
    const bool bReleased = LayerAtlas.Release(Slot, bHadRet ? Ret.Comp.Get() : nullptr);
    // Prune completed entries left behind by Plain components retired during NaniteUpgrade (whose slot stayed live),
    // inside the measured time so fence-scan work is accounted for in the frame GT budget.
    if (RetiredComponents.Num() > 64)
    {
        for (auto It = RetiredComponents.CreateIterator(); It; ++It)
        {
            if (It->Value.Fence.IsFenceComplete() && !LayerAtlas.IsAllocated(It->Value.LayerSlot))
            {
                It.RemoveCurrent();
            }
        }
    }
    if (OutMs) *OutMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
    return bReleased;
}

bool FUCPlanetTileBuilder::ReleaseUnboundLayerSlot(int32 Slot)
{
    return !bUseLayerAtlas || LayerAtlas.ReleaseUnbound(Slot);
}

bool FUCPlanetTileBuilder::BindLayerSlotToComponent(uint64 ComponentHandle, int32 LayerSlot,
                                                    float TileStepM, int32 TileQuads, double* OutMs)
{
    if (OutMs) *OutMs = 0.0;
    if (!bUseLayerAtlas || LayerSlot == INDEX_NONE || TileStepM <= 0.0f || TileQuads <= 0) return false;
    FCompRecord* Rec = Components.Find(ComponentHandle);
    if (!Rec || !Rec->Comp.IsValid()) return false;
    const double StartS = FPlatformTime::Seconds();
    const bool bBound = LayerAtlas.BindComponent(LayerSlot, *Rec->Comp.Get(), TileStepM, TileQuads);
    if (bBound) Rec->LayerSlot = LayerSlot;
    if (OutMs) *OutMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
    return bBound;
}

void FUCPlanetTileBuilder::SetTileCoarseEdges(uint64 ComponentHandle, uint8 CoarseEdgeMask)
{
    if (const FCompRecord* Rec = Components.Find(ComponentHandle); Rec && Rec->Comp.IsValid())
    {
        FSCTerrainLayerAtlas::SetComponentCoarseEdges(*Rec->Comp.Get(), CoarseEdgeMask);
    }
}

void FUCPlanetTileBuilder::FlushLayerAtlasForShutdown()
{
    if (!GUsingNullRHI && FApp::CanEverRender())
    {
        FlushRenderingCommands();
    }
}

uint64 FUCPlanetTileBuilder::RegisterTileComponent(const FSCPlanetNode& Node, uint64 MeshHandle,
                                                   ESCPlanetTileForm /*Form*/, double* OutMs,
                                                   int32 LayerSlot, float TileStepM, int32 TileQuads)
{
    if (OutMs) *OutMs = 0.0;
    AActor* OwnerActor = Owner.Get();
    const FMeshRecord* Rec = Meshes.Find(MeshHandle);
    if (!OwnerActor || !Rec || !Rec->Mesh.IsValid()) return 0;

    const double StartS = FPlatformTime::Seconds();
    UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(OwnerActor, NAME_None, RF_Transient);
    OwnerActor->AddInstanceComponent(Comp);
    Comp->SetupAttachment(OwnerActor->GetRootComponent());
    Comp->SetRelativeTransform(Rec->Placement.RelativeTransform);
    Comp->SetStaticMesh(Rec->Mesh.Get());
    SCTerrainTile::SetUpPlanet(*Comp, GroundMaterial.Get(),
                               Rec->Placement.CentreXmm, Rec->Placement.CentreYmm, Rec->Placement.RadialMm);
    // Per-wavelength wave WPO tiers: finest leaves get all 3 bands, parent ring gets long+mid, grandparent gets long only.
    const int32 WpoTier = UCPlanetSea::WaveTierForLevel(Node.Level, LeafLevel);
    const bool bHasSea = Rec->Mesh->GetStaticMaterials().Num() > 1;
    const bool bPureSea = bHasSea && Rec->Mesh->GetRenderData() &&
                          !Rec->Mesh->GetRenderData()->LODResources[0].Sections.IsEmpty() &&
                          Rec->Mesh->GetRenderData()->LODResources[0].Sections[0].MaterialIndex != 0;
    Comp->SetEvaluateWorldPositionOffset(WpoTier > 0);
    static_assert(UCPlanetSea::WaveTierCpd > FSCTerrainLayerAtlas::CpdCoarseEdgesIndex);
    Comp->SetCustomPrimitiveDataFloat(UCPlanetSea::WaveTierCpd, float(WpoTier));
    if (bPureSea)
    {
        Comp->SetCastShadow(false);
        Comp->SetVisibleInRayTracing(false);
    }
    int32 BoundSlot = INDEX_NONE;
    if (bUseLayerAtlas && LayerSlot != INDEX_NONE && TileStepM > 0.0f && TileQuads > 0 &&
        LayerAtlas.BindComponent(LayerSlot, *Comp, TileStepM, TileQuads))
    {
        BoundSlot = LayerSlot;
    }
    else
    {
        FSCTerrainLayerAtlas::ClearComponentSlot(*Comp);
    }
    Comp->RegisterComponent();
    if (OutMs) *OutMs = (FPlatformTime::Seconds() - StartS) * 1000.0;

    const uint64 CompHandle = NextHandle++;
    Components.Add(CompHandle, {Comp, BoundSlot});
    if (bHasSea) SeaComponents.Add(CompHandle);
    return CompHandle;
}

bool FUCPlanetTileBuilder::IsComponentProxyReady(const UPrimitiveComponent* Comp, bool bNoRendering)
{
    if (!Comp || !Comp->IsRegistered()) return false;
    // When rendering is disabled (-nullrhi) or the component/actor will not be added to the scene (hidden actor
    // or hidden component), Unreal creates no scene proxy; treat it as standing so swaps and waits do not stall.
    if (bNoRendering || !Comp->ShouldComponentAddToScene() || !Comp->ShouldRender()) return true;
    return Comp->GetSceneProxy() != nullptr;
}

bool FUCPlanetTileBuilder::HasSceneProxy(uint64 ComponentHandle) const
{
    const FCompRecord* Found = Components.Find(ComponentHandle);
    if (!Found || !Found->Comp.IsValid()) return false;
    return IsComponentProxyReady(Found->Comp.Get(), GUsingNullRHI || !FApp::CanEverRender());
}

void FUCPlanetTileBuilder::DestroyTileComponent(uint64 ComponentHandle, double* OutMs)
{
    if (OutMs) *OutMs = 0.0;
    SeaComponents.Remove(ComponentHandle);
    FCompRecord Rec;
    if (Components.RemoveAndCopyValue(ComponentHandle, Rec) && Rec.Comp.IsValid())
    {
        const double StartS = FPlatformTime::Seconds();
        UStaticMeshComponent* Comp = Rec.Comp.Get();
        if (bUseLayerAtlas && Rec.LayerSlot != INDEX_NONE)
        {
            LayerAtlas.UnbindComponent(Rec.LayerSlot, *Comp);
        }
        else
        {
            FSCTerrainLayerAtlas::ClearComponentSlot(*Comp);
        }
        Comp->DestroyComponent();
        if (OutMs) *OutMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
        if (bUseLayerAtlas && Rec.LayerSlot != INDEX_NONE)
        {
            FRetiredComponent& Ret = RetiredComponents.Add(ComponentHandle);
            Ret.Comp = Comp;
            Ret.LayerSlot = Rec.LayerSlot;
            if (!GUsingNullRHI && FApp::CanEverRender())
            {
                Ret.Fence.BeginFence();
            }
        }
    }
}

bool FUCPlanetTileBuilder::HasSeaInView(const FTransform& Camera, double HorizontalFov, double Aspect) const
{
    const double TanX = FMath::Tan(FMath::DegreesToRadians(HorizontalFov * 0.5));
    const double TanY = TanX / FMath::Max(0.5, Aspect);
    const double RadiusFactorX = FMath::Sqrt(1.0 + TanX * TanX);
    const double RadiusFactorY = FMath::Sqrt(1.0 + TanY * TanY);
    for (uint64 Handle : SeaComponents)
    {
        const UStaticMeshComponent* Comp = FindComponent(Handle);
        if (!Comp || !Comp->ShouldRender()) continue;
        const FVector Centre = Camera.InverseTransformPositionNoScale(Comp->Bounds.Origin);
        const double Radius = Comp->Bounds.SphereRadius + UCPlanetSea::MaxWpoDisplacementCm;
        if (Centre.X + Radius <= 0.0) continue;
        if (FMath::Abs(Centre.Y) > Centre.X * TanX + Radius * RadiusFactorX) continue;
        if (FMath::Abs(Centre.Z) > Centre.X * TanY + Radius * RadiusFactorY) continue;
        if (Centre.SizeSquared() <= FMath::Square(Radius + 280000.0)) return true;
    }
    return false;
}

void FUCPlanetTileBuilder::ReleaseMesh(uint64 MeshHandle, ESCPlanetTileForm Form, double* OutMs)
{
    if (OutMs) *OutMs = 0.0;
    FMeshRecord Rec;
    if (!Meshes.RemoveAndCopyValue(MeshHandle, Rec)) return;
    const double StartS = FPlatformTime::Seconds();
#if SC_WITH_MESH_BUILDER
    if (Form == ESCPlanetTileForm::Nanite && Rec.Mesh.IsValid())
    {
        SCRuntimeMesh::Release(Rec.Mesh.Get());
    }
#else
    (void)Form;
#endif
    Rec.Mesh.Reset();
    if (OutMs) *OutMs = (FPlatformTime::Seconds() - StartS) * 1000.0;
}

uint32 FUCPlanetTileBuilder::UsedNanitePages() const
{
#if SC_WITH_MESH_BUILDER
    return SCRuntimeMesh::UsedPages();
#else
    return 0;
#endif
}

const UStaticMeshComponent* FUCPlanetTileBuilder::FindComponent(uint64 ComponentHandle) const
{
    const FCompRecord* Found = Components.Find(ComponentHandle);
    return (Found && Found->Comp.IsValid()) ? Found->Comp.Get() : nullptr;
}

void FUCPlanetTileBuilder::SetTileFailFilterForTest(TFunction<bool(const FSCPlanetNode&)> Filter)
{
    TileFailFilterForTest = MoveTemp(Filter);
}

void FUCPlanetTileBuilder::WaitForInFlightPlainTasksForTest()
{
    if (!ActivePlainTasks.IsEmpty())
    {
        UE::Tasks::Wait(ActivePlainTasks);
    }
}

int32 FUCPlanetTileBuilder::GetWorkerLaunchCountForTest(const FSCPlanetNode& Node) const
{
    const int32* Count = WorkerLaunchCounts.Find(Node);
    return Count ? *Count : 0;
}

bool FUCPlanetTileBuilder::WasNodeInstalledForTest(const FSCPlanetNode& Node) const
{
    return InstalledNodesForTest.Contains(Node);
}

namespace
{
TSharedRef<FJsonObject> LaunchSettingsJson(const FSCPlanetLaunchSettingsSnapshot& Snap)
{
    TSharedRef<FJsonObject> L = MakeShared<FJsonObject>();
    L->SetBoolField(TEXT("ok"), Snap.bOk);
    L->SetNumberField(TEXT("r.Nanite.Streaming.NumInitialRootPages"), Snap.InitialRootPages);
    L->SetNumberField(TEXT("r.Nanite.MaxNodes"), Snap.MaxNodes);
    L->SetNumberField(TEXT("r.Shadow.Virtual.MaxPhysicalPages"), Snap.MaxShadowPhysicalPages);
    L->SetNumberField(TEXT("r.Shadow.Virtual.Clipmap.LastLevel"), Snap.ShadowClipmapLastLevel);
    return L;
}
} // namespace

void FUCPlanetTileBuilder::AppendStatusJson(const FSCPlanetFactoryStats& S,
                                            const FSCPlanetLaunchSettingsSnapshot& LaunchSnap,
                                            const TArray<FString>& Overflows, bool bLegPlaying,
                                            double LegTimeS, double LegEndS, FJsonObject& Out)
{
    // Rates & speed rule
    Out.SetNumberField(TEXT("plain_rate_tiles_s"), S.PlainRateTilesPerSec);
    Out.SetNumberField(TEXT("nanite_rate_tiles_s"), S.NaniteRateTilesPerSec);
    Out.SetNumberField(TEXT("camera_speed_mps"), S.CameraSpeedMps);
    Out.SetNumberField(TEXT("finest_allowed_level"), double(S.FinestAllowedLevel));

    // Drawn forms
    Out.SetNumberField(TEXT("tiles_drawn_plain"), S.TilesDrawnPlain);
    Out.SetNumberField(TEXT("tiles_drawn_nanite"), S.TilesDrawnNanite);
    Out.SetNumberField(TEXT("plain_share"), S.PlainShare);
    Out.SetNumberField(TEXT("plain_share_mean"), S.PlainShareMean);

    // Queues
    TSharedRef<FJsonObject> Q = MakeShared<FJsonObject>();
    Q->SetNumberField(TEXT("plain_requests"), S.PlainRequests);
    Q->SetNumberField(TEXT("plain_in_flight"), S.PlainInFlight);
    Q->SetNumberField(TEXT("plain_pending_install"), S.PlainPendingInstall);
    Q->SetNumberField(TEXT("nanite_queued"), S.NaniteQueued);
    Q->SetNumberField(TEXT("nanite_in_flight"), S.NaniteInFlight);
    Q->SetNumberField(TEXT("nanite_pending_install"), S.NanitePendingInstall);
    Q->SetNumberField(TEXT("nanite_workers"), S.NaniteWorkers);
    Q->SetNumberField(TEXT("nanite_dropped_unwanted"), double(S.NaniteDroppedUnwanted));
    Q->SetNumberField(TEXT("nanite_skipped_short_life"), double(S.NaniteSkippedShortLife));
    Q->SetNumberField(TEXT("install_refusals"), double(S.InstallRefusals));
    Q->SetNumberField(TEXT("nanite_pages_used"), double(S.NanitePagesUsed));
    Q->SetNumberField(TEXT("nanite_meshes_released"), double(S.NaniteMeshesReleased));
    Out.SetObjectField(TEXT("queues"), Q);

    // Swap, double drawing, holes, late tiles, GT ms/tile
    Out.SetBoolField(TEXT("pipelines_warm"), S.bPipelinesWarm);
    Out.SetNumberField(TEXT("active_swaps"), S.ActiveSwaps);
    Out.SetNumberField(TEXT("double_draw_frames"), double(S.DoubleDrawFrames));
    Out.SetNumberField(TEXT("double_draw_max_frames"), S.MaxDoubleDrawFrames);
    Out.SetNumberField(TEXT("holes_seen"), double(S.HolesSeen));
    Out.SetNumberField(TEXT("level_jump_violations"), double(S.LevelJumpViolations));
    Out.SetNumberField(TEXT("late_tiles"), double(S.LateTiles));
    Out.SetNumberField(TEXT("late_tiles_pending"), S.LateTilesPending);
    Out.SetNumberField(TEXT("max_request_to_draw_ms"), S.MaxRequestToDrawMs);
    Out.SetNumberField(TEXT("mean_request_to_draw_ms"), S.MeanRequestToDrawMs);

    Out.SetNumberField(TEXT("gt_ms_per_tile"), S.GtMsPerTile);
    Out.SetNumberField(TEXT("gt_ms_per_plain_tile"), S.GtMsPerPlainTile);
    Out.SetNumberField(TEXT("gt_ms_per_nanite_tile"), S.GtMsPerNaniteTile);
    Out.SetNumberField(TEXT("gt_install_worst_tick_ms"), S.GtWorstInstallTickMs);
    Out.SetNumberField(TEXT("gt_install_worst_tile_ms"), S.GtWorstTileInstallMs);
    Out.SetNumberField(TEXT("plain_build_ms_mean"), S.PlainBuildMsMean);
    Out.SetNumberField(TEXT("nanite_build_ms_mean"), S.NaniteBuildMsMean);
    Out.SetNumberField(TEXT("tiles_installed_plain"), double(S.TilesInstalledPlain));
    Out.SetNumberField(TEXT("tiles_installed_nanite"), double(S.TilesInstalledNanite));

    // Layer atlas
    TSharedRef<FJsonObject> LA = MakeShared<FJsonObject>();
    LA->SetNumberField(TEXT("capacity"), S.LayerAtlasCapacity);
    LA->SetNumberField(TEXT("allocated"), S.LayerAtlasAllocated);
    LA->SetNumberField(TEXT("pending_release"), S.LayerAtlasPendingRelease);
    LA->SetNumberField(TEXT("vram_mib"), double(S.LayerAtlasMemoryBytes) / (1024.0 * 1024.0));
    LA->SetNumberField(TEXT("uploads"), double(S.LayerUploads));
    LA->SetNumberField(TEXT("fallbacks"), double(S.LayerAtlasFallbacks));
    LA->SetNumberField(TEXT("upload_ms_mean"), S.LayerUploadMsMean);
    Out.SetObjectField(TEXT("layer_atlas"), LA);

    // Launch settings & overflows
    Out.SetObjectField(TEXT("launch_settings"), LaunchSettingsJson(LaunchSnap));
    Out.SetNumberField(TEXT("overflow_count"), Overflows.Num());
    Out.SetField(TEXT("overflow_warnings"), SCRpcJson::Strings(Overflows));

    // Leg playback
    Out.SetBoolField(TEXT("leg_playing"), bLegPlaying);
    Out.SetNumberField(TEXT("leg_time_s"), LegTimeS);
    Out.SetNumberField(TEXT("leg_end_s"), LegEndS);
}

void FUCPlanetTileBuilder::AppendUnloadedStatusJson(const FSCPlanetLaunchSettingsSnapshot& LaunchSnap, FJsonObject& Out)
{
    Out.SetNumberField(TEXT("plain_rate_tiles_s"), 0.0);
    Out.SetNumberField(TEXT("nanite_rate_tiles_s"), 0.0);
    Out.SetNumberField(TEXT("camera_speed_mps"), 0.0);
    Out.SetNumberField(TEXT("tiles_drawn_plain"), 0);
    Out.SetNumberField(TEXT("tiles_drawn_nanite"), 0);
    Out.SetNumberField(TEXT("plain_share"), 0.0);
    Out.SetNumberField(TEXT("double_draw_frames"), 0);
    Out.SetNumberField(TEXT("double_draw_max_frames"), 0);
    Out.SetNumberField(TEXT("holes_seen"), 0);
    Out.SetNumberField(TEXT("late_tiles"), 0);
    Out.SetNumberField(TEXT("gt_ms_per_tile"), 0.0);
    Out.SetObjectField(TEXT("launch_settings"), LaunchSettingsJson(LaunchSnap));
    Out.SetNumberField(TEXT("overflow_count"), 0);
    Out.SetBoolField(TEXT("leg_playing"), false);
}
