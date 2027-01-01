#include "SCPreparePlanetGroundCommandlet.h"

#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "Engine/VolumeTexture.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceBuildData.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Math/RandomStream.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Planet/UCPlanetOrbitKey.h"
#include "RenderCooker/TextureBuildData.h"
#include "SCGroundArrays.h"
#include "SCMaterialBuilder.h"
#include "SCPackageSource.h"
#include "SCPrepareDeep.h"
#include "SCRpcJson.h"
#include "SCTerrainTile.h"
#include "SCTextureImporter.h"
#include "SCTextureSource.h"
#include "UObject/SavePackage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCPlanetPrep, Log, All);

namespace
{
const FString Root = TEXT("/Game/SC/Planet");

bool Save(UObject& Asset, FString& Error)
{
    UPackage* Package = Asset.GetPackage();
    const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    if (IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true) && UPackage::SavePackage(Package, &Asset, *File, Args))
        return true;
    Error = TEXT("cannot save ") + Package->GetName();
    return false;
}

template<typename T>
T* Asset(const FString& Name)
{
    const FString Path = Root / Name;
    UPackage* Package = CreatePackage(*Path);
    Package->FullyLoad();
    if (auto* Existing = FindObject<T>(Package, *Name)) return Existing;
    return NewObject<T>(Package, *Name, RF_Public | RF_Standalone);
}

bool ReadLayers(const FString& Folder, FSCMaterialDesc& Out, FString& Error)
{
    FString Text;
    const auto Kit = FFileHelper::LoadFileToString(Text, *(Folder / TEXT("kit.json"))) ? SCRpcJson::Parse(Text) : nullptr;
    if (Kit && (!Kit->HasTypedField<EJson::Number>(TEXT("version")) || Kit->GetNumberField(TEXT("version")) != 1.0))
    {
        Error = TEXT("kit.json: only ground kit version 1 is supported");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
    if (!Kit || !Kit->TryGetArrayField(TEXT("ground"), Layers))
    {
        Error = TEXT("kit.json has no ground layers");
        return false;
    }
    // Soil, scree and bedrock follow the kit's roles. Sand is selected by the surface record.
    const TCHAR* Roles[] = {TEXT("soil"), TEXT("scree"), TEXT("bedrock"), TEXT("sand")};
    int32 Picks[] = {INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE};
    for (int32 I = 0; I < Layers->Num(); ++I)
    {
        const auto Layer = (*Layers)[I]->AsObject();
        if (SCRpcArgs::Str(Layer, TEXT("color")).IsEmpty()) continue;
        const FString Use = SCRpcArgs::Str(Layer, TEXT("use"));
        const FString Surface = SCRpcArgs::Str(Layer, TEXT("surface"));
        for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(Roles); ++Slot)
        {
            const bool bMatch = Slot == 3 ? (Surface == TEXT("sand") || Surface.StartsWith(TEXT("sand_"))) : Use == Roles[Slot];
            if (Picks[Slot] == INDEX_NONE && bMatch) Picks[Slot] = I;
        }
    }
    for (int32 Slot = 0; Slot < UE_ARRAY_COUNT(Roles); ++Slot)
        if (Picks[Slot] == INDEX_NONE)
        {
            Error = FString::Printf(TEXT("kit.json has no %s surface with a ground picture"), Roles[Slot]);
            return false;
        }
    const FString Selection = FString::Printf(TEXT("{\"ground\":[%d,%d,%d,%d]}"), Picks[0], Picks[1], Picks[2], Picks[3]);
    if (!FSCMaterialBuilder::DescribeGround(Text, Selection, Out, Error)) return false;
    if (!Out.Warnings.IsEmpty())
    {
        Error = FString::Join(Out.Warnings, TEXT(", "));
        return false;
    }
    return true;
}

bool ReadOrbitKey(const FString& Orbit, FString& OutKeyHex, FString& Error)
{
    FString Raw;
    if (!FFileHelper::LoadFileToString(Raw, *(Orbit / TEXT("key.txt"))) || !UUCPlanetOrbitKey::ParseHex(Raw, OutKeyHex))
    {
        Error = TEXT("the orbit export needs a 64-hex-digit key.txt from ground_maps");
        return false;
    }
    return true;
}

