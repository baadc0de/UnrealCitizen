// Coarse render meshes and the view-driven queue for their full-detail replacements.
#pragma once
#include "CoreMinimal.h"
#include "Async/Future.h"
#include "SCImport.h"
#include "SCMeshes.h"
#include "UObject/StrongObjectPtrTemplates.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include <atomic>
#if SC_WITH_MESH_BUILDER
#include "SCRuntimeMesh.h"
#endif

class ASCVehicle;
class FSCProcessedCache;
class UStaticMeshComponent;
class UWorld;

class FSCGeometryStreaming : public ISCGeometryStreaming
{
public:
    virtual ~FSCGeometryStreaming() override;
    /** Pure worker operation. Failure means the caller uses the exact variant as usual. */
    bool Reduce(const FSCDerivedMesh& Fine, FSCDerivedMesh& Coarse, double& Deviation) const;
    bool CanDefer(const FSCDerivedMesh& Fine) const;
    void Defer(ASCVehicle* Owner, UStaticMesh* Proxy, FSCDerivedMesh&& Fine, FString Label, double Deviation,
        bool bCollision, TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> Cache, const FString& Key);
    void Attach(ASCVehicle* Owner);
#if SC_WITH_MESH_BUILDER
    void TrackRetained(ASCVehicle* Owner, const TFunction<void(UStaticMesh*, UStaticMesh*)>& Replace);
#endif
    void QueueWrite(ASCVehicle* Owner, UStaticMesh* Mesh, const FSCDerivedMesh& Data, const FSCMeshBuildStats& Stats,
        TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> Cache, const FString& Key);
    virtual void Forget(ASCVehicle* Owner) override;
    virtual void Tick(UWorld* World) override;
    virtual bool IsWorking() const override { return InFlight.IsSet() || !Writes.IsEmpty(); }
    virtual void FlushForCapture(UWorld* World) override;
    virtual void FinishWrites(UWorld* World) override;
    virtual void PublishWrites() override;
    virtual void DropWrites() override;
    virtual void LogStatus(UWorld* World) const override;
    virtual const ISCImporting* GetImporter() const override;

    /** Relative to the horizontal FOV. The room's own meshes can prefetch behind the player. */
    static double Priority(const FBox& Bounds, const FVector& Eye, const FVector& Forward,
        double Fov, double Deviation, bool bInsideRoom, bool bRendered);
private:
#if SC_WITH_MESH_BUILDER
    struct FPipelinePrecache;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FSCGeometryPipelineTimeoutTest;
#endif
#endif
    struct FPending
    {
        TWeakObjectPtr<ASCVehicle> Owner;
        TWeakObjectPtr<UStaticMesh> Proxy;
        FSCDerivedMesh Fine;
        FString Label, Key;
        double Deviation = 0;
        bool bCollision = false, bAttached = false;
        TArray<TPair<TWeakObjectPtr<UStaticMeshComponent>, FString>> Components;
        TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> Cache;
#if SC_WITH_MESH_BUILDER
        TFunction<void(UStaticMesh*, UStaticMesh*)> ReplaceRetained;
        TSharedPtr<FPipelinePrecache> Pipelines;
#endif
    };
    struct FWrite
    {
        TWeakObjectPtr<ASCVehicle> Owner;
        TStrongObjectPtr<UStaticMesh> Mesh;
        FString Key;
        FSCDerivedMesh Collision;
        FSCMeshBuildStats Stats;
        TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> Cache;
#if SC_WITH_MESH_BUILDER
        TArray<uint8> RuntimeBlob;
#endif
    };
#if SC_WITH_MESH_BUILDER
    struct FRuntimeBuild
    {
        FSCRuntimeMeshCancel Cancel;
        UE::Tasks::FTaskEvent Ready{UE_SOURCE_LOCATION};
        TUniquePtr<FSCRuntimeMeshData> Data;
        TArray<uint8> CacheBlob;
        FString Error;
        double CompletedAt = 0;
    };
#endif
    struct FFineBuild
    {
        FPending Item;
        TStrongObjectPtr<UStaticMesh> Mesh;
        UE::Tasks::FTask SourceCommit;
        FSCMeshBuildStats Stats;
        double Started = 0;
        bool bSubmitted = false;
#if SC_WITH_MESH_BUILDER
        TSharedPtr<FRuntimeBuild> Runtime;
#endif
    };

    void BeginPromotion(int32 Index);
    void SubmitPromotion();
#if SC_WITH_MESH_BUILDER
    bool IsPromotionReady(double Now) const;
#endif
    void FinishPromotion(bool bWait);
    void WriteOne();
    void PublishIfDue();
    void StartPublish();
    TArray<FPending> Pending;
    TOptional<FFineBuild> InFlight;
    TArray<FWrite> Writes;
    TSet<TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe>> DirtyCaches;
    TSet<TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe>> PublishingCaches;
    TFuture<void> Publishing;
    std::atomic<int32> PendingTriangles{0};
    int32 Promoted = 0, Failed = 0, Written = 0;
    FVector LastEye = FVector::ZeroVector;
    FRotator LastOrientation = FRotator::ZeroRotator;
    double LastFlush = 0, LastCameraMotion = 0;
};
