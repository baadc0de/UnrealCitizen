// SCPrepareValley (SCPrepareValley.h): the two commands, their files, the level they become, and its stamp.
#include "SCPrepareValley.h"
#include "SCCookLibrary.h"
#include "SCFootSurface.h"
#include "SCFoliageWind.h"
#include "SCPlantWind.h"
#include "SCGroundArrays.h"
#include "SCImporter.h"
#include "SCMaterialBuilder.h"
#include "SCMeshImporter.h"
#include "SCMeshes.h"
#include "SCPackageReader.h"
#include "SCPackageSource.h"
#include "SCPlayerKit.h"
#include "SCPrepareDeep.h"
#include "SCPreparePlantWind.h"
#include "SCTerrainLayerAtlas.h"
#include "SCTextureImporter.h"
#include "SCVehicle.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "LevelEditorSubsystem.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCPrepareValley, Log, All);

namespace
{
using namespace SCPrepareValley;

/** Beyond this distance the plants stand still (cm): the load test's base value. */
constexpr int32 WindDistance = 10000;
/** A tile's centre lies on multiples of this in Z, as it does in X and Y, so that neighbours share their Nanite grid. */
constexpr int32 CentreStepMm = 1280;

TSharedPtr<FJsonObject> LoadJson(const FString& File, FString& Error)
{
    FString Text;
    TSharedPtr<FJsonObject> Root;
    int32 Version = 0;
    if (!FFileHelper::LoadFileToString(Text, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root)
        Error = File + TEXT(" does not read");
    else if (!Root->TryGetNumberField(TEXT("version"), Version) || Version != 1)
        Error = FString::Printf(TEXT("%s has version %d, not 1"), *File, Version);
    else
        return Root;
    return nullptr;
}
FString Text(const FJsonObject& Object, const TCHAR* Field)
{
    FString Value;
    Object.TryGetStringField(Field, Value); // a null reads as none
    return Value;
}
bool LoadBytes(const FString& File, int64 Want, TArray<uint8>& Out, FString& Error)
{
    if (!FFileHelper::LoadFileToArray(Out, *File)) Error = File + TEXT(" does not read");
    else if (Want >= 0 && Out.Num() != Want) Error = FString::Printf(TEXT("%s has %d bytes, not %lld"), *File, Out.Num(), Want);
    else return true;
    return false;
}
/** A file's values one after the other (little-endian, as this machine's). */
struct FCursor
{
    const TArray<uint8>& Bytes;
    int64 At = 0;
    template <typename T> T Next()
    {
        T Value{};
        if (At + int64(sizeof(T)) <= Bytes.Num()) FMemory::Memcpy(&Value, Bytes.GetData() + At, sizeof(T));
        At += sizeof(T);
        return Value;
    }
    bool Ended() const { return At == Bytes.Num(); }
    bool Overran() const { return At > Bytes.Num(); }
};

bool ReadGrid(const FJsonObject& Root, const TCHAR* Name, const FString& Folder, FGrid& Out, FString& Error)
{
    const TSharedPtr<FJsonObject>* O = nullptr;
    if (!Root.TryGetObjectField(Name, O) || !(*O)->TryGetNumberField(TEXT("posts"), Out.Posts) || !(*O)->TryGetNumberField(TEXT("step_mm"), Out.StepMm) ||
        !(*O)->TryGetNumberField(TEXT("tile_quads"), Out.TileQuads) || Out.Posts < 3 || Out.Posts > 8193 || Out.StepMm < 1 || Out.TileQuads < 1 ||
        (Out.Posts - 1) % Out.TileQuads != 0 || (Out.Posts - 1) % 2 != 0)
    {
        Error = FString::Printf(TEXT("valley.json: the grid \"%s\" is none"), Name);
        return false;
    }
    const int32 Count = Out.Posts * Out.Posts;
    TArray<uint8> Heights, Weights;
    if (!LoadBytes(Folder / FString::Printf(TEXT("height_%s.bin"), Name), int64(Count) * 4, Heights, Error) ||
        !LoadBytes(Folder / FString::Printf(TEXT("ground_%s.bin"), Name), int64(Count) * 4, Weights, Error))
        return false;
    Out.Heights.SetNumUninitialized(Count);
    FMemory::Memcpy(Out.Heights.GetData(), Heights.GetData(), Heights.Num());
    Out.Weights.Reset(Count);
    for (int32 I = 0; I < Count; ++I) Out.Weights.Emplace(Weights[I * 4], Weights[I * 4 + 1], Weights[I * 4 + 2], Weights[I * 4 + 3]);
    return true;
}

/** A grid's height, also one post beyond its edge: there on the slope of the last two. */
double Beyond(const FGrid& G, int32 X, int32 Y)
{
    const auto In = [&G](int32 Post) { return FMath::Clamp(Post, 0, G.Posts - 1); };
    const int32 CX = In(X), CY = In(Y);
    const double Edge = G.Heights[CY * G.Posts + CX];
    double Height = Edge;
    if (CX != X) Height += Edge - G.Heights[CY * G.Posts + CX - (X - CX)];
    if (CY != Y) Height += Edge - G.Heights[(CY - (Y - CY)) * G.Posts + CX];
    return Height;
}
/** A grid's surface at a place (mm from the middle), on its triangles. */
double OnGrid(const FGrid& Grid, double XMm, double YMm)
{
    const double Half = (Grid.Posts - 1) / 2.0;
    const double X = XMm / Grid.StepMm + Half, Y = YMm / Grid.StepMm + Half;
    const int32 IX = FMath::Clamp(FMath::FloorToInt32(X), 0, Grid.Posts - 2), IY = FMath::Clamp(FMath::FloorToInt32(Y), 0, Grid.Posts - 2);
    const double FX = X - IX, FY = Y - IY;
    const double A = Beyond(Grid, IX, IY), C = Beyond(Grid, IX + 1, IY + 1);
    const double B = FX >= FY ? Beyond(Grid, IX + 1, IY) : Beyond(Grid, IX, IY + 1);
    return FX >= FY ? A + FX * (B - A) + FY * (C - B) : A + FY * (B - A) + FX * (C - B);
}

/** What stands in the way in one tile, for nothing but collision: a slot per surface, in Surfaces' order. */
FSCDerivedMesh ContactMesh(const FValley& Valley, const TArray<FTriangle>& Triangles, const FIntVector& Centre, TArray<FString>& Surfaces)
{
    FSCDerivedMesh Out;
    Out.bEnableNanite = false;
    Out.bHasGeometry = true;
    FStaticMeshAttributes Attributes(Out.Description);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(1);
    TMap<FIntVector, FVertexInstanceID> Corners;
    const auto Corner = [&](const FIntVector& P) {
        if (const FVertexInstanceID* Known = Corners.Find(P)) return *Known;
        const FVertexID Vertex = Out.Description.CreateVertex();
        Attributes.GetVertexPositions()[Vertex] = FVector3f(FVector(P - Centre) / 10.0);
        const FVertexInstanceID Id = Out.Description.CreateVertexInstance(Vertex);
        Attributes.GetVertexInstanceNormals()[Id] = FVector3f::UpVector; // it is never drawn
        Attributes.GetVertexInstanceTangents()[Id] = FVector3f::ForwardVector;
        Attributes.GetVertexInstanceBinormalSigns()[Id] = 1.f;
        return Corners.Add(P, Id);
    };
    for (const FTriangle& T : Triangles)
    {
        if (T.Corners[0] == T.Corners[1] || T.Corners[1] == T.Corners[2] || T.Corners[2] == T.Corners[0]) continue; // no area
        const FString& Surface = T.Mesh == 0 ? Valley.Surfaces[0] : Valley.Meshes[T.Mesh - 1].Surface;
        int32 Slot = Surfaces.IndexOfByKey(Surface);
        if (Slot == INDEX_NONE)
        {
            Slot = Surfaces.Add(Surface);
            const FPolygonGroupID Group = Out.Description.CreatePolygonGroup();
            Attributes.GetPolygonGroupMaterialSlotNames()[Group] = FName(*FString::Printf(TEXT("Slot_%d"), Slot));
            Out.MaterialNames.Add(Surface);
        }
        // The pack winds a face the other way round than a mesh description.
        Out.Description.CreateTriangle(FPolygonGroupID(Slot), {Corner(T.Corners[0]), Corner(T.Corners[2]), Corner(T.Corners[1])});
    }
    return Out;
}

/** The ground's packed Texture2DArray layers (WP-W10 PR 1). Null when a picture does not read. */
UMaterialInstanceDynamic* GroundMaterial(ASCVehicle& Place, const FSCPackageSource& Package, const FSCMaterialDesc& Desc, FString& Error)
{
    FSCBuiltGroundArrays Arrays;
    if (!SCGroundArrays::Build(Package, Desc.GroundLayers, &Place, FString(), Arrays, Error)) return nullptr;
    TMap<FSCTextureKey, UTexture2D*> EmptyTextures;
    TArray<FString> Warnings;
    UMaterialInstanceDynamic* Material = FSCMaterialBuilder::Create(Desc, EmptyTextures, &Place, Warnings);
    if (!Material || !Warnings.IsEmpty())
    {
        Error = TEXT("the ground's material: ") + FString::Join(Warnings, TEXT("; "));
        return nullptr;
    }
    Arrays.ApplyToDynamic(*Material);
    Place.SourcePaths.Add(Arrays.Color, Arrays.SourceKeyPrefix + TEXT("_Color"));
    Place.SourcePaths.Add(Arrays.Normal, Arrays.SourceKeyPrefix + TEXT("_Normal"));
    Place.SourcePaths.Add(Arrays.SmoothHeight, Arrays.SourceKeyPrefix + TEXT("_SmoothHeight"));
    Place.Materials.Add(Material);
    return Material;
}

/** What a hit reports: a material that is only a surface's name, as the import's colliders have it. */
UMaterialInterface* SurfaceMaterial(ASCVehicle& Place, const FString& Surface, TMap<FString, UMaterialInterface*>& Known)
{
    if (UMaterialInterface** Found = Known.Find(Surface)) return *Found;
    UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), &Place);
    if (!Surface.IsEmpty())
    {
        USCFootSurface* Physical = NewObject<USCFootSurface>(&Place);
        Physical->Surface = FName(*Surface);
        USCFootSurface::Bind(*Material, Physical);
    }
    Place.Materials.Add(Material);
    return Known.Add(Surface, Material);
}

