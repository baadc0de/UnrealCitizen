#include "SCFoliageWind.h"
#include "Engine/StaticMesh.h"
#include "Rendering/NaniteResourceData.h"
#include "StaticMeshResources.h"

int32 SCFoliageWind::ProjectedDistanceCm(double VoxelSizeCm, int32 Height, double VerticalFov, double PixelsPerEdge)
{
    if (!FMath::IsFinite(VoxelSizeCm) || !FMath::IsFinite(VerticalFov) || !FMath::IsFinite(PixelsPerEdge) ||
        VoxelSizeCm <= 0 || Height <= 0 || VerticalFov <= 0 || VerticalFov >= 180 || PixelsPerEdge <= 0)
        return 0;
    const double Distance = VoxelSizeCm * Height / (2 * FMath::Tan(FMath::DegreesToRadians(VerticalFov * 0.5)) * PixelsPerEdge);
    return FMath::FloorToInt32(FMath::Min(Distance, double(MAX_int32)));
}

bool SCFoliageWind::HasVoxels(const UStaticMesh& Mesh)
{
    const auto* Render = Mesh.GetRenderData();
    const auto* Data = Render ? Render->GetNaniteResources() : nullptr;
    return Data && Data->VoxelMaterialsMask != 0;
}

#if WITH_EDITOR
#include "Camera/CameraComponent.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheKeyProxy.h"
#include "DerivedDataRequestOwner.h"
#include "Engine/StaticMeshDerivedDataEvents.h"
#include "HAL/IConsoleManager.h"
#include "Math/Float16.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshNaniteCacheIds.h"

namespace
{
// The encoded voxel size is the low half of the cluster's LOD error word.
bool VisitVoxelClusters(TConstArrayView64<uint8> Bulk, const Nanite::FPageStreamingState& Page,
                        TFunctionRef<void(double, const FSphere3f&)> Visit)
{
    if (uint64(Page.BulkOffset) + Page.BulkSize > uint64(Bulk.Num()) || Page.BulkSize < Page.PageSize ||
        Page.PageSize < NANITE_PAGE_DISK_HEADER_SIZE)
        return false;
    const uint8* Data = Bulk.GetData() + Page.BulkOffset + Page.BulkSize - Page.PageSize;
    uint32 ClusterCount = 0;
    FMemory::Memcpy(&ClusterCount, Data, sizeof(ClusterCount));
    if (ClusterCount == 0 || ClusterCount > NANITE_MAX_CLUSTERS_PER_PAGE) return false;

    const uint32 Start = NANITE_PAGE_DISK_HEADER_SIZE + NANITE_CLUSTER_DISK_HEADER_SIZE * ClusterCount + NANITE_GPU_PAGE_HEADER_SIZE;
    if (Start + ClusterCount * sizeof(Nanite::FPackedCluster) > Page.PageSize) return false;

    // Nanite pages store clusters in 16-byte lanes. Read only the fields needed here.
    auto Read = [&](uint32 Cluster, size_t Field, void* Value, size_t Size) {
        const size_t Offset = Start + (Field / 16 * ClusterCount + Cluster) * 16 + Field % 16;
        FMemory::Memcpy(Value, Data + Offset, Size);
    };
    for (uint32 Cluster = 0; Cluster < ClusterCount; ++Cluster)
    {
        uint32 Bricks = 0;
        Read(Cluster, offsetof(Nanite::FPackedCluster, BrickDataOffset_Num), &Bricks, sizeof(Bricks));
        if ((Bricks >> 22) == 0) continue;
        uint32 ErrorAndLength = 0;
        FSphere3f Bounds;
        Read(Cluster, offsetof(Nanite::FPackedCluster, LODErrorAndEdgeLength), &ErrorAndLength, sizeof(ErrorAndLength));
        Read(Cluster, offsetof(Nanite::FPackedCluster, LODBounds), &Bounds, sizeof(Bounds));
        FFloat16 Error;
        Error.Encoded = uint16(ErrorAndLength);
        const float Size = Error.GetFloat();
        if (!FMath::IsFinite(Size) || Size <= 0 || Bounds.Center.ContainsNaN() || !FMath::IsFinite(Bounds.W) || Bounds.W < 0)
            return false;
        Visit(Size, Bounds);
    }
    return true;
}

FSharedBuffer ReadStreamingDDC(const UStaticMesh& Mesh, const FStaticMeshRenderData& Render)
{
    using namespace UE::DerivedData;
    FCacheKeyProxy Key;
    FCacheGetChunkRequest Request;
    if (!IStaticMeshDerivedDataEvents::Get(&Mesh).GetNaniteStreamingDDCKey(Render, Key, Request.RawHash)) return {};
    const FCacheKey* CacheKey = Key.AsCacheKey();
    if (!CacheKey) return {};
    Request.Key = *CacheKey;
    Request.Id = UE::StaticMesh::GetNaniteStreamingDataValueId();
    FSharedBuffer Data;
    FRequestOwner Owner(EPriority::Blocking);
    GetCache().GetChunks(MakeArrayView(&Request, 1), Owner, [&Data](FCacheGetChunkResponse&& Response) {
        Data = MoveTemp(Response.RawData);
    });
    Owner.Wait();
    return Data;
}
}

