// CPU alpha silhouettes for plant mesh slots.
#pragma once
#include "CoreMinimal.h"
#include "MeshDescription.h"

struct FSCCoverage
{
    int32 Width = 0, Height = 0;
    TArray<uint8> Alpha; // Row zero is V=0. Both axes wrap.
};

namespace SCLeafOutline
{
inline constexpr int32 Version = 1;
inline constexpr float ErrorTexels = 6.0f;
inline constexpr float MaxErrorTexels = 64.0f;

// One package shares atlas outlines between the workers that derive its meshes.
class FCache
{
public:
    FCache();
    ~FCache();

private:
    struct FState;
    TUniquePtr<FState> State;
    friend int32 Cut(FMeshDescription&, int32, const FSCCoverage&, uint8, float,
        const FSCCoverage*, TMap<FTriangleID, int32>&, FCache*, const FString&);
};

// Returns the surviving triangle count in Slot, or INDEX_NONE if the slot could not be cut.
int32 Cut(FMeshDescription& Mesh, int32 Slot, const FSCCoverage& Coverage, uint8 Limit, float ErrorTexels);
int32 Cut(FMeshDescription& Mesh, int32 Slot, const FSCCoverage& Coverage, uint8 Limit, float ErrorTexels,
    const FSCCoverage* Coarser, TMap<FTriangleID, int32>& TriangleNodes, FCache* Cache, const FString& TextureHash);
int32 CutPartitioned(FMeshDescription& Mesh, int32 Slot, const FSCCoverage& Coverage, uint8 Limit, float ErrorTexels,
    TConstArrayView<int32> Labels, TMap<FTriangleID, int32>& TriangleNodes, TMap<FTriangleID, int32>& TriangleLabels);

// Reads at most the first two mips at or below 1024 texels per axis.
bool ReadCoverage(const class FSCPackageSource& Source, const FString& Path, FSCCoverage& Coverage,
    FSCCoverage& Coarser, FString& Hash, FString& Error);
}