template <typename T> T* AddComponent(ASCVehicle& Place, const FString& Name)
{
    T* Component = NewObject<T>(&Place, FName(*Name));
    Component->SetMobility(EComponentMobility::Movable);
    Component->SetupAttachment(Place.GetRootComponent());
    Place.AddInstanceComponent(Component);
    return Component;
}
} // namespace

FString SCPrepareValley::StampLines(const FStamp& S)
{
    return FString::Printf(TEXT("key=%s\nkit=%s\npack=%s\nwriter=%s\nleaves=%s"), *S.Key, *S.Kit, *S.Pack, *S.Writer, *S.Leaves);
}

FString SCPrepareValley::LeafSettings(TOptional<int32> OutlineVersion)
{
    const auto& Vars = IConsoleManager::Get();
    const auto* Cut = Vars.FindConsoleVariable(TEXT("sc.Import.CutLeaves"));
    const auto* Error = Vars.FindConsoleVariable(TEXT("sc.Import.LeafErrorTexels"));
    if (!Cut || !Cut->GetInt() || !Error) return TEXT("wind5:uncut");

    const auto* Pixels = Vars.FindConsoleVariable(TEXT("r.Nanite.MaxPixelsPerEdge"));
    const auto* Foliage = Vars.FindConsoleVariable(TEXT("r.Nanite.Foliage"));
    const auto* Voxels = Vars.FindConsoleVariable(TEXT("r.Nanite.AllowVoxels"));
    return FString::Printf(TEXT("wind5:%d:%.9g:%.9g:%d:%d"), OutlineVersion.Get(FSCMeshImporter::LeafOutlineVersion()),
        Error->GetFloat(), Pixels ? Pixels->GetFloat() : 0.f, Foliage ? Foliage->GetInt() : 0, Voxels ? Voxels->GetInt() : 0);
}

bool SCPrepareValley::ReadStamp(const FString& Level, FStamp& Out)
{
    Out = FStamp();
    TArray<FString> Lines;
    if (Level.IsEmpty() || !FFileHelper::LoadFileToStringArray(Lines, *FUCPrepared::StampFile(Level))) return false;
    for (int32 I = 3; I < Lines.Num(); ++I) // after the format, the build and the save's id
    {
        FString Key, Value;
        if (!Lines[I].Split(TEXT("="), &Key, &Value)) continue;
        if (Key == TEXT("key")) Out.Key = Value;
        else if (Key == TEXT("kit")) Out.Kit = Value;
        else if (Key == TEXT("pack")) Out.Pack = Value;
        else if (Key == TEXT("writer")) Out.Writer = Value;
        else if (Key == TEXT("leaves")) Out.Leaves = Value;
    }
    return !Out.Key.IsEmpty() && !Out.Kit.IsEmpty() && !Out.Pack.IsEmpty() && !Out.Writer.IsEmpty() && !Out.Leaves.IsEmpty();
}

