// Import one generated patch from an archive kit, or reopen its processed cache entry.
#include "SCBiomePatchImport.h"
#include "SCGroundArrays.h"
#include "SCPlantWind.h"
#include "SCPlayerKit.h"
#include "SCProcessedCache.h"
#include "SCTerrainLayerAtlas.h"
#include "SCTerrainTile.h"
#include "SCVehicle.h"
#include "Async/ParallelFor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "StaticMeshAttributes.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCBiomePatch, Log, All);

namespace
{
constexpr int32 InstanceBytes = 32;
constexpr uint16 ContactFlag = 1, CoverFlag = 2, RockFlag = 4;
constexpr int32 GroundCentreStepMm = 1280;
constexpr double TickBudget = 0.008;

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
    TArray<uint8> Weights, Cover;

    int32 HalfMm() const { return (Posts - 1) / 2 * StepMm; }
    int32 Along() const { return (Posts - 1) / Quads; }
    int32 Coordinate(int32 Post) const { return Post * StepMm - HalfMm(); }

    bool Read(const FSCPackageSource& Source, const FJsonObject& Manifest, const TCHAR* Name, FString& Error)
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
        auto Load = [&](const TCHAR* Kind, TArray<uint8>& Bytes, int32 BytesPerPost) {
            const FString Path = FString::Printf(TEXT("%ls_%ls.bin"), Kind, Name);
            if (!Source.ReadBytes(Path, Bytes, Error)) return false;
            if (Bytes.Num() == Posts * Posts * BytesPerPost) return true;
            Error = Path + TEXT(": unexpected size");
            return false;
        };
        TArray<uint8> HeightBytes;
        if (!Load(TEXT("height"), HeightBytes, 4) || !Load(TEXT("ground"), Weights, 4) || !Load(TEXT("cover"), Cover, 2)) return false;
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
        for (int32 Py = Low.Y - 1; Py <= Low.Y + Quads + 1; ++Py)
            for (int32 Px = Low.X - 1; Px <= Low.X + Quads + 1; ++Px)
            {
                const int32 Cx = FMath::Clamp(Px, 0, Posts - 1), Cy = FMath::Clamp(Py, 0, Posts - 1);
                const int32 At = Cy * Posts + Cx;
                Out.Heights.Add(Cx == Px && Cy == Py ? Heights[At] : FMath::RoundToInt32(
                    (Outside ? *Outside : *this).HeightOnSurface(Coordinate(Px), Coordinate(Py))));
                Out.Weights.Emplace(Weights[4 * At], Weights[4 * At + 1], Weights[4 * At + 2], Weights[4 * At + 3]);
                Out.Cover.Emplace(Cover[2 * At] / 255.f, Cover[2 * At + 1] / 255.f);
            }
        return Out;
    }
};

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
        if (!Record->TryGetArrayField(TEXT("points_mm"), Points) || !Record->TryGetArrayField(TEXT("triangles"), Triangles)
            || Points->IsEmpty() || Triangles->IsEmpty()) return nullptr;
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
            const auto Vertex = Data.Description.CreateVertex();
            Attr.GetVertexPositions()[Vertex] = FVector3f(P / 10.);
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
    TSharedPtr<FSCTarPackageSource> Source;
    FSCMaterialDesc Ground;
    SCGroundArrays::FRuntimeData Arrays;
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

    TArray<FPreparedTile> PrepareTiles(const FSCExportProgress& Progress) const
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
        });
        return Result;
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
        if (!FSCMaterialBuilder::DescribeGround(KitJson, ValleyJson, Ground, Error)) return false;
        const TCHAR* Names[] = {TEXT("core"), TEXT("ring"), TEXT("far")};
        for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
        {
            FGrid& Grid = Grids[I];
            if (!Grid.Read(*Source, *Valley, Names[I], Error)) return false;
            const int32 Inside = I > 0 ? Grids[I - 1].HalfMm() : 0;
            if (Inside >= Grid.HalfMm() || (Grid.HalfMm() - Inside) % (Grid.Quads * Grid.StepMm) != 0)
            {
                Error = TEXT("terrain grids do not share tile edges");
                return false;
            }
            for (int32 Y = 0; Y < Grid.Along(); ++Y)
                for (int32 X = 0; X < Grid.Along(); ++X)
                    if (FMath::Max(FMath::Abs(Grid.Coordinate(X * Grid.Quads) + Grid.Quads * Grid.StepMm / 2),
                        FMath::Abs(Grid.Coordinate(Y * Grid.Quads) + Grid.Quads * Grid.StepMm / 2)) >= Inside)
                        Tiles.Emplace(X, Y, I);
        }
        const double ScatterStart = FPlatformTime::Seconds();
        if (!ReadScatter(*Kit)) return false;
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
            Meshes.Add({{FName(*Mesh), FName(*Material)}, float(BaseMm / 10.), float(10. / FMath::Max(Height, 10.)), Height, Object});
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
        TArray<uint8> Bytes;
        if (!Source->ReadBytes(TEXT("instances.bin"), Bytes, Error)) return false;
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
            FScatter& Group = Scatter.FindOrAdd({Mesh, Flags & CoverFlag});
            const double Size = Scale / 10000.0;
            const FTransform& Transform = Group.Transforms.Emplace_GetRef(FQuat(Qx, Qy, Qz, Qw).GetNormalized(), FVector(X, Y, Z) / 10., FVector(Size));
            if ((Flags & ContactFlag) && !(Flags & CoverFlag) && ((Flags & RockFlag) || Size * Meshes[Mesh].HeightMm >= StandingHeightMm))
                Group.Blockers.Add(Transform);
            const float Custom[] = {Health / 255.f, Season / 255.f, PhaseX / 65535.f, PhaseY / 65535.f};
            Group.CustomData.Append(Custom, UE_ARRAY_COUNT(Custom));
        }
        Error.Reset();
        return true;
    }
};

