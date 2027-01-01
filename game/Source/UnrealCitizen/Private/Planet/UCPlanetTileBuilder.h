// WP-W9 §5.3, §5.4 (L): game-side ISCPlanetTileBuilder over ucsim (FUCPlanet), FSCMeshes::BuildPlain/InstallPlain,
// SCRuntimeMesh (when SC_WITH_MESH_BUILDER == 1), ground PSO pipeline warming, and engine overflow warning capture.
// Kept in its own file so UCPlanetHost.cpp changes stay minimal and isolated from PR M (sea and sky).
#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Misc/OutputDevice.h"
#include "Planet/SCPlanetFactory.h"
#include "Planet/SCPlanetLaunchSettings.h"
#include "Planet/UCPlanet.h"
#include "Planet/UCPlanetTileMesh.h"
#include "Async/TaskGraphInterfaces.h"
#include "Engine/StaticMesh.h"
#include "RenderCommandFence.h"
#include "SCTerrainLayerAtlas.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"
#include <atomic>
#if SC_WITH_MESH_BUILDER
#include "SCRuntimeMesh.h"
#endif

class AActor;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;

/** Captures Warning/Error log lines mentioning "overflow" while a planet session is loaded (WP-W9 §5.4). */
class FUCPlanetOverflowLog final : public FOutputDevice
{
public:
    ~FUCPlanetOverflowLog() override { Stop(); }

    void Start();
    void Stop();
    void Reset();
    TArray<FString> Snapshot() const;

    void Serialize(const TCHAR* Message, ELogVerbosity::Type Level, const FName& Category) override;

private:
    bool bRegistered = false;
    mutable FCriticalSection Mutex;
    TSet<FString> Messages;
};

/** Tracks asynchronous PSO precache compilation events for the planet ground material (WP-W9 §5.4).
 *  Starts not warm until either precaching is unavailable/empty or every submitted FGraphEvent completes. */
class FUCPlanetPipelineWarmup
{
public:
    ~FUCPlanetPipelineWarmup();

    void Start(AActor* Owner, UMaterialInterface* GroundMaterial, UMaterialInterface* SeaMaterial = nullptr);
    /** Test seam: submit explicit PSO precache completion events and verify IsReady() waits for them. */
    void StartWithEventsForTest(FGraphEventArray InEvents);
    bool IsReady();
    void Reset();

private:
    FGraphEventArray Events;
#if UE_WITH_PSO_PRECACHING
    TArray<uint32> RequestIDs;
#endif
    TStrongObjectPtr<UStaticMesh> DummyMesh;
    bool bStarted = false;
    bool bWarm = false;
};

/** Game implementation of ISCPlanetTileBuilder for AUCPlanetHost. */
class FUCPlanetTileBuilder final : public ISCPlanetTileBuilder
{
public:
    FUCPlanetTileBuilder(AActor* InOwner, TSharedPtr<FUCPlanet> InPlanet, double InBodyRadiusM,
                         UMaterialInterface* InGroundMaterial, UMaterialInterface* InSeaMaterial = nullptr,
                         TOptional<int32> InSeaMm = {}, uint8 InLeafLevel = 15, bool bInUseLayerAtlas = false);
    ~FUCPlanetTileBuilder() override;

    // ISCPlanetTileBuilder
    const ISCPlanetBounds* Bounds() const override;
    bool SupportsNanite() const override;
    bool ArePipelinesWarm() const override;
    void LaunchPlainBuild(const FSCPlanetNode& Node, TUniqueFunction<void(FSCPlanetBuiltPayload&&)>&& OnDone) override;
    bool LaunchNaniteWorker(TUniqueFunction<bool()>&& Step) override;
    FSCPlanetBuiltPayload BuildNaniteOnWorker(const FSCPlanetNode& Node) override;
    void CancelAndJoin() override;
    ESCPlanetInstallStatus InstallMesh(FSCPlanetBuiltPayload& Payload, uint64& OutMeshHandle,
                                       double& OutInstallMs, FString& OutError) override;
    bool UsesLayerAtlas() const override { return bUseLayerAtlas; }
    void InitLayerAtlas(int32 MaxResidentTiles, int32 ExchangeHeadroom) override;
    int32 AcquireLayerSlot() override;
    bool UploadLayerSlot(int32 Slot, TConstArrayView<uint16> PackedPosts, double* OutMs = nullptr) override;
    bool IsLayerSlotFenceComplete(uint64 RetiredComponentHandle, double* OutMs = nullptr) const override;
    bool ReleaseLayerSlot(int32 Slot, uint64 RetiredComponentHandle, double* OutMs = nullptr) override;
    bool ReleaseUnboundLayerSlot(int32 Slot) override;
    bool BindLayerSlotToComponent(uint64 ComponentHandle, int32 LayerSlot,
                                  float TileStepM, int32 TileQuads, double* OutMs = nullptr) override;
    void SetTileCoarseEdges(uint64 ComponentHandle, uint8 CoarseEdgeMask) override;
    void FlushLayerAtlasForShutdown() override;
    int32 GetLayerAtlasCapacity() const override { return LayerAtlas.GetCapacity(); }
    int32 GetLayerAtlasAllocatedCount() const override { return LayerAtlas.GetAllocatedCount(); }
    int64 GetLayerAtlasMemoryBytes() const override { return LayerAtlas.GetMemoryBytes(); }
    uint64 RegisterTileComponent(const FSCPlanetNode& Node, uint64 MeshHandle, ESCPlanetTileForm Form,
                                 double* OutMs = nullptr, int32 LayerSlot = INDEX_NONE,
                                 float TileStepM = 0.0f, int32 TileQuads = 0) override;
    bool HasSceneProxy(uint64 ComponentHandle) const override;
    void DestroyTileComponent(uint64 ComponentHandle, double* OutMs = nullptr) override;
    void ReleaseMesh(uint64 MeshHandle, ESCPlanetTileForm Form, double* OutMs = nullptr) override;
    uint32 UsedNanitePages() const override;

