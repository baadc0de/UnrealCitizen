// Import one generated patch from an archive kit, or reopen its processed cache entry.
#include "SCBiomePatchImport.h"
#include "SCBridgeClient.h" // scbridge.h: sc_biome_patch_version
#include "SCGroundArrays.h"
#include "SCImportJob.h"
#include "SCPlantWind.h"
#include "SCPlayerKit.h"
#include "SCProcessedCache.h"
#include "SCTerrainLayerAtlas.h"
#include "SCTerrainTile.h"
#include "SCTextureImporter.h"
#include "SCVehicle.h"
#include "Async/ParallelFor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2DArray.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "StaticMeshAttributes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "SCBridgeClient.h"
#include "Engine/GameInstance.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SCOutdoors.h"
#include "SCViewerSubsystem.h"
#include "SCViewerSettings.h"

class FSCBiomePatchTeardownTest;
class FSCBiomePatchCancelTest;
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCBiomePatch, Log, All);

namespace
{
#if WITH_DEV_AUTOMATION_TESTS
bool bFailNextBiomeForTest = false;
TSharedRef<ISCArchive, ESPMode::ThreadSafe> MakeBiomeFailureFixture();
FAutoConsoleCommand FailNextBiomeCommand(TEXT("sc.Test.FailNextBiome"), TEXT("Use the archive failure fixture for the next biome request"),
    FConsoleCommandDelegate::CreateLambda([] { bFailNextBiomeForTest = true; }));
#endif

constexpr int32 InstanceBytes = 32;
constexpr uint16 ContactFlag = 1, CoverFlag = 2, RockFlag = 4;
constexpr int32 DistantCrownGroup = 8;
constexpr int32 GroundCentreStepMm = 1280;
constexpr double TickBudget = 0.008;

void SetUpBiomeTile(UStaticMeshComponent& Component, UMaterialInterface* Material, bool bNear)
{
    SCTerrainTile::SetUp(Component, Material);
    // Ridges must keep casting beyond the camera's near shadow range.
    Component.SetCastFarShadow(true);
    if (bNear) Component.SetCollisionProfileName(TEXT("BlockAll"));
}

bool ReadJson(const FSCPackageSource& Source, const TCHAR* Name, FString& Text, TSharedPtr<FJsonObject>& Object, FString& Error)
{
    TArray<uint8> Bytes;
    if (!Source.ReadBytes(Name, Bytes, Error)) return false;
    FUTF8ToTCHAR Value(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
    Text = FString::ConstructFromPtrSize(Value.Get(), Value.Length());
    if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object) && Object) return true;
    Error = FString(Name) + TEXT(": invalid JSON");
    return false;
}

struct FGrid
{
    int32 Posts = 0, StepMm = 0, Quads = 0;
    TArray<int32> Heights;
    TArray<uint8> Weights, Cover, Canopy;

    int32 HalfMm() const { return (Posts - 1) / 2 * StepMm; }
    int32 Along() const { return (Posts - 1) / Quads; }
    int32 Coordinate(int32 Post) const { return Post * StepMm - HalfMm(); }

    bool ReadSpec(const FJsonObject& Manifest, const TCHAR* Name, FString& Error)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        if (!Manifest.TryGetObjectField(Name, Object) || !(*Object)->TryGetNumberField(TEXT("posts"), Posts) ||
            !(*Object)->TryGetNumberField(TEXT("step_mm"), StepMm) || !(*Object)->TryGetNumberField(TEXT("tile_quads"), Quads) ||
            Posts < 3 || Posts > 2049 || Posts % 2 == 0 || Quads < 1 || Quads > 128 || (Posts - 1) % Quads ||
            StepMm < 1 || int64(Posts - 1) * StepMm > 32'000'000)
        {
            Error = FString(TEXT("invalid terrain grid ")) + Name;
            return false;
        }
        return true;
    }

    bool Load(const FSCPackageSource& Source, const TCHAR* Name, FString& Error)
    {
        auto Load = [&](const TCHAR* Kind, TArray<uint8>& Bytes, int32 BytesPerPost) {
            const FString Path = FString::Printf(TEXT("%ls_%ls.bin"), Kind, Name);
            if (!Source.ReadBytes(Path, Bytes, Error)) return false;
            if (Bytes.Num() == Posts * Posts * BytesPerPost) return true;
            Error = Path + TEXT(": unexpected size");
            return false;
        };
        TArray<uint8> HeightBytes;
        if (!Load(TEXT("height"), HeightBytes, 4) || !Load(TEXT("ground"), Weights, 4) || !Load(TEXT("cover"), Cover, 2)) return false;
        const FString CanopyPath = FString::Printf(TEXT("canopy_%ls.bin"), Name);
        if (Source.Exists(CanopyPath) && !Load(TEXT("canopy"), Canopy, 1)) return false;
        Heights.SetNumUninitialized(Posts * Posts);
        FMemory::Memcpy(Heights.GetData(), HeightBytes.GetData(), HeightBytes.Num());
        return true;
    }

    double HeightOnSurface(int32 Xmm, int32 Ymm) const
    {
        const double X = double(Xmm + HalfMm()) / StepMm, Y = double(Ymm + HalfMm()) / StepMm;
        const int32 Ix = FMath::Clamp(FMath::FloorToInt32(X), 0, Posts - 2);
        const int32 Iy = FMath::Clamp(FMath::FloorToInt32(Y), 0, Posts - 2);
        const double U = X - Ix, V = Y - Iy;
        const int32 At = Iy * Posts + Ix;
        const double A = Heights[At], C = Heights[At + Posts + 1];
        const double B = Heights[At + (U >= V ? 1 : Posts)];
        return A + FMath::Max(U, V) * (B - A) + FMath::Min(U, V) * (C - B);
    }

    FSCTerrainTile Tile(int32 X, int32 Y, const FGrid* Outside) const
    {
        FSCTerrainTile Out;
        Out.Quads = Quads;
        Out.StepMm = StepMm;
        Out.bUV0FromCentre = true;
        const FIntPoint Low(X * Quads, Y * Quads);
        Out.CentreMm = {Coordinate(Low.X) + Quads * StepMm / 2, Coordinate(Low.Y) + Quads * StepMm / 2,
            FMath::RoundToInt32(double(Heights[(Low.Y + Quads / 2) * Posts + Low.X + Quads / 2]) / GroundCentreStepMm) * GroundCentreStepMm};
        const int32 Side = Out.Stride();
        Out.Heights.Reserve(Side * Side);
        Out.Weights.Reserve(Side * Side);
        Out.Cover.Reserve(Side * Side);
        Out.Climate.Reserve(Side * Side);
        for (int32 Py = Low.Y - 1; Py <= Low.Y + Quads + 1; ++Py)
            for (int32 Px = Low.X - 1; Px <= Low.X + Quads + 1; ++Px)
            {
                const int32 Cx = FMath::Clamp(Px, 0, Posts - 1), Cy = FMath::Clamp(Py, 0, Posts - 1);
                const int32 At = Cy * Posts + Cx;
                Out.Heights.Add(Cx == Px && Cy == Py ? Heights[At] : FMath::RoundToInt32(
                    (Outside ? *Outside : *this).HeightOnSurface(Coordinate(Px), Coordinate(Py))));
                Out.Weights.Emplace(Weights[4 * At], Weights[4 * At + 1], Weights[4 * At + 2], Weights[4 * At + 3]);
                Out.Cover.Emplace(Cover[2 * At] / 255.f, Cover[2 * At + 1] / 255.f);
                Out.Climate.Emplace(Canopy.IsEmpty() ? 0.f : Canopy[At] / 255.f, 0.f);
            }
        return Out;
    }
};

// Filter the common canopy lattice before resampling it into the ring's material UVs.
TArray<float> SmoothCanopy(const FGrid& Grid)
{
    TArray<float> Horizontal, Smooth;
    Horizontal.SetNumUninitialized(Grid.Canopy.Num());
    Smooth.SetNumUninitialized(Grid.Canopy.Num());
    constexpr int32 Weights[] = {1, 8, 28, 56, 70, 56, 28, 8, 1};
    for (int32 Y = 0; Y < Grid.Posts; ++Y)
        for (int32 X = 0; X < Grid.Posts; ++X)
        {
            float Value = 0.f;
            for (int32 I = 0; I < UE_ARRAY_COUNT(Weights); ++I)
                Value += Weights[I] * Grid.Canopy[Y * Grid.Posts + FMath::Clamp(X + I - 4, 0, Grid.Posts - 1)];
            Horizontal[Y * Grid.Posts + X] = Value / 256.f;
        }
    for (int32 Y = 0; Y < Grid.Posts; ++Y)
        for (int32 X = 0; X < Grid.Posts; ++X)
        {
            float Value = 0.f;
            for (int32 I = 0; I < UE_ARRAY_COUNT(Weights); ++I)
                Value += Weights[I] * Horizontal[FMath::Clamp(Y + I - 4, 0, Grid.Posts - 1) * Grid.Posts + X];
            Smooth[Y * Grid.Posts + X] = Value / 256.f;
        }
    return Smooth;
}

