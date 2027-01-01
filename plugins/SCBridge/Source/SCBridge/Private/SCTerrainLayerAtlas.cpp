// WP-W10 PR 1: shared 2D PF_FloatRGBA tile layer atlas (SCTerrainLayerAtlas.h).
#include "SCTerrainLayerAtlas.h"
#include "SCTerrainTile.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCTerrainAtlas, Log, All);

FSCTerrainPostLayers FSCTerrainPostLayers::FromLayerWeights(TConstArrayView<uint8> Weights, uint8 InSnow)
{
    FSCTerrainPostLayers Out;
    Out.Snow = InSnow;
    const int32 Count = FMath::Min(Weights.Num(), FSCTerrainLayerAtlas::MaxLayers);
    if (Count <= 0)
    {
        return Out;
    }

    int32 TopId[4] = {0, 1, 2, 3};
    uint8 TopW[4] = {0, 0, 0, 0};
    int32 Found = 0;
    for (int32 Id = 0; Id < Count; ++Id)
    {
        const uint8 W = Weights[Id];
        if (Found < 4)
        {
            TopId[Found] = Id;
            TopW[Found] = W;
            ++Found;
        }
        else
        {
            int32 MinSlot = 0;
            for (int32 K = 1; K < 4; ++K)
                if (TopW[K] < TopW[MinSlot] || (TopW[K] == TopW[MinSlot] && TopId[K] > TopId[MinSlot]))
                    MinSlot = K;
            if (W > TopW[MinSlot])
            {
                TopId[MinSlot] = Id;
                TopW[MinSlot] = W;
            }
        }
    }
    // Sort the kept 4 layers descending by weight (tie-break ascending ID) so the 3 largest sit in slots 0..2
    // and the 4th smallest sits in slot 3 with implicit weight 255 - (w0 + w1 + w2).
    for (int32 I = 0; I < 3; ++I)
        for (int32 J = I + 1; J < 4; ++J)
            if (TopW[J] > TopW[I] || (TopW[J] == TopW[I] && TopId[J] < TopId[I]))
            {
                Swap(TopId[I], TopId[J]);
                Swap(TopW[I], TopW[J]);
            }

    const int32 Sum = int32(TopW[0]) + int32(TopW[1]) + int32(TopW[2]) + int32(TopW[3]);
    if (Sum <= 0)
    {
        Out.Id[0] = 0; Out.Id[1] = 1; Out.Id[2] = 2; Out.Id[3] = 3;
        Out.Weight[0] = 255; Out.Weight[1] = 0; Out.Weight[2] = 0; Out.Weight[3] = 0;
        return Out;
    }
    int32 Rem = 255;
    for (int32 I = 0; I < 4; ++I)
    {
        Out.Id[I] = uint8(TopId[I]);
        const int32 Q = Sum == 255 ? int32(TopW[I]) : FMath::Clamp(FMath::RoundToInt(255.0f * TopW[I] / float(Sum)), 0, 255);
        Out.Weight[I] = uint8(Q);
        Rem -= Q;
    }
    Out.Weight[0] = uint8(FMath::Clamp(int32(Out.Weight[0]) + Rem, 0, 255));
    return Out;
}

FSCTerrainPostLayers FSCTerrainPostLayers::FromRgba(FColor Weights, uint8 InSnow)
{
    const uint8 Raw[4] = {Weights.R, Weights.G, Weights.B, Weights.A};
    return FromLayerWeights(MakeArrayView(Raw, 4), InSnow);
}

uint16 FSCTerrainLayerAtlas::EncodeHalf(uint8 LayerId, uint8 Weight)
{
    const uint32 Id = FMath::Min<uint32>(LayerId, MaxLayers - 1);
    const uint32 Exp = 1u + (Id >> 2);          // 1..8: always a finite normal positive half-float
    const uint32 Mant = ((Id & 3u) << 8) | uint32(Weight); // 0..1023: exact 2+8 mantissa bits
    return uint16((Exp << 10) | Mant);
}

void FSCTerrainLayerAtlas::DecodeHalf(uint16 HalfBits, uint8& OutLayerId, uint8& OutWeight)
{
    const uint32 Exp = (uint32(HalfBits) >> 10) & 31u;
    const uint32 High = Exp > 0u ? (Exp - 1u) : 0u;
    OutLayerId = uint8(FMath::Min<uint32>(High * 4u + ((uint32(HalfBits) >> 8) & 3u), MaxLayers - 1));
    OutWeight = uint8(uint32(HalfBits) & 255u);
}