void ConfigureOrbitArray(UTexture2DArray& Texture, const TArray64<uint8>& Pixels, int32 Edge, bool bColour, const FString& KeyHex)
{
    Texture.bSourceGeneratedFromSourceTexturesArray = false;
    auto& Build = Texture.GetPartial<FTextureBuildData>();
    Build.Source.Init(Edge, Edge, 6, 1, TSF_BGRA8, Pixels.GetData());
    Build.MipGenSettings = TMGS_SimpleAverage;
    Texture.SRGB = bColour;
    Texture.CompressionSettings = TC_BC7;
    Texture.NeverStream = true; // Mesh UVs cannot predict residency for the projected face lookup.
    Texture.AddressX = Texture.AddressY = Texture.AddressZ = TA_Clamp;
    Texture.RemoveUserDataOfClass(UUCPlanetOrbitKey::StaticClass());
    auto* KeyData = NewObject<UUCPlanetOrbitKey>(&Texture);
    KeyData->DigestHex = KeyHex;
    Texture.AddAssetUserData(KeyData);
}

void StampPrepVersion(UMaterialInterface& Material)
{
    Material.RemoveUserDataOfClass(UUCPlanetGroundVersion::StaticClass());
    auto* Ver = NewObject<UUCPlanetGroundVersion>(&Material);
    Ver->Version = UCPlanetGroundFormat::CurrentVersion;
    Material.AddAssetUserData(Ver);
}

UTexture2DArray* OrbitArray(const FString& Name, const TArray64<uint8>& Pixels, int32 Edge, bool bColour, const FString& KeyHex, FString& Error)
{
    auto* Texture = Asset<UTexture2DArray>(Name);
    ConfigureOrbitArray(*Texture, Pixels, Edge, bColour, KeyHex);
    Texture->PostEditChange();
    return Save(*Texture, Error) ? Texture : nullptr;
}

constexpr int32 ReliefSide = 128;

uint8 EncodeRelief(float Value)
{
    return uint8(FMath::RoundToInt(FMath::Clamp(.5f + .5f * Value, 0.f, 1.f) * 255.f));
}

struct FReliefNoise
{
    float Corners[16 * 16 * 16];

    explicit FReliefNoise(FRandomStream& Random)
    {
        for (float& Value : Corners) Value = Random.FRand() * 2.f - 1.f;
    }

    float Sample(FVector3f P, int32 Period, int32 Offset) const
    {
        const int32 X = FMath::FloorToInt(P.X), Y = FMath::FloorToInt(P.Y), Z = FMath::FloorToInt(P.Z);
        const FVector3f F = P - FVector3f(X, Y, Z);
        const FVector3f T = F * F * (FVector3f(3.f) - 2.f * F);
        const auto Corner = [this, Period, Offset](int32 I, int32 J, int32 K)
        {
            const int32 Mask = Period - 1;
            const int32 Index = Offset + (I & Mask) + 16 * ((J & Mask) + 16 * (K & Mask));
            return Corners[Index & 4095];
        };
        const float A = FMath::Lerp(Corner(X, Y, Z), Corner(X + 1, Y, Z), T.X);
        const float B = FMath::Lerp(Corner(X, Y + 1, Z), Corner(X + 1, Y + 1, Z), T.X);
        const float C = FMath::Lerp(Corner(X, Y, Z + 1), Corner(X + 1, Y, Z + 1), T.X);
        const float D = FMath::Lerp(Corner(X, Y + 1, Z + 1), Corner(X + 1, Y + 1, Z + 1), T.X);
        return FMath::Lerp(FMath::Lerp(A, B, T.Y), FMath::Lerp(C, D, T.Y), T.Z);
    }
};