bool SCPrepareValley::Write(const FString& Id, const FUCScenario::FValley& Key, const FString& Writer, const FString& ArchivePath,
                            const FString& ArchiveBuild, FPackWriter WritePack, FFiles& Out, FString& Error)
{
    Out = FFiles();
    Out.Folder = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/valley"), Id);
    Out.KitFolder = Out.Folder / TEXT("kit");
    // Nothing of an earlier run stays: the kit's folder is read whole.
    IFileManager& Files = IFileManager::Get();
    if (Files.DirectoryExists(*Out.Folder) && !Files.DeleteDirectory(*Out.Folder, false, true))
    {
        Error = TEXT("cannot delete ") + Out.Folder;
        return false;
    }
    const FString KeyFile = Out.Folder / TEXT("key.json"), KitFile = Out.KitFolder / TEXT("kit.json");
    if (!FFileHelper::SaveStringToFile(Key.KeyJson(), *KeyFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("cannot write ") + KeyFile;
        return false;
    }
    FString Text;
    double Seconds = 0;
    if (!SCPrepareDeep::RunWriter(Writer, FString::Printf(TEXT("--p4k \"%s\" kit --key \"%s\" \"%s\""), *ArchivePath, *KeyFile, *Out.KitFolder), Text, Seconds, Error))
        return false;
    // "<path> <bytes> bytes <digest> meshes=<n> archive=<build>"
    const FString Last = SCPrepareDeep::LastLine(Text);
    if (!SCPrepareDeep::FileDigest(KitFile, Out.Stamp.Kit, Error)) return false;
    if (!Last.Contains(TEXT(" bytes ") + Out.Stamp.Kit + TEXT(" "), ESearchCase::CaseSensitive))
    {
        Error = FString::Printf(TEXT("scviewer kit: %s has the digest %s, the command printed: %s"), *KitFile, *Out.Stamp.Kit, *Last.Right(500));
        return false;
    }
    if (const FString Build = SCPrepareDeep::Token(Last, TEXT("archive")); Build != ArchiveBuild)
    {
        Error = FString::Printf(TEXT("scviewer kit read archive build \"%s\", the session's is %s"), *Build, *ArchiveBuild);
        return false;
    }
    UE_LOGF(LogSCPrepareValley, Display, "SC_PREPARE valley kit %ls seconds=%.1f", *Last, Seconds);
    Out.Stamp.Leaves = LeafSettings();
    return WritePack(FString::Printf(TEXT("valley --kit \"%s\" --key \"%s\" --id \"%s\" \"%s\""), *KitFile, *KeyFile, *Id, *Out.Pack()), Out.Pack(),
                     Out.Stamp.Pack, Error) &&
           SCPrepareDeep::FileDigest(KeyFile, Out.Stamp.Key, Error) && SCPrepareDeep::FileDigest(Writer, Out.Stamp.Writer, Error);
}

bool SCPrepareValley::Read(const FFiles& Files, FValley& Out, FString& Error)
{
    Out = FValley();
    const FString KitFile = Files.KitFolder / TEXT("kit.json");
    const TSharedPtr<FJsonObject> Kit = LoadJson(KitFile, Error);
    const TSharedPtr<FJsonObject> Root = Kit ? LoadJson(Files.Folder / TEXT("valley.json"), Error) : nullptr;
    if (!Root) return false;
    // Every file that the valley names, by its bytes; the kit it was made from is this one.
    const auto Fits = [&Error](const FString& File, const FString& Want) {
        FString Digest;
        if (!SCPrepareDeep::FileDigest(File, Digest, Error)) return false;
        if (Digest == Want) return true;
        Error = FString::Printf(TEXT("%s has the digest %s, valley.json names %s"), *File, *Digest, *Want);
        return false;
    };
    if (!Fits(KitFile, Text(*Root, TEXT("kit")))) return false;
    const TSharedPtr<FJsonObject>* Names = nullptr;
    Root->TryGetObjectField(TEXT("files"), Names);
    for (const TCHAR* Name : {TEXT("contact.bin"), TEXT("env.ucpack"), TEXT("ground_core.bin"), TEXT("ground_ring.bin"), TEXT("height_core.bin"),
                              TEXT("height_ring.bin"), TEXT("instances.bin")})
        if (!Fits(Files.Folder / Name, Names ? Text(**Names, Name) : FString())) return false;

    const TArray<TSharedPtr<FJsonValue>>*Meshes = nullptr, *Grounds = nullptr, *Layers = nullptr, *Tiles = nullptr;
    if (!Kit->TryGetArrayField(TEXT("meshes"), Meshes) || !Kit->TryGetArrayField(TEXT("ground"), Grounds))
    {
        Error = KitFile + TEXT(" has no meshes or no ground");
        return false;
    }
    if (!Root->TryGetArrayField(TEXT("ground"), Layers) || Layers->IsEmpty() || Layers->Num() > 4 || !Root->TryGetArrayField(TEXT("tiles"), Tiles))
    {
        Error = TEXT("valley.json names no tiles, or not one to four ground layers");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Value : *Meshes)
    {
        const TSharedPtr<FJsonObject> O = Value->AsObject();
        if (!O) continue;
        Out.Meshes.Add({Text(*O, TEXT("glb")), Text(*O, TEXT("surface")), Text(*O, TEXT("kind")) == TEXT("plant")});
    }
    const TArray<TSharedPtr<FJsonValue>>* Species;
    const auto IsLiving = [](const FJsonObject& Variant) {
        bool bLitter = false;
        double Tag = 1.;
        Variant.TryGetBoolField(TEXT("litter"), bLitter);
        Variant.TryGetNumberField(TEXT("biome_tag"), Tag);
        // Upright stumps still take part in scatter, but share the untagged state of fallen wood.
        return !bLitter && Tag != 0.;
    };
    if (Kit->TryGetArrayField(TEXT("species"), Species))
        for (const auto& Entry : *Species)
        {
            const auto SpeciesRecord = Entry->AsObject();
            const TArray<TSharedPtr<FJsonValue>>* Variants;
            if (!SpeciesRecord || !SpeciesRecord->TryGetArrayField(TEXT("variants"), Variants)) continue;
            // A species with an authored stem collider also has woody variants that omit their own collider.
            const bool bWoody = Variants->ContainsByPredicate([&](const auto& Variant) {
                const auto Record = Variant->AsObject();
                int32 Index, Stem = 0;
                if (!Record || !IsLiving(*Record) || !Record->TryGetNumberField(TEXT("mesh"), Index) || !Meshes->IsValidIndex(Index)) return false;
                const auto Mesh = (*Meshes)[Index]->AsObject();
                return Mesh && Mesh->TryGetNumberField(TEXT("stem_mm"), Stem) && Stem > 0;
            });
            for (const auto& Variant : *Variants)
            {
                const auto Record = Variant->AsObject();
                int32 Index;
                if (!Record || !IsLiving(*Record) || !Record->TryGetNumberField(TEXT("mesh"), Index) || !Out.Meshes.IsValidIndex(Index)) continue;
                auto& Mesh = Out.Meshes[Index];
                Mesh.bWindCover = !bWoody && (!Mesh.bLiving || Mesh.bWindCover);
                Mesh.bLiving = Mesh.bPlant;
            }
        }
    FString KitJson, ValleyJson;
    if (!FFileHelper::LoadFileToString(KitJson, *KitFile) || !FFileHelper::LoadFileToString(ValleyJson, *(Files.Folder / TEXT("valley.json"))) ||
        !FSCMaterialBuilder::DescribeGround(KitJson, ValleyJson, Out.Ground, Error))
        return false;
    for (const FString& Warning : Out.Ground.Warnings) UE_LOGF(LogSCPrepareValley, Warning, "SC_PREPARE valley %ls", *Warning);
    for (const TSharedPtr<FJsonValue>& Value : *Layers) Out.Surfaces.Add(Text(*(*Grounds)[int32(Value->AsNumber())]->AsObject(), TEXT("surface")));
    if (!ReadGrid(*Root, TEXT("core"), Files.Folder, Out.Core, Error) || !ReadGrid(*Root, TEXT("ring"), Files.Folder, Out.Ring, Error)) return false;
    if (Root->HasField(TEXT("far")))
    {
        for (const TCHAR* Name : {TEXT("height_far.bin"), TEXT("ground_far.bin")})
            if (!Fits(Files.Folder / Name, Text(**Names, Name))) return false;
        if (!ReadGrid(*Root, TEXT("far"), Files.Folder, Out.Far, Error)) return false;
        const int64 RingHalf = int64(Out.Ring.Posts - 1) * Out.Ring.StepMm / 2;
        const int64 FarHalf = int64(Out.Far.Posts - 1) * Out.Far.StepMm / 2;
        const int64 Tile = int64(Out.Far.TileQuads) * Out.Far.StepMm;
        if (Out.Far.StepMm % Out.Ring.StepMm || Tile != RingHalf || FarHalf <= RingHalf || FarHalf > MAX_int32 / 2 || FarHalf % Tile)
        {
            Error = TEXT("valley.json: the far grid does not join the ring");
            return false;
        }
    }
    if ((**Names).HasField(TEXT("cover_core.bin")))
    {
        FGrid* Grids[] = {&Out.Core, &Out.Ring, &Out.Far};
        const TCHAR* CoverFiles[] = {TEXT("cover_core.bin"), TEXT("cover_ring.bin"), TEXT("cover_far.bin")};
        for (int32 I = 0; I < UE_ARRAY_COUNT(Grids); ++I)
        {
            FGrid& Grid = *Grids[I];
            const FString File = Files.Folder / CoverFiles[I];
            if (Grid.Posts && (!Fits(File, Text(**Names, CoverFiles[I])) || !LoadBytes(File, int64(Grid.Posts) * Grid.Posts * 2, Grid.Cover, Error)))
                return false;
        }
    }

    TArray<uint8> Bytes;
    if (!LoadBytes(Files.Folder / TEXT("instances.bin"), -1, Bytes, Error)) return false;
    FCursor I{Bytes};
    while (I.At + 32 <= Bytes.Num())
    {
        FInstance& N = Out.Instances.AddDefaulted_GetRef();
        N.Mesh = I.Next<uint16>();
        N.bCover = (I.Next<uint16>() & 2) != 0;
        int32 P[3];
        for (int32& V : P) V = I.Next<int32>();
        double Q[4];
        for (double& V : Q) V = I.Next<int16>() / 32767.0;
        const double Scale = I.Next<uint16>() / 10000.0;
        N.Transform = FTransform(FQuat(Q[0], Q[1], Q[2], Q[3]).GetNormalized(), FVector(P[0], P[1], P[2]) / 10.0, FVector(Scale));
        for (int32 K = 0; K < 2; ++K) N.Custom[K] = I.Next<uint8>() / 255.f;
        for (int32 K = 2; K < 4; ++K) N.Custom[K] = I.Next<uint16>() / 65535.f;
    }
    if (!I.Ended() || Out.Instances.ContainsByPredicate([&Out](const FInstance& N) { return !Out.Meshes.IsValidIndex(N.Mesh); }))
    {
        Error = TEXT("instances.bin does not end with an instance, or places a mesh that the kit has not");
        return false;
    }

    if (!LoadBytes(Files.Folder / TEXT("contact.bin"), -1, Bytes, Error)) return false;
    FCursor C{Bytes};
    int32 First = 0;
    for (const TSharedPtr<FJsonValue>& Value : *Tiles)
    {
        FTile T;
        const TSharedPtr<FJsonObject> O = Value->AsObject();
        const FString Grid = O ? Text(*O, TEXT("grid")) : FString();
        T.bRing = Grid == TEXT("ring");
        const FGrid& G = T.bRing ? Out.Ring : Out.Core;
        const int32 Along = (G.Posts - 1) / G.TileQuads;
        if ((!T.bRing && Grid != TEXT("core")) || !O->TryGetNumberField(TEXT("ix"), T.X) || !O->TryGetNumberField(TEXT("iy"), T.Y) ||
            !O->TryGetNumberField(TEXT("first"), T.First) || !O->TryGetNumberField(TEXT("count"), T.Count) || T.X < 0 || T.X >= Along || T.Y < 0 ||
            T.Y >= Along || T.First != First || T.Count < 0 || T.Count > Out.Instances.Num() - First)
        {
            Error = FString::Printf(TEXT("valley.json: tile %d does not fit its grid or the instances"), Out.Tiles.Num());
            return false;
        }
        First += T.Count;
        Out.Tiles.Add(T);
        TArray<FTriangle>& Contact = Out.Contact.AddDefaulted_GetRef();
        const uint32 Count = C.Next<uint32>();
        if (C.Overran() || int64(Count) * 40 > Bytes.Num() - C.At)
        {
            Error = TEXT("contact.bin ends within the tile ") + T.Name();
            return false;
        }
        Contact.SetNum(Count);
        for (FTriangle& Triangle : Contact)
        {
            for (FIntVector& P : Triangle.Corners)
                for (int32 K = 0; K < 3; ++K) P[K] = C.Next<int32>();
            Triangle.Mesh = C.Next<uint32>();
            if (Triangle.Mesh > uint32(Out.Meshes.Num()))
            {
                Error = TEXT("contact.bin names a mesh that the kit has not");
                return false;
            }
        }
    }
    if (First != Out.Instances.Num() || !C.Ended())
    {
        Error = TEXT("instances.bin or contact.bin holds more than valley.json's tiles");
        return false;
    }
    return true;
}

namespace
{
FSCTerrainTile MakeGroundTile(const FGrid& G, int32 TileX, int32 TileY, const FGrid* Outside)
{
    FSCTerrainTile Out;
    Out.Quads = G.TileQuads;
    Out.StepMm = G.StepMm;
    const int32 Middle = (G.Posts - 1) / 2;
    const FIntPoint Low(TileX * G.TileQuads, TileY * G.TileQuads);
    int32 Least = MAX_int32, Most = MIN_int32;
    for (int32 Y = Low.Y - 1; Y <= Low.Y + G.TileQuads + 1; ++Y)
        for (int32 X = Low.X - 1; X <= Low.X + G.TileQuads + 1; ++X)
        {
            const FIntPoint In(FMath::Clamp(X, 0, G.Posts - 1), FMath::Clamp(Y, 0, G.Posts - 1));
            const bool bInside = In == FIntPoint(X, Y);
            const int32 Height = bInside ? G.Heights[Y * G.Posts + X]
                : FMath::RoundToInt32(Outside ? OnGrid(*Outside, double(X - Middle) * G.StepMm, double(Y - Middle) * G.StepMm)
                                             : Beyond(G, X, Y));
            Out.Heights.Add(Height);
            Out.Weights.Add(G.Weights[In.Y * G.Posts + In.X]);
            if (!G.Cover.IsEmpty())
            {
                const int32 At = 2 * (In.Y * G.Posts + In.X);
                Out.Cover.Emplace(G.Cover[At] / 255.f, G.Cover[At + 1] / 255.f);
            }
            if (bInside)
            {
                Least = FMath::Min(Least, Height);
                Most = FMath::Max(Most, Height);
            }
        }
    Out.CentreMm = FIntVector((Low.X - Middle) * G.StepMm + G.TileQuads * G.StepMm / 2, (Low.Y - Middle) * G.StepMm + G.TileQuads * G.StepMm / 2,
                              FMath::RoundToInt32((double(Least) + Most) / 2.0 / CentreStepMm) * CentreStepMm);
    return Out;
}
} // namespace

FSCTerrainTile SCPrepareValley::GroundTile(const FValley& Valley, const FTile& Tile)
{
    return Tile.bRing ? MakeGroundTile(Valley.Ring, Tile.X, Tile.Y, Valley.Far.Posts ? &Valley.Far : nullptr)
                      : MakeGroundTile(Valley.Core, Tile.X, Tile.Y, &Valley.Ring);
}

ASCVehicle* SCPrepareValley::Place(UWorld& World, const FValley& Valley, const FString& KitFolder, const FString& Source,
    double FloorZ, FString& Error, const FString& WindRoot)
{
    // The kit as any package: its meshes and materials come from here, not its layout. No collision: that is the tiles'.
    FSCFolderPackageSource Package(KitFolder);
    FSCImportOptions Options;
    Options.World = &World;
    Options.ScenePath = FSCPlayerKit::FindRootScene(Package);
    Options.bBuildCollision = false;
    Options.bPublish = false;
    Options.bReplacePrevious = false;
    Options.bImportClips = false;
    FSCImportResult Result;
    if (Options.ScenePath.IsEmpty() || !FSCImporter::Import(Package, Options, Result) || !Result.Vehicle.Get())
    {
        Error = FString::Printf(TEXT("%s: %s"), *KitFolder, Options.ScenePath.IsEmpty() ? TEXT("no single root scene.json") : *Result.Error);
        return nullptr;
    }
    ASCVehicle* Kit = Result.Vehicle.Get();
    ASCVehicle* Place = World.SpawnActor<ASCVehicle>(FVector(0, 0, FloorZ), FRotator::ZeroRotator);
    if (!Place)
    {
        Error = TEXT("cannot place the valley's actor");
        return nullptr;
    }
    Place->SetActorLabel(FPaths::GetCleanFilename(Source));
    Place->Meshes = Kit->Meshes;
    Place->Textures = Kit->Textures;
    Place->Materials = Kit->Materials;
    Place->SourcePaths = Kit->SourcePaths;
    const bool bPrepareWind = !WindRoot.IsEmpty();
    FSCSceneManifest WindManifest;
    TMap<FString, TArray<const FSCMaterialSet*>> WindSidecars;
    TMap<TPair<int32, int32>, SCPreparePlantWind::FAsset> WindAssets;
    const FLinearColor Air = SCPlantWind::Read(World);
    const FVector WindDirection = FVector(Air.R, Air.G, 0.).GetSafeNormal();
    if (bPrepareWind)
    {
        Place->Tags.Add(SCPlantWind::Tag);
        if (!FSCPackageReader::Read(Package, WindManifest, Error, Options.ScenePath)) return nullptr;
        const auto Stash = [&](const FSCSceneInstance& Instance)
        {
            auto* Sidecar = WindManifest.Materials.FindByPredicate([&](const FSCMaterialSet& Material) {
                return Material.Path == Instance.MaterialSidecar;
            });
            if (Sidecar) WindSidecars.FindOrAdd(Instance.MeshAsset).AddUnique(Sidecar);
        };
        Stash(WindManifest.Root);
        for (const auto& Child : WindManifest.Children) Stash(Child);
        for (const auto& Interior : WindManifest.Interiors)
            for (const auto& Instance : Interior.Placements) Stash(Instance);
    }
    TArray<UObject*> Moved;
    GetObjectsWithOuter(Kit, Moved, EGetObjectsFlags::None);
    for (UObject* Object : Moved)
        if (Object->IsA<UTexture2D>() || Object->IsA<UMaterialInterface>() || Object->IsA<USCFootSurface>())
            Object->Rename(nullptr, Place, REN_DontCreateRedirectors | REN_NonTransactional);

    // What each GLB is drawn with: a mesh can be split into an opaque and a translucent part. One placement of it counts.
    TMap<FName, TArray<const UStaticMeshComponent*>> Parts;
    TArray<UStaticMeshComponent*> Components;
    Kit->GetComponents(Components);
    for (const UStaticMeshComponent* C : Components)
    {
        if (C->ComponentTags.IsEmpty() || C->ComponentHasTag(TEXT("SCGameCollision")) || !C->GetStaticMesh()) continue;
        TArray<const UStaticMeshComponent*>& Of = Parts.FindOrAdd(C->ComponentTags[0]);
        if (Of.IsEmpty() || Of[0]->GetAttachParent() == C->GetAttachParent()) Of.Add(C);
    }
    double ReferenceHeight = 0.;
    for (const FKitMesh& Entry : Valley.Meshes)
        if (Entry.bLiving && !Entry.bWindCover)
            if (const auto* Drawing = Parts.Find(FName(*Entry.Glb)))
                for (const auto* Component : *Drawing)
                    ReferenceHeight = FMath::Max(ReferenceHeight, Component->GetStaticMesh()->GetBoundingBox().GetSize().Z);
    UMaterialInstanceDynamic* Ground = GroundMaterial(*Place, Package, Valley.Ground, Error);
    if (!Ground) return nullptr;
    Ground->SetScalarParameterValue(TEXT("UseCoverWeights"), Valley.Core.Cover.IsEmpty() ? 0.f : 1.f);
    Ground->SetScalarParameterValue(TEXT("CoreHalfM"), float(Valley.Core.Posts - 1) * Valley.Core.StepMm / 2000.f);

    // Size the shared 2D layer atlas from the exact number of valley ground tiles (core + ring + far).
    int32 FarTileCount = 0;
    int32 MaxQuads = FMath::Max(Valley.Core.TileQuads, Valley.Ring.TileQuads);
    if (Valley.Far.Posts)
    {
        const int32 FarAlong = (Valley.Far.Posts - 1) / Valley.Far.TileQuads;
        FarTileCount = FarAlong * FarAlong - 4;
        MaxQuads = FMath::Max(MaxQuads, Valley.Far.TileQuads);
    }
    FSCTerrainLayerAtlas Atlas;
    const int32 TotalGroundTiles = FMath::Max(1, Valley.Tiles.Num() + FarTileCount);
    if (!Atlas.Init(MaxQuads + 1, TotalGroundTiles, 0, Place, /*bKeepCpuMirror*/ true))
    {
        Error = TEXT("cannot initialize the valley ground layer atlas");
        return nullptr;
    }

    const auto AddGround = [&](FSCTerrainTile Posts, const FString& Name, const TCHAR* GridName) {
        Posts.bUV0FromCentre = true;
        UStaticMesh* Mesh = SCTerrainTile::Build(Posts, Place, FName(*(TEXT("SM_Ground_") + Name)));
        if (!Mesh)
        {
            Error = TEXT("the ground tile ") + Name + TEXT(" was not built (TERRAIN_TILE in the log)");
            return false;
        }
        const int32 Slot = Atlas.Acquire();
        if (Slot == INDEX_NONE || !Atlas.UploadTile(Slot, Posts))
        {
            Error = TEXT("the ground layer atlas could not store tile ") + Name;
            return false;
        }
        Place->Meshes.Add(Mesh);
        Place->SourcePaths.Add(Mesh, FString::Printf(TEXT("%s/height_%s.bin/%s"), *Source, GridName, *Name));
        UStaticMeshComponent* Drawn = AddComponent<UStaticMeshComponent>(*Place, TEXT("Ground_") + Name);
        Drawn->SetRelativeLocation(FVector(Posts.CentreMm) / 10.0);
        Drawn->SetStaticMesh(Mesh);
        SCTerrainTile::SetUp(*Drawn, Ground);
        Drawn->SetDefaultCustomPrimitiveDataFloat(0, float(Posts.CentreMm.X) / 1000.f);
        Drawn->SetDefaultCustomPrimitiveDataFloat(1, float(Posts.CentreMm.Y) / 1000.f);
        Drawn->SetCustomPrimitiveDataFloat(0, float(Posts.CentreMm.X) / 1000.f);
        Drawn->SetCustomPrimitiveDataFloat(1, float(Posts.CentreMm.Y) / 1000.f);
        FSCTerrainLayerAtlas::SetComponentSlot(*Drawn, Slot, float(Posts.StepMm) / 1000.f, Posts.Quads, /*bPersistDefault*/ true);
        Drawn->RegisterComponent();
        return true;
    };
    if (const FGrid& Far = Valley.Far; Far.Posts)
    {
        const int32 Tiles = (Far.Posts - 1) / Far.TileQuads;
        const int32 FirstRingTile = Tiles / 2 - 1;
        for (int32 Y = 0; Y < Tiles; ++Y)
            for (int32 X = 0; X < Tiles; ++X)
            {
                if (X >= FirstRingTile && X <= FirstRingTile + 1 && Y >= FirstRingTile && Y <= FirstRingTile + 1) continue;
                const FString Name = FString::Printf(TEXT("far_%d_%d"), X, Y);
                if (!AddGround(MakeGroundTile(Far, X, Y, nullptr), Name, TEXT("far"))) return nullptr;
            }
    }
    TMap<FString, UMaterialInterface*> SurfaceMaterials;
    TArray<FVector2d> PlantScales;
    PlantScales.Init(FVector2d(TNumericLimits<double>::Max(), 0), Valley.Meshes.Num());
    for (const auto& Instance : Valley.Instances)
        if (Valley.Meshes[Instance.Mesh].bPlant)
        {
            const FVector S = Instance.Transform.GetScale3D().GetAbs();
            auto& Range = PlantScales[Instance.Mesh];
            Range.X = FMath::Min(Range.X, S.GetMin());
            Range.Y = FMath::Max(Range.Y, S.GetMax());
        }
    TMap<TPair<int32, const UStaticMesh*>, TOptional<SCFoliageWind::FCutoff>> PlantWind;
    // Nanite reserves transforms per component, even when the provider is shared.
    TMap<FIntVector, UInstancedSkinnedMeshComponent*> WindComponents;
    int32 Colliders = 0, Groups = 0;
    for (int32 Index = 0; Index < Valley.Tiles.Num(); ++Index)
    {
        const FTile& Tile = Valley.Tiles[Index];
        const FString Name = Tile.Name();
        const FSCTerrainTile Posts = GroundTile(Valley, Tile);
        const FVector Centre = FVector(Posts.CentreMm) / 10.0;
        if (!AddGround(Posts, Name, Tile.bRing ? TEXT("ring") : TEXT("core"))) return nullptr;

        TArray<FString> Surfaces;
        FSCDerivedMesh Contact = ContactMesh(Valley, Valley.Contact[Index], Posts.CentreMm, Surfaces);
        FSCMeshBuildStats Stats;
        UStaticMesh* Collider = Surfaces.IsEmpty() ? nullptr
            : !FSCMeshes::DeriveCollision(Contact, Error)
                ? nullptr
                : FSCMeshes::Instantiate(Contact, Place, FName(*(TEXT("SM_Contact_") + Name)), /*bBuildCollision*/ true, nullptr, Stats, Error);
        if (!Collider)
        {
            Error = FString::Printf(TEXT("the collider of the tile %s: %s"), *Name, Surfaces.IsEmpty() ? TEXT("no triangles") : *Error);
            return nullptr;
        }
        Colliders += Stats.CollisionTriangles;
        Place->Meshes.Add(Collider);
        Place->SourcePaths.Add(Collider, FString::Printf(TEXT("%s/contact.bin/%s"), *Source, *Name));
        UStaticMeshComponent* Hidden = AddComponent<UStaticMeshComponent>(*Place, TEXT("Contact_") + Name);
        Hidden->SetRelativeLocation(Centre);
        Hidden->SetStaticMesh(Collider);
        for (int32 Slot = 0; Slot < Surfaces.Num(); ++Slot) Hidden->SetMaterial(Slot, SurfaceMaterial(*Place, Surfaces[Slot], SurfaceMaterials));
        // It alone answers traces, the camera and what moves (a ship's colliders answer the pawn only: its drawn parts
        // answer the traces, and here they have no collision).
        Hidden->SetCollisionProfileName(TEXT("BlockAll"));
        Hidden->ComponentTags.Add(TEXT("SCGameCollision"));
        Hidden->SetVisibility(false);
        Hidden->SetHiddenInGame(true);
        Hidden->CastShadow = false;
        Hidden->bAffectDistanceFieldLighting = false;
        Hidden->bAffectDynamicIndirectLighting = false;
        Hidden->bVisibleInRayTracing = false;
        Hidden->RegisterComponent();

        TMap<TPair<int32, bool>, TArray<int32>> Same; // by mesh and cover, in the file's order
        for (int32 I = Tile.First; I < Tile.First + Tile.Count; ++I) Same.FindOrAdd({Valley.Instances[I].Mesh, Valley.Instances[I].bCover}).Add(I);
        for (const auto& [Which, Members] : Same)
        {
            const FKitMesh& What = Valley.Meshes[Which.Key];
            const TArray<const UStaticMeshComponent*>* Drawing = Parts.Find(FName(*What.Glb));
            if (!Drawing)
            {
                Error = FString::Printf(TEXT("the kit's package places no %s"), *What.Glb);
                return nullptr;
            }
            for (int32 Part = 0; Part < Drawing->Num(); ++Part)
            {
                const UStaticMeshComponent* From = (*Drawing)[Part];
                const FString ComponentName = FString::Printf(TEXT("Kit_%s_%d_%d_%d"), *Name, Which.Key, Which.Value ? 1 : 0, Part);
                const auto CopyAppearance = [&](UMeshComponent& To, bool bCopyMaterials = true) {
                    if (bCopyMaterials)
                        for (int32 Slot = 0; Slot < From->OverrideMaterials.Num(); ++Slot)
                            if (From->OverrideMaterials[Slot]) To.SetMaterial(Slot, From->OverrideMaterials[Slot]);
                    To.CastShadow = From->CastShadow;
                    To.bAffectDistanceFieldLighting = From->bAffectDistanceFieldLighting;
                    To.bAffectDynamicIndirectLighting = From->bAffectDynamicIndirectLighting;
                    To.SetVisibility(From->GetVisibleFlag());
                    To.SetCollisionProfileName(TEXT("NoCollision"));
                    To.ComponentTags = {From->ComponentTags[0]};
                    if (Which.Value) To.ComponentTags.Add(TEXT("SCCover"));
                };
                const TOptional<SCFoliageWind::FCutoff>* Safe = nullptr;
                if (What.bLiving)
                {
                    const TPair<int32, const UStaticMesh*> Key(Which.Key, From->GetStaticMesh());
                    Safe = PlantWind.Find(Key);
                    if (!Safe)
                    {
                        const FVector S = From->GetRelativeScale3D().GetAbs();
                        const auto Scale = PlantScales[Which.Key];
                        Safe = &PlantWind.Add(Key, SCFoliageWind::ForMesh(*Key.Value, FVector2d(Scale.X * S.GetMin(), Scale.Y * S.GetMax())));
                        if (*Safe)
                            UE_LOGF(LogSCPrepareValley, Display, "SC_PREPARE plant wind mesh=%ls voxel_cm=%.6f wpo_cm=%d",
                                   *What.Glb, (*Safe)->FinestVoxelCm, (*Safe)->DistanceCm);
                    }
                }
                const bool bSkin = bPrepareWind && What.bLiving && (!What.bWindCover ||
                    (Safe && *Safe && (*Safe)->DistanceCm < SCPlantWind::CoverDistanceCm));
                if (bSkin)
                {
                    auto& Asset = WindAssets.FindOrAdd({Which.Key, Part});
                    const FString Path = WindRoot / FString::Printf(TEXT("Plant_%d_%d"), Which.Key, Part);
                    if (!Asset.Mesh && !Asset.Build(Package, What.Glb, WindSidecars.FindRef(What.Glb), *From, Path, ReferenceHeight, What.bWindCover, Error))
                    {
                        Error = What.Glb + TEXT(": ") + Error;
                        return nullptr;
                    }
                    auto*& To = WindComponents.FindOrAdd(FIntVector(Which.Key, Part, int32(Which.Value)));
                    if (!To)
                    {
                        const FString WindName = FString::Printf(TEXT("Wind_%d_%d_%d"), Which.Key, Part, int32(Which.Value));
                        To = AddComponent<UInstancedSkinnedMeshComponent>(*Place, WindName);
                        if (!Asset.Bind(*To, *From, Error)) return nullptr;
                        CopyAppearance(*To, false);
                        To->ComponentTags.Add(SCPlantWind::Tag);
                        if (What.bWindCover) To->ComponentTags.Add(SCPlantWind::CoverTag);
                        To->SetNumCustomDataFloats(4);
                        ++Groups;
                    }
                    for (const int32 I : Members)
                    {
                        const FInstance& Instance = Valley.Instances[I];
                        const FTransform Local = From->GetRelativeTransform() * Instance.Transform;
                        const FTransform At = Local * Place->GetActorTransform();
                        const auto Id = To->AddInstance(Local, SCPlantWind::Track(At, WindDirection, Instance.Custom[2]));
                        if (!To->SetCustomData(Id, MakeArrayView(Instance.Custom, 4)))
                        {
                            Error = TEXT("could not save the skinned plant's instance data");
                            return nullptr;
                        }
                    }
                    continue;
                }
                auto* To = AddComponent<UInstancedStaticMeshComponent>(*Place, ComponentName);
                To->SetStaticMesh(From->GetStaticMesh());
                CopyAppearance(*To);
                if (What.bPlant)
                {
                    const int32 Distance = !What.bLiving ? 0 : bPrepareWind ? SCPlantWind::CoverDistanceCm
                        : Safe && *Safe ? (*Safe)->DistanceCm : WindDistance;
                    To->SetEvaluateWorldPositionOffset(Distance > 0);
                    To->SetWorldPositionOffsetDisableDistance(Distance);
                    if (Safe && *Safe) To->ComponentTags.Add(TEXT("SCVoxelWind"));
                }
                TArray<FTransform> Transforms;
                TArray<float> Custom;
                for (const int32 I : Members)
                {
                    Transforms.Add(From->GetRelativeTransform() * Valley.Instances[I].Transform);
                    Custom.Append(Valley.Instances[I].Custom, 4);
                    if (bPrepareWind && What.bLiving && What.bWindCover)
                        Custom[Custom.Num() - 2] = SCPlantWind::Phase(Transforms.Last().GetLocation(), WindDirection, Valley.Instances[I].Custom[2]);
                }
                To->SetNumCustomDataFloats(4);
                To->AddInstances(Transforms, false);
                To->SetCustomData(0, Members.Num() - 1, Custom);
                To->RegisterComponent();
                ++Groups;
            }
        }
    }
    if (!Atlas.FlushCpuMirrorToBulkData())
    {
        Error = TEXT("cannot flush the valley ground layer atlas");
        return nullptr;
    }
    Atlas.BindMaterial(*Ground);
    Place->Textures.Add(Atlas.GetTexture());
    Place->SourcePaths.Add(Atlas.GetTexture(), Source + TEXT("/ground_layer_atlas"));
    for (const auto& [Key, Component] : WindComponents) Component->RegisterComponent();
    Kit->Destroy();
    Place->bCollisionBuilt = Place->bCollisionReady = true;
    UE_LOGF(LogSCPrepareValley, Display, "SC_PREPARE valley %ls tiles=%d instances=%d instanced_components=%d meshes=%d collision_triangles=%d warnings=%d",
           *Source, Valley.Tiles.Num(), Valley.Instances.Num(), Groups, Valley.Meshes.Num(), Colliders, Result.Warnings.Num());
    return Place;
}

void SCPrepareValley::AddSky(UWorld& World)
{
    // As viewer/scripts/create_viewer.py lights Viewer_Daylight. The exposure is the session's own (SCViewerExposure).
    auto* Sun = World.SpawnActor<ADirectionalLight>(FVector(0, 0, 600), FRotator(-45, -30, 0));
    Sun->SetActorLabel(TEXT("Sun"));
    Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
    Sun->GetLightComponent()->SetIntensity(100000.f); // lux, a clear day
    auto* Sky = World.SpawnActor<ASkyLight>(FVector(0, 0, 800), FRotator::ZeroRotator);
    Sky->SetActorLabel(TEXT("Sky light"));
    Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
    Sky->GetLightComponent()->bRealTimeCapture = true;
    auto* Atmosphere = World.SpawnActor<ASkyAtmosphere>();
    Atmosphere->SetActorLabel(TEXT("Sky atmosphere"));
    Atmosphere->GetComponent()->SetAerialPespectiveViewDistanceScale(4.f);
}

bool SCPrepareValley::Fill(UWorld& World, const FFiles& Files, const FString& Source, const FString& Root, const FString& Shared, const FString& Build,
                           double FloorZ, FString& Error)
{
    FValley Valley;
    if (!Read(Files, Valley, Error)) return false;
    ASCVehicle* Actor = Place(World, Valley, Files.KitFolder, Source, FloorZ, Error, Root / TEXT("Wind"));
    if (!Actor) return false;
    AddSky(World);
    if (!USCCookLibrary::CookEnvironment(Actor, Root, Shared, Build, /*bKeepRigs*/ true, /*bInstanceParts*/ false))
    {
        Error = TEXT("the cook of ") + Source + TEXT(" did not save every asset");
        return false;
    }
    if (!GEditor->GetEditorSubsystem<ULevelEditorSubsystem>()->SaveCurrentLevel())
    {
        Error = TEXT("cannot save ") + World.GetPackage()->GetName();
        return false;
    }
    return true;
}

FString SCPrepareValley::Problem(const FUCPrepared& Record, const FUCScenario& Source, const FString& Writer)
{
    if (!Source.Valley) return FString();
    const FString Fix = TEXT(": run ") + FUCPrepared::PrepareCommand(Record.Scenario);
    FString Now, Error;
    if (!SCPrepareDeep::FileDigest(Writer, Now, Error)) return FString::Printf(TEXT("scenario %s: %s%s"), *Record.Scenario, *Error, *Fix);
    if (Now != Record.ProvenanceWriter)
        return FString::Printf(TEXT("scenario %s: the valley's generator changed (%s is %s, the record's provenance.writer %s)%s"), *Record.Scenario, *Writer, *Now,
                               *Record.ProvenanceWriter, *Fix);
    const FString Level = Record.Environments.IsEmpty() ? FString() : Record.Environments[0].Level;
    FStamp Stamp;
    if (!ReadStamp(Level, Stamp)) return FString::Printf(TEXT("scenario %s: the level \"%s\" has no valley stamp%s"), *Record.Scenario, *Level, *Fix);
    const TCHAR* Other = Stamp.Key != SCPrepareDeep::TextDigest(Source.Valley->KeyJson()) ? TEXT("another key")
                         : Stamp.Pack != Record.Environments[0].PackDigest                ? TEXT("another valley than the record's pack")
                         : Stamp.Writer != Record.ProvenanceWriter                        ? TEXT("another writer")
                                                                                          : nullptr;
    return Other ? FString::Printf(TEXT("scenario %s: %s was made from %s%s"), *Record.Scenario, *Level, Other, *Fix) : FString();
}