bool ReadCrownPixels(const FSCPackageSource& Source, const FSCTextureKey& Key, int32 MaxSide,
    TArray<FColor>& Pixels, FIntPoint& Extent, bool& bSRGB)
{
    TArray<uint8> DDS;
    FString Error;
    sc_dds_info Info{};
    if (!Source.ReadBytes(Key.Path, DDS, Error) || sc_dds_prepare(DDS.GetData(), DDS.Num(), false, &Info) != SC_STATUS_OK)
        return false;
    const uint8 Format = FSCTextureImporter::PixelFormatOf(Info.dxgi_format, bSRGB);
    if (Format == PF_Unknown) return false;
    int64 Offset = Info.data_offset;
    for (uint32 Mip = 0; Mip < Info.mip_count; ++Mip)
    {
        Extent = {int32(FMath::Max(1u, Info.width >> Mip)), int32(FMath::Max(1u, Info.height >> Mip))};
        const int64 Size = GPixelFormats[Format].Get2DTextureMipSizeInBytes(Info.width, Info.height, Mip);
        if (Extent.GetMax() <= MaxSide)
        {
            Pixels.SetNumUninitialized(Extent.X * Extent.Y);
            return sc_texels_decode_bgra8(DDS.GetData() + Offset, Size, Info.dxgi_format, Extent.X, Extent.Y,
                reinterpret_cast<uint8*>(Pixels.GetData()), Pixels.Num() * sizeof(FColor)) == SC_STATUS_OK;
        }
        Offset += Size;
    }
    return false;
}

FLinearColor CrownColour(const FSCPackageSource& Source, FName Material, float Health, float Season)
{
    FString Text, Error;
    TSharedPtr<FJsonObject> Sidecar;
    const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
    if (!ReadJson(Source, *Material.ToString(), Text, Sidecar, Error)
        || !Sidecar->TryGetArrayField(TEXT("submaterials"), Slots)) return FLinearColor::Black;
    for (const auto& Entry : *Slots)
    {
        const auto Slot = Entry->AsObject();
        FString Family;
        if (!Slot || !Slot->TryGetStringField(TEXT("shader_family"), Family) || Family != TEXT("Vegetation")) continue;
        FSCSubmaterial Sub;
        Sub.ShaderFamily = Family;
        const auto Writer = TJsonWriterFactory<>::Create(&Sub.Json);
        FJsonSerializer::Serialize(Slot.ToSharedRef(), Writer);
        const FSCMaterialDesc Desc = FSCMaterialBuilder::Describe(Sub, nullptr);
        const auto* TableKey = Desc.Textures.Find(TEXT("DiffuseMap"));
        const auto* IndexKey = Desc.Textures.Find(TEXT("ColorIndexMap"));
        if (!TableKey || !IndexKey || Desc.bHidden || Desc.Scalars.FindRef(TEXT("UseColorLookup")) <= 0.f) continue;
        TArray<FColor> Table, Indices;
        FIntPoint Extent, IndexExtent;
        bool bSRGB, bIndexSRGB;
        if (!ReadCrownPixels(Source, *TableKey, 512, Table, Extent, bSRGB) || Extent.Y < 2
            || !ReadCrownPixels(Source, *IndexKey, 256, Indices, IndexExtent, bIndexSRGB)) continue;
        // The foliage material uses the index map's G for the row, B for brightness and A for coverage.
        const int32 Column = FMath::Clamp(FMath::FloorToInt(Season * Extent.X), 0, Extent.X - 1);
        const int32 Half = Extent.Y / 2;
        const float Cutoff = Desc.Scalars.FindRef(TEXT("AlphaTest")) * 255.f;
        const auto Linear = [bSRGB](FColor C) { return bSRGB ? FLinearColor(C) : C.ReinterpretAsLinear(); };
        FLinearColor Sum(0, 0, 0);
        int32 Count = 0;
        for (const FColor Index : Indices)
        {
            if (Index.A <= Cutoff) continue;
            const int32 Y = FMath::Min(Index.G * Half / 255, Half - 1);
            const FLinearColor Healthy = Linear(Table[Y * Extent.X + Column]);
            const FLinearColor Dying = Linear(Table[(Y + Half) * Extent.X + Column]);
            Sum += FMath::Lerp(Dying, Healthy, Health) * (Index.B / 255.f);
            ++Count;
        }
        if (Count) return (Sum / Count) * Desc.Vectors.FindRef(TEXT("DiffuseColor"));
    }
    return FLinearColor::Black;
}

struct FPartsKey
{
    FName Mesh, Material;
    bool operator==(const FPartsKey&) const = default;
    friend uint32 GetTypeHash(const FPartsKey& Key) { return HashCombine(GetTypeHash(Key.Mesh), GetTypeHash(Key.Material)); }
};

struct FScatter
{
    TArray<FTransform> Transforms;
    TArray<float> CustomData;
    TArray<FTransform> Blockers;
};

struct FKitMesh
{
    FPartsKey Parts;
    float BaseCm = 0, InvHeightCm = 0;
    double HeightMm = 0;
    TSharedPtr<FJsonObject> Record;

    UStaticMesh* BuildContact(UObject* Outer, FString& Error) const
    {
        Error = TEXT("invalid biome contact mesh");
        const TArray<TSharedPtr<FJsonValue>> *Points = nullptr, *Triangles = nullptr;
        // Bound the collision cooker input before allocating any mesh storage.
        constexpr int32 MaxPoints = 1 << 18, MaxTriangles = 1 << 20;
        if (!Record->TryGetArrayField(TEXT("points_mm"), Points) || !Record->TryGetArrayField(TEXT("triangles"), Triangles)
            || Points->IsEmpty() || Points->Num() > MaxPoints || Triangles->IsEmpty() || Triangles->Num() > MaxTriangles) return nullptr;
        FSCDerivedMesh Data;
        Data.bEnableNanite = false;
        Data.bHasGeometry = true;
        FStaticMeshAttributes Attr(Data.Description);
        Attr.Register();
        Attr.GetVertexInstanceUVs().SetNumChannels(1);
        const FPolygonGroupID Slot = Data.Description.CreatePolygonGroup();
        Attr.GetPolygonGroupMaterialSlotNames()[Slot] = TEXT("Slot_0");
        Data.MaterialNames.Add(TEXT("Collision"));
        TArray<FVertexInstanceID> Corners;
        Corners.Reserve(Points->Num());
        for (const auto& Point : *Points)
        {
            const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
            FVector P;
            if (!Point->TryGetArray(Row) || Row->Num() != 3 || !(*Row)[0]->TryGetNumber(P.X)
                || !(*Row)[1]->TryGetNumber(P.Y) || !(*Row)[2]->TryGetNumber(P.Z) || P.ContainsNaN()) return nullptr;
            const FVector Cm = P / 10.;
            if (Cm.GetAbsMax() > MAX_flt) return nullptr;
            const FVector3f Position(Cm);
            if (Position.ContainsNaN()) return nullptr;
            const auto Vertex = Data.Description.CreateVertex();
            Attr.GetVertexPositions()[Vertex] = Position;
            const auto Corner = Data.Description.CreateVertexInstance(Vertex);
            Attr.GetVertexInstanceNormals()[Corner] = FVector3f::UpVector;
            Attr.GetVertexInstanceTangents()[Corner] = FVector3f::ForwardVector;
            Attr.GetVertexInstanceBinormalSigns()[Corner] = 1.f;
            Corners.Add(Corner);
        }
        for (const auto& Triangle : *Triangles)
        {
            const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
            int32 A, B, C;
            if (!Triangle->TryGetArray(Row) || Row->Num() != 3 || !(*Row)[0]->TryGetNumber(A)
                || !(*Row)[1]->TryGetNumber(B) || !(*Row)[2]->TryGetNumber(C) || A == B || A == C || B == C
                || !Corners.IsValidIndex(A) || !Corners.IsValidIndex(B) || !Corners.IsValidIndex(C)) return nullptr;
            // The kit uses the rules pack face winding.
            Data.Description.CreateTriangle(Slot, {Corners[A], Corners[C], Corners[B]});
        }
        FSCMeshBuildStats Stats;
        Error.Reset();
        if (!FSCMeshes::DeriveCollision(Data, Error)) return nullptr;
        return FSCMeshes::Instantiate(Data, Outer, NAME_None, true, nullptr, Stats, Error, /*bCoarseProxy*/ true);
    }
};

struct FPreparedTile
{
    FSCTerrainTile Tile;
    FSCDerivedMesh Geometry;
    FString Error;
    bool bNear = false;
};

struct FBuild
{
    static constexpr const TCHAR* GridNames[] = {TEXT("core"), TEXT("ring"), TEXT("far")};
    TSharedPtr<FSCTarPackageSource> Source;
    FSCPackageBytes UncachedTar;
    FSCMaterialDesc Ground;
    SCGroundArrays::FRuntimeData Arrays;
    bool bHasCrownColour = false;
    FLinearColor MeanCrown = FLinearColor::Black;
    FGrid Grids[3];
    TArray<FIntVector> Tiles;
    TArray<FKitMesh> Meshes;
    TBitArray<> Living;
    TMap<FIntPoint, FScatter> Scatter;
    FString Scene, Error;
    bool bCacheHit = false;
    int32 Instances = 0;
    int64 TarBytes = 0;
    double ScatterMs = 0, ArraysMs = 0;
    std::atomic<int32> TilesPrepared{0};

    bool ReadGridSpecs(const FJsonObject& Valley, int32& TileCount)
    {
        int64 Total = 0;
        for (int32 I = 0; I < UE_ARRAY_COUNT(GridNames); ++I)
        {
            FGrid& Grid = Grids[I];
            if (!Grid.ReadSpec(Valley, GridNames[I], Error)) return false;
            const int32 Inside = I > 0 ? Grids[I - 1].HalfMm() : 0;
            const int32 Span = Grid.Quads * Grid.StepMm;
            if (Inside >= Grid.HalfMm() || (Grid.HalfMm() - Inside) % Span != 0)
            {
                Error = TEXT("terrain grids do not share tile edges");
                return false;
            }
            const int64 Along = Grid.Along(), InnerAlong = 2 * Inside / Span;
            Total += Along * Along - InnerAlong * InnerAlong;
        }
        if (Total > FSCTerrainLayerAtlas::MaxTiles)
        {
            Error = TEXT("biome terrain exceeds the atlas tile limit");
            return false;
        }
        TileCount = int32(Total);
        return true;
    }