void FSCTerrainLayerAtlas::PackPosts(TConstArrayView<FSCTerrainPostLayers> Posts, TArray<uint16>& OutRGBA16F)
{
    OutRGBA16F.SetNumUninitialized(Posts.Num() * 4);
    for (int32 I = 0; I < Posts.Num(); ++I)
    {
        const FSCTerrainPostLayers& P = Posts[I];
        uint16* Dst = &OutRGBA16F[I * 4];
        Dst[0] = EncodeHalf(P.Id[0], P.Weight[0]);
        Dst[1] = EncodeHalf(P.Id[1], P.Weight[1]);
        Dst[2] = EncodeHalf(P.Id[2], P.Weight[2]);
        Dst[3] = EncodeHalf(P.Id[3], P.Snow);
    }
}

void FSCTerrainLayerAtlas::PackTileWeights(int32 Quads, TConstArrayView<FSCTerrainPostLayers> PostsWithBorder, TArray<uint16>& OutRGBA16F)
{
    const int32 Side = Quads + 1;
    const int32 Stride = Quads + 3;
    if (Quads < 1 || PostsWithBorder.Num() != Stride * Stride)
    {
        OutRGBA16F.Reset();
        return;
    }
    OutRGBA16F.SetNumUninitialized(Side * Side * 4);
    for (int32 Y = 0; Y < Side; ++Y)
    {
        for (int32 X = 0; X < Side; ++X)
        {
            const FSCTerrainPostLayers& P = PostsWithBorder[(Y + 1) * Stride + (X + 1)];
            uint16* Dst = &OutRGBA16F[(Y * Side + X) * 4];
            Dst[0] = EncodeHalf(P.Id[0], P.Weight[0]);
            Dst[1] = EncodeHalf(P.Id[1], P.Weight[1]);
            Dst[2] = EncodeHalf(P.Id[2], P.Weight[2]);
            Dst[3] = EncodeHalf(P.Id[3], P.Snow);
        }
    }
}

void FSCTerrainLayerAtlas::PackTileWeights(const FSCTerrainTile& Tile, TArray<uint16>& OutRGBA16F)
{
    const int32 Side = Tile.Quads + 1;
    const int32 Stride = Tile.Stride();
    OutRGBA16F.SetNumUninitialized(Side * Side * 4);
    for (int32 Y = 0; Y < Side; ++Y)
    {
        for (int32 X = 0; X < Side; ++X)
        {
            const int32 SrcIdx = (Y + 1) * Stride + (X + 1);
            const FSCTerrainPostLayers P = FSCTerrainPostLayers::FromRgba(Tile.Weights[SrcIdx]);
            uint16* Dst = &OutRGBA16F[(Y * Side + X) * 4];
            Dst[0] = EncodeHalf(P.Id[0], P.Weight[0]);
            Dst[1] = EncodeHalf(P.Id[1], P.Weight[1]);
            Dst[2] = EncodeHalf(P.Id[2], P.Weight[2]);
            Dst[3] = EncodeHalf(P.Id[3], P.Snow);
        }
    }
}