TArray<FColor> BakeMidRelief()
{
    constexpr int32 Cells = 8;
    constexpr int32 Steps = ReliefSide / Cells;
    const auto CellIndex = [](int32 X, int32 Y, int32 Z)
    {
        return (X & (Cells - 1)) + Cells * ((Y & (Cells - 1)) + Cells * (Z & (Cells - 1)));
    };
    const auto VoxelIndex = [](int32 X, int32 Y, int32 Z)
    {
        return (X & (ReliefSide - 1)) + ReliefSide * ((Y & (ReliefSide - 1)) + ReliefSide * (Z & (ReliefSide - 1)));
    };
    FRandomStream Random(7153);
    FVector3f Sites[Cells * Cells * Cells];
    for (FVector3f& Site : Sites)
    {
        const float X = Random.FRand(), Y = Random.FRand(), Z = Random.FRand();
        Site = FVector3f(X, Y, Z) * .78f + FVector3f(.11f);
    }
    const FReliefNoise Noise(Random);

    TArray<float> Height;
    Height.SetNumUninitialized(ReliefSide * ReliefSide * ReliefSide);
    double Sum = 0;
    float MinHeight = 0.f, MaxHeight = 0.f;
    for (int32 Z = 0; Z < ReliefSide; ++Z)
        for (int32 Y = 0; Y < ReliefSide; ++Y)
            for (int32 X = 0; X < ReliefSide; ++X)
            {
                const FVector3f P = (FVector3f(X, Y, Z) + FVector3f(.5f)) / float(Steps);
                const FVector3f Warp(Noise.Sample(P * .5f, 4, 17), Noise.Sample(P * .5f, 4, 1571),
                                     Noise.Sample(P * .5f, 4, 3413));
                const FVector3f Q = P + .48f * Warp;
                const int32 CX = FMath::FloorToInt(Q.X), CY = FMath::FloorToInt(Q.Y), CZ = FMath::FloorToInt(Q.Z);
                float First = 100.f;
                for (int32 J = CZ - 1; J <= CZ + 1; ++J)
                    for (int32 I = CY - 1; I <= CY + 1; ++I)
                        for (int32 K = CX - 1; K <= CX + 1; ++K)
                        {
                            const FVector3f Site = Sites[CellIndex(K, I, J)] + FVector3f(K, I, J);
                            First = FMath::Min(First, ((Q - Site) * FVector3f(1.0f, .8f, 1.15f)).SizeSquared());
                        }
                const float Weathering = Noise.Sample(P, 8, 523);
                const float Grain = Noise.Sample(P * 2.f, 16, 2971);
                // Rounded clumps of different widths merge into continuous cover.
                const float Width = .55f + .17f * Weathering;
                const float Crown = 1.f - FMath::SmoothStep(.06f, Width * Width, First);
                const float H = Crown * (.52f + .19f * Grain) + .28f * Weathering + .11f * Grain;
                Height[VoxelIndex(X, Y, Z)] = H;
                Sum += H;
                MinHeight = FMath::Min(MinHeight, H);
                MaxHeight = FMath::Max(MaxHeight, H);
            }

    const float Mean = float(Sum / Height.Num());
    const float Contrast = FMath::Min(1.45f, .98f / FMath::Max(MaxHeight - Mean, Mean - MinHeight));
    TArray<FColor> Pixels;
    Pixels.Reserve(Height.Num());
    for (int32 Z = 0; Z < ReliefSide; ++Z)
        for (int32 Y = 0; Y < ReliefSide; ++Y)
            for (int32 X = 0; X < ReliefSide; ++X)
            {
                const float DX = Height[VoxelIndex(X + 1, Y, Z)] - Height[VoxelIndex(X - 1, Y, Z)];
                const float DY = Height[VoxelIndex(X, Y + 1, Z)] - Height[VoxelIndex(X, Y - 1, Z)];
                const float DZ = Height[VoxelIndex(X, Y, Z + 1)] - Height[VoxelIndex(X, Y, Z - 1)];
                Pixels.Emplace(EncodeRelief(2.f * DX), EncodeRelief(2.f * DY), EncodeRelief(2.f * DZ),
                               EncodeRelief(Contrast * (Height[VoxelIndex(X, Y, Z)] - Mean)));
            }
    return Pixels;
}