    TArray<FPreparedTile> PrepareTiles(const FSCExportProgress& Progress)
    {
        TArray<FPreparedTile> Result;
        Result.SetNum(Tiles.Num());
        ParallelFor(Tiles.Num(), [&](int32 Index) {
            if (Progress.IsCancelRequested()) return;
            const FIntVector& Key = Tiles[Index];
            FPreparedTile& Out = Result[Index];
            Out.bNear = Key.Z < 2;
            Out.Tile = Grids[Key.Z].Tile(Key.X, Key.Y, Out.bNear ? &Grids[Key.Z + 1] : nullptr);
            if (!SCTerrainTile::Describe(Out.Tile, Out.Geometry, Out.Error) ||
                (Out.bNear && !FSCMeshes::DeriveCollision(Out.Geometry, Out.Error)))
                if (Out.Error.IsEmpty()) Out.Error = TEXT("could not prepare terrain tile");
            ++TilesPrepared;
        });
        return Result;
    }

    void FilterCanopy()
    {
        auto& Far = Grids[2];
        if (Far.Canopy.IsEmpty()) return;
        const TArray<float> Smooth = SmoothCanopy(Far);
        for (int32 I = 0; I < Far.Canopy.Num(); ++I)
            Far.Canopy[I] = FMath::RoundToInt(Smooth[I]);
        auto& Ring = Grids[1];
        Ring.Canopy.SetNumUninitialized(Ring.Posts * Ring.Posts);
        for (int32 Y = 0; Y < Ring.Posts; ++Y)
            for (int32 X = 0; X < Ring.Posts; ++X)
            {
                const double U = double(Ring.Coordinate(X) + Far.HalfMm()) / Far.StepMm;
                const double V = double(Ring.Coordinate(Y) + Far.HalfMm()) / Far.StepMm;
                const int32 Ix = FMath::FloorToInt(U), Iy = FMath::FloorToInt(V);
                const int32 At = Iy * Far.Posts + Ix;
                Ring.Canopy[Y * Ring.Posts + X] = FMath::RoundToInt(FMath::BiLerp(Smooth[At], Smooth[At + 1],
                    Smooth[At + Far.Posts], Smooth[At + Far.Posts + 1], U - Ix, V - Iy));
            }
    }

    void PrepareCrownColour(int32 StandingHeightMm)
    {
        struct FCrownShare { double Area = 0., Health = 0., Season = 0.; };
        TMap<FName, FCrownShare> Shares;
        const double ClearingCm = Grids[0].HalfMm() / 10.;
        for (const auto& [Key, Group] : Scatter)
        {
            const FKitMesh& Mesh = Meshes[Key.X];
            double Crown;
            if (Key.Y || !Living[Key.X] || Mesh.Parts.Material.IsNone()
                || !Mesh.Record->TryGetNumberField(TEXT("crown_mm"), Crown) || Crown <= StandingHeightMm) continue;
            auto& Share = Shares.FindOrAdd(Mesh.Parts.Material);
            for (int32 I = 0; I < Group.Transforms.Num(); ++I)
            {
                const FTransform& Transform = Group.Transforms[I];
                if (Transform.GetLocation().SizeSquared2D() <= FMath::Square(ClearingCm)) continue;
                const double Area = FMath::Square(Transform.GetScale3D().X * Crown);
                Share.Area += Area;
                Share.Health += Area * Group.CustomData[I * 4];
                Share.Season += Area * Group.CustomData[I * 4 + 1];
            }
        }
        Shares.KeySort(FNameLexicalLess());
        double Total = 0.;
        FLinearColor Sum(0, 0, 0);
        for (const auto& [Material, Share] : Shares)
        {
            if (Share.Area <= 0.) continue;
            const FLinearColor Colour = CrownColour(*Source, Material, Share.Health / Share.Area, Share.Season / Share.Area);
            if (Colour.GetLuminance() <= 0.f) continue;
            Total += Share.Area;
            Sum += Colour * Share.Area;
        }
        if (Total > 0.)
        {
            MeanCrown = Sum / Total;
            bHasCrownColour = true;
        }
    }

    bool Read(FSCPackageBytes Tar)
    {
        TarBytes = Tar.Num();
        Source = MakeShared<FSCTarPackageSource>(MoveTemp(Tar));
        if (!Source->IsValid()) { Error = Source->GetError(); return false; }
        Scene = FSCPlayerKit::FindRootScene(*Source);
        if (Scene.IsEmpty()) { Error = TEXT("biome has no root scene"); return false; }
        FString KitJson, ValleyJson;
        TSharedPtr<FJsonObject> Kit, Valley;
        if (!ReadJson(*Source, TEXT("kit.json"), KitJson, Kit, Error) ||
            !ReadJson(*Source, TEXT("valley.json"), ValleyJson, Valley, Error)) return false;
        int32 KitVersion = 0, ValleyVersion = 0;
        if (!Kit->TryGetNumberField(TEXT("version"), KitVersion) || KitVersion != 2 ||
            !Valley->TryGetNumberField(TEXT("version"), ValleyVersion) || ValleyVersion != 1)
        {
            Error = TEXT("unsupported biome patch format");
            return false;
        }
        int32 TileCount = 0;
        if (!ReadGridSpecs(*Valley, TileCount) ||
            !FSCMaterialBuilder::DescribeGround(KitJson, ValleyJson, Ground, Error)) return false;
        Tiles.Reserve(TileCount);
        for (int32 I = 0; I < UE_ARRAY_COUNT(GridNames); ++I)
        {
            FGrid& Grid = Grids[I];
            if (!Grid.Load(*Source, GridNames[I], Error)) return false;
            const int32 Inside = I > 0 ? Grids[I - 1].HalfMm() : 0;
            for (int32 Y = 0; Y < Grid.Along(); ++Y)
                for (int32 X = 0; X < Grid.Along(); ++X)
                    if (FMath::Max(FMath::Abs(Grid.Coordinate(X * Grid.Quads) + Grid.Quads * Grid.StepMm / 2),
                        FMath::Abs(Grid.Coordinate(Y * Grid.Quads) + Grid.Quads * Grid.StepMm / 2)) >= Inside)
                        Tiles.Emplace(X, Y, I);
        }
        const double ScatterStart = FPlatformTime::Seconds();
        if (!ReadScatter(*Kit)) return false;
        FilterCanopy();
        const double ArrayStart = FPlatformTime::Seconds();
        if (!SCGroundArrays::PrepareRuntime(*Source, Ground.GroundLayers, Arrays, Error)) return false;
        ScatterMs = (ArrayStart - ScatterStart) * 1000;
        ArraysMs = (FPlatformTime::Seconds() - ArrayStart) * 1000;
        return true;
    }

    bool ReadScatter(const FJsonObject& Kit)
    {
        const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr, *Species = nullptr;
        int32 StandingHeightMm = 0;
        Error = TEXT("invalid biome meshes or scatter records");
        if (!Kit.TryGetArrayField(TEXT("meshes"), Rows) || !Kit.TryGetArrayField(TEXT("species"), Species)
            || Rows->Num() > int32(MAX_uint16) + 1
            || !Kit.TryGetNumberField(TEXT("standing_height_mm"), StandingHeightMm) || StandingHeightMm <= 0) return false;
        for (const auto& Row : *Rows)
        {
            const auto Object = Row->AsObject();
            FString Mesh, Material;
            if (!Object || !Object->TryGetStringField(TEXT("glb"), Mesh) || Mesh.IsEmpty()) return false;
            Object->TryGetStringField(TEXT("material_sidecar"), Material);
            const TArray<TSharedPtr<FJsonValue>> *Min = nullptr, *Max = nullptr;
            double BaseMm = 0, TopMm = 0;
            if (!Object->TryGetArrayField(TEXT("min_mm"), Min) || !Object->TryGetArrayField(TEXT("max_mm"), Max) ||
                Min->Num() != 3 || Max->Num() != 3 || !(*Min)[2]->TryGetNumber(BaseMm) || !(*Max)[2]->TryGetNumber(TopMm)) return false;
            const double Height = TopMm - BaseMm;
            const float BaseCm = float(BaseMm / 10.), InvHeightCm = float(10. / FMath::Max(Height, 10.));
            if (!FMath::IsFinite(BaseCm) || !FMath::IsFinite(Height) || !FMath::IsFinite(InvHeightCm)) return false;
            Meshes.Add({{FName(*Mesh), FName(*Material)}, BaseCm, InvHeightCm, Height, Object});
        }
        Living.Init(false, Meshes.Num());
        for (const auto& Row : *Species)
        {
            const auto Object = Row->AsObject();
            const TArray<TSharedPtr<FJsonValue>>* Variants = nullptr;
            if (!Object || !Object->TryGetArrayField(TEXT("variants"), Variants)) return false;
            for (const auto& Variant : *Variants)
            {
                const auto Record = Variant->AsObject();
                int32 Mesh = INDEX_NONE, Tag = 1;
                bool bLitter = false;
                if (!Record || !Record->TryGetNumberField(TEXT("mesh"), Mesh) || !Meshes.IsValidIndex(Mesh)) return false;
                Record->TryGetNumberField(TEXT("biome_tag"), Tag);
                Record->TryGetBoolField(TEXT("litter"), bLitter);
                if (Tag != 0 && !bLitter) Living[Mesh] = true;
            }
        }
        if (!ReadScatterFile(TEXT("instances.bin"), StandingHeightMm, false)) return false;
        if (Source->Exists(TEXT("crowns.bin")) && !ReadScatterFile(TEXT("crowns.bin"), StandingHeightMm, true)) return false;
        if (!Grids[2].Canopy.IsEmpty()) PrepareCrownColour(StandingHeightMm);
        Error.Reset();
        return true;
    }