bool FSCTerrainLayerAtlas::Init(int32 InPostSide, int32 MaxResidentTiles, int32 ExchangeHeadroom, UObject* Outer, bool bKeepCpuMirror)
{
    Reset();
    const int64 Total = int64(MaxResidentTiles) + int64(ExchangeHeadroom);
    if (InPostSide < 2 || MaxResidentTiles < 1 || ExchangeHeadroom < 0 || Total > MaxTiles)
    {
        UE_LOGF(LogSCTerrainAtlas, Error, "TERRAIN_ATLAS invalid sizing post_side=%d resident=%d headroom=%d",
                InPostSide, MaxResidentTiles, ExchangeHeadroom);
        return false;
    }

    Capacity = int32(Total);
    PostSide = InPostSide;
    Cols = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(double(Capacity))));
    Rows = (Capacity + Cols - 1) / Cols;
    const int32 TexW = Cols * PostSide;
    const int32 TexH = Rows * PostSide;
    if (TexW > 16384 || TexH > 16384)
    {
        UE_LOGF(LogSCTerrainAtlas, Error, "TERRAIN_ATLAS %dx%d exceeds 16384 texture limit", TexW, TexH);
        Reset();
        return false;
    }

    UObject* TexOuter = Outer ? Outer : GetTransientPackage();
    UTexture2D* Tex = NewObject<UTexture2D>(TexOuter, MakeUniqueObjectName(TexOuter, UTexture2D::StaticClass(), TEXT("T_SC_GroundLayerAtlas")),
                                            Outer ? RF_NoFlags : RF_Transient);
    auto* Platform = new FTexturePlatformData();
    Platform->SizeX = TexW;
    Platform->SizeY = TexH;
    Platform->SetNumSlices(1);
    Platform->PixelFormat = PF_FloatRGBA;

    const int64 NumHalfs = int64(TexW) * TexH * 4;
    const uint16 ZeroId = EncodeHalf(0, 0);
    const uint16 FullLayer0 = EncodeHalf(0, 255);
    auto* Mip = new FTexture2DMipMap(TexW, TexH, 1);
    Mip->BulkData.Lock(LOCK_READ_WRITE);
    uint16* MipData = reinterpret_cast<uint16*>(Mip->BulkData.Realloc(NumHalfs * sizeof(uint16)));
    for (int64 I = 0; I < NumHalfs; I += 4)
    {
        MipData[I] = FullLayer0;
        MipData[I + 1] = ZeroId;
        MipData[I + 2] = ZeroId;
        MipData[I + 3] = ZeroId;
    }
    Mip->BulkData.Unlock();
    Platform->Mips.Add(Mip);

    Tex->SetPlatformData(Platform);
    Tex->SRGB = false;
    Tex->Filter = TF_Nearest;
    Tex->NeverStream = true;
    Tex->bNotOfflineProcessed = true;
    Tex->AddressX = Tex->AddressY = TA_Clamp;
    Tex->CompressionSettings = TC_HDR;
    Tex->LODGroup = TEXTUREGROUP_ColorLookupTable;
    Tex->UpdateResource();

    AtlasTexture.Reset(Tex);
    bCpuMirror = bKeepCpuMirror;
    if (bCpuMirror)
    {
        CpuMirror.SetNumUninitialized(int32(NumHalfs));
        for (int64 I = 0; I < NumHalfs; I += 4)
        {
            CpuMirror[I] = FullLayer0;
            CpuMirror[I + 1] = ZeroId;
            CpuMirror[I + 2] = ZeroId;
            CpuMirror[I + 3] = ZeroId;
        }
    }

    Occupied.Init(false, Capacity);
    SlotHadBoundComponent.Init(false, Capacity);
    SlotBoundComponents.SetNum(Capacity);
    FreeSlots.Reserve(Capacity);
    for (int32 S = Capacity - 1; S >= 0; --S) FreeSlots.Add(S); // pop gives 0, 1, 2, ...
    return true;
}

void FSCTerrainLayerAtlas::Reset()
{
    AtlasTexture.Reset();
    PostSide = Cols = Rows = Capacity = 0;
    bCpuMirror = false;
    FreeSlots.Reset();
    Occupied.Empty();
    SlotHadBoundComponent.Empty();
    SlotBoundComponents.Reset();
    CpuMirror.Reset();
}

int32 FSCTerrainLayerAtlas::Acquire()
{
    if (FreeSlots.IsEmpty()) return INDEX_NONE;
    const int32 Slot = FreeSlots.Pop(EAllowShrinking::No);
    Occupied[Slot] = true;
    SlotHadBoundComponent[Slot] = false;
    SlotBoundComponents[Slot].Reset();
    return Slot;
}

