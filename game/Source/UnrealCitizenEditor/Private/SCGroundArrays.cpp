// WP-W10 PR 1: pack 1..32 ground layers into 3 UTexture2DArrays for M_SC_Ground (SCGroundArrays.h).
#include "SCGroundArrays.h"
#include "Engine/Texture2DArray.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/SecureHash.h"
#include "PixelFormat.h"
#include "RenderCooker/TextureBuildData.h"
#include "SCBridgeClient.h"
#include "SCPackageSource.h"
#include "SCTextureImporter.h"
#include "UObject/Package.h"

namespace
{
bool DecodeToBgra8(const FSCDecodedTexture& D, TArray64<uint8>& OutBgra, int32& OutW, int32& OutH, FString& Error)
{
    OutW = FMath::Max(1, D.Width >> D.SkipMips);
    OutH = FMath::Max(1, D.Height >> D.SkipMips);
    const int64 Expected = int64(OutW) * OutH * 4;
    if (!D.IsBlocks())
    {
        if (!D.Mips.IsValidIndex(D.SkipMips) || D.Mips[D.SkipMips].Num() != Expected)
        {
            Error = TEXT("unexpected uncompressed mip 0 size");
            return false;
        }
        OutBgra.SetNumUninitialized(Expected);
        FMemory::Memcpy(OutBgra.GetData(), D.Mips[D.SkipMips].GetData(), Expected);
        return true;
    }

    const EPixelFormat Fmt = EPixelFormat(D.PixelFormat);
    uint32 Dxgi = 0;
    switch (Fmt)
    {
    case PF_B8G8R8A8: Dxgi = 87; break;
    case PF_R8G8B8A8: Dxgi = 28; break;
    case PF_G8: Dxgi = 61; break;
    case PF_DXT1: Dxgi = 71; break;
    case PF_DXT3: Dxgi = 74; break;
    case PF_DXT5: Dxgi = 77; break;
    case PF_BC4: Dxgi = 80; break;
    case PF_BC5: Dxgi = 83; break;
    case PF_BC7: Dxgi = 98; break;
    default:
        Error = FString::Printf(TEXT("unsupported ground pixel format %s"), GPixelFormats[Fmt].Name);
        return false;
    }
    int64 Offset = D.DataOffset;
    for (int32 I = 0; I < D.SkipMips; ++I)
        Offset += int64(GPixelFormats[Fmt].Get2DTextureMipSizeInBytes(uint32(D.Width), uint32(D.Height), uint32(I)));
    const int64 MipBytes = int64(GPixelFormats[Fmt].Get2DTextureMipSizeInBytes(uint32(D.Width), uint32(D.Height), uint32(D.SkipMips)));
    if (Offset + MipBytes > D.Dds.Num())
    {
        Error = TEXT("truncated DDS mip 0");
        return false;
    }
    OutBgra.SetNumUninitialized(Expected);
    if (sc_texels_decode_bgra8(D.Dds.GetData() + Offset, size_t(MipBytes), Dxgi, uint32(OutW), uint32(OutH),
                               OutBgra.GetData(), size_t(Expected)) != SC_STATUS_OK)
    {
        Error = FString::Printf(TEXT("sc_texels_decode_bgra8 failed (%s)"), UTF8_TO_TCHAR(sc_last_error(nullptr)));
        return false;
    }
    return true;
}

// Bilinear resample BGRA8 SrcW x SrcH -> DstEdge x DstEdge into Dst.
void ResampleBgra8(const uint8* Src, int32 SrcW, int32 SrcH, uint8* Dst, int32 DstEdge)
{
    if (SrcW == DstEdge && SrcH == DstEdge)
    {
        FMemory::Memcpy(Dst, Src, int64(DstEdge) * DstEdge * 4);
        return;
    }
    for (int32 Y = 0; Y < DstEdge; ++Y)
    {
        const float Fy = (Y + 0.5f) * float(SrcH) / float(DstEdge) - 0.5f;
        const int32 Y0 = FMath::Clamp(FMath::FloorToInt(Fy), 0, SrcH - 1);
        const int32 Y1 = FMath::Min(Y0 + 1, SrcH - 1);
        const float Ty = FMath::Clamp(Fy - Y0, 0.f, 1.f);
        for (int32 X = 0; X < DstEdge; ++X)
        {
            const float Fx = (X + 0.5f) * float(SrcW) / float(DstEdge) - 0.5f;
            const int32 X0 = FMath::Clamp(FMath::FloorToInt(Fx), 0, SrcW - 1);
            const int32 X1 = FMath::Min(X0 + 1, SrcW - 1);
            const float Tx = FMath::Clamp(Fx - X0, 0.f, 1.f);
            const uint8* P00 = Src + (int64(Y0) * SrcW + X0) * 4;
            const uint8* P10 = Src + (int64(Y0) * SrcW + X1) * 4;
            const uint8* P01 = Src + (int64(Y1) * SrcW + X0) * 4;
            const uint8* P11 = Src + (int64(Y1) * SrcW + X1) * 4;
            uint8* Out = Dst + (int64(Y) * DstEdge + X) * 4;
            for (int32 C = 0; C < 4; ++C)
            {
                const float Top = FMath::Lerp(float(P00[C]), float(P10[C]), Tx);
                const float Bot = FMath::Lerp(float(P01[C]), float(P11[C]), Tx);
                Out[C] = uint8(FMath::Clamp(FMath::RoundToInt(FMath::Lerp(Top, Bot, Ty)), 0, 255));
            }
        }
    }
}

UTexture2DArray* MakeArrayAsset(UObject* Outer, const FString& PackageRoot, const FString& Name,
                                const TArray64<uint8>& Pixels, int32 Edge, int32 Slices,
                                bool bSRGB, TextureCompressionSettings Compression)
{
    UTexture2DArray* Tex = nullptr;
    if (!PackageRoot.IsEmpty())
    {
        const FString Path = PackageRoot / Name;
        UPackage* Pkg = CreatePackage(*Path);
        Pkg->FullyLoad();
        Tex = FindObject<UTexture2DArray>(Pkg, *Name);
        if (!Tex) Tex = NewObject<UTexture2DArray>(Pkg, *Name, RF_Public | RF_Standalone);
    }
    else
    {
        UObject* UseOuter = Outer ? Outer : GetTransientPackage();
        Tex = NewObject<UTexture2DArray>(UseOuter, MakeUniqueObjectName(UseOuter, UTexture2DArray::StaticClass(), *Name),
                                         Outer ? RF_NoFlags : RF_Transient);
    }
    Tex->bSourceGeneratedFromSourceTexturesArray = false;
    auto& Build = Tex->GetPartial<FTextureBuildData>();
    Build.Source.Init(Edge, Edge, Slices, 1, TSF_BGRA8, Pixels.GetData());
    Build.MipGenSettings = TMGS_SimpleAverage;
    Tex->SRGB = bSRGB;
    Tex->CompressionSettings = Compression;
    Tex->AddressX = Tex->AddressY = TA_Wrap;
    Tex->AddressZ = TA_Clamp;
    Tex->PostEditChange();
    return Tex;
}
} // namespace