UVolumeTexture* PrepareMidRelief(FString& Error)
{
    auto* Texture = Asset<UVolumeTexture>(TEXT("T_PlanetGroundRelief"));
    const TArray<FColor> Pixels = BakeMidRelief();
    auto& Build = Texture->GetPartial<FTextureBuildData>();
    Build.Source.Init(ReliefSide, ReliefSide, ReliefSide, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
    Build.MipGenSettings = TMGS_SimpleAverage;
    Texture->SRGB = false;
    Texture->CompressionSettings = TC_VectorDisplacementmap;
    Texture->Filter = TF_Trilinear;
    Texture->NeverStream = true;
    Texture->AddressMode = TA_Wrap;
    Texture->PostEditChange();
    return Save(*Texture, Error) ? Texture : nullptr;
}

UTexture2D* PrepareRockDetail(const FSCBuiltGroundArrays& Arrays, int32 Slice, FString& Error)
{
    const auto& Source = Arrays.Color->GetPartial<FTextureBuildData>().Source;
    const int32 Edge = Source.GetSizeX();
    const int64 Count = int64(Edge) * Edge;
    const int64 RequiredBytes = int64(Slice + 1) * Count * sizeof(FColor);
    TArray64<uint8> Colour, Normal, SmoothHeight;
    if (Slice == INDEX_NONE || Edge < 1 || Source.GetSizeY() != Edge || !Source.GetMipData(Colour, 0) ||
        !Arrays.Normal->GetPartial<FTextureBuildData>().Source.GetMipData(Normal, 0) ||
        !Arrays.SmoothHeight->GetPartial<FTextureBuildData>().Source.GetMipData(SmoothHeight, 0) ||
        FMath::Min3(Colour.Num(), Normal.Num(), SmoothHeight.Num()) < RequiredBytes)
    {
        Error = TEXT("cannot read bedrock source pixels");
        return nullptr;
    }
    const auto SlicePixels = [Count, Slice](const TArray64<uint8>& Bytes)
    {
        return reinterpret_cast<const FColor*>(Bytes.GetData()) + Count * Slice;
    };
    const FColor* Colours = SlicePixels(Colour);
    const FColor* Normals = SlicePixels(Normal);
    const FColor* Heights = SlicePixels(SmoothHeight);
    const auto Signals = [&](int64 Index)
    {
        return FVector2d(FLinearColor(Colours[Index]).G, Heights[Index].G / 255.0);
    };
    FVector2d Sum = FVector2d::ZeroVector, Squares = FVector2d::ZeroVector;
    for (int64 I = 0; I < Count; ++I)
    {
        const FVector2d Value = Signals(I);
        Sum += Value;
        Squares += Value * Value;
    }
    const FVector2d Mean = Sum / Count;
    const FVector2d Variance = Squares / Count - Mean * Mean;
    const FVector2d Range(FMath::Max(.08, 3.0 * FMath::Sqrt(FMath::Max(0.0, Variance.X))),
                          FMath::Max(.08, 3.0 * FMath::Sqrt(FMath::Max(0.0, Variance.Y))));
    // One filtered read gives the bedrock normal, height and signed colour contrast.
    TArray64<FColor> Pixels;
    Pixels.Reserve(Count);
    for (int64 I = 0; I < Count; ++I)
    {
        const FVector2d Signal = (Signals(I) - Mean) / Range;
        Pixels.Emplace(Normals[I].R, Normals[I].G, EncodeRelief(float(Signal.Y)), EncodeRelief(float(Signal.X)));
    }
    auto* Texture = Asset<UTexture2D>(TEXT("T_PlanetGroundRockDetail"));
    auto& Build = Texture->GetPartial<FTextureBuildData>();
    Build.Source.Init(Edge, Edge, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
    Build.MipGenSettings = TMGS_SimpleAverage;
    Texture->SRGB = false;
    Texture->CompressionSettings = TC_BC7;
    Texture->Filter = TF_Trilinear;
    Texture->NeverStream = true;
    Texture->AddressX = Texture->AddressY = TA_Wrap;
    Texture->PostEditChange();
    return Save(*Texture, Error) ? Texture : nullptr;
}

bool Prepare(const FString& Folder, const FString& Orbit, FString& Error)
{
    FSCMaterialDesc Desc;
    if (!ReadLayers(Folder, Desc, Error)) return false;
    FString EdgeText;
    int32 Edge = 0;
    if (!FFileHelper::LoadFileToString(EdgeText, *(Orbit / TEXT("edge.txt"))) ||
        !LexTryParseString(Edge, *EdgeText.TrimStartAndEnd()) || Edge < 2 || Edge > 2048 || !FMath::IsPowerOfTwo(Edge))
    {
        Error = TEXT("the orbit export needs a power-of-two edge.txt between 2 and 2048");
        return false;
    }
    FString KeyHex;
    if (!ReadOrbitKey(Orbit, KeyHex, Error)) return false;
    TArray64<uint8> Albedo, Normal;
    const int64 Size = int64(Edge) * Edge * 6 * 4;
    if (!FFileHelper::LoadFileToArray(Albedo, *(Orbit / TEXT("albedo.bgra"))) || Albedo.Num() != Size ||
        !FFileHelper::LoadFileToArray(Normal, *(Orbit / TEXT("normal.bgra"))) || Normal.Num() != Size)
    {
        Error = TEXT("both orbit maps need six complete BGRA faces");
        return false;
    }
    auto* Parent = FSCMaterialBuilder::LoadMaster(*FSCMaterialBuilder::ParentPath(ESCMaster::Ground, ESCBlend::Opaque, true));
    const FMaterialParameterInfo ReliefParameter(TEXT("GroundRelief"));
    const FMaterialParameterInfo RockParameter(TEXT("GroundRockDetail"));
    UTexture* ReliefDefault = nullptr;
    UTexture* RockDefault = nullptr;
    if (!Parent || !Parent->IsTwoSided() ||
        !Parent->GetTextureParameterValue(ReliefParameter, ReliefDefault) || !Cast<UVolumeTexture>(ReliefDefault) ||
        !Parent->GetTextureParameterValue(RockParameter, RockDefault) || !Cast<UTexture2D>(RockDefault))
    {
        Error = TEXT("regenerate M_SC_Ground and its two-sided instance");
        return false;
    }
    const FSCFolderPackageSource Source(Folder);
    FSCBuiltGroundArrays GroundArrays;
    if (!SCGroundArrays::Build(Source, Desc.GroundLayers, nullptr, Root / TEXT("Layers"), GroundArrays, Error))
        return false;
    if (!Save(*GroundArrays.Color, Error) || !Save(*GroundArrays.Normal, Error) || !Save(*GroundArrays.SmoothHeight, Error))
        return false;

    auto* BodyColour = OrbitArray(TEXT("T_PlanetOrbitColour"), Albedo, Edge, true, KeyHex, Error);
    auto* BodyNormal = BodyColour ? OrbitArray(TEXT("T_PlanetOrbitNormal"), Normal, Edge, false, KeyHex, Error) : nullptr;
    if (!BodyNormal) return false;
    auto* Relief = PrepareMidRelief(Error);
    if (!Relief) return false;
    const int32 RockSlice = Desc.GroundLayers.IndexOfByPredicate([](const FSCGroundLayerDesc& Layer) { return Layer.bRock; });
    auto* RockDetail = PrepareRockDetail(GroundArrays, RockSlice, Error);
    if (!RockDetail) return false;

    auto* Material = Asset<UMaterialInstanceConstant>(TEXT("MI_SC_PlanetGround"));
    auto& Edit = Material->GetPartial<FMaterialInstanceConstantBuildData>();
    Edit.SetParentEditorOnly(Parent);
    Material->GetPartial<FMaterialInstanceBuildData>().SetStaticSwitchParameterValueEditorOnly(FMaterialParameterInfo(TEXT("PlanetGround")), true);
    const auto Scalar = [&Edit](FName Name, float Value) { Edit.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Name), Value); };
    for (const auto& Pair : Desc.Scalars) Scalar(Pair.Key, Pair.Value);
    for (const auto& Pair : Desc.Vectors) Edit.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(Pair.Key), Pair.Value);
    GroundArrays.ApplyToConstant(Edit);
    Edit.SetTextureParameterValueEditorOnly(ReliefParameter, Relief);
    Edit.SetTextureParameterValueEditorOnly(RockParameter, RockDetail);
    Scalar(TEXT("GroundWrapM"), float(SCTerrainTile::PeriodMm) / 1000.f);
    Scalar(TEXT("GroundMacroM"), 208.f);
    Scalar(TEXT("CoreHalfM"), 0.f);
    StampPrepVersion(*Material);
    Material->PostEditChange();
    if (!Save(*Material, Error)) return false;

    auto* Body = Asset<UMaterialInstanceConstant>(TEXT("MI_SC_PlanetGroundBody"));
    auto& BodyEdit = Body->GetPartial<FMaterialInstanceConstantBuildData>();
    BodyEdit.SetParentEditorOnly(Material);
    Body->GetPartial<FMaterialInstanceBuildData>().SetStaticSwitchParameterValueEditorOnly(FMaterialParameterInfo(TEXT("PlanetBody")), true);
    BodyEdit.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("BodyFadeStartM")), 150000.f * 1024.f / Edge);
    BodyEdit.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("BodyFadeEndM")), 300000.f * 1024.f / Edge);
    BodyEdit.SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("BodyAlbedo")), BodyColour);
    BodyEdit.SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("BodyNormal")), BodyNormal);
    StampPrepVersion(*Body);
    Body->PostEditChange();
    return Save(*Body, Error);
}
}