bool FSCTerrainLayerAtlas::Upload(int32 Slot, TConstArrayView<uint16> PackedRGBA16F)
{
    if (!IsAllocated(Slot) || !AtlasTexture.IsValid() || PackedRGBA16F.Num() != PostSide * PostSide * 4)
        return false;

    const int32 DstX = (Slot % Cols) * PostSide;
    const int32 DstY = (Slot / Cols) * PostSide;
    if (bCpuMirror)
    {
        const int32 TexW = Cols * PostSide;
        for (int32 Y = 0; Y < PostSide; ++Y)
            FMemory::Memcpy(&CpuMirror[((DstY + Y) * TexW + DstX) * 4],
                            &PackedRGBA16F[Y * PostSide * 4], PostSide * 4 * sizeof(uint16));
    }

    // Heap-allocate a copy freed by the render thread once the RHI upload completes.
    const int32 ByteCount = PackedRGBA16F.Num() * sizeof(uint16);
    uint8* Copy = static_cast<uint8*>(FMemory::Malloc(ByteCount));
    FMemory::Memcpy(Copy, PackedRGBA16F.GetData(), ByteCount);
    auto* Region = new FUpdateTextureRegion2D(DstX, DstY, 0, 0, PostSide, PostSide);
    AtlasTexture->UpdateTextureRegions(0, 1, Region, uint32(PostSide * 8), 8, Copy,
                                       [](uint8* SrcData, const FUpdateTextureRegion2D* Regions) {
                                           FMemory::Free(SrcData);
                                           delete Regions;
                                       });
    return true;
}

bool FSCTerrainLayerAtlas::UploadPosts(int32 Slot, TConstArrayView<FSCTerrainPostLayers> Posts)
{
    if (Posts.Num() != PostSide * PostSide) return false;
    TArray<uint16> Packed;
    PackPosts(Posts, Packed);
    return Upload(Slot, Packed);
}

bool FSCTerrainLayerAtlas::UploadTile(int32 Slot, const FSCTerrainTile& Tile)
{
    const int32 TileSide = Tile.Quads + 1;
    if (TileSide < 2 || TileSide > PostSide || Tile.Weights.Num() != Tile.Stride() * Tile.Stride()) return false;
    TArray<uint16> TilePacked;
    PackTileWeights(Tile, TilePacked);
    if (TileSide == PostSide) return Upload(Slot, TilePacked);
    TArray<uint16> Padded;
    Padded.Init(EncodeHalf(0, 0), PostSide * PostSide * 4);
    for (int32 Y = 0; Y < TileSide; ++Y)
        FMemory::Memcpy(&Padded[Y * PostSide * 4], &TilePacked[Y * TileSide * 4], TileSide * 4 * sizeof(uint16));
    return Upload(Slot, Padded);
}

bool FSCTerrainLayerAtlas::Release(int32 Slot, const UPrimitiveComponent* RetiredComponent)
{
    if (!IsAllocated(Slot)) return false;
    if (RetiredComponent && RetiredComponent->IsRegistered())
    {
        UE_LOGF(LogSCTerrainAtlas, Warning, "TERRAIN_ATLAS refused release of slot %d while component %ls is still registered",
                Slot, *RetiredComponent->GetName());
        return false;
    }
    TArray<TWeakObjectPtr<const UPrimitiveComponent>>& Bound = SlotBoundComponents[Slot];
    for (int32 I = Bound.Num() - 1; I >= 0; --I)
    {
        const UPrimitiveComponent* Comp = Bound[I].Get();
        if (!Comp || Comp == RetiredComponent)
        {
            Bound.RemoveAtSwap(I, EAllowShrinking::No);
            continue;
        }
        if (Comp->IsRegistered())
        {
            UE_LOGF(LogSCTerrainAtlas, Warning, "TERRAIN_ATLAS refused release of slot %d while sibling component %ls is still registered",
                    Slot, *Comp->GetName());
            return false;
        }
    }
    if (!RetiredComponent && !SlotHadBoundComponent[Slot])
    {
        UE_LOGF(LogSCTerrainAtlas, Warning, "TERRAIN_ATLAS refused release of untracked slot %d with null component", Slot);
        return false;
    }
    Bound.Reset();
    SlotHadBoundComponent[Slot] = false;
    Occupied[Slot] = false;
    FreeSlots.Add(Slot);
    return true;
}

bool FSCTerrainLayerAtlas::ReleaseUnbound(int32 Slot)
{
    if (!IsAllocated(Slot) || SlotHadBoundComponent[Slot] || !SlotBoundComponents[Slot].IsEmpty())
        return false;
    Occupied[Slot] = false;
    FreeSlots.Add(Slot);
    return true;
}

