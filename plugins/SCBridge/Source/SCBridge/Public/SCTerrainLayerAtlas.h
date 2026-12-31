// WP-W10 PR 1: shared 2D PF_FloatRGBA tile layer atlas for M_SC_Ground (valley and planet).
// Each tile owns one PostSide x PostSide slot; each texel packs 3 (layer_id, weight) pairs plus snow as exact
// positive normal IEEE-754 half-floats (4 L1 Loads per pixel). Sized from resident + exchange tile counts;
// Acquire() returns INDEX_NONE when full (never aliases), and Release() frees a slot only after its component is gone.
#pragma once
#include "CoreMinimal.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"

class UMaterialInstanceDynamic;
class UPrimitiveComponent;
class UStaticMeshComponent;
struct FSCTerrainTile;

/** Top-3 layer IDs (0..31), weights summing to 255, and snow overlay (0..255) for one terrain post. */
struct SCBRIDGE_API FSCTerrainPostLayers
{
    uint8 Id[3] = {0, 1, 2};
    uint8 Weight[3] = {255, 0, 0};
    uint8 Snow = 0;

    /** Project a 4-layer RGBA weight byte tuple onto top-3 (id, weight) summing to 255. */
    static FSCTerrainPostLayers FromRgba(FColor Weights, uint8 InSnow = 0);
};

class SCBRIDGE_API FSCTerrainLayerAtlas
{
public:
    static constexpr int32 MaxLayers = 32;
    static constexpr int32 CpdSlotIndex = 3;  ///< GroundAtlasSlot
    static constexpr int32 CpdStepIndex = 4;  ///< GroundTileStepM
    static constexpr int32 CpdQuadsIndex = 5; ///< GroundTileQuads

    /** Encode (LayerId in 0..31, Weight in 0..255) as a bit-exact positive normal IEEE-754 half-float. */
    static uint16 EncodeHalf(uint8 LayerId, uint8 Weight);
    /** Decode a half-float bit pattern produced by EncodeHalf back into (LayerId, Weight). */
    static void DecodeHalf(uint16 HalfBits, uint8& OutLayerId, uint8& OutWeight);

    /** Pack PostSide x PostSide FSCTerrainPostLayers into 4 uint16 half-float bit patterns per post. */
    static void PackPosts(TConstArrayView<FSCTerrainPostLayers> Posts, TArray<uint16>& OutRGBA16F);
    /** Extract the (Quads+1) x (Quads+1) surface posts from Tile.Weights and pack them for Upload(). */
    static void PackTileWeights(const FSCTerrainTile& Tile, TArray<uint16>& OutRGBA16F);

    /** Allocate the transient PF_FloatRGBA 2D atlas sized for MaxResidentTiles + ExchangeHeadroom slots. */
    bool Init(int32 InPostSide, int32 MaxResidentTiles, int32 ExchangeHeadroom = 0, UObject* Outer = nullptr, bool bKeepCpuMirror = false);
    void Reset();

    /** Acquire a free slot index, or INDEX_NONE if the atlas is full (caller must wait, never reuse another tile's slot). */
    int32 Acquire();
    /** Upload packed RGBA16F bit patterns (4 * PostSide * PostSide uint16s) into an allocated slot. */
    bool Upload(int32 Slot, TConstArrayView<uint16> PackedRGBA16F);
    bool UploadPosts(int32 Slot, TConstArrayView<FSCTerrainPostLayers> Posts);
    bool UploadTile(int32 Slot, const FSCTerrainTile& Tile);
    /** Free Slot only when its owning component is gone (null or unregistered). Returns false if still registered. */
    bool Release(int32 Slot, const UPrimitiveComponent* RetiredComponent = nullptr);

    /** Copy the CPU mirror into Mip 0 BulkData so editor cooking (SCTextureSource) persists all uploaded slots. */
    bool FlushCpuMirrorToBulkData();

    /** Bind GroundLayerAtlas, GroundAtlasCols and GroundAtlasPostSide onto a dynamic ground material instance. */
    void BindMaterial(UMaterialInstanceDynamic& MID) const;
    /** Set custom primitive data slots 3..5 (GroundAtlasSlot, GroundTileStepM, GroundTileQuads) on a tile component. */
    static void SetComponentSlot(UStaticMeshComponent& Component, int32 Slot, float StepM, int32 Quads);
    /** Clear GroundAtlasSlot to -1 (vertex-color fallback) on a component. */
    static void ClearComponentSlot(UStaticMeshComponent& Component);

    /** CPU mirror of M_SC_Ground's 4-corner bilinear atlas lookup (requires bKeepCpuMirror=true; for tests). */
    bool SampleCell(int32 Slot, float LocalUm, float LocalVm, float StepM, int32 Quads, float OutWeights[MaxLayers], float& OutSnow) const;

    UTexture2D* GetTexture() const { return AtlasTexture.Get(); }
    int32 GetPostSide() const { return PostSide; }
    int32 GetCols() const { return Cols; }
    int32 GetRows() const { return Rows; }
    int32 GetCapacity() const { return Capacity; }
    int32 GetAllocatedCount() const { return Capacity - FreeSlots.Num(); }
    int32 GetFreeCount() const { return FreeSlots.Num(); }
    bool IsAllocated(int32 Slot) const { return Slot >= 0 && Slot < Capacity && Occupied[Slot]; }
    int64 GetMemoryBytes() const { return int64(Cols) * PostSide * int64(Rows) * PostSide * 8; }

private:
    TStrongObjectPtr<UTexture2D> AtlasTexture;
    int32 PostSide = 0;
    int32 Cols = 0;
    int32 Rows = 0;
    int32 Capacity = 0;
    bool bCpuMirror = false;
    TArray<int32> FreeSlots;
    TBitArray<> Occupied;
    TArray<uint16> CpuMirror; // TexWidth * TexHeight * 4 uint16s when bCpuMirror is true
};