    bool ReadScatterFile(const TCHAR* Path, int32 StandingHeightMm, bool bDistantCrown)
    {
        TArray<uint8> Bytes;
        if (!Source->ReadBytes(Path, Bytes, Error)) return false;
        if (Bytes.Num() % InstanceBytes != 0) return false;
        FMemoryReader Reader(Bytes);
        for (; !Reader.AtEnd(); ++Instances)
        {
            uint16 Mesh = 0, Flags = 0, Scale = 0, PhaseX = 0, PhaseY = 0;
            uint8 Health = 0, Season = 0;
            int32 X = 0, Y = 0, Z = 0;
            int16 Qx = 0, Qy = 0, Qz = 0, Qw = 0;
            Reader << Mesh << Flags << X << Y << Z << Qx << Qy << Qz << Qw << Scale << Health << Season << PhaseX << PhaseY;
            if (!Meshes.IsValidIndex(Mesh) || Scale == 0) return false;
            const double Size = Scale / 10000.0;
            if (bDistantCrown && (Flags != 0 || !Living[Mesh] || Size * Meshes[Mesh].HeightMm < 6000.)) return false;
            FScatter& Group = Scatter.FindOrAdd({Mesh, bDistantCrown ? DistantCrownGroup : Flags & CoverFlag});
            const FTransform& Transform = Group.Transforms.Emplace_GetRef(FQuat(Qx, Qy, Qz, Qw).GetNormalized(), FVector(X, Y, Z) / 10., FVector(Size));
            if ((Flags & ContactFlag) && !(Flags & CoverFlag) && ((Flags & RockFlag) || Size * Meshes[Mesh].HeightMm >= StandingHeightMm))
                Group.Blockers.Add(Transform);
            const float Custom[] = {Health / 255.f, Season / 255.f, PhaseX / 65535.f, PhaseY / 65535.f};
            Group.CustomData.Append(Custom, UE_ARRAY_COUNT(Custom));
        }
        return true;
    }
};

/** The stored patch is read again only by a viewer whose library would make the same one. */
FString PatchVersion()
{
    char* Text = nullptr;
    FString Version;
    if (sc_biome_patch_version(&Text) == SC_STATUS_OK)
    {
        Version = UTF8_TO_TCHAR(Text);
        sc_free_string(Text);
    }
    return Version;
}
FString PatchCacheKey(const FString& ArchiveBuild, const FString& Version, const FString& KeyJson)
{
    return FSCProcessedCache::Key(TEXT("biome-kit-v2-patch-v1-lod2-cover-mask-contact|") + ArchiveBuild + TEXT("|") + Version, KeyJson);
}

class FPatch final : public ISCBiomePatch
{
public:
    FPatch(UWorld& InWorld, double InFloorZ, const FString& KeyJson, const FString& ArchiveBuild,
        TSharedRef<ISCArchive, ESPMode::ThreadSafe> Archive, TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> InCache)
        : World(&InWorld), FloorZ(InFloorZ), Cache(MoveTemp(InCache)), BuildId(ArchiveBuild)
    {
        StartTime = FPlatformTime::Seconds();
        CacheKey = PatchCacheKey(BuildId, PatchVersion(), KeyJson);
        Prepare = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Archive, KeyJson, Key = CacheKey, Cache = Cache, Progress = Progress]() -> TSharedPtr<FBuild> {
            auto Data = MakeShared<FBuild>();
            TArray<uint8> Bytes;
            Progress->Report("Reading cached biome", 0, 1);
            if (Cache && Cache->ReadBlob(Key, Bytes))
            {
                Data->bCacheHit = true;
                if (Data->Read(FSCPackageBytes(MoveTemp(Bytes))) || Progress->IsCancelRequested()) return Data;
                Data = MakeShared<FBuild>();
            }
            if (Progress->IsCancelRequested()) return Data;
            auto Export = Archive->ExportBiomePatch(KeyJson, Progress);
            const FSCExportResult& Result = Export.GetResult();
            if (!Result.bOK) { Data->Error = Result.Error.ToString(); return Data; }
            Progress->Report("Preparing terrain and ground textures", 1, 1);
            if (!Data->Read(Result.Tar))
            {
                if (Data->Error.IsEmpty()) Data->Error = TEXT("invalid biome patch");
            }
            else if (Cache && Cache->IsEnabled() && Result.Tar.Num() <= Cache->GetCapBytes() && Result.Tar.Num() < MAX_int32)
                Data->UncachedTar = Result.Tar;
            return Data;
        }, UE::Tasks::ETaskPriority::BackgroundNormal);
    }

    ~FPatch() override { Release(); }

    void Cancel() override
    {
        if (bDone) return;
        Progress->RequestCancel();
        if (Import && !Import->IsFinished()) Import->Cancel();
    }

    bool Tick() override
    {
        if (bDone) return true;
        if (Progress->IsCancelRequested())
        {
            if ((Prepare.IsValid() && !Prepare.IsCompleted()) || (PrepareTiles.IsValid() && !PrepareTiles.IsCompleted()) ||
                (SaveCache.IsValid() && !SaveCache.IsCompleted()) || (Import && Import->HasPendingWorkers()))
                return false;
            Release();
            Phase = TEXT("Cancelled");
            bDone = true;
            return true;
        }
        FString Error;
        if (!Step(Error))
        {
            if (Error.IsEmpty()) Error = TEXT("Could not place the biome");
            Release();
            UE_LOGF(LogSCBiomePatch, Warning, "BIOME failed: %ls", *Error);
            Phase = Error;
            bDone = true;
        }
        return bDone;
    }

    AActor* GetActor() const override { return bDone ? Place.Get() : nullptr; }
    int32 GetMeshBuilds() const { return MeshBuilds; }
    int32 GetCachedMeshes() const { return CachedMeshes; }
    float GetProgress() const override
    {
        if (bDone) return Place.IsValid() ? 1.f : 0.f;
        if (!Data) return 0.6f * Progress->GetFraction();
        if (Import) return 0.6f + 0.25f * Import->GetFraction();
        return 0.85f + 0.15f * float(TileIndex + GroupIndex) / FMath::Max(1, Data->Tiles.Num() + Groups.Num());
    }
    FString GetPhase() const override
    {
        if (bDone) return Phase;
        if (Progress->IsCancelRequested()) return TEXT("Cancelling");
        if (!Data) return Progress->GetPhase();
        if (Import) return Import->GetPhase();
        if (PrepareTiles.IsValid())
            return FString::Printf(TEXT("Preparing terrain tiles %d/%d"), Data->TilesPrepared.load(), Data->Tiles.Num());
        if (TileIndex < Data->Tiles.Num())
            return FString::Printf(TEXT("Placing terrain tile %d/%d"), TileIndex + 1, Data->Tiles.Num());
        if (GroupIndex < Groups.Num())
            return FString::Printf(TEXT("Placing plant and rock group %d/%d"), GroupIndex + 1, Groups.Num());
        return TEXT("Saving the processed cache");
    }

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class ::FSCBiomePatchTeardownTest;
    friend class ::FSCBiomePatchCancelTest;
    explicit FPatch(UWorld& InWorld) : World(&InWorld), FloorZ(0.) {}