bool FSCTerrainLayerAtlas::FlushCpuMirrorToBulkData()
{
    if (!bCpuMirror || !AtlasTexture.IsValid() || !AtlasTexture->GetPlatformData() || AtlasTexture->GetPlatformData()->Mips.IsEmpty())
        return false;
    FlushRenderingCommands();
    FTexture2DMipMap& Mip = AtlasTexture->GetPlatformData()->Mips[0];
    const int64 Bytes = int64(CpuMirror.Num()) * sizeof(uint16);
    void* Dst = Mip.BulkData.Lock(LOCK_READ_WRITE);
    Dst = Mip.BulkData.Realloc(Bytes);
    FMemory::Memcpy(Dst, CpuMirror.GetData(), Bytes);
    Mip.BulkData.Unlock();
    AtlasTexture->UpdateResource();
    return true;
}

void FSCTerrainLayerAtlas::BindMaterial(UMaterialInstanceDynamic& MID) const
{
    if (!AtlasTexture.IsValid()) return;
    MID.SetTextureParameterValue(TEXT("GroundLayerAtlas"), AtlasTexture.Get());
    MID.SetScalarParameterValue(TEXT("GroundAtlasCols"), float(Cols));
    MID.SetScalarParameterValue(TEXT("GroundAtlasPostSide"), float(PostSide));
}

bool FSCTerrainLayerAtlas::BindComponent(int32 Slot, UStaticMeshComponent& Component, float StepM, int32 Quads)
{
    if (!IsAllocated(Slot)) return false;
    SetComponentSlot(Component, Slot, StepM, Quads);
    SlotHadBoundComponent[Slot] = true;
    TArray<TWeakObjectPtr<const UPrimitiveComponent>>& Bound = SlotBoundComponents[Slot];
    for (const TWeakObjectPtr<const UPrimitiveComponent>& Existing : Bound)
        if (Existing.Get() == &Component) return true;
    Bound.Add(&Component);
    return true;
}

void FSCTerrainLayerAtlas::UnbindComponent(int32 Slot, UStaticMeshComponent& Component)
{
    ClearComponentSlot(Component);
    if (!IsAllocated(Slot)) return;
    TArray<TWeakObjectPtr<const UPrimitiveComponent>>& Bound = SlotBoundComponents[Slot];
    for (int32 I = Bound.Num() - 1; I >= 0; --I)
        if (!Bound[I].IsValid() || Bound[I].Get() == &Component)
            Bound.RemoveAtSwap(I, EAllowShrinking::No);
}

void FSCTerrainLayerAtlas::SetComponentSlot(UStaticMeshComponent& Component, int32 Slot, float StepM, int32 Quads, bool bPersistDefault)
{
    // 1-based slot index in CPD 3 so unset CPD (0.0 in UE GPU Scene) falls back cleanly to vertex-color weights.
    const float EncodedSlot = Slot >= 0 ? float(Slot + 1) : 0.0f;
    if (bPersistDefault)
    {
        // Preserve any already-written lower CPD entries (e.g. GroundOffsetX/Y/Z in 0..2) before
        // SetDefaultCustomPrimitiveData calls ResetCustomPrimitiveData().
        const TArray<float> Prev = Component.GetCustomPrimitiveData().Data;
        for (int32 I = 0; I < FMath::Min(Prev.Num(), CpdSlotIndex); ++I)
            Component.SetDefaultCustomPrimitiveDataFloat(I, Prev[I]);
        Component.SetDefaultCustomPrimitiveDataFloat(CpdSlotIndex, EncodedSlot);
        Component.SetDefaultCustomPrimitiveDataFloat(CpdStepIndex, StepM);
        Component.SetDefaultCustomPrimitiveDataFloat(CpdQuadsIndex, float(Quads));
    }
    Component.SetCustomPrimitiveDataFloat(CpdSlotIndex, EncodedSlot);
    Component.SetCustomPrimitiveDataFloat(CpdStepIndex, StepM);
    Component.SetCustomPrimitiveDataFloat(CpdQuadsIndex, float(Quads));
}

void FSCTerrainLayerAtlas::SetComponentCoarseEdges(UStaticMeshComponent& Component, uint8 CoarseEdgeMask)
{
    Component.SetCustomPrimitiveDataFloat(CpdCoarseEdgesIndex, float(CoarseEdgeMask & 0xFu));
}

void FSCTerrainLayerAtlas::ClearComponentSlot(UStaticMeshComponent& Component)
{
    Component.SetCustomPrimitiveDataFloat(CpdSlotIndex, 0.0f);
}