void FSCBuiltGroundArrays::ApplyToDynamic(UMaterialInstanceDynamic& MID) const
{
    if (Color) MID.SetTextureParameterValue(TEXT("GroundColorArray"), Color);
    if (Normal) MID.SetTextureParameterValue(TEXT("GroundNormalArray"), Normal);
    if (SmoothHeight) MID.SetTextureParameterValue(TEXT("GroundSmoothHeightArray"), SmoothHeight);
}

void FSCBuiltGroundArrays::ApplyToConstant(FMaterialInstanceConstantBuildData& Edit) const
{
    if (Color) Edit.SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("GroundColorArray")), Color);
    if (Normal) Edit.SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("GroundNormalArray")), Normal);
    if (SmoothHeight) Edit.SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("GroundSmoothHeightArray")), SmoothHeight);
}

bool SCGroundArrays::Build(const FSCPackageSource& Package, TConstArrayView<FSCGroundLayerDesc> Layers, UObject* Outer,
                           const FString& PackageRoot, FSCBuiltGroundArrays& Out, FString& Error)
{
    Out = FSCBuiltGroundArrays();
    if (Layers.IsEmpty() || Layers.Num() > 32)
    {
        Error = FString::Printf(TEXT("ground arrays need 1 to 32 layers, got %d"), Layers.Num());
        return false;
    }

    // Collect unique texture keys across all layers and decode once in parallel.
    TArray<FSCTextureKey> Keys;
    FString KeyConcat;
    auto AddKey = [&](const FSCTextureKey& K) {
        if (!K.Path.IsEmpty())
        {
            Keys.AddUnique(K);
            KeyConcat += FString::Printf(TEXT("|%s#%d"), *K.Path, int32(K.Role));
        }
    };
    for (const FSCGroundLayerDesc& L : Layers)
    {
        AddKey(L.Color);
        AddKey(L.Normal);
        AddKey(L.Smoothness);
        AddKey(L.Height);
    }

    struct FRawImage { TArray64<uint8> Bgra; int32 W = 0, H = 0; };
    TMap<FSCTextureKey, FRawImage> Images;
    int32 MaxEdge = 0;
    for (FSCDecodedTexture& D : FSCTextureImporter::DecodeAll(Package, Keys))
    {
        const FSCTextureKey Key = D.Key;
        if (!D.Error.IsEmpty())
        {
            Error = Key.Path + TEXT(": ") + D.Error;
            return false;
        }
        FRawImage Img;
        if (!DecodeToBgra8(D, Img.Bgra, Img.W, Img.H, Error))
        {
            Error = Key.Path + TEXT(": ") + Error;
            return false;
        }
        MaxEdge = FMath::Max(MaxEdge, FMath::Max(Img.W, Img.H));
        Images.Add(Key, MoveTemp(Img));
    }

    int32 Edge = 4;
    const int32 Clamped = FMath::Clamp(MaxEdge > 0 ? MaxEdge : 1024, 4, 2048);
    while (Edge < Clamped) Edge <<= 1;

    const int32 Slices = Layers.Num();
    const int64 SliceBytes = int64(Edge) * Edge * 4;
    TArray64<uint8> ColorPx, NormalPx, SmoothHeightPx;
    ColorPx.SetNumUninitialized(SliceBytes * Slices);
    NormalPx.SetNumUninitialized(SliceBytes * Slices);
    SmoothHeightPx.SetNumUninitialized(SliceBytes * Slices);

    TArray64<uint8> ScratchSm, ScratchHt;
    ScratchSm.SetNumUninitialized(SliceBytes);
    ScratchHt.SetNumUninitialized(SliceBytes);

    for (int32 S = 0; S < Slices; ++S)
    {
        const FSCGroundLayerDesc& L = Layers[S];
        uint8* DstCol = ColorPx.GetData() + S * SliceBytes;
        uint8* DstNrm = NormalPx.GetData() + S * SliceBytes;
        uint8* DstSH = SmoothHeightPx.GetData() + S * SliceBytes;

        if (const FRawImage* Img = Images.Find(L.Color))
            ResampleBgra8(Img->Bgra.GetData(), Img->W, Img->H, DstCol, Edge);
        else
            FMemory::Memset(DstCol, 255, SliceBytes);

        if (const FRawImage* Img = Images.Find(L.Normal))
            ResampleBgra8(Img->Bgra.GetData(), Img->W, Img->H, DstNrm, Edge);
        else
            for (int64 P = 0; P < SliceBytes; P += 4) { DstNrm[P] = 255; DstNrm[P + 1] = 128; DstNrm[P + 2] = 128; DstNrm[P + 3] = 255; }

        const FRawImage* SmImg = Images.Find(L.Smoothness);
        const FRawImage* HtImg = Images.Find(L.Height);
        if (SmImg) ResampleBgra8(SmImg->Bgra.GetData(), SmImg->W, SmImg->H, ScratchSm.GetData(), Edge);
        if (HtImg) ResampleBgra8(HtImg->Bgra.GetData(), HtImg->W, HtImg->H, ScratchHt.GetData(), Edge);
        // FSCTextureImporter::DecodeAll already converted DerivedRoughness PNGs into smoothness; pack R=smooth, G=height.
        for (int64 P = 0; P < SliceBytes; P += 4)
        {
            const uint8 Smooth = SmImg ? ScratchSm[P + 2] : 0; // BGRA: byte 2 is R
            const uint8 Height = HtImg ? ScratchHt[P + 2] : 128;
            DstSH[P] = 0;          // B
            DstSH[P + 1] = Height; // G = height
            DstSH[P + 2] = Smooth; // R = smoothness
            DstSH[P + 3] = 255;    // A
        }
    }

    Out.Edge = Edge;
    Out.SourceKeyPrefix = TEXT("GroundArrays_") + FMD5::HashAnsiString(*KeyConcat).Left(12);
    Out.Color = MakeArrayAsset(Outer, PackageRoot, TEXT("T_SC_GroundColorArray"), ColorPx, Edge, Slices, true, TC_Default);
    Out.Normal = MakeArrayAsset(Outer, PackageRoot, TEXT("T_SC_GroundNormalArray"), NormalPx, Edge, Slices, false, TC_Normalmap);
    Out.SmoothHeight = MakeArrayAsset(Outer, PackageRoot, TEXT("T_SC_GroundSmoothHeightArray"), SmoothHeightPx, Edge, Slices, false, TC_Normalmap);
    return Out.Color && Out.Normal && Out.SmoothHeight;
}