#endif
    void Release()
    {
        Progress->RequestCancel();
        if (Import && !Import->IsFinished()) Import->Cancel();
        if (Prepare.IsValid()) Prepare.Wait();
        if (PrepareTiles.IsValid()) PrepareTiles.Wait();
        if (SaveCache.IsValid()) SaveCache.Wait();
        Prepare = {};
        PrepareTiles = {};
        SaveCache = {};
        Import.Reset();
        if (Cache) Cache->FinishBatch(CacheBatch, false);
        Atlas.Reset();
        Data.Reset();
        PreparedTiles.Empty();
        Parts.Empty();
        Groups.Empty();
        GroundMaterial.Reset();
        if (Place.IsValid() && World.IsValid() && !World->bIsTearingDown) Place->Destroy();
        Place.Reset();
    }

    bool Step(FString& Error)
    {
        if (!Data)
        {
            if (!Prepare.IsCompleted()) return true;
            Data = Prepare.GetResult();
            Prepare = {};
            if (!Data->Error.IsEmpty()) { Error = Data->Error; return false; }
            if (!World.IsValid() || !Data->Source) { Error = TEXT("biome preparation cancelled"); return false; }
            FSCImportOptions Options;
            Options.World = World.Get();
            Options.ScenePath = Data->Scene;
            Options.ActorTransform.SetTranslation(FVector(0, 0, FloorZ));
            Options.bPublish = Options.bReplacePrevious = Options.bBuildCollision = Options.bImportClips = false;
            Options.bBiomeKit = true;
            Options.ProcessedCache = Cache;
            Options.CacheArchiveBuild = BuildId;
            Import = MakeShared<FSCImportJob>(*Data->Source, Options, Data->Source, &CacheBatch);
            PrepareTiles = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Build = Data, Progress = Progress] {
                return Build->PrepareTiles(*Progress);
            }, UE::Tasks::ETaskPriority::BackgroundNormal);
        }
        if (Import)
        {
            const bool bFinished = Import->Tick(false, TickBudget);
            if (ASCVehicle* Actor = Import->GetSpawnedVehicle())
            {
                Actor->SetActorHiddenInGame(true);
                Actor->SetActorEnableCollision(false);
            }
            if (!bFinished) return true;
            Place = Import->GetResult().Vehicle;
            Error = Import->GetResult().Error;
            MeshBuilds = Import->GetResult().MeshBuilds;
            CachedMeshes = Import->GetResult().CachedMeshes;
            Import.Reset();
            if (!Place.IsValid()) return false;
            if (!SetUp(Error)) return false;
        }
        if (PrepareTiles.IsValid())
        {
            if (!PrepareTiles.IsCompleted()) return true;
            PreparedTiles = MoveTemp(PrepareTiles.GetResult());
            PrepareTiles = {};
        }
        const double Until = FPlatformTime::Seconds() + TickBudget;
        do
        {
            if (TileIndex < Data->Tiles.Num())
            {
                if (!PlaceTile(MoveTemp(PreparedTiles[TileIndex++]), Error)) return false;
            }
            else if (GroupIndex < Groups.Num())
            {
                if (!PlaceGroup(Groups[GroupIndex++], Error)) return false;
            }
            else
            {
                if (!Data->UncachedTar.IsEmpty())
                {
                    SaveCache = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, Tar = MoveTemp(Data->UncachedTar)] {
                        return !Progress->IsCancelRequested() &&
                            Cache->WriteBlob(CacheKey, MakeArrayView(Tar.GetData(), int32(Tar.Num())), &CacheBatch);
                    }, UE::Tasks::ETaskPriority::BackgroundNormal);
                    return true;
                }
                if (SaveCache.IsValid())
                {
                    if (!SaveCache.IsCompleted()) return true;
                    if (!SaveCache.GetResult())
                    {
                        Error = TEXT("Could not save the processed place");
                        return false;
                    }
                }
                if (Cache)
                {
                    const bool bPublish = Data->bCacheHit || SaveCache.IsValid();
                    Cache->FinishBatch(CacheBatch, bPublish);
                    if (bPublish) SaveCache = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Cache = Cache] { return Cache->Flush(); });
                }
                for (const auto& Pair : Parts)
                    for (auto* Original : Pair.Value) Original->DestroyComponent();
                bDone = true;
                Phase = TEXT("Ready");
                UE_LOGF(LogSCBiomePatch, Display,
                    "BIOME ready cached=%d seconds=%.3f tar_bytes=%lld tiles=%d groups=%d instances=%d scatter_ms=%.1f arrays=%dx%d arrays_ms=%.1f builds=%d mesh_hits=%d",
                    Data->bCacheHit, FPlatformTime::Seconds() - StartTime, Data->TarBytes, TileIndex, GroupIndex, Data->Instances,
                    Data->ScatterMs, Data->Arrays.Edge, Data->Arrays.Slices, Data->ArraysMs, MeshBuilds, CachedMeshes);
                Data.Reset();
                PreparedTiles.Reset();
                Parts.Reset();
                break;
            }
        } while (FPlatformTime::Seconds() < Until);
        return true;
    }

    bool SetUp(FString& Error)
    {
        TInlineComponentArray<UStaticMeshComponent*> Components(Place.Get());
        for (auto* Component : Components)
        {
            const auto& Tags = Component->ComponentTags;
            if (!Tags.IsEmpty() && Component->GetStaticMesh() && !Component->ComponentHasTag(TEXT("SCGameCollision")))
                Parts.FindOrAdd({Tags[0], Tags.IsValidIndex(1) ? Tags[1] : NAME_None}).Add(Component);
        }
        Data->Scatter.GetKeys(Groups);
        Groups.Sort([](const FIntPoint& A, const FIntPoint& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; });
        TArray<FString> Warnings;
        GroundMaterial = FSCMaterialBuilder::Create(Data->Ground, {}, Place.Get(), Warnings);
        const int32 MaxQuads = FMath::Max3(Data->Grids[0].Quads, Data->Grids[1].Quads, Data->Grids[2].Quads);
        if (!GroundMaterial.IsValid() || !Atlas.Init(MaxQuads + 1, Data->Tiles.Num(), 0, Place.Get()))
        {
            Error = TEXT("could not create the biome ground material");
            return false;
        }
        const auto Arrays = SCGroundArrays::InstallRuntime(Data->Arrays, *Place.Get());
        Arrays.ApplyToDynamic(*GroundMaterial.Get());
        if (Arrays.Normal)
        {
            // Reuse the kit normals at a broader scale. The material takes one medium-distance sample.
            GroundMaterial->SetTextureParameterValue(TEXT("GroundMediumNormalArray"), Arrays.Normal);
            auto Flags = FLinearColor(0, 0, 0, 0);
            for (int32 I = 0; I < Data->Ground.GroundLayers.Num(); ++I)
            {
                Flags.Component(I % 4) = float((I << 1) | int32(Data->Ground.GroundLayers[I].bRock));
                if (I % 4 == 3 || I + 1 == Data->Ground.GroundLayers.Num())
                    GroundMaterial->SetVectorParameterValue(FName(*FString::Printf(TEXT("LayerFlags%d"), I / 4)), Flags);
            }
            GroundMaterial->SetScalarParameterValue(TEXT("MediumNormalTileM"), 8.f * Data->Ground.GroundLayers[0].TileM);
            GroundMaterial->SetScalarParameterValue(TEXT("MediumNormalStrength"), .45f);
        }
        GroundMaterial->SetScalarParameterValue(TEXT("UseCoverWeights"), 1.f);
        GroundMaterial->SetScalarParameterValue(TEXT("UseCanopyWeights"), 1.f);
        if (Data->bHasCrownColour)
        {
            GroundMaterial->SetVectorParameterValue(TEXT("MeanCrownColour"), Data->MeanCrown);
            GroundMaterial->SetScalarParameterValue(TEXT("UseCrownColour"), 1.f);
        }
        GroundMaterial->SetScalarParameterValue(TEXT("CoreHalfM"), Data->Grids[0].HalfMm() / 1000.f);
        Atlas.BindMaterial(*GroundMaterial.Get());
        Place->Materials.Add(GroundMaterial.Get());
        return true;
    }

    bool PlaceTile(FPreparedTile Prepared, FString& Error)
    {
        if (!Prepared.Error.IsEmpty()) { Error = MoveTemp(Prepared.Error); return false; }
        const FSCTerrainTile& Tile = Prepared.Tile;
        const bool bNear = Prepared.bNear;
        FSCMeshBuildStats Stats;
        // Use the same direct geometry upload in editor and packaged viewers.
        UStaticMesh* Mesh = FSCMeshes::Instantiate(Prepared.Geometry, Place.Get(), NAME_None, bNear, GroundMaterial.Get(), Stats, Error, /*bCoarseProxy*/ true);
        if (!Mesh) return false;
        const int32 Slot = Atlas.Acquire();
        if (Slot == INDEX_NONE || !Atlas.UploadTile(Slot, Tile)) { Error = TEXT("could not upload ground layers"); return false; }
        auto* Component = Add<UStaticMeshComponent>();
        Component->SetStaticMesh(Mesh);
        Component->SetRelativeLocation(FVector(Tile.CentreMm) / 10.0);
        SetUpBiomeTile(*Component, GroundMaterial.Get(), bNear);
        Component->SetCustomPrimitiveDataFloat(0, Tile.CentreMm.X / 1000.f);
        Component->SetCustomPrimitiveDataFloat(1, Tile.CentreMm.Y / 1000.f);
        FSCTerrainLayerAtlas::SetComponentSlot(*Component, Slot, Tile.StepMm / 1000.f, Tile.Quads);
        Component->RegisterComponent();
        return true;
    }

    bool PlaceGroup(const FIntPoint& Key, FString& Error)
    {
        const FKitMesh& From = Data->Meshes[Key.X];
        const auto* Sources = Parts.Find(From.Parts);
        if (!Sources) { Error = TEXT("a biome mesh has no imported draw parts"); return false; }
        const FScatter& Group = Data->Scatter.FindChecked(Key);
        if (!Group.Blockers.IsEmpty())
        {
            UStaticMesh* Mesh = From.BuildContact(Place.Get(), Error);
            if (!Mesh) return false;
            auto* Contact = Add<UInstancedStaticMeshComponent>();
            Contact->ComponentTags.Add(TEXT("SCBiomeContact"));
            Contact->SetStaticMesh(Mesh);
            Contact->SetVisibility(false);
            Contact->SetCollisionProfileName(TEXT("BlockAll"));
            Contact->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Contact->AddInstances(Group.Blockers, false);
            Contact->RegisterComponent();
        }
        for (auto* Original : *Sources)
        {
            auto* Component = Add<UInstancedStaticMeshComponent>();
            Component->SetStaticMesh(Original->GetStaticMesh());
            Component->SetCollisionProfileName(TEXT("NoCollision"));
            for (int32 I = 0; I < Original->GetNumMaterials(); ++I)
            {
                UMaterialInterface* Material = Original->GetMaterial(I);
                static const FName InvHeight(TEXT("PatchInvHeightCm"));
                float Current = 0;
                if (auto* Dynamic = Cast<UMaterialInstanceDynamic>(Material); Dynamic && Dynamic->GetScalarParameterValue(InvHeight, Current))
                {
                    Dynamic->SetScalarParameterValue(InvHeight, From.InvHeightCm);
                    Dynamic->SetScalarParameterValue(TEXT("PatchBaseCm"), From.BaseCm);
                }
                Component->SetMaterial(I, Material);
            }
            const bool bDistantCrown = Key.Y == DistantCrownGroup;
            if (bDistantCrown)
            {
                Component->SetCastShadow(false);
                Component->SetVisibleInRayTracing(false);
            }
            const bool bWind = !bDistantCrown && Data->Living[Key.X];
            Component->SetEvaluateWorldPositionOffset(bWind);
            if (bWind) Component->SetWorldPositionOffsetDisableDistance(Key.Y ? SCPlantWind::CoverDistanceCm : 10000);
            const FTransform Local = Original->GetComponentTransform().GetRelativeTransform(Place->GetActorTransform());
            TArray<FTransform> Transforms;
            Transforms.Reserve(Group.Transforms.Num());
            for (const auto& At : Group.Transforms) Transforms.Add(Local * At);
            Component->SetNumCustomDataFloats(4);
            Component->AddInstances(Transforms, false);
            Component->SetCustomData(0, Transforms.Num() - 1, Group.CustomData);
            Component->RegisterComponent();
        }
        return true;
    }

    template<typename T> T* Add()
    {
        auto* Component = NewObject<T>(Place.Get(), NAME_None, RF_Transient);
        Place->AddInstanceComponent(Component);
        Component->SetupAttachment(Place->GetRootComponent());
        Component->SetCanEverAffectNavigation(false);
        return Component;
    }

    TWeakObjectPtr<UWorld> World;
    double FloorZ, StartTime = 0;
    TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> Cache;
    FString BuildId, CacheKey, Phase;
    FSCProcessedWriteBatch CacheBatch;
    TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress = MakeShared<FSCExportProgress, ESPMode::ThreadSafe>();
    UE::Tasks::TTask<TSharedPtr<FBuild>> Prepare;
    UE::Tasks::TTask<TArray<FPreparedTile>> PrepareTiles;
    UE::Tasks::TTask<bool> SaveCache;
    TArray<FPreparedTile> PreparedTiles;
    TSharedPtr<FBuild> Data;
    TSharedPtr<ISCImportJob> Import;
    TWeakObjectPtr<ASCVehicle> Place;
    TWeakObjectPtr<UMaterialInstanceDynamic> GroundMaterial;
    FSCTerrainLayerAtlas Atlas;
    TMap<FPartsKey, TArray<UStaticMeshComponent*>> Parts;
    TArray<FIntPoint> Groups;
    int32 TileIndex = 0, GroupIndex = 0;
    int32 MeshBuilds = 0, CachedMeshes = 0;
    bool bDone = false;
};
} // namespace

