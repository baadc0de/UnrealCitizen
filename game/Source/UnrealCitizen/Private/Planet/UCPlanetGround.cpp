// WP-W9 §5.5 (J2b): runtime planet ground material selection and orbit-map body identity check.
#include "Planet/UCPlanetGround.h"
#include "Engine/Texture2DArray.h"
#include "Engine/TexturePlatformData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "PixelFormat.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/UCPlanet.h"
#include <cmath>

namespace UCPlanetGround
{
namespace
{
struct FBitReader
{
    uint64 Lo = 0;
    uint64 Hi = 0;
    int32 Pos = 0;

    explicit FBitReader(const uint8 (&Block)[16])
    {
        FMemory::Memcpy(&Lo, Block, 8);
        FMemory::Memcpy(&Hi, Block + 8, 8);
    }

    uint32 Read(int32 Bits)
    {
        if (Bits <= 0) return 0;
        uint64 Val = 0;
        if (Pos < 64)
        {
            Val = Lo >> Pos;
            if (Pos + Bits > 64) Val |= Hi << (64 - Pos);
        }
        else
        {
            Val = Hi >> (Pos - 64);
        }
        Pos += Bits;
        return uint32(Val & ((1ULL << Bits) - 1ULL));
    }

    void Skip(int32 Bits) { Pos += Bits; }
};

uint32 UnquantizeEndpoint(uint32 Value, int32 PrecBits)
{
    if (PrecBits >= 8) return Value & 0xFFu;
    const int32 Shift = 8 - PrecBits;
    return ((Value << Shift) | (Value >> (PrecBits - Shift))) & 0xFFu;
}

uint32 Bc7Weight(int32 IndexBits, uint32 Index)
{
    static constexpr uint32 W2[4] = {0, 21, 43, 64};
    static constexpr uint32 W3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
    static constexpr uint32 W4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    if (IndexBits == 2) return W2[Index & 3u];
    if (IndexBits == 3) return W3[Index & 7u];
    return W4[Index & 15u];
}

uint8 InterpolateBc7(uint32 E0, uint32 E1, uint32 Weight)
{
    return uint8((E0 * (64u - Weight) + E1 * Weight + 32u) >> 6);
}

bool ReadMipBytes(UTexture2DArray& Texture, int32 MipIndex, TArray64<uint8>& OutBytes, int32& OutSizeX, int32& OutSizeY,
                  EPixelFormat& OutFormat, FString& OutError)
{
    FTexturePlatformData* PlatformData = Texture.GetPlatformData();
#if WITH_EDITOR
    if (!PlatformData)
    {
        Texture.FinishCachePlatformData();
        PlatformData = Texture.GetPlatformData();
    }
#endif
    if (!PlatformData || !PlatformData->Mips.IsValidIndex(MipIndex))
    {
        OutError = TEXT("texture platform data or mip unavailable");
        return false;
    }
    const int32 MipsInTail = PlatformData->GetNumMipsInTail();
    const int32 LoadableMips = PlatformData->Mips.Num() - (MipsInTail > 0 ? (MipsInTail - 1) : 0);
    if (MipIndex >= LoadableMips || LoadableMips <= 0 || LoadableMips > MAX_TEXTURE_MIP_COUNT)
    {
        OutError = TEXT("requested mip is packed in tail or out of range");
        return false;
    }

    FTexture2DMipMap& Mip = PlatformData->Mips[MipIndex];
    OutSizeX = Mip.SizeX;
    OutSizeY = Mip.SizeY;
    OutFormat = PlatformData->PixelFormat;

    // Non-destructive read when the mip's bulk data is already in memory (transient tests and resident mips).
    const int64 InlineSize = Mip.BulkData.GetBulkDataSize();
    if (InlineSize > 0 && (Mip.BulkData.IsBulkDataLoaded() || !Mip.BulkData.CanLoadFromDisk()))
    {
        if (const void* Src = Mip.BulkData.LockReadOnly())
        {
            OutBytes.SetNumUninitialized(InlineSize);
            FMemory::Memcpy(OutBytes.GetData(), Src, size_t(InlineSize));
            Mip.BulkData.Unlock();
            return true;
        }
        Mip.BulkData.Unlock();
    }

    // Load from DDC (editor) or IO store / pak (staged/packaged), starting at mip 0 so earlier mips are never discarded.
    void* MipData[MAX_TEXTURE_MIP_COUNT] = {};
    int64 MipSizes[MAX_TEXTURE_MIP_COUNT] = {};
    const bool bLoaded = PlatformData->TryLoadMipsWithSizes(0, MipData, MipSizes, Texture.GetPathName());
    bool bCopied = false;
    if (bLoaded && MipData[MipIndex] && MipSizes[MipIndex] > 0)
    {
        OutBytes.SetNumUninitialized(MipSizes[MipIndex]);
        FMemory::Memcpy(OutBytes.GetData(), MipData[MipIndex], size_t(MipSizes[MipIndex]));
        bCopied = true;
    }
    for (int32 I = 0; I < MAX_TEXTURE_MIP_COUNT; ++I)
    {
        if (MipData[I]) FMemory::Free(MipData[I]);
    }
    if (!bCopied)
    {
        OutError = TEXT("TryLoadMipsWithSizes could not load orbit texture mip");
        return false;
    }
    return true;
}

bool SampleSliceTexel(const uint8* SliceBytes, int64 SliceSize, int32 SizeX, int32 SizeY, EPixelFormat Format,
                      int32 X, int32 Y, FColor& OutColor)
{
    if (X < 0 || Y < 0 || X >= SizeX || Y >= SizeY) return false;
    if (Format == PF_BC7)
    {
        // Only block-origin texels (4*bx, 4*by) are sampled: pixel 0 of every BC7 mode is subset 0's anchor.
        if ((X & 3) != 0 || (Y & 3) != 0) return false;
        const int32 BlocksX = FMath::Max(1, SizeX / 4);
        const int32 BlocksY = FMath::Max(1, SizeY / 4);
        const int64 Offset = (int64(Y / 4) * BlocksX + int64(X / 4)) * 16;
        if (Offset + 16 > SliceSize || BlocksX * BlocksY * 16LL > SliceSize) return false;
        uint8 Block[16];
        FMemory::Memcpy(Block, SliceBytes + Offset, 16);
        return DecodeBC7Pixel0(Block, OutColor);
    }
    if (Format == PF_B8G8R8A8)
    {
        const int64 Offset = (int64(Y) * SizeX + int64(X)) * 4;
        if (Offset + 4 > SliceSize) return false;
        OutColor = FColor(SliceBytes[Offset + 2], SliceBytes[Offset + 1], SliceBytes[Offset + 0], SliceBytes[Offset + 3]);
        return true;
    }
    return false;
}

UMaterialInterface* TryLoadMaterialAsset(const FString& PackagePath, const FString& AssetName)
{
    if (!FPackageName::DoesPackageExist(PackagePath)) return nullptr;
    return LoadObject<UMaterialInterface>(nullptr, *(PackagePath + TEXT(".") + AssetName));
}
} // namespace

bool DecodeBC7Pixel0(const uint8 (&Block)[16], FColor& OutColor)
{
    if (Block[0] == 0) return false; // reserved BC7 mode
    int32 Mode = 0;
    while (Mode < 8 && ((Block[0] >> Mode) & 1u) == 0) ++Mode;
    if (Mode >= 8) return false;

    struct FModeSpec
    {
        int32 Subsets;
        int32 PartitionBits;
        int32 RotationBits;
        int32 IndexSelBits;
        int32 ColorBits;
        int32 AlphaBits;
        int32 EndpointPBits;
        int32 SharedPBits;
        int32 IndexBits;
        int32 IndexBits2;
    };
    static constexpr FModeSpec Specs[8] = {
        {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, // mode 0
        {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, // mode 1
        {3, 6, 0, 0, 5, 0, 0, 0, 2, 0}, // mode 2
        {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, // mode 3
        {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, // mode 4
        {1, 0, 2, 0, 7, 8, 0, 0, 2, 2}, // mode 5
        {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, // mode 6
        {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}, // mode 7
    };
    const FModeSpec& S = Specs[Mode];
    FBitReader Bits(Block);
    Bits.Skip(Mode + 1);           // mode bits
    Bits.Skip(S.PartitionBits);    // pixel 0 is always in subset 0
    const uint32 Rotation = Bits.Read(S.RotationBits);
    const uint32 IndexSel = Bits.Read(S.IndexSelBits);

    const int32 SkipOtherSubsetsColor = (2 * S.Subsets - 2) * S.ColorBits;
    uint32 R0 = Bits.Read(S.ColorBits);
    uint32 R1 = Bits.Read(S.ColorBits);
    Bits.Skip(SkipOtherSubsetsColor);
    uint32 G0 = Bits.Read(S.ColorBits);
    uint32 G1 = Bits.Read(S.ColorBits);
    Bits.Skip(SkipOtherSubsetsColor);
    uint32 B0 = Bits.Read(S.ColorBits);
    uint32 B1 = Bits.Read(S.ColorBits);
    Bits.Skip(SkipOtherSubsetsColor);

    uint32 A0 = 255u, A1 = 255u;
    if (S.AlphaBits > 0)
    {
        A0 = Bits.Read(S.AlphaBits);
        A1 = Bits.Read(S.AlphaBits);
        Bits.Skip((2 * S.Subsets - 2) * S.AlphaBits);
    }

    int32 ColorPrec = S.ColorBits;
    int32 AlphaPrec = S.AlphaBits;
    if (S.EndpointPBits > 0)
    {
        const uint32 P0 = Bits.Read(1);
        const uint32 P1 = Bits.Read(1);
        Bits.Skip(2 * S.Subsets - 2);
        R0 = (R0 << 1) | P0; R1 = (R1 << 1) | P1;
        G0 = (G0 << 1) | P0; G1 = (G1 << 1) | P1;
        B0 = (B0 << 1) | P0; B1 = (B1 << 1) | P1;
        ++ColorPrec;
        if (S.AlphaBits > 0)
        {
            A0 = (A0 << 1) | P0; A1 = (A1 << 1) | P1;
            ++AlphaPrec;
        }
    }
    else if (S.SharedPBits > 0)
    {
        const uint32 P = Bits.Read(1);
        Bits.Skip(S.Subsets - 1);
        R0 = (R0 << 1) | P; R1 = (R1 << 1) | P;
        G0 = (G0 << 1) | P; G1 = (G1 << 1) | P;
        B0 = (B0 << 1) | P; B1 = (B1 << 1) | P;
        ++ColorPrec;
    }

    R0 = UnquantizeEndpoint(R0, ColorPrec); R1 = UnquantizeEndpoint(R1, ColorPrec);
    G0 = UnquantizeEndpoint(G0, ColorPrec); G1 = UnquantizeEndpoint(G1, ColorPrec);
    B0 = UnquantizeEndpoint(B0, ColorPrec); B1 = UnquantizeEndpoint(B1, ColorPrec);
    if (S.AlphaBits > 0)
    {
        A0 = UnquantizeEndpoint(A0, AlphaPrec);
        A1 = UnquantizeEndpoint(A1, AlphaPrec);
    }

    // Pixel 0 is always the anchor of subset 0, so its index omits the leading 0 MSB (IndexBits - 1 bits).
    const uint32 Idx1 = Bits.Read(S.IndexBits - 1);
    uint32 ColorIdx = Idx1, AlphaIdx = Idx1;
    int32 ColorIdxBits = S.IndexBits, AlphaIdxBits = S.IndexBits;
    if (S.IndexBits2 > 0)
    {
        Bits.Skip(15 * S.IndexBits); // remaining 15 pixels of primary index stream (Subsets == 1 in modes 4 and 5)
        const uint32 Idx2 = Bits.Read(S.IndexBits2 - 1);
        if (IndexSel == 0)
        {
            AlphaIdx = Idx2;
            AlphaIdxBits = S.IndexBits2;
        }
        else
        {
            ColorIdx = Idx2;
            ColorIdxBits = S.IndexBits2;
            AlphaIdx = Idx1;
            AlphaIdxBits = S.IndexBits;
        }
    }

    const uint32 WC = Bc7Weight(ColorIdxBits, ColorIdx);
    const uint32 WA = (S.AlphaBits > 0) ? Bc7Weight(AlphaIdxBits, AlphaIdx) : 0u;
    uint8 R = InterpolateBc7(R0, R1, WC);
    uint8 G = InterpolateBc7(G0, G1, WC);
    uint8 B = InterpolateBc7(B0, B1, WC);
    uint8 A = (S.AlphaBits > 0) ? InterpolateBc7(A0, A1, WA) : 255u;

    if (Rotation == 1) Swap(R, A);
    else if (Rotation == 2) Swap(G, A);
    else if (Rotation == 3) Swap(B, A);

    OutColor = FColor(R, G, B, A);
    return true;
}

bool OrbitNormalTextureMatchesBody(UTexture2DArray& NormalTex, FUCPlanet& Planet, uint32 BodyIndex, uint32 BodyK,
                                   FString& OutDetail)
{
    FTexturePlatformData* PlatformData = NormalTex.GetPlatformData();
#if WITH_EDITOR
    if (!PlatformData)
    {
        NormalTex.FinishCachePlatformData();
        PlatformData = NormalTex.GetPlatformData();
    }
#endif
    if (!PlatformData)
    {
        OutDetail = TEXT("orbit normal texture has no platform data");
        return false;
    }
    const int32 Edge = PlatformData->SizeX;
    const int32 Slices = PlatformData->GetNumSlices();
    if (Slices != SCPlanetLattice::FaceCount || Edge != PlatformData->SizeY || Edge < 4 || Edge > 2048 || !FMath::IsPowerOfTwo(Edge))
    {
        OutDetail = FString::Printf(TEXT("unexpected orbit normal shape %dx%dx%d"), Edge, PlatformData->SizeY, Slices);
        return false;
    }
    if (BodyK < 8)
    {
        OutDetail = FString::Printf(TEXT("body k=%u too small for orbit map comparison"), BodyK);
        return false;
    }

    const uint32 TexLevel = uint32(FMath::FloorLog2(Edge));
    const uint32 BakedOrbitLevel = FMath::Min<uint32>(10u, BodyK - 6u);
    if (TexLevel < BakedOrbitLevel)
    {
        // A coarser prepared texture cannot match a higher baked level via its own mips without repainting; check directly if valid.
        if (TexLevel + 2u > BodyK)
        {
            OutDetail = FString::Printf(TEXT("orbit texture level %u incompatible with body k=%u"), TexLevel, BodyK);
            return false;
        }
    }
    // Compare at SampleLevel = min(TexLevel, BakedOrbitLevel): exact mip 0 when TexLevel == BakedOrbitLevel (1024 on 1,000 km),
    // and reads directly from ucsim's already-baked orbit cache without triggering an on-the-fly repaint.
    const uint32 SampleLevel = FMath::Min(TexLevel, BakedOrbitLevel);
    const int32 MipIndex = int32(TexLevel - SampleLevel);

    TArray64<uint8> MipBytes;
    int32 MipSizeX = 0, MipSizeY = 0;
    EPixelFormat Format = PF_Unknown;
    FString ReadErr;
    if (!ReadMipBytes(NormalTex, MipIndex, MipBytes, MipSizeX, MipSizeY, Format, ReadErr))
    {
        OutDetail = ReadErr;
        return false;
    }
    const int32 ExpectedSide = 1 << SampleLevel;
    if (MipSizeX != ExpectedSide || MipSizeY != ExpectedSide)
    {
        OutDetail = FString::Printf(TEXT("mip %d size %dx%d != expected %d"), MipIndex, MipSizeX, MipSizeY, ExpectedSide);
        return false;
    }
    const int64 SliceSize = MipBytes.Num() / SCPlanetLattice::FaceCount;
    if (SliceSize <= 0 || SliceSize * SCPlanetLattice::FaceCount != MipBytes.Num())
    {
        OutDetail = TEXT("orbit normal mip size is not divisible by 6 faces");
        return false;
    }

    // Sample up to 16 x 16 block-origin texels per face (1,536 points across all 6 faces).
    const int32 BlocksPerSide = FMath::Max(1, ExpectedSide / 4);
    const int32 GridSamples = FMath::Min(16, BlocksPerSide);
    int64 SamplesChecked = 0;
    int64 BadSamples = 0;
    double SumAbsChannelErr = 0.0;
    int32 MaxChannelErr = 0;
    double SumTangentDot = 0.0;
    double SumTexTangentSq = 0.0;
    double SumRefTangentSq = 0.0;

    TArray<UcPlanetTexel> MapTexels;
    for (uint32 Face = 0; Face < SCPlanetLattice::FaceCount; ++Face)
    {
        const uint32 Rc = Planet.Map(BodyIndex, Face, SampleLevel, MapTexels);
        if (Rc != UC_OK || MapTexels.Num() != ExpectedSide * ExpectedSide)
        {
            OutDetail = FString::Printf(TEXT("planet_map(face=%u, level=%u) failed (code %u)"), Face, SampleLevel, Rc);
            return false;
        }
        const uint8* SlicePtr = MipBytes.GetData() + int64(Face) * SliceSize;
        for (int32 Gy = 0; Gy < GridSamples; ++Gy)
        {
            const int32 By = (Gy * BlocksPerSide + BlocksPerSide / 2) / GridSamples;
            const int32 Y = By * 4;
            for (int32 Gx = 0; Gx < GridSamples; ++Gx)
            {
                const int32 Bx = (Gx * BlocksPerSide + BlocksPerSide / 2) / GridSamples;
                const int32 X = Bx * 4;
                FColor Decoded;
                if (!SampleSliceTexel(SlicePtr, SliceSize, MipSizeX, MipSizeY, Format, X, Y, Decoded))
                {
                    OutDetail = FString::Printf(TEXT("cannot decode orbit normal texel (%u,%d,%d)"), Face, X, Y);
                    return false;
                }
                const UcPlanetTexel& Ref = MapTexels[Y * ExpectedSide + X];
                // Match ground_maps.rs normal encoding: [x,y,z] -> round((n/32767 + 1) * 127.5), stored in R, G, B.
                const int32 ExpR = FMath::Clamp(FMath::RoundToInt32((double(Ref.normal_q15[0]) / 32767.0 + 1.0) * 127.5), 0, 255);
                const int32 ExpG = FMath::Clamp(FMath::RoundToInt32((double(Ref.normal_q15[1]) / 32767.0 + 1.0) * 127.5), 0, 255);
                const int32 ExpB = FMath::Clamp(FMath::RoundToInt32((double(Ref.normal_q15[2]) / 32767.0 + 1.0) * 127.5), 0, 255);
                const int32 DR = FMath::Abs(int32(Decoded.R) - ExpR);
                const int32 DG = FMath::Abs(int32(Decoded.G) - ExpG);
                const int32 DB = FMath::Abs(int32(Decoded.B) - ExpB);
                const int32 MaxD = FMath::Max3(DR, DG, DB);
                SumAbsChannelErr += double(DR + DG + DB) / 3.0;
                MaxChannelErr = FMath::Max(MaxChannelErr, MaxD);
                if (MaxD > 8) ++BadSamples;

                // Tangent-space slope correlation removes the shared spherical base normal so two different bodies
                // with relief cannot match by sharing the same cube-sphere face orientation.
                const FVector BaseDir = SCPlanetLattice::DirectionUV(
                    uint8(Face),
                    SCPlanetLattice::Coord(2LL * X + 1, 2LL * ExpectedSide),
                    SCPlanetLattice::Coord(2LL * Y + 1, 2LL * ExpectedSide));
                const FVector RefN(double(Ref.normal_q15[0]) / 32767.0,
                                   double(Ref.normal_q15[1]) / 32767.0,
                                   double(Ref.normal_q15[2]) / 32767.0);
                const FVector TexN(double(Decoded.R) / 127.5 - 1.0,
                                   double(Decoded.G) / 127.5 - 1.0,
                                   double(Decoded.B) / 127.5 - 1.0);
                const FVector RefTan = RefN - BaseDir * FVector::DotProduct(RefN, BaseDir);
                const FVector TexTan = TexN - BaseDir * FVector::DotProduct(TexN, BaseDir);
                SumTangentDot += FVector::DotProduct(RefTan, TexTan);
                SumRefTangentSq += RefTan.SizeSquared();
                SumTexTangentSq += TexTan.SizeSquared();
                ++SamplesChecked;
            }
        }
    }

    const double MeanErr = SamplesChecked > 0 ? SumAbsChannelErr / double(SamplesChecked) : 255.0;
    const double BadFrac = SamplesChecked > 0 ? double(BadSamples) / double(SamplesChecked) : 1.0;
    const double RefRms = SamplesChecked > 0 ? std::sqrt(SumRefTangentSq / double(SamplesChecked)) : 0.0;
    const double TexRms = SamplesChecked > 0 ? std::sqrt(SumTexTangentSq / double(SamplesChecked)) : 0.0;
    const double TangentCorr = (SumRefTangentSq > 1e-6 && SumTexTangentSq > 1e-6)
        ? (SumTangentDot / std::sqrt(SumRefTangentSq * SumTexTangentSq))
        : 0.0;

    // Allow BC7 quantization error on exact mip 0 (tight) and modest mip-averaging error when comparing a downsampled mip.
    const double MeanLimit = (MipIndex == 0) ? 3.5 : 5.5;
    const int32 MaxLimit = (MipIndex == 0) ? 20 : 32;
    const double BadFracLimit = (MipIndex == 0) ? 0.02 : 0.06;
    const double CorrLimit = (MipIndex == 0) ? 0.90 : 0.80;
    const bool bReliefMismatch = (FMath::Max(RefRms, TexRms) > 0.02) && (TangentCorr < CorrLimit);
    const bool bMatched = SamplesChecked > 0 && MeanErr <= MeanLimit && MaxChannelErr <= MaxLimit &&
                          BadFrac <= BadFracLimit && !bReliefMismatch;

    OutDetail = FString::Printf(
        TEXT("edge=%d mip=%d samples=%lld mean_err=%.2f max_err=%d bad=%.3f tan_corr=%.3f ref_rms=%.4f tex_rms=%.4f -> %s"),
        Edge, MipIndex, SamplesChecked, MeanErr, MaxChannelErr, BadFrac, TangentCorr, RefRms, TexRms,
        bMatched ? TEXT("match") : TEXT("mismatch"));
    return bMatched;
}

bool OrbitMapsMatchBody(UMaterialInterface* BodyMaterial, FUCPlanet& Planet, uint32 BodyIndex, uint32 BodyK,
                        int32 SeaMm, FString& OutDetail)
{
    if (!BodyMaterial)
    {
        OutDetail = TEXT("MI_SC_PlanetGroundBody not loaded");
        return false;
    }
    if (SeaMm != 0)
    {
        // ground_maps always bakes sea_mm = 0, so a body with a shifted sea level has different shore and snow colours.
        OutDetail = FString::Printf(TEXT("body sea_mm=%d differs from prepared sea_mm=0"), SeaMm);
        return false;
    }
    UTexture* NormalParam = nullptr;
    UTexture* AlbedoParam = nullptr;
    if (!BodyMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("BodyNormal")), NormalParam) || !NormalParam ||
        !BodyMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("BodyAlbedo")), AlbedoParam) || !AlbedoParam)
    {
        OutDetail = TEXT("MI_SC_PlanetGroundBody lacks BodyNormal or BodyAlbedo texture parameter");
        return false;
    }
    UTexture2DArray* NormalArray = Cast<UTexture2DArray>(NormalParam);
    UTexture2DArray* AlbedoArray = Cast<UTexture2DArray>(AlbedoParam);
    if (!NormalArray || !AlbedoArray)
    {
        OutDetail = TEXT("BodyNormal or BodyAlbedo is not a UTexture2DArray");
        return false;
    }
    FTexturePlatformData* NormalPD = NormalArray->GetPlatformData();
    FTexturePlatformData* AlbedoPD = AlbedoArray->GetPlatformData();
#if WITH_EDITOR
    if (!NormalPD) { NormalArray->FinishCachePlatformData(); NormalPD = NormalArray->GetPlatformData(); }
    if (!AlbedoPD) { AlbedoArray->FinishCachePlatformData(); AlbedoPD = AlbedoArray->GetPlatformData(); }
#endif
    if (!NormalPD || !AlbedoPD || NormalPD->SizeX != AlbedoPD->SizeX || NormalPD->SizeY != AlbedoPD->SizeY ||
        AlbedoPD->GetNumSlices() != SCPlanetLattice::FaceCount)
    {
        OutDetail = FString::Printf(TEXT("BodyAlbedo/BodyNormal platform data unavailable or mismatched (normal=%p albedo=%p)"),
                                    NormalPD, AlbedoPD);
        return false;
    }
    return OrbitNormalTextureMatchesBody(*NormalArray, Planet, BodyIndex, BodyK, OutDetail);
}

UMaterialInterface* CreateFallbackMaterial(UObject* Outer)
{
    if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(
            nullptr, TEXT("/SCBridge/Materials/MI_SC_Fallback_TwoSided.MI_SC_Fallback_TwoSided")))
    {
        if (UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, Outer))
        {
            Mid->SetVectorParameterValue(TEXT("DiffuseColor"), FLinearColor(0.19f, 0.182f, 0.17f, 1.f));
            Mid->SetScalarParameterValue(TEXT("Smoothness"), 0.08f);
            return Mid;
        }
        return Base;
    }
    return UMaterial::GetDefaultMaterial(MD_Surface);
}