class FPatch final : public ISCBiomePatch
{
public:
    FPatch(UWorld& InWorld, double InFloorZ, const FString& KeyJson, const FString& ArchiveBuild,
        TSharedRef<ISCArchive, ESPMode::ThreadSafe> Archive, TSharedPtr<FSCProcessedCache, ESPMode::ThreadSafe> InCache)
        : World(&InWorld), FloorZ(InFloorZ), Cache(MoveTemp(InCache)), BuildId(ArchiveBuild)
    {
        StartTime = FPlatformTime::Seconds();
        const FString Key = FSCProcessedCache::Key(TEXT("biome-kit-v2-patch-v1-lod2-cover-mask-contact|") + BuildId, KeyJson);
        Prepare = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Archive, KeyJson, Key, Cache = Cache, Progress = Progress]() -> TSharedPtr<FBuild> {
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
            else if (Cache && !Progress->IsCancelRequested() && Result.Tar.Num() < MAX_int32)
            {
                Cache->WriteBlob(Key, MakeArrayView(Result.Tar.GetData(), int32(Result.Tar.Num())));
                Cache->Flush();
            }
            return Data;
        }, UE::Tasks::ETaskPriority::BackgroundNormal);
    }

    ~FPatch() override
    {
        Progress->RequestCancel();
        if (Import && !Import->IsFinished()) Import->Cancel();
        if (Place.IsValid() && World.IsValid() && !World->bIsTearingDown) Place->Destroy();
    }

    bool Tick() override
    {
        if (bDone) return true;
        FString Error;
        if (!Step(Error))
        {
            if (Place.IsValid()) Place->Destroy();
            Place.Reset();
            UE_LOGF(LogSCBiomePatch, Warning, "BIOME failed: %ls", *Error);
            Phase = Error;
            bDone = true;
        }
        return bDone;
    }

    AActor* GetActor() const override { return bDone ? Place.Get() : nullptr; }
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
        if (!Data) return Progress->GetPhase();
        if (Import) return Import->GetPhase();
        return TEXT("Placing terrain and plants");
    }

private:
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
            Import = ISCImporting::Get()->NewJob(*Data->Source, Options, Data->Source);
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
                for (const auto& Pair : Parts)
                    for (auto* Original : Pair.Value) Original->DestroyComponent();
                bDone = true;
                Phase = TEXT("Ready");
                UE_LOGF(LogSCBiomePatch, Display,
                    "BIOME ready cached=%d seconds=%.3f tar_bytes=%lld tiles=%d groups=%d instances=%d scatter_ms=%.1f arrays=%dx%d arrays_ms=%.1f",
                    Data->bCacheHit, FPlatformTime::Seconds() - StartTime, Data->TarBytes, TileIndex, GroupIndex, Data->Instances,
                    Data->ScatterMs, Data->Arrays.Edge, Data->Arrays.Slices, Data->ArraysMs);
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
        SCGroundArrays::InstallRuntime(Data->Arrays, *Place.Get()).ApplyToDynamic(*GroundMaterial.Get());
        GroundMaterial->SetScalarParameterValue(TEXT("UseCoverWeights"), 1.f);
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
        SCTerrainTile::SetUp(*Component, GroundMaterial.Get());
        if (bNear) Component->SetCollisionProfileName(TEXT("BlockAll"));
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
            const bool bWind = Data->Living[Key.X];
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
    FString BuildId, Phase;
    TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress = MakeShared<FSCExportProgress, ESPMode::ThreadSafe>();
    UE::Tasks::TTask<TSharedPtr<FBuild>> Prepare;
    UE::Tasks::TTask<TArray<FPreparedTile>> PrepareTiles;
    TArray<FPreparedTile> PreparedTiles;
    TSharedPtr<FBuild> Data;
    TSharedPtr<ISCImportJob> Import;
    TWeakObjectPtr<ASCVehicle> Place;
    TWeakObjectPtr<UMaterialInstanceDynamic> GroundMaterial;
    FSCTerrainLayerAtlas Atlas;
    TMap<FPartsKey, TArray<UStaticMeshComponent*>> Parts;
    TArray<FIntPoint> Groups;
    int32 TileIndex = 0, GroupIndex = 0;
    bool bDone = false;
};
} // namespace

TSharedPtr<ISCBiomePatch> SCBiomePatchImport::Start(UWorld& World, double FloorZ, const FString& KeyJson,
    const FString& ArchiveBuild, TSharedRef<ISCArchive, ESPMode::ThreadSafe> Archive,
    TSharedPtr<ISCProcessedCache, ESPMode::ThreadSafe> Cache)
{
    return MakeShared<FPatch>(World, FloorZ, KeyJson, ArchiveBuild, MoveTemp(Archive), StaticCastSharedPtr<FSCProcessedCache>(Cache));
}