TSharedPtr<ISCBiomePatch> SCBiomePatchImport::Start(UWorld& World, double FloorZ, const FString& KeyJson,
    const FString& ArchiveBuild, TSharedRef<ISCArchive, ESPMode::ThreadSafe> Archive,
    TSharedPtr<ISCProcessedCache, ESPMode::ThreadSafe> Cache)
{
#if WITH_DEV_AUTOMATION_TESTS
    if (bFailNextBiomeForTest)
    {
        bFailNextBiomeForTest = false;
        return MakeShared<FPatch>(World, FloorZ, KeyJson, ArchiveBuild, MakeBiomeFailureFixture(), nullptr);
    }
#endif
    return MakeShared<FPatch>(World, FloorZ, KeyJson, ArchiveBuild, MoveTemp(Archive), StaticCastSharedPtr<FSCProcessedCache>(Cache));
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBiomeTerrainShadowTest, "SCBridge.Import.BiomePatch.TerrainShadow",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCBiomeTerrainShadowTest::RunTest(const FString&)
{
    for (bool bNear : {true, false})
    {
        auto* Tile = NewObject<UStaticMeshComponent>();
        SetUpBiomeTile(*Tile, nullptr, bNear);
        TestTrue(TEXT("terrain casts beyond the sun's near shadow range"), Tile->CastShadow && Tile->bCastFarShadow);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBiomeCanopyTest, "SCBridge.Import.BiomePatch.Canopy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCBiomeCanopyTest::RunTest(const FString&)
{
    FBuild Build;
    FGrid& Core = Build.Grids[0];
    Core.Posts = 3;
    Core.StepMm = 1000;
    Core.Quads = 2;
    Core.Heights.Init(0, 9);
    Core.Weights.Init(0, 36);
    Core.Cover.Init(255, 18);
    const FSCTerrainTile CoreTile = Core.Tile(0, 0, nullptr);
    TestEqual(TEXT("tiles with cover alone still supply UV2"), CoreTile.Climate.Num(), CoreTile.Stride() * CoreTile.Stride());
    TestFalse(TEXT("grass cover does not become canopy"), CoreTile.Climate.ContainsByPredicate(
        [](const FVector2f& Value) { return Value != FVector2f::ZeroVector; }));
    auto& Far = Build.Grids[2];
    auto& Ring = Build.Grids[1];
    Far.Posts = Ring.Posts = 17;
    Far.StepMm = 16000;
    Ring.StepMm = 4000;
    Far.Canopy.Init(0, 17 * 17);
    Far.Canopy[8 * 17 + 10] = 255;
    Build.FilterCanopy();
    TestTrue(TEXT("canopy thins through adjacent posts"), Far.Canopy[8 * 17 + 9] > Far.Canopy[8 * 17 + 8]
        && Far.Canopy[8 * 17 + 8] > 0);
    TestEqual(TEXT("both grids carry the same canopy at the join"), Ring.Canopy[8 * 17 + 16], Far.Canopy[8 * 17 + 10]);
    TestEqual(TEXT("open ground stays open"), Far.Canopy[0], uint8(0));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBiomePatchInputTest, "SCBridge.Import.BiomePatch.DamagedInput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCBiomePatchInputTest::RunTest(const FString&)
{
    TSharedPtr<FJsonObject> Valley;
    const TCHAR* GridJson = TEXT(R"({
        "core":{"posts":2049,"tile_quads":1,"step_mm":1},
        "ring":{"posts":2049,"tile_quads":1,"step_mm":2},
        "far":{"posts":2049,"tile_quads":1,"step_mm":4}
    })");
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GridJson), Valley)) return false;
    FBuild Build;
    int32 TileCount = 0;
    TestFalse(TEXT("oversized patch rejected from its grid specifications"), Build.ReadGridSpecs(*Valley, TileCount));
    TestEqual(TEXT("atlas tile limit"), Build.Error, FString(TEXT("biome terrain exceeds the atlas tile limit")));
    TestEqual(TEXT("no tile array was allocated"), Build.Tiles.GetAllocatedSize(), SIZE_T(0));
    TestEqual(TEXT("no post array was allocated"), Build.Grids[0].Heights.GetAllocatedSize(), SIZE_T(0));

    FKitMesh Mesh;
    const TCHAR* ContactJson = TEXT(R"({"points_mm":[[1e40,0,0],[10,0,0],[0,10,0]],"triangles":[[0,1,2]]})");
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ContactJson), Mesh.Record)) return false;
    FString Error;
    TestNull(TEXT("nonfinite float contact coordinate rejected"), Mesh.BuildContact(GetTransientPackage(), Error));
    TestEqual(TEXT("rejected before collision cooking"), Error, FString(TEXT("invalid biome contact mesh")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBiomePatchTeardownTest, "SCBridge.Import.BiomePatch.Teardown",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCBiomePatchTeardownTest::RunTest(const FString&)
{
    for (bool bTiles : {false, true})
    {
        USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
        if (!TestNotNull(TEXT("viewer world"), Viewer)) return false;
        UWorld* World = Viewer->GetGameInstance()->GetWorld();
        Viewer->SetEnvironment(TEXT("none")); // a new viewer has its hangar still to load
        Viewer->Outdoors = MakeShared<FSCOutdoors>();
        TestFalse(TEXT("nothing loads"), Viewer->IsLoadingByFrames());
        auto* Patch = new FPatch(*World);
        Viewer->Outdoors->BiomePatch = MakeShareable(Patch);
        TestTrue(TEXT("the frame cap is lifted while the place loads"), Viewer->IsLoadingByFrames());
        FEventRef Started;
        std::atomic<bool> Exited = false;
        const auto WaitForCancel = [Progress = Patch->Progress, &Started, &Exited] {
            Started->Trigger();
            const double Until = FPlatformTime::Seconds() + 2.;
            while (!Progress->IsCancelRequested() && FPlatformTime::Seconds() < Until)
                FPlatformProcess::SleepNoStats(.001f);
            Exited = Progress->IsCancelRequested();
        };
        if (bTiles)
        {
            Patch->Data = MakeShared<FBuild>();
            Patch->PrepareTiles = UE::Tasks::Launch(UE_SOURCE_LOCATION, [WaitForCancel] {
                WaitForCancel();
                return TArray<FPreparedTile>();
            });
        }
        else
            Patch->Prepare = UE::Tasks::Launch(UE_SOURCE_LOCATION, [WaitForCancel]() -> TSharedPtr<FBuild> {
                WaitForCancel();
                return MakeShared<FBuild>();
            });
        const auto Export = Patch->Prepare;
        const auto Tiles = Patch->PrepareTiles;
        TestTrue(TEXT("preparation worker started"), Started->Wait(2000));
        bool bJoinedBeforeWorldCleanup = false;
        const auto Handle = FWorldDelegates::OnWorldCleanup.AddLambda([&](UWorld* Cleaning, bool, bool) {
            if (Cleaning == World) bJoinedBeforeWorldCleanup = Exited && (bTiles ? Tiles.IsCompleted() : Export.IsCompleted());
        });
        USCViewerSubsystem::DestroyHeadless(Viewer);
        FWorldDelegates::OnWorldCleanup.Remove(Handle);
        if (bTiles) Tiles.Wait(); else Export.Wait();
        TestTrue(bTiles ? TEXT("tile preparation joined before world cleanup") : TEXT("export joined before world cleanup"),
            bJoinedBeforeWorldCleanup);
    }

    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("viewer world"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    UWorld& World = *Viewer->GetGameInstance()->GetWorld();
    FPatch Patch(World);
    Patch.Data = MakeShared<FBuild>();
    Patch.Place = World.SpawnActor<ASCVehicle>();
    if (!TestTrue(TEXT("placing atlas initialized"), Patch.Place.IsValid() && Patch.Atlas.Init(2, 2, 0, Patch.Place.Get())))
        return false;
    Patch.Parts.FindOrAdd(FPartsKey{}).Add(Patch.Add<UStaticMeshComponent>());
    Patch.Data->Tiles.SetNum(2);
    Patch.PreparedTiles.SetNum(2);
    Patch.TileIndex = 1;
    Patch.PreparedTiles[1].Error = TEXT("damaged second tile");
    TestTrue(TEXT("placement stopped"), Patch.Tick());
    TestEqual(TEXT("placement failure retained"), Patch.GetPhase(), FString(TEXT("damaged second tile")));
    TestNull(TEXT("partial place destroyed"), Patch.Place.Get());
    TestNull(TEXT("atlas released"), Patch.Atlas.GetTexture());
    TestFalse(TEXT("patch data released"), Patch.Data.IsValid());
    TestTrue(TEXT("parts and prepared tiles released"), Patch.Parts.IsEmpty() && Patch.PreparedTiles.IsEmpty());
    return !HasAnyErrors();
}
#endif

// The choice test uses the real viewer world and patch tick with a small archive fixture.
#if WITH_DEV_AUTOMATION_TESTS
namespace
{
class FBiomeTestPatch final : public ISCBiomePatch
{
public:
    bool bDone = false;
    bool bCancelled = false;
    AActor* Actor = nullptr;
    bool Tick() override { return bDone; }
    void Cancel() override { bCancelled = true; }
    AActor* GetActor() const override { return Actor; }
    float GetProgress() const override { return 0.f; }
    FString GetPhase() const override { return TEXT("fixture place"); }
};

class FBiomeTestArchive final : public FSCBridgeClient
{
public:
    int32 Requests = 0;

    virtual UE::Tasks::TTask<FSCExportResult> ExportBiomePatch(const FString&,
        TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress) override
    {
        return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Attempt = ++Requests, Progress = MoveTemp(Progress)] {
            FSCExportResult Result;
            if (Attempt == 1) Result.Error = FText::FromString(TEXT("fixture archive failed"));
            else
            {
                const double Until = FPlatformTime::Seconds() + 3.;
                while (!Progress->IsCancelRequested() && FPlatformTime::Seconds() < Until)
                    FPlatformProcess::SleepNoStats(.001f);
            }
            return Result;
        });
    }
};

TSharedRef<ISCArchive, ESPMode::ThreadSafe> MakeBiomeFailureFixture()
{
    return MakeShared<FBiomeTestArchive>();
}

class FPausedBiomeSource final : public FSCPackageSource
{
public:
    FEventRef Entered, Resume;
    bool Exists(const FString&) const override { return true; }
    TArray<FString> ListFiles(const FString&) const override { return {}; }
    bool ReadBytes(const FString&, TArray<uint8>&, FString& Error) const override
    {
        Entered->Trigger();
        Resume->Wait(3000);
        Error = TEXT("fixture import stopped");
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBiomePatchCancelTest, "SCBridge.Import.BiomePatch.Cancel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCBiomePatchCancelTest::RunTest(const FString&)
{
    const FString Root = FPaths::AutomationTransientDir() / FGuid::NewGuid().ToString();
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    const auto Cache = MakeShared<FSCProcessedCache>(Root, 64ll << 20);
    const uint8 Payload[] = {7};
    const FString OldKey = FSCProcessedCache::Key(TEXT("fixture"), TEXT("ready"));
    const FString NewKey = FSCProcessedCache::Key(TEXT("fixture"), TEXT("building"));
    if (!TestTrue(TEXT("previous cache entry"), Cache->WriteBlob(OldKey, Payload))) return false;
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("viewer world"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    UWorld& World = *Viewer->GetGameInstance()->GetWorld();
    for (const FString Phase : {FString(TEXT("tiles")), FString(TEXT("import")), FString(TEXT("placement")), FString(TEXT("saving"))})
    {
        FEventRef Entered, Resume;
        const auto Source = MakeShared<FPausedBiomeSource>();
        FPatch Patch(World);
        Patch.Cache = Cache;
        Patch.Data = MakeShared<FBuild>();
        if (!TestTrue(TEXT("staged cache entry"), Cache->WriteBlob(NewKey, Payload, &Patch.CacheBatch))) return false;
        const auto Pause = [&] { Entered->Trigger(); Resume->Wait(3000); };
        if (Phase == TEXT("tiles"))
            Patch.PrepareTiles = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Pause] { Pause(); return TArray<FPreparedTile>(); });
        else if (Phase == TEXT("import"))
        {
            FSCImportOptions Options;
            Options.World = &World;
            Options.ScenePath = TEXT("scene.json");
            Patch.Import = MakeShared<FSCImportJob>(*Source, Options, Source);
            Patch.Import->Tick(false);
        }
        else if (Phase == TEXT("saving"))
            Patch.SaveCache = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Pause] { Pause(); return true; });
        else
            Patch.Place = World.SpawnActor<ASCVehicle>();

        if (Phase == TEXT("import")) TestTrue(TEXT("archive reader entered"), Source->Entered->Wait(2000));
        else if (Phase != TEXT("placement")) TestTrue(TEXT("worker entered"), Entered->Wait(2000));
        Patch.Cancel();
        if (Phase != TEXT("placement"))
            TestFalse(TEXT("cancel lets the active worker finish without blocking the tick"), Patch.Tick());
        Source->Resume->Trigger();
        Resume->Trigger();
        const double Until = FPlatformTime::Seconds() + 2.;
        while (!Patch.Tick() && FPlatformTime::Seconds() < Until) FPlatformProcess::SleepNoStats(.001f);
        TestEqual(*Phase, Patch.GetPhase(), FString(TEXT("Cancelled")));
        TArray<uint8> Bytes;
        TestTrue(TEXT("previous cache remains readable"), Cache->ReadBlob(OldKey, Bytes));
        TestFalse(TEXT("cancelled entry is not in the index"), Cache->ReadBlob(NewKey, Bytes));
        TArray<FString> Directories;
        IFileManager::Get().FindFiles(Directories, *(Root / TEXT("*")), false, true);
        TestEqual(TEXT("cancel removes staged files"), Directories.Num(), 1);
        TestNull(TEXT("cancel releases the actor"), Patch.Place.Get());
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCOutdoorsBiomeChoiceTest, "SCBridge.Import.BiomePatch.Choice",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCOutdoorsBiomeChoiceTest::RunTest(const FString&)
{
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("viewer world"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    Viewer->EnvironmentFolder = FSCOutdoors::Id;
    Viewer->bEnvironmentPending = false;
    Viewer->Outdoors = MakeShared<FSCOutdoors>();
    Viewer->Outdoors->Ground = Viewer->GetGameInstance()->GetWorld()->SpawnActor<AActor>();
    auto& Acknowledged = USCViewerSettings::Get()->AcknowledgedOutdoorsBiomes;
    const auto Previous = Acknowledged;
    ON_SCOPE_EXIT { Acknowledged = Previous; };
    Acknowledged.Remove(TEXT("forest"));
    Viewer->ArchiveState = ESCArchiveState::Closed;
    TestFalse(TEXT("forest unavailable without the game"), Viewer->CanBuildOutdoorsBiome());
    Viewer->ChooseOutdoorsBiome(TEXT("forest"));
    TestTrue(TEXT("plain stays active without an archive"), Viewer->GetOutdoorsBiomeNotice().IsEmpty() &&
        Viewer->GetActiveOutdoorsBiome() == TEXT("plain"));

    const auto Archive = MakeShared<FBiomeTestArchive>();
    Viewer->Client = Archive;
    Viewer->ArchiveState = ESCArchiveState::Ready;
    TestTrue(TEXT("forest available with the archive"), Viewer->CanBuildOutdoorsBiome());
    Viewer->ChooseOutdoorsBiome(TEXT("forest"));
    TestEqual(TEXT("notice before first export"), Viewer->GetOutdoorsBiomeNotice(), FString(TEXT("forest")));
    Viewer->AnswerOutdoorsBiomeNotice(false, false);
    Viewer->StepOutdoorsBiome();
    TestEqual(TEXT("declining starts no export"), Archive->Requests, 0);
    Viewer->ChooseOutdoorsBiome(TEXT("forest"));
    Viewer->AnswerOutdoorsBiomeNotice(true, false);
    const auto Until = [&](auto Predicate) {
        const double Deadline = FPlatformTime::Seconds() + 3.;
        do {
            Viewer->StepOutdoorsBiome();
            if (Predicate()) return true;
            FPlatformProcess::SleepNoStats(.001f);
        } while (FPlatformTime::Seconds() < Deadline);
        return false;
    };
    TestTrue(TEXT("failure state offers the forest again"), Until([&] { return !Viewer->GetOutdoorsBiomeFailure().IsEmpty(); }));
    TestEqual(TEXT("archive error reaches the panel"), Viewer->GetOutdoorsBiomeFailure(), FString(TEXT("fixture archive failed")));
    Viewer->ChooseOutdoorsBiome(TEXT("forest"));
    TestTrue(TEXT("notice acknowledged once"), Viewer->GetOutdoorsBiomeNotice().IsEmpty());
    TestTrue(TEXT("retry starts a second export"), Until([&] { return Archive->Requests == 2 && Viewer->IsOutdoorsBiomeLoading(); }));
    Viewer->CancelOutdoorsBiome();
    TestTrue(TEXT("cancel returns to plain"), Until([&] { return Viewer->GetOutdoorsBiome() == TEXT("plain"); }));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCOutdoorsBiomeBusyTest, "SCBridge.Import.BiomePatch.Busy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCOutdoorsBiomeBusyTest::RunTest(const FString&)
{
    const FString Root = FPaths::AutomationTransientDir() / FGuid::NewGuid().ToString();
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    auto Cache = MakeShared<FSCProcessedCache>(Root, 64ll << 20);
    const FString Key = FSCProcessedCache::Key(TEXT("fixture"), TEXT("previous place"));
    const uint8 Payload[] = {7};
    if (!TestTrue(TEXT("cache fixture"), Cache->WriteBlob(Key, Payload))) return false;
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("viewer world"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    Viewer->ProcessedCache = Cache;
    Viewer->ArchiveState = ESCArchiveState::Ready;
    Viewer->EnvironmentFolder = FSCOutdoors::Id;
    Viewer->Outdoors = MakeShared<FSCOutdoors>();
    Viewer->OutdoorsBiome = TEXT("forest");
    Viewer->OutdoorsArchiveGeneration = Viewer->ArchiveGeneration;
    const auto Patch = MakeShared<FBiomeTestPatch>();
    Viewer->Outdoors->BiomePatch = Patch;

    TestTrue(TEXT("the viewer is busy"), Viewer->IsBusy());
    TestTrue(TEXT("the picker waits on the current environment"), Viewer->IsEnvironmentWorking());
    TestFalse(TEXT("a vehicle must wait"), Viewer->CanLoad(TEXT("fixture ship")));
    TestTrue(TEXT("fly and orbit remain available"), Viewer->SetCameraMode(ESCCameraMode::Fly) && Viewer->SetCameraMode(ESCCameraMode::Orbit));
    Viewer->ClearProcessedCache();
    TArray<uint8> Bytes;
    TestTrue(TEXT("the cache is left alone"), Cache->ReadBlob(Key, Bytes));
    Viewer->CancelEnvironmentWork();
    TestTrue(TEXT("the picker asks the patch to cancel"), Patch->bCancelled);
    Viewer->SetEnvironment(TEXT("none"), false);
    Viewer->StepOutdoorsBiome();
    TestTrue(TEXT("the plain ground stays while the patch drains"), Viewer->IsOutdoors());
    TestTrue(TEXT("the viewer still waits for the patch"), Viewer->IsBusy());
    Patch->bDone = true;
    Viewer->StepOutdoorsBiome();
    Viewer->StepEnvironment();
    TestFalse(TEXT("the studio opens when cancellation finishes"), Viewer->IsOutdoors());
    TestEqual(TEXT("the studio request is taken"), Viewer->GetEnvironmentRequest(), FString(TEXT("none")));

    Viewer->Outdoors = MakeShared<FSCOutdoors>();
    Viewer->OutdoorsBiome = TEXT("forest");
    Viewer->OutdoorsArchiveGeneration = Viewer->ArchiveGeneration;
    const auto Second = MakeShared<FBiomeTestPatch>();
    Viewer->Outdoors->BiomePatch = Second;
    Viewer->SetOutdoorsBiome(TEXT("plain"));
    TestTrue(TEXT("the direct Plain request cancels without waiting"), Second->bCancelled && Viewer->IsOutdoorsBiomeLoading());
    Second->bDone = true;
    Viewer->StepOutdoorsBiome();
    TestEqual(TEXT("Plain is chosen once the patch finishes"), Viewer->GetOutdoorsBiome(), FString(TEXT("plain")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCOutdoorsBiomeLeavingTest, "SCBridge.Import.BiomePatch.Leaving",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCOutdoorsBiomeLeavingTest::RunTest(const FString&)
{
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("viewer world"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    UWorld* World = Viewer->GetGameInstance()->GetWorld();
    Viewer->PlayedWorld = World;
    Viewer->Client = MakeShared<FBiomeTestArchive>();
    Viewer->ArchiveState = ESCArchiveState::Ready;
    enum class EVisit { Loading, Cancelling, Failed, Ready };
    for (const EVisit Visit : {EVisit::Loading, EVisit::Cancelling, EVisit::Failed, EVisit::Ready})
    {
        Viewer->SetEnvironment(FSCOutdoors::Id, false);
        Viewer->StepEnvironment();
        if (!TestTrue(TEXT("Outdoors opened"), Viewer->IsOutdoors())) return false;
        Viewer->OutdoorsBiome = TEXT("forest");
        Viewer->OutdoorsArchiveGeneration = Viewer->ArchiveGeneration;
        const auto Patch = MakeShared<FBiomeTestPatch>();
        Viewer->Outdoors->BiomePatch = Patch;
        Patch->bDone = Visit == EVisit::Failed || Visit == EVisit::Ready;
        if (Visit == EVisit::Ready) Patch->Actor = World->SpawnActor<AActor>();
        Viewer->StepOutdoorsBiome();
        if (Visit == EVisit::Cancelling) Viewer->CancelOutdoorsBiome();
        Viewer->SetEnvironment(TEXT("none"), false);
        Patch->bDone = true;
        Viewer->StepOutdoorsBiome();
        Viewer->StepEnvironment();

        const FString Expected = Visit == EVisit::Ready ? TEXT("forest") : TEXT("plain");
        TestEqual(TEXT("only a standing forest stays chosen"), Viewer->GetOutdoorsBiome(), Expected);
        Viewer->SetEnvironment(FSCOutdoors::Id, false);
        Viewer->StepEnvironment();
        if (Visit != EVisit::Ready)
        {
            Viewer->StepOutdoorsBiome();
            TestEqual(TEXT("returning opens Plain"), Viewer->GetActiveOutdoorsBiome(), FString(TEXT("plain")));
            TestTrue(TEXT("no abandoned build restarts"), Viewer->IsOutdoors() && !Viewer->Outdoors->BiomePatch.IsValid());
        }
    }
    Viewer->OutdoorsBiomeNotice = TEXT("forest");
    Viewer->Outdoors->BiomePatch = MakeShared<FBiomeTestPatch>();
    Viewer->CancelOutdoorsBiome();
    Viewer->OnWorldCleanup(World, true, true);
    TestEqual(TEXT("teardown drops an unfinished choice"), Viewer->GetOutdoorsBiome(), FString(TEXT("plain")));
    TestTrue(TEXT("teardown clears notice and cancellation"), Viewer->GetOutdoorsBiomeNotice().IsEmpty() && !Viewer->bCancellingOutdoorsBiome);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBiomePatchKeyTest, "SCBridge.Import.BiomePatchKey",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FSCBiomePatchKeyTest::RunTest(const FString&)
{
    const FString Version = PatchVersion(), Key = PatchCacheKey(TEXT("build"), Version, TEXT("{}"));
    TestTrue(TEXT("the library names its exporter and its patch sources"), Version.Contains(TEXT(":dirty=")) && Version.Contains(TEXT(":patch=")));
    TestNotEqual(TEXT("another library does not read the patch"), PatchCacheKey(TEXT("build"), Version + TEXT("x"), TEXT("{}")), Key);
    TestNotEqual(TEXT("another game build does not read it"), PatchCacheKey(TEXT("other"), Version, TEXT("{}")), Key);
    TestEqual(TEXT("the same viewer reads it again"), PatchCacheKey(TEXT("build"), PatchVersion(), TEXT("{}")), Key);
    return !HasAnyErrors();
}
#endif

#if SC_WITH_MESH_BUILDER && WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCForestRuntimeMeshTest, "SCBridge.RuntimeMesh.Forest",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FSCForestRuntimeMeshTest::RunTest(const FString&)
{
    const FString Root = FPaths::AutomationTransientDir() / FGuid::NewGuid().ToString();
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    const auto Archive = ISCArchive::Create();
    if (!TestTrue(TEXT("archive reader is available"), Archive.IsValid())) return false;
    const FSCOpenResult Open = Archive->Open({}, FPaths::ConvertRelativePathToFull(Root / TEXT("archive"))).GetResult();
    const FString OpenError = Open.Error.ToString();
    if (!Open.bOK && (OpenError.Contains(TEXT("Star Citizen not found in default locations")) ||
        OpenError.Contains(TEXT("found in any channel"))))
    {
        UE_LOGF(LogSCBiomePatch, Display, "FOREST_RUNTIME skipped: no Star Citizen archive");
        return true;
    }
    if (!TestTrue(*OpenError, Open.bOK)) return false;
    TSharedPtr<FSCProcessedCache> Cache = MakeShared<FSCProcessedCache>(Root / TEXT("processed"), 2ll << 30);
    if (!TestTrue(TEXT("processed cache is empty and enabled"), Cache->IsEnabled() && Cache->Stats().Entries == 0)) return false;
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("viewer world"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    UWorld& World = *Viewer->GetGameInstance()->GetWorld();
    const TCHAR* Key = TEXT("{\"biome\":\"forest\",\"seed\":1}");
    const auto Visit = [&]() {
        auto Patch = MakeUnique<FPatch>(World, 0., Key, Open.ArchiveBuildId, Archive.ToSharedRef(), Cache);
        const double Until = FPlatformTime::Seconds() + 240.;
        while (!Patch->Tick() && FPlatformTime::Seconds() < Until) FPlatformProcess::SleepNoStats(.001f);
        return Patch;
    };
    auto Cold = Visit();
    const auto* Place = Cast<ASCVehicle>(Cold->GetActor());
    if (!TestNotNull(*Cold->GetPhase(), Place)) return false;
    TestTrue(TEXT("built the forest meshes"), Cold->GetMeshBuilds() > 0);
    TestTrue(TEXT("all imported forest meshes have Nanite data"), !Place->Meshes.IsEmpty() &&
        !Place->Meshes.ContainsByPredicate([](const auto& Mesh) { return !Mesh || !Mesh->HasValidNaniteData(); }));
    TestTrue(TEXT("processed Nanite payloads were written"), Cache->Stats().Entries > 1);
    const int32 ColdMeshes = Place->Meshes.Num();
    Cold.Reset();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    Cache.Reset();
    Cache = MakeShared<FSCProcessedCache>(Root / TEXT("processed"), 2ll << 30);
    const auto Warm = Visit();
    TestNotNull(*Warm->GetPhase(), Warm->GetActor());
    TestEqual(TEXT("restored every mesh from the reopened disk cache"), Warm->GetCachedMeshes(), ColdMeshes);
    TestEqual(TEXT("built no meshes on the cached visit"), Warm->GetMeshBuilds(), 0);
    return !HasAnyErrors();
}
#endif