TOptional<SCFoliageWind::FCutoff> SCFoliageWind::ForMesh(const UStaticMesh& Mesh, FVector2d ScaleRange)
{
    const auto* Render = Mesh.GetRenderData();
    const auto* Data = Render ? Render->GetNaniteResources() : nullptr;
    if (!Data || !Data->VoxelMaterialsMask) return {};

    const auto* Camera = GetDefault<UCameraComponent>();
    const double TanHorizontal = FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView * 0.5));
    const double TanVertical = TanHorizontal / Camera->AspectRatio;
    const double VerticalFov = FMath::RadiansToDegrees(2 * FMath::Atan(TanVertical));
    const double CornerCosSquared = 1.0 / (1.0 + FMath::Square(TanHorizontal) + FMath::Square(TanVertical));
    // Use the shorter of the project's two load-test picture heights.
    constexpr int32 Height = 1080;
    const auto* Edge = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.MaxPixelsPerEdge"));
    const double PixelsPerEdge = Edge ? Edge->GetFloat() : 0;

    const auto& Bulk = Data->StreamablePages;
    const FSharedBuffer Cached = Bulk.GetBulkDataSize() == 0 && Data->HasStreamingData() ? ReadStreamingDDC(Mesh, *Render) : FSharedBuffer();
    const auto* Loaded = Bulk.GetBulkDataSize() > 0 ? static_cast<const uint8*>(Bulk.LockReadOnly()) : nullptr;
    ON_SCOPE_EXIT { if (Loaded) Bulk.Unlock(); };
    const TConstArrayView64<uint8> Stream = Loaded ? TConstArrayView64<uint8>(Loaded, Bulk.GetBulkDataSize()) :
        TConstArrayView64<uint8>(static_cast<const uint8*>(Cached.GetData()), Cached.GetSize());

    FCutoff Result{TNumericLimits<double>::Max(), MAX_int32};
    const FVector3f MeshCentre(Mesh.GetBounds().Origin);
    for (int32 Index = 0; Index < Data->PageStreamingStates.Num(); ++Index)
    {
        if (!VisitVoxelClusters(Data->IsRootPage(Index) ? TConstArrayView64<uint8>(Data->RootData) : Stream,
                               Data->PageStreamingStates[Index], [&](double Size, const FSphere3f& Bounds) {
            Result.FinestVoxelCm = FMath::Min(Result.FinestVoxelCm, Size);
            const double CentreDistance = ProjectedDistanceCm(Size * ScaleRange.X, Height, VerticalFov, PixelsPerEdge);
            // Voxels can start earlier off axis or on the far side of the instance.
            const double Reach = ((Bounds.Center - MeshCentre).Length() + Bounds.W) * ScaleRange.Y;
            const double Safe = FMath::Max(0., CentreDistance * CornerCosSquared - Reach);
            Result.DistanceCm = FMath::Min(Result.DistanceCm, FMath::FloorToInt32(Safe));
        })) return FCutoff{};
    }
    return Result.DistanceCm == MAX_int32 ? FCutoff{} : Result;
}
#endif