    /** Lookup a registered component by opaque ComponentHandle (for GetDrawnTiles / 1 cm gate). */
    const UStaticMeshComponent* FindComponent(uint64 ComponentHandle) const;
    bool HasSeaInView(const FTransform& Camera, double HorizontalFov, double Aspect) const;
    /** True when Comp has a standing scene proxy, or when no proxy is expected (no rendering, hidden actor/component). */
    static bool IsComponentProxyReady(const UPrimitiveComponent* Comp, bool bNoRendering);

    /** Test hooks matching J2 host tests. */
    void SetTileFailFilterForTest(TFunction<bool(const FSCPlanetNode&)> Filter);
    void WaitForInFlightPlainTasksForTest();
    int32 GetWorkerLaunchCountForTest(const FSCPlanetNode& Node) const;
    bool WasNodeInstalledForTest(const FSCPlanetNode& Node) const;
    int32 GetInstalledTileCountForTest() const { return InstalledTileCount; }

    /** Append PR L factory telemetry, launch settings, and overflow warnings into /planet/status JSON. */
    static void AppendStatusJson(const FSCPlanetFactoryStats& Stats, const FSCPlanetLaunchSettingsSnapshot& LaunchSnap,
                                 const TArray<FString>& Overflows, bool bLegPlaying, double LegTimeS, double LegEndS,
                                 FJsonObject& Out);
    static void AppendUnloadedStatusJson(const FSCPlanetLaunchSettingsSnapshot& LaunchSnap, FJsonObject& Out);

private:
    struct FBoundsAdapter final : public ISCPlanetBounds
    {
        FUCPlanet* Planet = nullptr;
        uint32 BodyIndex = 0;
        TOptional<double> SeaLevelM;
        bool Bound(const FSCPlanetNode& Node, FSCPlanetHeightBound& Out) const override;
    };

    struct FMeshRecord
    {
        TStrongObjectPtr<UStaticMesh> Mesh;
        FUCPlanetTilePlacement Placement;
        ESCPlanetTileForm Form = ESCPlanetTileForm::Plain;
    };

    struct FCompRecord
    {
        TWeakObjectPtr<UStaticMeshComponent> Comp;
        int32 LayerSlot = INDEX_NONE;
    };

    struct FRetiredComponent
    {
        TWeakObjectPtr<UStaticMeshComponent> Comp;
        FRenderCommandFence Fence;
        int32 LayerSlot = INDEX_NONE;
    };

    void StartWarmingPipelines();

    TWeakObjectPtr<AActor> Owner;
    TSharedPtr<FUCPlanet> Planet;
    double BodyRadiusM = 1000000.0;
    TOptional<int32> SeaMm;
    uint8 LeafLevel = 15;
    bool bUseLayerAtlas = false;
    TStrongObjectPtr<UMaterialInterface> GroundMaterial;
    TStrongObjectPtr<UMaterialInterface> SeaMaterial;
    FBoundsAdapter BoundsAdapter;
    FSCTerrainLayerAtlas LayerAtlas;

    TSharedPtr<std::atomic<bool>> bCancelled;
#if SC_WITH_MESH_BUILDER
    TSharedPtr<FSCRuntimeMeshCancel> NaniteCancel;
    TSharedPtr<std::atomic<int32>> LiveNaniteWorkers;
#endif
    TArray<UE::Tasks::FTask> ActivePlainTasks;
    TUniquePtr<FUCPlanetPipelineWarmup> PipelineWarmup;

    uint64 NextHandle = 1;
    TMap<uint64, FMeshRecord> Meshes;
    TMap<uint64, FCompRecord> Components;
    TMap<uint64, FRetiredComponent> RetiredComponents;
    TSet<uint64> SeaComponents;

    // Test hooks and counters
    TFunction<bool(const FSCPlanetNode&)> TileFailFilterForTest;
    TMap<FSCPlanetNode, int32> WorkerLaunchCounts;
    TSet<FSCPlanetNode> InstalledNodesForTest;
    int32 InstalledTileCount = 0;
};
