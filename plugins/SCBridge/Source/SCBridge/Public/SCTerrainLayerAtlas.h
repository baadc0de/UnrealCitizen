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

/** Top-4 layer IDs (0..31), weights summing to 255, and snow overlay (0..255) for one terrain post.
 *  Stored in 4 half-floats: channels 0..2 hold (Id[0..2], Weight[0..2]), channel 3 holds (Id[3], Snow) with
 *  implicit Weight[3] = 255 - (Weight[0] + Weight[1] + Weight[2]) so 4-layer posts round-trip without scaling. */
struct SCBRIDGE_API FSCTerrainPostLayers
{
    uint8 Id[4] = {0, 1, 2, 3};
    uint8 Weight[4] = {255, 0, 0, 0};
    uint8 Snow = 0;

    /** Project any 1..32 layer weight byte array onto top-4 (id, weight) summing to 255 (no scaling when <=4 layers sum to 255). */
    static FSCTerrainPostLayers FromLayerWeights(TConstArrayView<uint8> Weights, uint8 InSnow = 0);
    /** Project a 4-layer RGBA weight byte tuple onto 4 (id, weight) pairs summing to 255 without dropping the 4th layer. */
    static FSCTerrainPostLayers FromRgba(FColor Weights, uint8 InSnow = 0);
};

class SCBRIDGE_API FSCTerrainLayerAtlas
{
public:
    static constexpr int32 MaxLayers = 32;
    static constexpr int32 MaxTiles = 16384;
    static constexpr int32 CpdSlotIndex = 3;        ///< GroundAtlasSlot (1-based; 0 = vertex-color fallback)
    static constexpr int32 CpdStepIndex = 4;        ///< GroundTileStepM
    static constexpr int32 CpdQuadsIndex = 5;       ///< GroundTileQuads
    static constexpr int32 CpdCoarseEdgesIndex = 6; ///< GroundCoarseEdges (4-bit mask: 1=-X, 2=+X, 4=-Y, 8=+Y)

    /** Encode (LayerId in 0..31, Weight in 0..255) as a bit-exact positive normal IEEE-754 half-float. */
    static uint16 EncodeHalf(uint8 LayerId, uint8 Weight);
    /** Decode a half-float bit pattern produced by EncodeHalf back into (LayerId, Weight). */
    static void DecodeHalf(uint16 HalfBits, uint8& OutLayerId, uint8& OutWeight);

    /** Pack PostSide x PostSide FSCTerrainPostLayers into 4 uint16 half-float bit patterns per post. */
    static void PackPosts(TConstArrayView<FSCTerrainPostLayers> Posts, TArray<uint16>& OutRGBA16F);
    /** Extract the (Quads+1) x (Quads+1) interior posts from a (Quads+3) x (Quads+3) bordered array and pack for Upload(). */
    static void PackTileWeights(int32 Quads, TConstArrayView<FSCTerrainPostLayers> PostsWithBorder, TArray<uint16>& OutRGBA16F);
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
    /** Free Slot only when every bound component is unregistered/gone (RetiredComponent must be unregistered, or null only
     *  if BindComponent tracked the slot's components and all of them have expired or unregistered). */
    bool Release(int32 Slot, const UPrimitiveComponent* RetiredComponent);
    /** Free an acquired slot that was never bound to any component (e.g. after a failed upload). */
    bool ReleaseUnbound(int32 Slot);

    /** Copy the CPU mirror into Mip 0 BulkData so editor cooking (SCTextureSource) persists all uploaded slots. */
    bool FlushCpuMirrorToBulkData();

    /** Bind GroundLayerAtlas, GroundAtlasCols and GroundAtlasPostSide onto a dynamic ground material instance. */
    void BindMaterial(UMaterialInstanceDynamic& MID) const;
    /** Bind Slot onto Component (sets CPD 3..5 and records Component so Release cannot alias a registered user,
     *  including when Plain and Nanite components of the same tile share one slot during a swap). */
    bool BindComponent(int32 Slot, UStaticMeshComponent& Component, float StepM, int32 Quads);
    /** Clear GroundAtlasSlot on Component (safe before pooling or destroying) and drop it from Slot's tracked users. */
    void UnbindComponent(int32 Slot, UStaticMeshComponent& Component);
    /** Set custom primitive data slots 3..5 (GroundAtlasSlot, GroundTileStepM, GroundTileQuads) on a tile component.
     *  Set bPersistDefault=true only for editor-cooked level assets (valley prep); runtime calls write only transient
     *  CustomPrimitiveData so lower CPD slots (e.g. planet GroundOffsetX/Y/Z in 0..2) are never reset to zero. */
    static void SetComponentSlot(UStaticMeshComponent& Component, int32 Slot, float StepM, int32 Quads, bool bPersistDefault = false);
    /** Set custom primitive data slot 6 (GroundCoarseEdges 4-bit coarser-neighbour mask: 1=-X, 2=+X, 4=-Y, 8=+Y). */
    static void SetComponentCoarseEdges(UStaticMeshComponent& Component, uint8 CoarseEdgeMask);
    /** Clear GroundAtlasSlot to 0 (vertex-color fallback) on a component. */
    static void ClearComponentSlot(UStaticMeshComponent& Component);

    /** CPU mirror of M_SC_Ground's 4-corner bilinear atlas lookup (requires bKeepCpuMirror=true; for tests). */
    bool SampleCell(int32 Slot, float LocalUm, float LocalVm, float StepM, int32 Quads,
                    float OutWeights[MaxLayers], float& OutSnow, uint8 CoarseEdgeMask = 0) const;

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
    TBitArray<> SlotHadBoundComponent;
    TArray<TArray<TWeakObjectPtr<const UPrimitiveComponent>>> SlotBoundComponents;
    TArray<uint16> CpuMirror; // TexWidth * TexHeight * 4 uint16s when bCpuMirror is true
};