UMaterialInterface* ResolveMaterial(UObject* Outer, const FString& ContentRoot, FUCPlanet& Planet, uint32 BodyIndex,
                                    uint32 BodyK, int32 SeaMm, FString& OutKind, bool& OutOrbitMatched, FString& OutDetail)
{
    OutOrbitMatched = false;
    const FString Root = ContentRoot.IsEmpty() ? FString(DefaultContentRoot) : ContentRoot;
    UMaterialInterface* NearMat = TryLoadMaterialAsset(Root / TEXT("MI_SC_PlanetGround"), TEXT("MI_SC_PlanetGround"));
    UMaterialInterface* BodyMat = TryLoadMaterialAsset(Root / TEXT("MI_SC_PlanetGroundBody"), TEXT("MI_SC_PlanetGroundBody"));

    if (!NearMat && !BodyMat)
    {
        OutKind = TEXT("fallback");
        OutDetail = FString::Printf(TEXT("prepared folder %s absent"), *Root);
        return CreateFallbackMaterial(Outer);
    }
    if (BodyMat && OrbitMapsMatchBody(BodyMat, Planet, BodyIndex, BodyK, SeaMm, OutDetail))
    {
        OutKind = TEXT("planet_ground_body");
        OutOrbitMatched = true;
        return BodyMat;
    }
    if (NearMat)
    {
        OutKind = TEXT("planet_ground");
        if (OutDetail.IsEmpty()) OutDetail = TEXT("MI_SC_PlanetGroundBody absent; using near ground only");
        return NearMat;
    }
    // BodyMat existed alone without MI_SC_PlanetGround and did not match this body: refuse to wear another body's colours.
    OutKind = TEXT("fallback");
    OutDetail = TEXT("orbit maps did not match and MI_SC_PlanetGround is absent; ") + OutDetail;
    return CreateFallbackMaterial(Outer);
}
} // namespace UCPlanetGround