bool FSCTerrainLayerAtlas::SampleCell(int32 Slot, float LocalUm, float LocalVm, float StepM, int32 Quads,
                                      float OutWeights[MaxLayers], float& OutSnow, uint8 CoarseEdgeMask) const
{
    FMemory::Memzero(OutWeights, sizeof(float) * MaxLayers);
    OutSnow = 0.0f;
    if (!bCpuMirror || !IsAllocated(Slot) || StepM <= 0.0f || Quads < 1 || Quads + 1 > PostSide)
        return false;

    const int32 TexW = Cols * PostSide;
    const int32 Ox = (Slot % Cols) * PostSide;
    const int32 Oy = (Slot / Cols) * PostSide;
    const float Gx = LocalUm / StepM + Quads * 0.5f;
    const float Gy = LocalVm / StepM + Quads * 0.5f;
    const int32 C0x = FMath::Clamp(FMath::FloorToInt(Gx), 0, Quads - 1);
    const int32 C0y = FMath::Clamp(FMath::FloorToInt(Gy), 0, Quads - 1);
    const float Fx = FMath::Clamp(Gx - float(C0x), 0.0f, 1.0f);
    const float Fy = FMath::Clamp(Gy - float(C0y), 0.0f, 1.0f);
    float Cb[4] = {(1.0f - Fx) * (1.0f - Fy), Fx * (1.0f - Fy), (1.0f - Fx) * Fy, Fx * Fy};
    int32 Px[4] = {C0x, C0x + 1, C0x, C0x + 1};
    int32 Py[4] = {C0y, C0y, C0y + 1, C0y + 1};

    if (CoarseEdgeMask != 0)
    {
        if ((CoarseEdgeMask & 1u) != 0 && C0x == 0)
        {
            if ((C0y & 1) == 0) { Cb[0] += 0.5f * Cb[2]; Cb[2] *= 0.5f; Py[2] += 1; }
            else                { Cb[2] += 0.5f * Cb[0]; Cb[0] *= 0.5f; Py[0] -= 1; }
        }
        if ((CoarseEdgeMask & 2u) != 0 && C0x == Quads - 1)
        {
            if ((C0y & 1) == 0) { Cb[1] += 0.5f * Cb[3]; Cb[3] *= 0.5f; Py[3] += 1; }
            else                { Cb[3] += 0.5f * Cb[1]; Cb[1] *= 0.5f; Py[1] -= 1; }
        }
        if ((CoarseEdgeMask & 4u) != 0 && C0y == 0)
        {
            if ((C0x & 1) == 0) { Cb[0] += 0.5f * Cb[1]; Cb[1] *= 0.5f; Px[1] += 1; }
            else                { Cb[1] += 0.5f * Cb[0]; Cb[0] *= 0.5f; Px[0] -= 1; }
        }
        if ((CoarseEdgeMask & 8u) != 0 && C0y == Quads - 1)
        {
            if ((C0x & 1) == 0) { Cb[2] += 0.5f * Cb[3]; Cb[3] *= 0.5f; Px[3] += 1; }
            else                { Cb[3] += 0.5f * Cb[2]; Cb[2] *= 0.5f; Px[2] -= 1; }
        }
    }

    float Sum = 0.0f;
    for (int32 K = 0; K < 4; ++K)
    {
        const uint16* H = &CpuMirror[((Oy + Py[K]) * TexW + (Ox + Px[K])) * 4];
        uint8 Ids[4] = {};
        uint8 Ws[4] = {};
        uint8 SnowByte = 0;
        DecodeHalf(H[0], Ids[0], Ws[0]);
        DecodeHalf(H[1], Ids[1], Ws[1]);
        DecodeHalf(H[2], Ids[2], Ws[2]);
        DecodeHalf(H[3], Ids[3], SnowByte);
        const int32 WSum3 = int32(Ws[0]) + int32(Ws[1]) + int32(Ws[2]);
        Ws[3] = WSum3 < 255 ? uint8(255 - WSum3) : 0;
        for (int32 S = 0; S < 4; ++S)
        {
            const float Contrib = Cb[K] * (float(Ws[S]) / 255.0f);
            OutWeights[Ids[S]] += Contrib;
            Sum += Contrib;
        }
        OutSnow += Cb[K] * (float(SnowByte) / 255.0f);
    }
    if (Sum > 1e-6f)
        for (int32 L = 0; L < MaxLayers; ++L) OutWeights[L] /= Sum;
    return true;
}