USCPreparePlanetGroundCommandlet::USCPreparePlanetGroundCommandlet()
{
    IsClient = IsServer = false;
    IsEditor = LogToConsole = true;
}

int32 USCPreparePlanetGroundCommandlet::Main(const FString& Params)
{
    FString Kit, Orbit, Error;
    if (!FParse::Value(*Params, TEXT("Kit="), Kit) || !FParse::Value(*Params, TEXT("Orbit="), Orbit))
        Error = TEXT("use -run=SCPreparePlanetGround -Kit=<kit directory> -Orbit=<ground_maps directory>");
    else if (Prepare(FPaths::ConvertRelativePathToFull(Kit), FPaths::ConvertRelativePathToFull(Orbit), Error))
    {
        UE_LOGF(LogSCPlanetPrep, Display, "SC_PLANET_GROUND_OK %ls", *Root);
        return 0;
    }
    UE_LOGF(LogSCPlanetPrep, Error, "%ls", *Error);
    return 1;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetMidReliefTest, "UnrealCitizen.Prepare.PlanetGround.MidRelief",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPlanetMidReliefTest::RunTest(const FString&)
{
    const TArray<FColor> Pixels = BakeMidRelief();
    FVector4d Sum(0.0, 0.0, 0.0, 0.0);
    int32 Min = 255, Max = 0;
    for (FColor Pixel : Pixels)
    {
        Sum += FVector4d(Pixel.R, Pixel.G, Pixel.B, Pixel.A);
        Min = FMath::Min(Min, int32(Pixel.A));
        Max = FMath::Max(Max, int32(Pixel.A));
    }
    const FVector4d Mean = Sum * (2.0 / (255.0 * Pixels.Num()));
    TestTrue(TEXT("signed relief and its gradients average to zero"),
             FMath::Abs(Mean.X - 1.0) < .003 && FMath::Abs(Mean.Y - 1.0) < .003 &&
             FMath::Abs(Mean.Z - 1.0) < .003 && FMath::Abs(Mean.W - 1.0) < .003);
    TestTrue(TEXT("bake keeps distinct cracks and crowns"), Max - Min > 100);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlanetGroundKitVersionTest, "UnrealCitizen.Prepare.PlanetGround.KitVersion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPlanetGroundKitVersionTest::RunTest(const FString&)
{
    const FString TempDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("PlanetGroundKitVersionTest"));
    if (!TestTrue(TEXT("temporary kit directory"), IFileManager::Get().MakeDirectory(*TempDir, true))) return false;
    struct FDirGuard { FString Path; ~FDirGuard() { IFileManager::Get().DeleteDirectory(*Path, false, true); } } Cleanup{TempDir};
    const FString KitPath = TempDir / TEXT("kit.json");
    static constexpr TCHAR Fixture[] = TEXT(R"({"version":%d,"ground":[
        {"use":"%ls","surface":"sand","color":"sand.dds","normal":"sand_n.dds","smoothness":"sand_s.dds","height":"sand_h.dds"},
        {"use":"soil","color":"soil.dds","normal":"soil_n.dds","smoothness":"soil_s.dds","height":"soil_h.dds"},
        {"use":"scree","color":"scree.dds","normal":"scree_n.dds","smoothness":"scree_s.dds","height":"scree_h.dds"},
        {"use":"bedrock","color":"rock.dds","normal":"rock_n.dds","smoothness":"rock_s.dds","height":"rock_h.dds"}]})");
    FSCMaterialDesc Desc;
    FString Error;
    if (!TestTrue(TEXT("write point kit"), FFileHelper::SaveStringToFile(FString::Printf(Fixture, 1, TEXT("sand")), *KitPath))) return false;
    TestTrue(TEXT("point kit accepted"), ReadLayers(TempDir, Desc, Error));
    if (!TestTrue(TEXT("write whole-body kit"), FFileHelper::SaveStringToFile(FString::Printf(Fixture, 2, TEXT("soil")), *KitPath))) return false;
    Error.Reset();
    TestFalse(TEXT("whole-body kit refused before selecting sand as soil"), ReadLayers(TempDir, Desc, Error));
    TestTrue(TEXT("names the supported version in one line"), Error.Contains(TEXT("version 1")) && !Error.Contains(TEXT("\n")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCOrbitArrayCompressionTest, "UnrealCitizen.Prepare.PlanetGround.OrbitCompression",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCOrbitArrayCompressionTest::RunTest(const FString&)
{
    constexpr int32 Edge = 4;
    const FString SampleKey = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    TArray64<uint8> Pixels;
    Pixels.Init(128, Edge * Edge * 6 * 4);
    auto* Colour = NewObject<UTexture2DArray>();
    auto* Normal = NewObject<UTexture2DArray>();
    ConfigureOrbitArray(*Colour, Pixels, Edge, true, SampleKey);
    ConfigureOrbitArray(*Normal, Pixels, Edge, false, SampleKey);
    TestEqual(TEXT("orbit colour compression"), Colour->CompressionSettings.GetValue(), TC_BC7);
    TestEqual(TEXT("orbit normal compression"), Normal->CompressionSettings.GetValue(), TC_BC7);
    TestEqual(TEXT("orbit colour mip filter"), Colour->GetPartial<FTextureBuildData>().MipGenSettings.GetValue(), TMGS_SimpleAverage);
    TestEqual(TEXT("orbit normal mip filter"), Normal->GetPartial<FTextureBuildData>().MipGenSettings.GetValue(), TMGS_SimpleAverage);
    TestTrue(TEXT("orbit colour mip chain stays resident"), Colour->NeverStream);
    TestTrue(TEXT("orbit normal mip chain stays resident"), Normal->NeverStream);
    TestTrue(TEXT("orbit colour is sRGB"), Colour->SRGB);
    TestFalse(TEXT("orbit normals are linear"), Normal->SRGB);
    const auto* ColourKey = Cast<UUCPlanetOrbitKey>(Colour->GetAssetUserDataOfClass(UUCPlanetOrbitKey::StaticClass()));
    const auto* NormalKey = Cast<UUCPlanetOrbitKey>(Normal->GetAssetUserDataOfClass(UUCPlanetOrbitKey::StaticClass()));
    TestTrue(TEXT("orbit colour carries key user data"), ColourKey && ColourKey->DigestHex == SampleKey);
    TestTrue(TEXT("orbit normal carries key user data"), NormalKey && NormalKey->DigestHex == SampleKey);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPreparePlanetGroundKeyTest, "UnrealCitizen.Planet.PrepareGroundKey",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCPreparePlanetGroundKeyTest::RunTest(const FString&)
{
    const FString TempDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("PlanetPrepKeyTest"));
    IFileManager::Get().DeleteDirectory(*TempDir, false, true);
    IFileManager::Get().MakeDirectory(*TempDir, true);
    struct FDirGuard { FString Path; ~FDirGuard() { IFileManager::Get().DeleteDirectory(*Path, false, true); } } Cleanup{TempDir};

    // Missing key.txt must be refused in one line.
    FString KeyHex, Error;
    TestFalse(TEXT("missing key.txt refused"), ReadOrbitKey(TempDir, KeyHex, Error));
    TestTrue(TEXT("missing key error is one line"), !Error.IsEmpty() && !Error.Contains(TEXT("\n")));

    // Malformed key.txt must be refused in one line.
    FFileHelper::SaveStringToFile(TEXT("not-a-64-hex-digest\n"), *(TempDir / TEXT("key.txt")));
    Error.Empty();
    TestFalse(TEXT("malformed key.txt refused"), ReadOrbitKey(TempDir, KeyHex, Error));
    TestTrue(TEXT("malformed key error is one line"), !Error.IsEmpty() && !Error.Contains(TEXT("\n")));

    // Valid uppercase 64-hex key.txt is accepted, canonicalized to lowercase, and persisted via ConfigureOrbitArray.
    const FString UpperKey = TEXT("ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789");
    FFileHelper::SaveStringToFile(UpperKey + TEXT("\r\n"), *(TempDir / TEXT("key.txt")));
    Error.Empty();
    TestTrue(TEXT("valid key.txt accepted"), ReadOrbitKey(TempDir, KeyHex, Error));
    TestEqual(TEXT("key canonicalized to lowercase"), KeyHex, UpperKey.ToLower());

    TArray64<uint8> Pixels;
    Pixels.Init(128, 4 * 4 * 6 * 4);
    auto* Tex = NewObject<UTexture2DArray>();
    ConfigureOrbitArray(*Tex, Pixels, 4, false, KeyHex);
    const auto* Stored = Cast<UUCPlanetOrbitKey>(Tex->GetAssetUserDataOfClass(UUCPlanetOrbitKey::StaticClass()));
    TestTrue(TEXT("stored user data matches parsed key"), Stored && Stored->DigestHex == KeyHex);
    return !HasAnyErrors();
}
#endif
