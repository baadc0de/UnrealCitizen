#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "SCMeshes.h"
#include "SCFoliageWind.h"
#include "SCPackageSource.h"
#include "SCPackageReader.h"
#include "SCMeshImporter.h"
#include "SCAnimImporter.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "SCImporter.h"
#include "SCImportJob.h"
#include "SCLightImporter.h"
#include "SCFogVolumeImporter.h"
#include "SCVolumetricFog.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "EngineUtils.h"
#include "SCProjectorCollisionSlots.h"
#include "SCProcessedCache.h"
#include "SCProcessedMeshCache.h"
#include "SCInstancing.h"
#include "SCClipCatalog.h"
#include "SCRigComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "SCVehicle.h"
#include "SCVehicleInstances.h"
#include "SCViewerSubsystem.h"
#include "SCViewOptions.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#if SC_WITH_MESH_BUILDER
#include "SCRuntimeMesh.h"
#include "Engine/MeshNaniteSettings.h"
#include "Rendering/NaniteResources.h"
#include "RenderUtils.h"
#include "StaticMeshResources.h"
#endif
#include "Components/StaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Components/LightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MaterialShared.h"
#include "RenderingThread.h"
#include "RHI.h"
#if WITH_EDITOR
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionSubstrateEngineTypes.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#endif
#include "StaticMeshResources.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "UObject/UObjectGlobals.h"
#include "Util/ColorConstants.h"

namespace
{
class FMemorySource : public FSCPackageSource
{
public:
    TMap<FString, TArray<uint8>> Files;
    void Add(const FString& Name, const FString& Text)
    { FTCHARToUTF8 Utf8(*Text); TArray<uint8> B; B.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()); Files.Add(Name, MoveTemp(B)); }
    bool Exists(const FString& Path) const override { return Files.Contains(Path); }
    bool ReadBytes(const FString& Path, TArray<uint8>& Out, FString& Error) const override
    { if (auto* B = Files.Find(Path)) { Out = *B; return true; } Error = TEXT("Missing fixture"); return false; }
    TArray<FString> ListFiles(const FString& Prefix) const override
    { TArray<FString> R; for (const auto& P : Files) if (Prefix.IsEmpty() || P.Key.StartsWith(Prefix)) R.Add(P.Key); R.Sort(); return R; }
};
void Append32(TArray<uint8>& B, uint32 V) { B.Append(reinterpret_cast<uint8*>(&V), 4); }
FMemorySource Triangle(FVector4f MiddleColor = FVector4f(0.25f, 0.5f, 0.75f, 1))
{
    // Entirely synthetic: asymmetric metre-sized triangle, authored tangent, two UVs and colours.
    FMemorySource S; TArray<uint8> Bin;
    const float Values[] = {
        0,0,0, 2,0,0, 0,3,0, // positions
        0,0,1, 0,0,1, 0,0,1, // normals
        1,0,0,1, 1,0,0,1, 1,0,0,1, // tangent
        0,0, 1,0, 0,1, // UV0
        0.2f,0.3f, 0.4f,0.5f, 0.6f,0.7f, // UV1
        1,0,0,1, MiddleColor.X,MiddleColor.Y,MiddleColor.Z,MiddleColor.W, 0,0,1,1 // colors
    };
    Bin.Append(reinterpret_cast<const uint8*>(Values), sizeof(Values));
    const FString Json = TEXT(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":216}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":36},{"buffer":0,"byteOffset":72,"byteLength":48},{"buffer":0,"byteOffset":120,"byteLength":24},{"buffer":0,"byteOffset":144,"byteLength":24},{"buffer":0,"byteOffset":168,"byteLength":48}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},{"bufferView":3,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":4,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":5,"componentType":5126,"count":3,"type":"VEC4"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TANGENT":2,"TEXCOORD_0":3,"TEXCOORD_1":4,"COLOR_0":5}}]}],"nodes":[{"mesh":0,"name":"Synthetic"}],"scenes":[{"nodes":[0]}],"scene":0})");
    FTCHARToUTF8 UTF8(*Json); TArray<uint8> J; J.Append(reinterpret_cast<const uint8*>(UTF8.Get()), UTF8.Length());
    while (J.Num() % 4) J.Add(' ');
    TArray<uint8> B; Append32(B, 0x46546c67); Append32(B, 2); Append32(B, 28 + J.Num() + Bin.Num());
    Append32(B, J.Num()); Append32(B, 0x4e4f534a); B.Append(J); Append32(B, Bin.Num()); Append32(B, 0x004e4942); B.Append(Bin);
    S.Files.Add(TEXT("triangle.glb"), MoveTemp(B)); return S;
}
TArray<uint8> EditGLB(const TArray<uint8>& Bytes, TFunctionRef<void(TSharedPtr<FJsonObject>)> Edit)
{
    uint32 JsonSize; FMemory::Memcpy(&JsonSize, Bytes.GetData() + 12, 4);
    const FString Text(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + 20), JsonSize));
    TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object); Edit(Object);
    FString Edited; FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Edited));
    FTCHARToUTF8 Utf8(*Edited); TArray<uint8> J; J.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
    while (J.Num() % 4) J.Add(' ');
    TArray<uint8> B; Append32(B, 0x46546c67); Append32(B, 2); Append32(B, Bytes.Num() - JsonSize + J.Num());
    Append32(B, J.Num()); Append32(B, 0x4e4f534a); B.Append(J);
    B.Append(Bytes.GetData() + 20 + JsonSize, Bytes.Num() - 20 - JsonSize); return B;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLeafCutTest, "SCBridge.Import.LeafCut", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLeafCutTest::RunTest(const FString& Parameters)
{
    FMemorySource Source = Triangle();
    const FString Path = TEXT("triangle.glb");
    Source.Files[Path] = EditGLB(Source.Files[Path], [](const TSharedPtr<FJsonObject>& Json) {
        const auto Material = MakeShared<FJsonObject>();
        const auto Extras = MakeShared<FJsonObject>();
        const auto Semantic = MakeShared<FJsonObject>();
        const auto Packed = MakeShared<FJsonObject>();
        Packed->SetNumberField(TEXT("PackedVertexData"), 1);
        Semantic->SetObjectField(TEXT("public_params"), Packed);
        Extras->SetStringField(TEXT("shader"), TEXT("Vegetation"));
        Extras->SetObjectField(TEXT("semantic"), Semantic);
        Material->SetObjectField(TEXT("extras"), Extras);
        Material->SetStringField(TEXT("alphaMode"), TEXT("MASK"));
        Json->SetArrayField(TEXT("materials"), {MakeShared<FJsonValueObject>(Material)});
        Json->GetArrayField(TEXT("meshes"))[0]->AsObject()->GetArrayField(TEXT("primitives"))[0]->AsObject()->SetNumberField(TEXT("material"), 0);
    });
    uint32 JsonSize;
    FMemory::Memcpy(&JsonSize, Source.Files[Path].GetData() + 12, 4);
    uint8* Bin = Source.Files[Path].GetData() + 28 + JsonSize;
    const float MiddleNormal[] = {0.6f, 0, 0.8f};
    const float MiddleTangent[] = {0.8f, 0, -0.6f};
    FMemory::Memcpy(Bin + 48, MiddleNormal, sizeof(MiddleNormal));
    FMemory::Memcpy(Bin + 88, MiddleTangent, sizeof(MiddleTangent));
    FSCMaterialSet Sidecar;
    FSCSubmaterial& Leaves = Sidecar.Submaterials.AddDefaulted_GetRef();
    Leaves.ShaderFamily = TEXT("Vegetation");
    Leaves.Json = TEXT(R"({"alpha_config":{"alpha_test":0.5},"texture_slots":[{"slot":"TexSlot3","export_path":"leaf.png"}]})");
    const FSCMaterialSet* Sidecars[] = {&Sidecar};

    constexpr int32 Size = 256;
    constexpr double Radius = 0.21;
    auto& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    auto WriteAlpha = [&](bool bEmpty) {
        TArray<FColor> Pixels;
        Pixels.SetNumUninitialized(Size * Size);
        for (int32 Y = 0; Y < Size; ++Y)
            for (int32 X = 0; X < Size; ++X)
            {
                const FVector2d UV((X + 0.5) / Size, (Y + 0.5) / Size);
                const double Distance = (UV - FVector2d(0.33, 0.34)).Length();
                const int32 Alpha = FMath::RoundToInt(128 + (Radius - Distance) * Size * 20);
                Pixels[Y * Size + X] = FColor(255, 255, 255, bEmpty ? 0 : FMath::Clamp(Alpha, 0, 255));
            }
        auto Png = Module.CreateImageWrapper(EImageFormat::PNG);
        Png->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), Size, Size, ERGBFormat::BGRA, 8);
        const TArray64<uint8> Encoded = Png->GetCompressed();
        Source.Files.FindOrAdd(TEXT("leaf.png")).Reset();
        Source.Files[TEXT("leaf.png")].Append(Encoded.GetData(), Encoded.Num());
    };
    auto* Switch = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Import.CutLeaves"));
    auto* OutlineError = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Import.LeafErrorTexels"));
    const FName TestTag(TEXT("SCBridge.Import.LeafCut"));
    const IConsoleVariable::FSetContext Override(ECVF_SetByConsole, TestTag);
    ON_SCOPE_EXIT { Switch->Unset(ECVF_SetByConsole, TestTag); OutlineError->Unset(ECVF_SetByConsole, TestTag); };
    Switch->Set(1, Override);
    OutlineError->Set(0.75f, Override);
    WriteAlpha(false);
    FSCDerivedMesh Cut;
    FString Error;
    if (!FSCMeshImporter::Derive(Source, Path, Cut, Error, Sidecars)) { AddError(Error); return false; }
    TestTrue(TEXT("cut plant can voxelize"), Cut.bVoxelizePlant);
    FStaticMeshConstAttributes Attr(Cut.Description);
    const auto UVs = Attr.GetVertexInstanceUVs();
    double Area = 0;
    for (FTriangleID Triangle : Cut.Description.Triangles().GetElementIDs())
    {
        const auto Corners = Cut.Description.GetTriangleVertexInstances(Triangle);
        const FVector2d A(UVs.Get(Corners[0], 0)), B(UVs.Get(Corners[1], 0)), C(UVs.Get(Corners[2], 0));
        Area += FMath::Abs(FVector2d::CrossProduct(B - A, C - A)) * 0.5;
        TestTrue(TEXT("triangle keeps its owning node"), Cut.TriangleNodes.Contains(Triangle));
        for (const auto Corner : Corners)
        {
            const FVector2f UV = UVs.Get(Corner, 0);
            TestTrue(TEXT("interpolated UV1"), UVs.Get(Corner, 1).Equals(FVector2f(0.2f, 0.3f) + FVector2f(1,1) * (0.2f * UV.X + 0.4f * UV.Y), 1e-5f));
            TestTrue(TEXT("interpolated wind"), UVs.Get(Corner, 2).Equals(
                FVector2f(1 - (95.0f / 127) * UV.X - UV.Y, (31 + 128 * UV.X) / 224), 1e-5f));
            TestTrue(TEXT("interpolated colour"), Attr.GetVertexInstanceColors()[Corner].Equals(FVector4f(UV.X + UV.Y, 0, UV.X + UV.Y, 1), 1e-5f));
            const FVector Normal = FVector(0.6 * UV.X, 0, 1 - 0.2 * UV.X).GetSafeNormal();
            const FVector Tangent = FVector(1 - 0.2 * UV.X, 0, -0.6 * UV.X).GetSafeNormal();
            TestTrue(TEXT("interpolated normal"), Attr.GetVertexInstanceNormals()[Corner].Equals(FVector3f(FSCMeshes::Position(Normal).GetSafeNormal()), 1e-5f));
            TestTrue(TEXT("interpolated tangent"), Attr.GetVertexInstanceTangents()[Corner].Equals(FVector3f(FSCMeshes::Position(Tangent).GetSafeNormal()), 1e-5f));
        }
    }
    const double Expected = UE_PI * Radius * Radius;
    TestTrue(FString::Printf(TEXT("disc area %.5f within 2%% of %.5f"), Area, Expected), FMath::Abs(Area / Expected - 1) < 0.02);

    WriteAlpha(true);
    FSCDerivedMesh Empty;
    TestTrue(TEXT("derive empty alpha"), FSCMeshImporter::Derive(Source, Path, Empty, Error, Sidecars));
    TestEqual(TEXT("empty card leaves no triangles"), Empty.Description.Triangles().Num(), 0);
    TestNotEqual(TEXT("changed coverage changes the key"), Cut.ContentHash, Empty.ContentHash);

    Source.Files.Remove(TEXT("leaf.png"));
    FSCDerivedMesh Missing;
    TestTrue(TEXT("derive missing alpha"), FSCMeshImporter::Derive(Source, Path, Missing, Error, Sidecars));
    TestEqual(TEXT("missing texture keeps the card"), Missing.Description.Triangles().Num(), 1);
    TestFalse(TEXT("missing coverage keeps PreserveArea"), Missing.bVoxelizePlant);
    TestTrue(TEXT("missing coverage warns"), !Missing.Warnings.IsEmpty());
    return true;
}

namespace
{
void TarEntry(TArray<uint8>& Out, const FString& Name, const FString& Prefix, char Type, TConstArrayView<uint8> Payload, uint64 DeclaredSize = MAX_uint64)
{
    TArray<uint8> Header; Header.SetNumZeroed(512);
    auto Put = [&](int32 Offset, int32 Length, const FString& Text) { FTCHARToUTF8 U(*Text); FMemory::Memcpy(Header.GetData() + Offset, U.Get(), FMath::Min(Length, U.Length())); };
    Put(0,100,Name); Put(345,155,Prefix); Put(257,6,TEXT("ustar")); Header[156] = Type;
    uint64 Size = DeclaredSize == MAX_uint64 ? Payload.Num() : DeclaredSize;
    auto Oct = [](uint64 Value, int32 Digits) { FString R; do { R = FString::Chr(TCHAR('0' + (Value & 7))) + R; Value >>= 3; } while (Value); return FString::ChrN(FMath::Max(0, Digits - R.Len()), '0') + R; };
    Put(124,12,Oct(Size, 11));
    FMemory::Memset(Header.GetData() + 148, ' ', 8);
    uint32 Sum = 0; for (uint8 C : Header) Sum += C;
    Put(148,8,Oct(Sum, 6)); Header[154] = 0; Header[155] = ' ';
    Out.Append(Header); Out.Append(Payload.GetData(), Payload.Num());
    while (Out.Num() % 512) Out.Add(0);
}
void TarEntry(TArray<uint8>& Out, const FString& Name, const FString& Prefix, char Type, const FString& Payload, uint64 DeclaredSize = MAX_uint64)
{
    const FTCHARToUTF8 Utf8(*Payload);
    TarEntry(Out, Name, Prefix, Type, TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), DeclaredSize);
}
FString PaxPath(const FString& Path)
{
    const FString Body = TEXT("path=") + Path + TEXT("\n");
    int32 Length = FTCHARToUTF8(*Body).Length() + 2;
    for (;;) { const int32 Next = FTCHARToUTF8(*Body).Length() + FString::FromInt(Length).Len() + 1; if (Next == Length) break; Length = Next; }
    return FString::FromInt(Length) + TEXT(" ") + Body;
}
// One mesh with an opaque, a glass, a decal and a blended material, each on a triangle of its own; the scene is the caller's.
FMemorySource MixedMaterials()
{
    auto Source = Triangle();
    Source.Files[TEXT("triangle.glb")] = EditGLB(Source.Files[TEXT("triangle.glb")], [](auto J)
    {
        TArray<TSharedPtr<FJsonValue>> Materials;
        for (const TCHAR* Name : {TEXT("Opaque"), TEXT("Glass"), TEXT("Decal"), TEXT("Blended")}) { auto M=MakeShared<FJsonObject>(); M->SetStringField(TEXT("name"),Name); Materials.Add(MakeShared<FJsonValueObject>(M)); }
        J->SetArrayField(TEXT("materials"),Materials);
        auto Mesh=J->GetArrayField(TEXT("meshes"))[0]->AsObject(); auto P=Mesh->GetArrayField(TEXT("primitives"))[0]->AsObject();
        TArray<TSharedPtr<FJsonValue>> Primitives;
        for (int32 Slot = 0; Slot < 4; ++Slot)
        {
            auto Primitive = MakeShared<FJsonObject>(); Primitive->Values = P->Values;
            Primitive->SetNumberField(TEXT("material"), Slot); Primitives.Add(MakeShared<FJsonValueObject>(Primitive));
        }
        Mesh->SetArrayField(TEXT("primitives"), Primitives);
    });
    Source.Add(TEXT("mixed.json"), TEXT(R"({"submaterials":[{"submaterial_name":"Opaque","shader_family":"Illum"},{"submaterial_name":"Glass","shader_family":"GlassPBR"},{"submaterial_name":"Decal","shader_family":"MeshDecal"},{"submaterial_name":"Blended","shader_family":"Illum","alpha_config":{"mode":"blended"}}]})"));
    return Source;
}

class FIndexedShipFixture final : public FSCPackageSource
{
public:
    explicit FIndexedShipFixture(double Offset = 1) : Tar(Build(Offset)) {}

    virtual FString ContentId() const override { return Tar.ContentId(); }
    virtual bool Exists(const FString& Path) const override { return Tar.Exists(Path); }
    virtual TArray<FString> ListFiles(const FString& Prefix) const override { return Tar.ListFiles(Prefix); }
    virtual bool ReadBytes(const FString& Path, TArray<uint8>& Out, FString& Error) const override
    {
        if (Path.EndsWith(TEXT(".glb"))) ++GlbReads;
        return Tar.ReadBytes(Path, Out, Error);
    }

    mutable std::atomic<int32> GlbReads{0};
private:
    const FSCTarPackageSource Tar;
    static TArray<uint8> Build(double Offset)
    {
        FMemorySource Source = MixedMaterials();
        Source.Files[TEXT("triangle.glb")] = EditGLB(Source.Files[TEXT("triangle.glb")], [Offset](auto Json) {
            Json->GetArrayField(TEXT("nodes"))[0]->AsObject()->SetArrayField(TEXT("translation"),
                {MakeShared<FJsonValueNumber>(Offset), MakeShared<FJsonValueNumber>(0), MakeShared<FJsonValueNumber>(0)});
        });
        Source.Add(TEXT("scene.json"), TEXT(R"({"version":3,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture",
            "mesh_asset":"triangle.glb","material_sidecar":"mixed.json","animations":[{"name":"Open","sidecar":"open.json"}],
            "lights":[{"name":"Lamp","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":3,"intensity_candela_proxy":25}]},
            "children":[{"entity_name":"Panel","parent_entity_name":"Fixture","mesh_asset":"triangle.glb","material_sidecar":"mixed.json",
            "source_transform_basis":"gltf_y_up","parent_attachment":{"attachment_target":"Synthetic","attachment_type":"bone"},
            "door":{"animation_speed":2}}]})"));
        Source.Add(TEXT("open.json"), FString::Printf(TEXT(R"({"fps":30,"frame_count":1,"bones":{"0x%X":[{"source_node_name":"Synthetic",
            "has_position":true,"position":[[0,0,0],[0,1,0]]}]}})"), FSCClipSampling::BoneHash(TEXT("Synthetic"))));
        TArray<uint8> Bytes;
        for (const FString& Path : Source.ListFiles(FString()))
            TarEntry(Bytes, Path, FString(), '0', TConstArrayView<uint8>(Source.Files[Path]));
        Bytes.AddZeroed(1024);
        return Bytes;
    }
};

struct FIndexedShipSnapshot
{
    TArray<FString> Parts;
    FString GeometryHash;
    FVector Socket = FVector::ZeroVector;
    FBox Bounds{ForceInit};
    int32 Lights = 0, Doors = 0, ClipTracks = 0, CollisionTriangles = 0;
    float LightIntensity = 0.f, DoorSpeed = 0.f;
};

bool ImportIndexedShip(FIndexedShipFixture& Source, const FString& CacheDir, FIndexedShipSnapshot& Snapshot)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { FSCImporter::Unload(World); World->DestroyWorld(false); };
    FSCImportOptions Options;
    Options.World = World;
    Options.CacheArchiveBuild = TEXT("synthetic");
    Options.ProcessedCache = MakeShared<FSCProcessedCache, ESPMode::ThreadSafe>(CacheDir, 1 << 26);
    FSCImportResult Result;
    if (!FSCImporter::Import(Source, Options, Result) || !Result.Vehicle.IsValid()) return false;
    const ASCVehicle& Ship = *Result.Vehicle.Get();
    Snapshot.GeometryHash = Result.ContentHashes.FindRef(TEXT("triangle.glb"));
    Snapshot.Bounds = FSCMeshes::InspectionBounds(Ship);
    Snapshot.Lights = Ship.Lights.Num();
    Snapshot.Doors = Ship.DoorRecords.Num();
    for (const ULightComponent* Light : Ship.Lights) Snapshot.LightIntensity += Light->Intensity;
    for (const auto& Pair : Ship.DoorRecords) Snapshot.DoorSpeed += Pair.Value.Door.AnimationSpeed;
    for (const auto& Pair : Result.MeshStats) Snapshot.CollisionTriangles += Pair.Value.CollisionTriangles;
    for (const auto& Clip : Ship.ClipCatalog->Clips)
        for (const auto& Binding : Clip.Bindings) Snapshot.ClipTracks += Binding.Tracks.Num();
    for (const USCRigComponent* Rig : Ship.Rigs)
        if (Rig->DoesSocketExist(TEXT("Synthetic"))) Snapshot.Socket = Rig->GetSocketLocation(TEXT("Synthetic"));
    Ship.ForEachComponent<UStaticMeshComponent>(false, [&](const UStaticMeshComponent* Part) {
        if (!Part->GetStaticMesh()) return;
        FString Entry = Ship.SourcePaths.FindRef(Part->GetStaticMesh()) + TEXT(" ") + Part->GetComponentTransform().ToString();
        for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
            if (const UMaterialInterface* Material = Part->GetMaterial(Slot)) Entry += TEXT(" ") + Material->GetMaterial()->GetName();
        Snapshot.Parts.Add(MoveTemp(Entry));
    });
    Snapshot.Parts.Sort();
    return true;
}

FMemorySource ProjectedDecalPackage()
{
    auto Source = Triangle();
    Source.Add(TEXT("scene.json"), TEXT(R"({
        "version":2,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture","mesh_asset":"triangle.glb"},
        "interiors":[{"name":"Room","container_transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[1,2,3,1]],
        "projectors":[
            {"authored":{"position":[2,3,4],"rotation_xyzw":[0,0,0.7071067811865475,0.7071067811865475]},
             "source_to_container_transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[10,20,30,1]],
             "projection_box":{"half_extent":0.75,"evidence":"authoring_frame"},"material_sidecar":"projected.json"},
            {"authored":{"position":[2,3,4],"rotation_xyzw":[0,0,0,1]},"projection_box":null,"material_sidecar":"unused.json"}
        ]}]})"));
    Source.Add(TEXT("projected.json"), TEXT(R"({"version":2,"submaterials":[{
        "submaterial_name":"Fixture","shader_family":"Decal","shader":"Decal",
        "decoded_feature_flags":{"tokens":["NORMAL_MAP"]},
        "authored_attributes":[{"name":"Diffuse","value":"1,1,1"},{"name":"Opacity","value":"0.88999999"},
                               {"name":"Shininess","value":"255"},{"name":"StringGenMask","value":"%NORMAL_MAP"}],
        "public_params":{"AlphaFalloff":2,"AngleFadeThreshold":0.55000001,"ColorBlendFactor":1,
                         "NormalBlendFactor":1,"GlossySpecularBlendFactor":1},
        "declared_param_defaults":{"AlbedoBlendMode":[0],"NormalBlendMode":[0],"SpecGlossBlendMode":[0],
                                   "ObjectTypeCullMask":[0],"IndoorCull":[0]},
        "texture_slots":[{"role":"base_color","export_path":"pixel.png"},
                         {"role":"normal_gloss","source_path":"normal.dds","export_path":"pixel.png"}],
        "derived_textures":[{"role":"roughness","source_path":"normal.dds","export_path":"pixel.png"}]
    }]})"));
    FBase64::Decode(TEXT("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4z8DwHwAFAAH/iZk9HQAAAABJRU5ErkJggg=="),
        Source.Files.Add(TEXT("pixel.png")));
    return Source;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEntityIndexRoundTrip, "SCBridge.Import.EntityIndex.RoundTrip",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCEntityIndexRoundTrip::RunTest(const FString&)
{
    const FString Root = FPaths::ProjectIntermediateDir() / TEXT("EntityIndexTest") / FGuid::NewGuid().ToString();
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    FIndexedShipFixture Source;
    FIndexedShipSnapshot Cold, Warm;
    if (!TestTrue(TEXT("cold import"), ImportIndexedShip(Source, Root, Cold))) return false;
    TestEqual(TEXT("cold GLB read"), Source.GlbReads.exchange(0), 1);
    if (!TestTrue(TEXT("warm import with a reopened cache"), ImportIndexedShip(Source, Root, Warm))) return false;
    TestEqual(TEXT("warm GLB reads"), Source.GlbReads.load(), 0);
    TestTrue(TEXT("parts, transforms and materials"), Cold.Parts.Num() > 2 && Warm.Parts == Cold.Parts);
    TestTrue(TEXT("bounds"), Warm.Bounds.Equals(Cold.Bounds));
    TestTrue(TEXT("socket transform"), !Cold.Socket.IsNearlyZero() && Warm.Socket.Equals(Cold.Socket));
    TestTrue(TEXT("collision triangles"), Cold.CollisionTriangles > 0 && Warm.CollisionTriangles == Cold.CollisionTriangles);
    TestTrue(TEXT("lights"), Cold.Lights == 1 && Warm.Lights == Cold.Lights);
    TestTrue(TEXT("door bindings"), Cold.Doors == 1 && Warm.Doors == Cold.Doors);
    TestTrue(TEXT("light intensity"), Cold.LightIntensity > 0.f && Warm.LightIntensity == Cold.LightIntensity);
    TestTrue(TEXT("door animation speed"), Cold.DoorSpeed == 2.f && Warm.DoorSpeed == Cold.DoorSpeed);
    TestTrue(TEXT("animation tracks"), Cold.ClipTracks > 0 && Warm.ClipTracks == Cold.ClipTracks);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCEntityIndexStale, "SCBridge.Import.EntityIndex.Stale",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCEntityIndexStale::RunTest(const FString&)
{
    const FString Root = FPaths::ProjectIntermediateDir() / TEXT("EntityIndexTest") / FGuid::NewGuid().ToString();
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    FIndexedShipFixture Original, Changed(3);
    FIndexedShipSnapshot Before, After, Warm;
    if (!TestTrue(TEXT("original import"), ImportIndexedShip(Original, Root, Before)) ||
        !TestTrue(TEXT("changed GLB import"), ImportIndexedShip(Changed, Root, After))) return false;
    TestEqual(TEXT("the changed GLB was derived"), Changed.GlbReads.exchange(0), 1);
    TestNotEqual(TEXT("the old hash is stale"), After.GeometryHash, Before.GeometryHash);
    TestFalse(TEXT("the changed geometry moved the socket"), After.Socket.Equals(Before.Socket));
    if (!TestTrue(TEXT("changed package has a warm index"), ImportIndexedShip(Changed, Root, Warm))) return false;
    TestEqual(TEXT("the changed GLB was not read again"), Changed.GlbReads.load(), 0);
    TestEqual(TEXT("the changed hash is retained"), Warm.GeometryHash, After.GeometryHash);
    return true;
}

}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderProjectedDecal, "SCBridge.Reader.ProjectedDecal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderProjectedDecal::RunTest(const FString&)
{
    const auto Source = ProjectedDecalPackage();
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("read package"), FSCPackageReader::Read(Source, Scene, Error))) return false;
    TestEqual(TEXT("the proved projector supplies a material dependency"), Scene.Materials.Num(), 1);
    if (Scene.Materials.Num() == 1) TestEqual(TEXT("projector sidecar"), Scene.Materials[0].Path, FString(TEXT("projected.json")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCImportProjectorCollisionSlot, "SCBridge.Import.ProjectorCollisionSlot",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCImportProjectorCollisionSlot::RunTest(const FString&)
{
    FSCDerivedMesh Data;
    Data.MaterialNames = {TEXT("Glass"), TEXT("Metal")};
    Data.bHasGeometry = true;
    Data.bEnableNanite = false;
    Data.bHasTangents = true;
    auto& Mesh = Data.Description;
    FStaticMeshAttributes Attributes(Mesh);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(1);
    const FPolygonGroupID Groups[] = {Mesh.CreatePolygonGroup(), Mesh.CreatePolygonGroup()};
    for (int32 Face = 0; Face < 4; ++Face)
    {
        TArray<FVertexInstanceID> Corners;
        for (const FVector3f Offset : {FVector3f(0, -50, -50), FVector3f(0, 0, 50), FVector3f(0, 50, -50)})
        {
            const FVertexID Vertex = Mesh.CreateVertex();
            Attributes.GetVertexPositions()[Vertex] = Offset + FVector3f(0, Face * 200.f, 0);
            const auto Corner = Mesh.CreateVertexInstance(Vertex);
            Corners.Add(Corner);
            Attributes.GetVertexInstanceNormals()[Corner] = FVector3f(-1, 0, 0);
            Attributes.GetVertexInstanceTangents()[Corner] = FVector3f(0, 1, 0);
            Attributes.GetVertexInstanceBinormalSigns()[Corner] = 1.f;
        }
        Mesh.CreateTriangle(Groups[Face % 2], Corners);
    }
    FString Error;
    if (!TestTrue(*Error, FSCMeshes::DeriveCollision(Data, Error))) return false;
    FSCDerivedMesh Glass;
    FSCMeshes::SplitTranslucent(Data, {0}, Glass);
    TestEqual(TEXT("only two triangles are displayed"), Mesh.Triangles().Num(), 2);
    FSCMeshBuildStats Stats;
    UStaticMesh* Display = FSCMeshes::Instantiate(Data, GetTransientPackage(), NAME_None, true, nullptr, Stats, Error, true);
    if (!TestNotNull(*Error, Display)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Owner = World->SpawnActor<AActor>();
    auto* Surface = NewObject<UInstancedStaticMeshComponent>(Owner);
    Owner->AddInstanceComponent(Surface);
    Owner->SetRootComponent(Surface);
    Surface->SetStaticMesh(Display);
    Surface->SetCollisionProfileName(TEXT("BlockAll"));
    UMaterialInterface* Metal = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), Owner);
    Surface->SetMaterial(1, Metal);
    Surface->AddInstance(FTransform::Identity);
    Surface->RegisterComponent();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(SCProjectorCollisionSlotTest), true);
    Query.bReturnFaceIndex = true;
    FHitResult Hit;
    if (!TestTrue(TEXT("the projector centre hits the second metal triangle"),
        World->LineTraceSingleByChannel(Hit, FVector(-100, 600, 0), FVector(100, 600, 0), ECC_Visibility, Query))) return false;
    TestEqual(TEXT("the hit carries the source face ID"), Hit.FaceIndex, 3);
    int32 Section = INDEX_NONE;
    TestTrue(TEXT("the old render-section lookup misses this collision face"),
        Surface->GetMaterialFromCollisionFaceIndex(Hit.FaceIndex, Section) != Metal);
    FSCProjectorCollisionSlots Slots;
    TestEqual(TEXT("the collision material selects the instance's metal slot"), Slots.FindMaterial(Hit), Metal);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCImportProjectedDecal, "SCBridge.Import.ProjectedDecal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCImportProjectedDecal::RunTest(const FString&)
{
    auto Source = ProjectedDecalPackage();
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { FSCImporter::Unload(World); World->DestroyWorld(false); };
    FSCImportOptions Options;
    Options.World = World;
    Options.bBuildCollision = false;
    FSCImportResult Result;
    if (!TestTrue(TEXT("import package"), FSCImporter::Import(Source, Options, Result)) || !Result.Vehicle.IsValid()) return false;
    ASCVehicle* Vehicle = Result.Vehicle.Get();
    TArray<UDecalComponent*> Decals;
    Vehicle->GetComponents(Decals);
    if (!TestEqual(TEXT("only the proved projector becomes a decal"), Decals.Num(), 1)) return false;
    if (!TestEqual(TEXT("interior anchor count"), Vehicle->InteriorAnchors.Num(), 1)) return false;
    UDecalComponent* Decal = Decals[0];
    UMaterialInterface* Material = Decal->GetDecalMaterial();
    if (!TestNotNull(TEXT("decal material"), Material)) return false;
    const auto ShowInterior = [World](const TCHAR* Command)
    {
        IConsoleManager::Get().ProcessUserConsoleInput(Command, *GLog, World);
    };
    ShowInterior(TEXT("sc.Interior.Show * 0"));
    TestFalse(TEXT("hiding the interior hides its projector"), Decal->GetVisibleFlag());
    ShowInterior(TEXT("sc.Interior.Show * 1"));
    TestTrue(TEXT("showing the interior restores its projector"), Decal->GetVisibleFlag());
    auto* Assembly = World->SpawnActor<ASCVehicle>();
    if (!TestNotNull(TEXT("assembly fixture"), Assembly)) return false;
    Assembly->BeginAssembly();
    Assembly->InteriorAnchors.Add(Assembly->GetRootComponent());
    ShowInterior(TEXT("sc.Interior.Show * 0"));
    TestTrue(TEXT("a matching assembly refuses the command before any interior is hidden"), Decal->GetVisibleFlag());
    TArray<UDecalComponent*> RevealControls;
    UMaterialInterface* ControlMaterials[] = {Material, UMaterial::GetDefaultMaterial(MD_DeferredDecal)};
    for (UMaterialInterface* ControlMaterial : ControlMaterials)
    {
        auto* Control = NewObject<UDecalComponent>(Assembly);
        Assembly->AddInstanceComponent(Control);
        Control->SetupAttachment(Assembly->GetRootComponent());
        Control->SetDecalMaterial(ControlMaterial);
        Control->RegisterComponent();
        TestFalse(TEXT("a decal registered under a hidden actor cannot render"), Control->ShouldRender());
        RevealControls.Add(Control);
    }
    Assembly->EndAssembly(false);
    TestTrue(TEXT("the reveal schedules decals even when there are no meshes"), Assembly->IsAppearing());
    if (!GUsingNullRHI)
    {
        Assembly->Tick(0.f);
        World->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        TestNotNull(TEXT("the projected material's decal enters the scene after reveal"), RevealControls[0]->GetSceneData().SceneProxy);
        TestNotNull(TEXT("the engine material's decal enters the scene after reveal"), RevealControls[1]->GetSceneData().SceneProxy);
        AddInfo(TEXT("Checked the projected and default decal proxies with an active renderer"));
    }
    TestEqual(TEXT("directly attached to the interior"), Decal->GetAttachParent(), Vehicle->InteriorAnchors[0].Get());
    TestTrue(TEXT("both translation frames in centimetres"), Decal->GetComponentLocation().Equals(FVector(2500, 1300, 3700)));
    TestTrue(TEXT("cube half extents in centimetres"), Decal->DecalSize.Equals(FVector(75)));
    TestTrue(TEXT("SC +Z is opposite decal X"), Decal->GetForwardVector().Equals(-FVector::UpVector));
    TestTrue(TEXT("U follows rotated SC +X"), Decal->GetUpVector().Equals(FVector::ForwardVector));
    TestTrue(TEXT("V follows rotated SC -Y"), Decal->GetRightVector().Equals(FVector::RightVector));
    TestEqual(TEXT("first projected decal's sort order"), Decal->SortOrder, 1);
    Vehicle->InteriorAnchors[0]->AddLocalOffset(FVector(100, 0, 0));
    TestTrue(TEXT("projector follows its moving interior"), Decal->GetComponentLocation().Equals(FVector(2600, 1300, 3700)));
    Vehicle->AddActorWorldOffset(FVector(0, 0, 100));
    TestTrue(TEXT("projector moves with vehicle"), Decal->GetComponentLocation().Equals(FVector(2600, 1300, 3800)));
    const UMaterial* Master = Material->GetMaterial();
    TestEqual(TEXT("oil material uses one colour, normal and gloss pass"), Master->GetFName(), FName(TEXT("M_SC_ProjectedDecal_7")));
    TestEqual(TEXT("decal uses a deferred master"), int32(Master->MaterialDomain), int32(MD_DeferredDecal));
    float Opacity = 0;
    TestTrue(TEXT("the oil material retains its authored opacity"),
        Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Opacity")), Opacity) && FMath::IsNearlyEqual(Opacity, 0.88999999f));
#if WITH_EDITOR
    const auto* Front = Cast<UMaterialExpressionSubstrateConvertToDecal>(Master->GetEditorOnlyData()->FrontMaterial.Expression);
    if (!TestNotNull(TEXT("the gloss master outputs a Substrate decal"), Front)) return false;
    const auto* Correction = Cast<UMaterialExpressionSubstrateMetallicCorrection>(Front->DecalMaterial.Expression);
    if (!TestNotNull(TEXT("the decal preserves its metallic through Substrate conversion"), Correction)) return false;
    const auto* Shading = Cast<UMaterialExpressionSubstrateShadingModels>(Correction->A.Expression);
    if (!TestNotNull(TEXT("the decal uses legacy DBuffer channels"), Shading)) return false;
    TestTrue(TEXT("shading and correction use the same receiver metallic input"),
        Shading->Metallic.IsConnected() && Shading->Metallic.Expression == Correction->Metallic.Expression);
    const auto* Normal = Cast<UMaterialExpressionAppendVector>(Shading->Normal.Expression);
    if (!TestNotNull(TEXT("projected normal is assembled from DDNA channels"), Normal)) return false;
    const auto* UV = Cast<UMaterialExpressionAppendVector>(Normal->A.Expression);
    if (!TestNotNull(TEXT("projected normal assembles U and V"), UV)) return false;
    const auto* NegativeGreen = Cast<UMaterialExpressionMultiply>(UV->A.Expression);
    if (!TestNotNull(TEXT("U undoes the upload's green inversion"), NegativeGreen)) return false;
    const auto* Sample = Cast<UMaterialExpressionTextureSampleParameter2D>(UV->B.Expression);
    const auto* Sign = Cast<UMaterialExpressionConstant>(NegativeGreen->B.Expression);
    TestTrue(TEXT("V reads red from the DDNA sampler"), Sample && Sample->ParameterName == TEXT("NormalGlossMap") && UV->B.MaskR);
    TestTrue(TEXT("U reads negative green from the same sampler"), Sample && NegativeGreen->A.Expression == Sample
        && NegativeGreen->A.MaskG && Sign && Sign->R == -1.0f);
    TestTrue(TEXT("Z keeps the reconstructed blue component"), Sample && Normal->B.Expression == Sample && Normal->B.MaskB);
#endif
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCImportLightDistanceFade, "SCBridge.Lights.DistanceFade",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCImportLightDistanceFade::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":3,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture","lights":[
        {"name":"Fade","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":3,"intensity_candela_proxy":25,
         "fade_min_distance_m":0,"fade_max_distance_m":80,"fade_max_fade_m":30},
        {"name":"Cutoff","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":6,"intensity_candela_proxy":25,
         "fade_max_distance_m":50,"fade_max_fade_m":0},
        {"name":"Unlimited","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":6,"intensity_candela_proxy":25,
         "fade_max_distance_m":-1,"fade_max_fade_m":30},
        {"name":"ZeroEnd","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":6,"intensity_candela_proxy":25,
         "fade_max_distance_m":0,"fade_max_fade_m":30},
        {"name":"Legacy","semantic_light_kind":"point","transform_basis":"cryengine_z_up","radius_m":6,"intensity_candela_proxy":25}
    ]}})"));
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("read fixture package"), FSCPackageReader::Read(Source, Scene, Error))) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    ON_SCOPE_EXIT { Vehicle->Destroy(); World->DestroyWorld(false); };
    TArray<FString> Warnings;
    const auto NoHelper = [](const FString&) -> USceneComponent* { return nullptr; };
    FSCLightImporter::Build(Source, Scene.Root, Vehicle, Vehicle->GetRootComponent(), NoHelper, Warnings, false, true);
    if (!TestEqual(TEXT("five light components"), Vehicle->Lights.Num(), 5)) return false;
    TestEqual(TEXT("far cutoff in centimetres"), Vehicle->Lights[0]->MaxDrawDistance, 8000.f);
    TestEqual(TEXT("authored width in centimetres"), Vehicle->Lights[0]->MaxDistanceFadeRange, 3000.f);
    TestEqual(TEXT("zero width still cuts off"), Vehicle->Lights[1]->MaxDrawDistance, 5000.f);
    TestEqual(TEXT("zero width"), Vehicle->Lights[1]->MaxDistanceFadeRange, 0.f);
    for (int32 Index : {2, 3, 4})
    {
        TestEqual(TEXT("no cutoff"), Vehicle->Lights[Index]->MaxDrawDistance, 0.f);
        TestEqual(TEXT("no fade range"), Vehicle->Lights[Index]->MaxDistanceFadeRange, 0.f);
    }
    auto* Ship = World->SpawnActor<ASCVehicle>();
    ON_SCOPE_EXIT { Ship->Destroy(); };
    FSCLightImporter::Build(Source, Scene.Root, Ship, Ship->GetRootComponent(), NoHelper, Warnings);
    if (!TestEqual(TEXT("five ship light components"), Ship->Lights.Num(), 5)) return false;
    TestEqual(TEXT("ship light keeps its draw range"), Ship->Lights[0]->MaxDrawDistance, 0.f);
    TestEqual(TEXT("ship light keeps its fade width"), Ship->Lights[0]->MaxDistanceFadeRange, 0.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderLightStyleFormats, "SCBridge.Reader.LightStyleFormats",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderLightStyleFormats::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":2,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture"},
        "light_styles":{"1":{"samples_per_second":8,"samples":[[0.5,0.5,0.5],[1,1,1]]},
        "2":{"speed":8,"keyframes":[[0.5],[1,1,1]]},"3":{"speed":null,"keyframes":[[0.25,0.5,1.0]]}}})"));
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("Read the scene"), FSCPackageReader::Read(Source, Scene, Error))) return false;
    const FSCLightStyleWaveform* Legacy = Scene.LightStyles.Find(1);
    const FSCLightStyleWaveform* Current = Scene.LightStyles.Find(2);
    const FSCLightStyleWaveform* Constant = Scene.LightStyles.Find(3);
    if (!TestTrue(TEXT("All waveform records read"), Legacy && Current && Constant)) return false;
    TestEqual(TEXT("Authored speed"), Current->SamplesPerSecond, Legacy->SamplesPerSecond);
    TestTrue(TEXT("Scalar key expanded to RGB"), Current->Samples == Legacy->Samples);
    TestTrue(TEXT("Constant RGB key with no speed"), Constant->Samples == TArray<FVector3f>{FVector3f(0.25f, 0.5f, 1.0f)});
    return true;
}

// WP-A1-4: a gear leg is a character of its own for the ship's controller, and a clip's fragment options name theirs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderFragmentCharacters, "SCBridge.Rig.FragmentCharacters",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderFragmentCharacters::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture"},"children":[
        {"entity_name":"Leg","source_transform_basis":"gltf_y_up","scope_context":"GearLeft"},
        {"entity_name":"Chair","source_transform_basis":"gltf_y_up","scope_context":null}]})"));
    Source.Add(TEXT("gear.json"), TEXT(R"({"name":"gear","fps":30,"frame_count":30,"bones":{},"fragments":[
        {"fragment":"Gear","frag_tags":["Deploy"],"scopes":["Hull"],"contexts":["Self"],"animations":[{"name":"GEAR","speed":-1.0}],"procedurals":[
            {"type":"Audio","time":1.5,"params":{"StartTrigger":"Play_Door","StopTrigger":"","AttachmentJoint":"door_left"}},
            {"type":"PlaySound","time":0.0,"params":{"StartTrigger":"Play_Lock","AttachmentJoint":""}},
            {"type":"Audio","time":0.0,"params":{"StartTrigger":""}},{"type":"ParticleEffect","time":0.0,"params":{"StartTrigger":"Not_A_Sound"}}]},
        {"fragment":"Gear","frag_tags":["Deploy"],"tags":["Other_Ship"],"scopes":[],"animations":[{"name":"gear"}]},
        {"fragment":"Gear","frag_tags":["Deploy"],"tags":["Leg"],"scopes":["Left","Right"],"contexts":["GearLeft","GearRight"],"animations":[{"name":"gear"}]},
        {"fragment":"Ladder","frag_tags":["Open"],"tags":["AI"],"scopes":["Hull"],"when_tags":["AI"],"animations":[{"name":"gear"}]},
        {"fragment":"Ladder","frag_tags":["Open"],"animations":[{"name":"gear"}]}]})"));
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("Read the scene"), FSCPackageReader::Read(Source, Scene, Error)) || !TestEqual(TEXT("Both children"), Scene.Children.Num(), 2)) return false;
    TestEqual(TEXT("The leg's context"), Scene.Children[0].ScopeContext, FString(TEXT("GearLeft")));
    TestTrue(TEXT("The chair has none"), Scene.Children[1].ScopeContext.IsEmpty());
    FSCClipRecord Record;
    Record.Name = TEXT("gear");
    Record.Sidecar = TEXT("gear.json");
    FSCImportedClip Clip;
    TSharedPtr<FJsonObject> Json;
    if (!TestTrue(TEXT("Read the clip"), FSCAnimImporter::Read(Source, Record, TEXT("Fixture"), Clip, Json, Error)) ||
        !TestEqual(TEXT("The option that no scope chooses is left out, and the one for a state"), Clip.Fragments.Num(), 3)) return false;
    TestTrue(TEXT("The hull's option"), Clip.Fragments[0].Contexts == TArray<FName>{TEXT("Self")} && Clip.Fragments[0].Speed == -1);
    const TArray<FSCFragmentSound>& Sounds = Clip.Fragments[0].Sounds;
    if (TestEqual(TEXT("Its two sounds"), Sounds.Num(), 2))
    {
        TestTrue(TEXT("one at a joint, later"), Sounds[0].Trigger == TEXT("Play_Door") && Sounds[0].Joint == TEXT("door_left") && Sounds[0].Time == 1.5f);
        TestTrue(TEXT("one at once"), Sounds[1].Trigger == TEXT("Play_Lock") && Sounds[1].Joint.IsNone() && Sounds[1].Time == 0);
    }
    TestTrue(TEXT("The legs' option has none"), Clip.Fragments[1].Sounds.IsEmpty());
    TestTrue(TEXT("The legs' option"), Clip.Fragments[1].Contexts == TArray<FName>{TEXT("GearLeft"), TEXT("GearRight")} && Clip.Fragments[1].Scopes.Num() == 2);
    TestTrue(TEXT("A fragment without scopes stays, for every rig"), Clip.Fragments[2].Scopes.IsEmpty() && Clip.Fragments[2].Contexts.IsEmpty());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCFogAuthoredStrengthTest, "SCBridge.Fog.AuthoredStrength",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCFogAuthoredStrengthTest::RunTest(const FString&)
{
    const struct
    {
        const TCHAR* Label;
        FVector SizeM;
        float Density;
        FVector Ramp;
        float Base, Before, Midpoint;
    } Cases[] = {
        {TEXT("large bay"), FVector(130, 200, 66), 0.03f, FVector(2, 10, 0.9), 0.0075f, 0.00075f, 0.004125f},
        {TEXT("XL bay"), FVector(256, 360, 240), 0.03f, FVector(2, 10, 0.9), 0.005556f, 0.000556f, 0.003056f},
        {TEXT("hold ellipsoid"), FVector(18.600033, 54.499741, 14.61002), 0.1f, FVector(7.5, 30, 1), 0.025f, 0.f, 0.0125f},
    };
    for (const auto& Case : Cases)
    {
        FSCFogVolumeAuthored Data;
        Data.SizeM = Case.SizeM;
        Data.GlobalDensity = Case.Density;
        Data.DepthRamp = Case.Ramp;
        const float Base = Data.ExtinctionPerM();
        TestEqual(FString::Printf(TEXT("%s extinction per metre"), Case.Label), Base, Case.Base, 1e-6f);
        const FVector3f Ramp = Data.RampCoefficients();
        const auto Sample = [&](float DepthM) {
            return Base * FMath::Lerp(1.f, FMath::SmoothStep(0.f, 1.f, DepthM * Ramp.X + Ramp.Y), Ramp.Z);
        };
        TestEqual(FString::Printf(TEXT("%s before ramp"), Case.Label), Sample(0), Case.Before, 1e-6f);
        TestEqual(FString::Printf(TEXT("%s midway through ramp"), Case.Label), Sample((Case.Ramp.X + Case.Ramp.Y) * 0.5), Case.Midpoint, 1e-6f);
        TestEqual(FString::Printf(TEXT("%s after ramp"), Case.Label), Sample(Case.Ramp.Y + 1), Case.Base, 1e-6f);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCFogVolumesTest, "SCBridge.Fog.Volumes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCFogVolumesTest::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":2,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture"},
        "fog_volumes":[{"name":"Box","transform_basis":"cryengine_z_up","position":[2,1,3],
            "rotation":[0.70710678,0,0,0.70710678],"scale":[1,2,1],
            "params":{"active":true,"volumeType":1,"size":{"x":4,"y":3,"z":2},"globalDensity":0.125,
                "densityOffset":1,"hdrDynamic":2,"softEdges":0.5,"fallOffDirLati":90,"fallOffShift":0.25,"fallOffScale":0.75,
                "rampStart":2,"rampEnd":10,"rampInfluence":0.9}}],
        "interiors":[{"name":"Hold","fog_volumes":[{"name":"Ellipsoid","transform_basis":"cryengine_z_up",
            "params":{"volumeType":0,"size":{"x":2,"y":3,"z":4},"globalDensity":0.25,"color":{"r":0.5,"g":0.25,"b":1}}}]}]})"));
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("read scene"), FSCPackageReader::Read(Source, Scene, Error)) ||
        !TestEqual(TEXT("root volume"), Scene.Root.FogVolumeJson.Num(), 1) ||
        !TestEqual(TEXT("interior"), Scene.Interiors.Num(), 1)) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    ON_SCOPE_EXIT { Vehicle->Destroy(); World->DestroyWorld(false); };
    TArray<FString> Warnings;
    auto* Host = World->GetSubsystem<USCVolumetricFog>();
    Host->SetLowQuality(false);
    auto* Grid = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricFog.GridPixelSize"));
    auto* Haze = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Look.Haze"));
    if (!TestNotNull(TEXT("fog grid cvar"), Grid) || !TestNotNull(TEXT("haze toggle"), Haze)) return false;
    const FName TestTag(TEXT("FogVolumesTest"));
    ON_SCOPE_EXIT { Grid->Unset(ECVF_SetByTemp, TestTag); Haze->Unset(ECVF_SetByTemp, TestTag); };
    Grid->Set(24, ECVF_SetByTemp, TestTag);
    Haze->Set(1, ECVF_SetByTemp, TestTag);
    SCFogVolumeImporter::Build(Scene.Root.FogVolumeJson, *Vehicle, *Vehicle->GetRootComponent(), false, Warnings);
    SCFogVolumeImporter::Build(Scene.Interiors[0].Container.FogVolumeJson, *Vehicle, *Vehicle->GetRootComponent(), false, Warnings);
    TestTrue(TEXT("records build without warnings"), Warnings.IsEmpty());
    TArray<USCFogVolumeComponent*> Volumes;
    Vehicle->GetComponents(Volumes);
    if (!TestEqual(TEXT("box and ellipsoid components"), Volumes.Num(), 2)) return false;
    auto* const* BoxEntry = Volumes.FindByPredicate([](const USCFogVolumeComponent* C) { return C->GetRelativeLocation().Z > 0; });
    if (!TestNotNull(TEXT("box at the authored height"), BoxEntry)) return false;
    auto* Box = *BoxEntry;
    TestEqual(TEXT("metres and Cry basis"), Box->GetRelativeLocation(), FVector(100, 200, 300));
    TestTrue(TEXT("rotation follows authored X axis"), Box->GetRelativeRotation().Vector().Equals(FVector::ForwardVector, 1e-4));
    TestTrue(TEXT("dimensions include entity scale"),
        (Box->GetStaticMesh()->GetBounds().BoxExtent * Box->GetRelativeScale3D()).Equals(FVector(200, 300, 100)));
    auto* Strength = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Look.HazeStrength"));
    if (!TestNotNull(TEXT("runtime haze strength"), Strength)) return false;
    ON_SCOPE_EXIT { Strength->Unset(ECVF_SetByConsole, TestTag); };
    const auto Extinction = [](const USCFogVolumeComponent& Volume) {
        const auto& Data = Volume.GetCustomPrimitiveData().Data;
        return Data.IsValidIndex(USCFogVolumeComponent::ExtinctionDataIndex) ? Data[USCFogVolumeComponent::ExtinctionDataIndex] : -1.f;
    };
    Strength->Set(1.f, ECVF_SetByConsole, TestTag);
    const float Base = Extinction(*Box);
    TestTrue(TEXT("registered fog has positive extinction"), Base > 0.f);
    Strength->Set(0.5f, ECVF_SetByConsole, TestTag);
    TestEqual(TEXT("strength immediately scales existing fog"), Extinction(*Box), Base * 0.5f);

    TArray<uint8> Bytes;
    FObjectWriter Writer(Bytes);
    Writer.SetIsPersistent(true);
    Box->Serialize(Writer);
    auto* ReadBack = NewObject<USCFogVolumeComponent>(Vehicle);
    FObjectReader Reader(Bytes);
    Reader.SetIsPersistent(true);
    ReadBack->Serialize(Reader);
    TestFalse(TEXT("volume serialization succeeds"), Reader.IsError());
    TestEqual(TEXT("saved size includes entity scale"), ReadBack->Authored.SizeM, FVector(4, 6, 2));
    TestEqual(TEXT("saved density"), ReadBack->Authored.GlobalDensity, 0.125f);
    TestEqual(TEXT("saved density offset"), ReadBack->Authored.DensityOffset, 1.f);
    TestEqual(TEXT("saved HDR dynamic"), ReadBack->Authored.HdrDynamic, 2.f);
    TestEqual(TEXT("saved soft edge"), ReadBack->Authored.SoftEdges, 0.5f);
    TestTrue(TEXT("saved falloff direction"), ReadBack->Authored.FalloffDirection.Equals(FVector::UpVector));
    TestEqual(TEXT("saved falloff shift"), ReadBack->Authored.FalloffShift, 0.25f);
    TestEqual(TEXT("saved falloff scale"), ReadBack->Authored.FalloffScale, 0.75f);
    TestTrue(TEXT("saved depth ramp"), ReadBack->Authored.DepthRamp.Equals(FVector(2, 10, 0.9), 1e-6));
    TestEqual(TEXT("saved master material"), ReadBack->GetMaterial(0), Box->GetMaterial(0));
    ReadBack->RegisterComponent();
    TestEqual(TEXT("saved volume applies the current strength at registration"), Extinction(*ReadBack), Base * 0.5f);
    ReadBack->DestroyComponent();
    for (const auto* Volume : Volumes)
    {
        TestEqual(TEXT("noncolliding volume"), Volume->GetCollisionEnabled(), ECollisionEnabled::NoCollision);
        TestTrue(TEXT("voxelization uses the non-Nanite mesh"), Volume->IsDisallowNanite());
    }

    TActorIterator<AExponentialHeightFog> Fog(World);
    if (!TestTrue(TEXT("volumes hold a fog actor"), bool(Fog))) return false;
    auto* FogActor = *Fog;
    const FSCVolumetricFogSky SkySettings{FVector::ZeroVector, 0.01f, 0.3f, 0.7f, 10000.f};
    Host->SetSky(SkySettings);
    const auto* SkyFog = Host->GetSkyFog();
    TestTrue(TEXT("sky shares the volume host"), SkyFog && SkyFog->GetOwner() == FogActor);
    TestEqual(TEXT("default fog uses the fine grid"), Grid->GetInt(), 8);
    Host->SetLowQuality(true);
    TestTrue(TEXT("low quality keeps the volume visible"), Volumes[0]->IsVisible());
    TestEqual(TEXT("low quality coarsens the shared grid"), Grid->GetInt(), 16);
    Haze->Set(0, ECVF_SetByTemp, TestTag);
    TestFalse(TEXT("the manual switch hides low-quality haze"), Volumes[0]->IsVisible());
    TestTrue(TEXT("an independent sky request keeps the host"), IsValid(FogActor));
    TestEqual(TEXT("sky alone keeps the fine grid"), Grid->GetInt(), 8);
    Haze->Set(1, ECVF_SetByTemp, TestTag);
    Host->SetSky({});
    TestTrue(TEXT("low-quality haze keeps the host without sky"), IsValid(FogActor));
    TestEqual(TEXT("haze alone keeps the coarse grid"), Grid->GetInt(), 16);
    Host->SetLowQuality(false);
    TestEqual(TEXT("default quality restores the fine grid immediately"), Grid->GetInt(), 8);
    Host->SetLowQuality(true);
    UWorld* SkyWorld = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { SkyWorld->DestroyWorld(false); };
    auto* SkyHost = SkyWorld->GetSubsystem<USCVolumetricFog>();
    SkyHost->SetSky(SkySettings);
    TestEqual(TEXT("a second sky host leaves the low haze grid coarse"), Grid->GetInt(), 16);
    Volumes[0]->UnregisterComponent();
    TestTrue(TEXT("remaining volume holds the host"), IsValid(FogActor));
    Volumes[1]->UnregisterComponent();
    TestFalse(TEXT("last volume releases the host"), bool(TActorIterator<AExponentialHeightFog>(World)));
    TestEqual(TEXT("the remaining sky host regains the fine grid"), Grid->GetInt(), 8);
    SkyHost->SetSky({});
    TestEqual(TEXT("last release restores the previous grid"), Grid->GetInt(), 24);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCFogViewerGeometryTest, "SCBridge.Fog.ViewerGeometry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCFogViewerGeometryTest::RunTest(const FString&)
{
    auto* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("viewer"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    UWorld* World = Viewer->GetGameInstance()->GetWorld();
    auto* Vehicle = World->SpawnActor<ASCVehicle>();
    auto* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto AddMesh = [&](UStaticMeshComponent* Mesh, const FVector& Position) {
        Vehicle->AddInstanceComponent(Mesh);
        Mesh->SetupAttachment(Vehicle->GetRootComponent());
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetStaticMesh(Cube);
        Mesh->SetRelativeLocation(Position);
        Mesh->RegisterComponent();
    };
    auto* Part = NewObject<UStaticMeshComponent>(Vehicle);
    auto* OtherPart = NewObject<UStaticMeshComponent>(Vehicle);
    AddMesh(Part, FVector::ZeroVector);
    AddMesh(OtherPart, FVector(100, 0, 0));
    Viewer->AdoptPackageVehicle(Vehicle);
    const FBox Measured = Vehicle->ExplorationBounds();

    auto* Fog = NewObject<USCFogVolumeComponent>(Vehicle);
    AddMesh(Fog, FVector(10000, 0, 0));
    auto* Host = World->GetSubsystem<USCVolumetricFog>();
    Host->SetLowQuality(false);
    TestTrue(TEXT("the fog does not extend measured bounds"), Vehicle->ExplorationBounds().Equals(Measured));

    Viewer->IsolateComponent(Part);
    TestFalse(TEXT("normal geometry is isolated"), OtherPart->GetVisibleFlag());
    TestTrue(TEXT("isolation leaves the visible fog alone"), Fog->GetVisibleFlag());
    Host->SetLowQuality(true);
    Viewer->FrameAll();
    TestTrue(TEXT("normal geometry is restored"), OtherPart->GetVisibleFlag());
    TestTrue(TEXT("clearing isolation keeps low-quality haze visible"), Fog->GetVisibleFlag());
    Viewer->IsolateComponent(Part);
    Host->SetLowQuality(false);
    Viewer->FrameAll();
    TestTrue(TEXT("clearing isolation keeps default-quality haze visible"), Fog->GetVisibleFlag());
    Viewer->IsolateComponent(Fog);
    TestFalse(TEXT("a fog volume cannot be the isolation target"), Viewer->IsComponentIsolationActive());
    TestTrue(TEXT("selecting fog leaves the model visible"), OtherPart->GetVisibleFlag());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderItemClip, "SCBridge.Rig.ItemClipReceiver",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderItemClip::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture","animations":[
        {"name":"item_left__release","sidecar":"left.json"}]}})"));
    Source.Add(TEXT("left.json"), TEXT(R"({"name":"item_left__release","owner_entity":"Rack","display_name":"Rack - Release [left]",
        "receiver_port_paths":[["wing","left"]],"fps":30,"frame_count":30,"bones":{},"fragments":[
        {"fragment":"Rack","animations":[{"name":"item_left__release","speed":-0.5}]}]})"));
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("Read the scene"), FSCPackageReader::Read(Source, Scene, Error)) ||
        !TestEqual(TEXT("One clip"), Scene.Clips.Num(), 1)) return false;
    FSCImportedClip Clip;
    TSharedPtr<FJsonObject> Json;
    if (!TestTrue(TEXT("Read the sidecar"), FSCAnimImporter::Read(Source, Scene.Clips[0], TEXT("Fixture"), Clip, Json, Error))) return false;
    TestEqual(TEXT("The clip keeps its own animation id"), Clip.Id, FName(TEXT("item_left__release")));
    TestEqual(TEXT("The rack owns the clip"), Clip.Owner, FString(TEXT("Rack")));
    TestTrue(TEXT("... and is an item"), Clip.Items == TArray<FString>{TEXT("Rack")});
    TestTrue(TEXT("The nested receiver is kept"), Clip.ReceiverPorts == TArray<FString>{TEXT("wing/left")});
    if (TestEqual(TEXT("The item's fragment is kept"), Clip.Fragments.Num(), 1))
        TestEqual(TEXT("The namespaced id finds its authored speed"), Clip.Fragments[0].Speed, -0.5f);

    // One that only two parts bring has no owner and names those.
    Source.Add(TEXT("left.json"), TEXT(R"({"receiver_entities":["Bench","Objects/Stool.cga"],"fps":30,"frame_count":30,"bones":{}})"));
    FSCImportedClip Shared;
    if (!TestTrue(TEXT("Read a shared clip"), FSCAnimImporter::Read(Source, Scene.Clips[0], TEXT("Fixture"), Shared, Json, Error))) return false;
    TestEqual(TEXT("The vehicle orders it"), Shared.Owner, FString(TEXT("Fixture")));
    TestTrue(TEXT("It is for the two parts"), Shared.Items == TArray<FString>{TEXT("Bench"), TEXT("Objects/Stool.cga")});
    return true;
}
// Five parts whose meshes have the same node name: a clip makes a rig of the parts that it is for only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCImportItemClipRigs, "SCBridge.Import.ItemClipRigs",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCImportItemClipRigs::RunTest(const FString&)
{
    FMemorySource Source = Triangle();
    const TArray<uint8> Mesh = Source.Files[TEXT("triangle.glb")];
    FString Children, Clips;
    for (const TCHAR* Part : {TEXT("Rack"), TEXT("Bench"), TEXT("Mount"), TEXT("Shelf")})
    {
        Source.Files.Add(FString(Part) + TEXT(".glb"), Mesh);
        Children += FString::Printf(TEXT(R"(%s{"entity_name":"%s","parent_entity_name":"Fixture","mesh_asset":"%s.glb","port_path":["%s"],"source_transform_basis":"gltf_y_up"})"),
            Children.IsEmpty() ? TEXT("") : TEXT(","), Part, Part, Part);
    }
    Source.Files.Add(TEXT("box.glb"), Mesh);
    const TPair<const TCHAR*, const TCHAR*> For[] = {
        {TEXT("rack"), TEXT(R"("owner_entity":"Rack")")},
        {TEXT("bench"), TEXT(R"("receiver_entities":["Bench"])")},
        {TEXT("mount"), TEXT(R"("owner_entity":"Mount","receiver_port_paths":[["Mount"]])")},
        {TEXT("box"), TEXT(R"("owner_entity":"objects/box.cga")")}};
    for (const auto& [Name, Whose] : For)
    {
        Source.Add(FString(Name) + TEXT(".json"), FString::Printf(TEXT(R"({%s,"fps":30,"frame_count":1,"bones":{"0x%X":[{"source_node_name":"Synthetic",
            "has_position":true,"position":[[0,0,0],[0,1,0]]}]}})"), Whose, FSCClipSampling::BoneHash(TEXT("Synthetic"))));
        Clips += FString::Printf(TEXT(R"(%s{"name":"%s","sidecar":"%s.json"})"), Clips.IsEmpty() ? TEXT("") : TEXT(","), Name, Name);
    }
    Source.Add(TEXT("scene.json"), FString::Printf(TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture","animations":[%s]},"children":[%s],
        "interiors":[{"name":"deck","placements":[{"cgf_path":"Data/Objects/Box.cga","mesh_asset":"box.glb"}]}]})"), *Clips, *Children));
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { FSCImporter::Unload(World); World->DestroyWorld(false); };
    FSCImportOptions Options;
    Options.World = World;
    Options.bBuildCollision = false;
    FSCImportResult Result;
    if (!TestTrue(TEXT("import package"), FSCImporter::Import(Source, Options, Result)) || !Result.Vehicle.IsValid()) return false;
    TArray<FString> Rigs;
    for (const USCRigComponent* Rig : Result.Vehicle->Rigs) Rigs.Add(Rig->OwnerEntity);
    Rigs.Sort();
    TestEqual(TEXT("the parts with a clip of their own are rigs"), FString::Join(Rigs, TEXT(" ")), FString(TEXT("Bench Data/Objects/Box.cga Mount Rack")));
    if (TestEqual(TEXT("four clips"), Result.Vehicle->ClipCatalog->Clips.Num(), 4))
        for (const FSCImportedClip& Clip : Result.Vehicle->ClipCatalog->Clips)
            TestEqual(Clip.Name + TEXT(" binds its own part"), Clip.Bindings.Num(), 1);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderSoundOnlyFragment, "SCBridge.Reader.SoundOnlyFragment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderSoundOnlyFragment::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture",
        "animations":[{"name":"missing","sidecar":"missing.json"}],
        "fragments":[
            {"fragment":"Gear","guid":"option","owner_entity":"Leg","frag_tags":["Deploy"],"scopes":["Motor"],
             "contexts":["Left"],"option_weight":0.5,"animations":[],"procedurals":[
                {"type":"PlaySound","time":0.5,"end":1.75,"params":{"StartTrigger":"fixture_gear","AttachmentJoint":"leg"}}]},
            {"fragment":"Gear","animations":[{"name":"missing"}],"procedurals":[{"type":"Audio","params":{"StartTrigger":"fixture_missing"}}]},
            {"fragment":"Gear","procedurals":[{"type":"Audio","params":{"StartTrigger":"fixture_missing"}}]},
            {"fragment":"Gear","animations":[],"scopes":[],"procedurals":[{"type":"Audio","params":{"StartTrigger":"fixture_inactive"}}]},
            {"fragment":"Gear","animations":[],"scopes":["Motor"],"when_tags":["Power"],"procedurals":[{"type":"Audio","params":{"StartTrigger":"fixture_inactive"}}]}
        ]}})"));
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("read the scene"), FSCPackageReader::Read(Source, Scene, Error)) ||
        !TestEqual(TEXT("one authored sound-only option"), Scene.SoundOnlyFragments.Num(), 1)) return false;
    TestEqual(TEXT("the missing clip is still indexed"), Scene.Clips.Num(), 1);
    const FSCClipFragment& F = Scene.SoundOnlyFragments[0];
    TestTrue(TEXT("the whole option"), F.Fragment == TEXT("Gear") && F.OptionId == TEXT("option") &&
        F.Owner == TEXT("Leg") && F.OptionWeight == 0.5f && F.FragmentTags == TArray<FName>{TEXT("Deploy")} &&
        F.Scopes == TArray<FName>{TEXT("Motor")} && F.Contexts == TArray<FName>{TEXT("Left")} && F.AnimationNames.IsEmpty());
    if (TestEqual(TEXT("one sound"), F.Sounds.Num(), 1))
        TestTrue(TEXT("trigger, joint and timing"), F.Sounds[0].Trigger == TEXT("fixture_gear") &&
            F.Sounds[0].Joint == TEXT("leg") && F.Sounds[0].Time == 0.5f && F.Sounds[0].End == 1.75f);

    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Legacy"}})"));
    TestTrue(TEXT("old scene still reads"), FSCPackageReader::Read(Source, Scene, Error));
    TestTrue(TEXT("old scene has no independent options"), Scene.SoundOnlyFragments.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderSeats, "SCBridge.Seat.PackageMetadata",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderSeats::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture"},
        "children":[
          {"entity_name":"FixtureSeat","source_transform_basis":"gltf_y_up","port_path":["owner","seat"],
           "seat":{"attachment":{"type":"Host","bone":"sitting"},"can_drive":false,"min_yaw":-30.0,
                   "dashboard":{"port":"panel"},"usable":{"validate_exit":true},
                   "actor_iks":[{"limb":"TestLeg","bone":"floor_socket"},{"limb":"Invalid"}],
                   "user_fragments":[{"state":"Select","look_layer":false,"query_frag_tags":["control","Select"],
                     "layers":[{"layer":0,"animation":"fixture_clip","speed":1.0}],
                     "procedurals":[{"type":"PositionAdjust","blend":0.4}]},
                    {"state":"Deselect","look_layer":false,"query_frag_tags":["control","Deselect"],"layers":[]},
                    {"state":"Idle","look_layer":true,"query_frag_tags":["control"],"layers":[{"layer":0,"animation":"look"}]}]}},
          {"entity_name":"FixtureAccess","source_transform_basis":"gltf_y_up",
           "interaction_points":[{"helper_name":"access","radius":1.2,"angle_range":180,"view_angle_limit":90,
                                  "interactions":[{"name":"press","display_name":"Use chair"}]}],
           "seat_access":{"gateways":[{"name":"gate","vehicle_fragment":"Door",
              "open":{"fragment_tags":"Open"},"close":{"fragment_tags":"Close"}}],
             "entrances":[{"name":"boarding","seat_port_path":["owner","seat"],
             "conditions":{"zero_g":"Either","landed":"True"},"linked_gateways":[{"gateway":"gate",
               "open":{"dependency":"Never","enter_delay":0.25},"close":{"dependency":"Never"}}],
             "enter":{"interaction":"press","fragment_tags":"Back","skip_state":"SkipDeploy"},
             "exit":{"interior":true,"attachment":{"type":"Host","bone":"sitting"}}}]}},
          {"entity_name":"Unknown","source_transform_basis":"gltf_y_up","seat":{"attachment":{"bone":"unknown"}}},
          {"entity_name":"FixtureDash","source_transform_basis":"gltf_y_up","port_path":["owner","panel"],
           "actor_iks":[{"limb":"TestLeg","bone":"pedal_socket","blend_time":0.25,"align_end_effector":false,"is_foot":true}],
           "seat_joint_controls":[{"joint":"pedal","variable":"VehiclePower","axis":0,"rotation":true,
             "from_start":0,"from_end":1,"to_start":0,"to_end":-30,"minimum":-1,"maximum":1,
             "default":0,"interpolation":"Linear","time":0.5}]}
        ]})"));
    FSCSceneManifest Scene;
    FString Error;
    if (!TestTrue(TEXT("Read seat manifest"), FSCPackageReader::Read(Source, Scene, Error)) ||
        !TestEqual(TEXT("All fixtures are kept"), Scene.Children.Num(), 4)) return false;
    const auto& Seat = Scene.Children[0].Seat;
    if (!TestTrue(TEXT("Seat metadata is present"), Seat.IsSet())) return false;
    TestEqual(TEXT("A flight-observer seat is Crew"), int32(Seat->Role), int32(ESCSeatRole::Crew));
    TestEqual(TEXT("Attachment"), Seat->Attachment, FName(TEXT("sitting")));
    TestEqual(TEXT("Seat attachment owner"), Seat->AttachmentType, FName(TEXT("Host")));
    TestTrue(TEXT("Exit validation preserved"), Seat->ValidateExit.Get(false));
    TestTrue(TEXT("Idle has an authored look layer and no body layer"), Seat->bLookOnlyIdle);
    if (TestEqual(TEXT("Both authored actions"), Seat->Actions.Num(), 2))
    {
        TestTrue(TEXT("The one without a layer plays nothing"), Seat->Actions[1].State == TEXT("Deselect") && Seat->Actions[1].PlaysNothing());
        TestFalse(TEXT("The one with a clip plays it"), Seat->Actions[0].PlaysNothing());
        TestEqual(TEXT("Action clip"), Seat->Actions[0].Animation, FName(TEXT("fixture_clip")));
        TestEqual(TEXT("PositionAdjust blend"), Seat->Actions[0].PositionAdjust, 0.4f);
    }
    const auto& SeatIK = Scene.Children[0].SeatActorIKs;
    if (TestEqual(TEXT("The old seat exports one complete binding"), SeatIK.Num(), 1))
    {
        TestEqual(TEXT("Legacy seat target"), SeatIK[0].Bone, FName(TEXT("floor_socket")));
        TestTrue(TEXT("Legacy target aligns the end effector"), SeatIK[0].bAlignEndEffector);
        TestFalse(TEXT("Legacy target has no foot classification"), SeatIK[0].bFoot);
    }
    const auto& Dash = Scene.Children[3];
    if (TestEqual(TEXT("The dashboard owns a binding"), Dash.SeatActorIKs.Num(), 1))
    {
        TestEqual(TEXT("Dashboard target"), Dash.SeatActorIKs[0].Bone, FName(TEXT("pedal_socket")));
        TestEqual(TEXT("Authored blend time"), Dash.SeatActorIKs[0].BlendTime, 0.25f);
        TestFalse(TEXT("Position-only target"), Dash.SeatActorIKs[0].bAlignEndEffector);
        TestTrue(TEXT("The dashboard target is a foot"), Dash.SeatActorIKs[0].bFoot);
    }
    if (TestEqual(TEXT("The dashboard owns a pedal curve"), Dash.SeatJointControls.Num(), 1))
    {
        TestEqual(TEXT("Input variable"), Dash.SeatJointControls[0].Variable, FName(TEXT("VehiclePower")));
        TestEqual(TEXT("Authored rotation"), Dash.SeatJointControls[0].ToEnd, -30.f);
    }
    const auto& Access = Scene.Children[1];
    if (TestEqual(TEXT("One seat access path"), Access.SeatEntrances.Num(), 1))
    {
        TestEqual(TEXT("Nested path preserved"), FString::Join(Access.SeatEntrances[0].SeatPortPath, TEXT("/")), FString(TEXT("owner/seat")));
        TestEqual(TEXT("Resolved interaction"), Access.SeatEntrances[0].Enter.Interaction, FName(TEXT("press")));
        TestEqual(TEXT("Exit attachment owner"), Access.SeatEntrances[0].Exit.AttachmentType, FName(TEXT("Host")));
        TestTrue(TEXT("Interior exit"), Access.SeatEntrances[0].Exit.bInterior);
        TestEqual(TEXT("Only specific world conditions are retained"), Access.SeatEntrances[0].Conditions.Num(), 1);
        TestEqual(TEXT("Landed condition"), Access.SeatEntrances[0].Conditions.FindRef(TEXT("landed")), FName(TEXT("True")));
        const auto& Gates = Access.SeatEntrances[0].Gateways;
        if (TestEqual(TEXT("One supported gateway"), Gates.Num(), 1))
        {
            TestEqual(TEXT("Gateway fragment override"), Gates[0].Fragment, FName(TEXT("Door")));
            TestEqual(TEXT("Authored opening delay"), Gates[0].OpenEnter, 0.25f);
        }
    }
    if (TestEqual(TEXT("One child interaction prompt"), Access.InteractionPoints.Num(), 1))
        TestEqual(TEXT("View angle"), Access.InteractionPoints[0].ViewAngleLimit.Get(0.f), 90.f);
    if (TestTrue(TEXT("Unknown seat definition is kept"), Scene.Children[2].Seat.IsSet()))
        TestEqual(TEXT("Missing pilot capability leaves role unknown"), int32(Scene.Children[2].Seat->Role), int32(ESCSeatRole::Unknown));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderTurretSeats, "SCBridge.Seat.TurretRole",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderTurretSeats::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Fixture"},
        "children":[
          {"entity_name":"RotatingMount","source_transform_basis":"gltf_y_up","item_type":"TurretBase","seat":{"attachment":{"bone":"fixture"}}},
          {"entity_name":"WorkMount","source_transform_basis":"gltf_y_up","item_type":"UtilityTurret","seat":{"attachment":{"bone":"fixture"}}},
          {"entity_name":"OtherMount","source_transform_basis":"gltf_y_up","item_type":"TurretBase"}
        ]})"));
    FString Error;
    FSCSceneManifest Scene;
    if (!TestTrue(TEXT("read the scene"), FSCPackageReader::Read(Source, Scene, Error)) ||
        !TestEqual(TEXT("three mount records"), Scene.Children.Num(), 3)) return false;
    for (int32 Index = 0; Index < 2; ++Index)
        if (TestTrue(TEXT("mount has an authored seat"), Scene.Children[Index].Seat.IsSet()))
            TestTrue(TEXT("the turret operator occupies a crew seat"), Scene.Children[Index].Seat->Role == ESCSeatRole::Crew);
    TestFalse(TEXT("a mount needs an authored seat"), Scene.Children[2].Seat.IsSet());
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderSeatGateway, "SCBridge.Seat.GatewayDependencies",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderSeatGateway::RunTest(const FString&)
{
    auto Check = [&](const TCHAR* Open, const TCHAR* Close, bool bSync, bool bOneWay, bool bSupported) {
        FMemorySource Source;
        Source.Add(TEXT("scene.json"), *FString::Printf(TEXT(R"({"version":1,"export_kind":"Decomposed",
            "root_entity":{"entity_name":"Fixture"},"children":[
            {"entity_name":"Access","source_transform_basis":"gltf_y_up",
            "seat_access":{"gateways":[{"name":"gate","open":{"fragment_tags":"Open"},"close":{"fragment_tags":"Close"}}],
            "entrances":[{"name":"boarding","linked_gateways":[{"gateway":"gate","sync_to_entrance":%s,"one_way":%s,
                "open":{"dependency":"%s","enter_delay":0.25,"exit_delay":0.75},"close":{"dependency":"%s"}}]}]}}]})"),
            bSync ? TEXT("true") : TEXT("false"), bOneWay ? TEXT("true") : TEXT("false"), Open, Close));
        FString Error;
        FSCSceneManifest Scene;
        if (!TestTrue(TEXT("read the scene"), FSCPackageReader::Read(Source, Scene, Error)) ||
            !TestEqual(TEXT("one child"), Scene.Children.Num(), 1) ||
            !TestEqual(TEXT("one entrance"), Scene.Children[0].SeatEntrances.Num(), 1)) return;
        const FSCSeatEntrance& Entrance = Scene.Children[0].SeatEntrances[0];
        TestEqual(FString::Printf(TEXT("gateway support: %s/%s sync=%d one-way=%d"), Open, Close, bSync, bOneWay),
            !Entrance.bUnsupportedSequence, bSupported);
        if (bSupported && TestEqual(TEXT("one linked gate retained"), Entrance.Gateways.Num(), 1))
        {
            TestEqual(TEXT("entry delay"), Entrance.Gateways[0].OpenEnter, 0.25f);
            TestEqual(TEXT("exit delay"), Entrance.Gateways[0].OpenExit, 0.75f);
        }
    };
    for (const TCHAR* Open : {TEXT("Never"), TEXT("Enter"), TEXT("Exit"), TEXT("Always")})
        Check(Open, TEXT("Never"), false, false, true);
    Check(TEXT("Unknown"), TEXT("Never"), false, false, false);
    Check(TEXT("Never"), TEXT("Always"), false, false, false);
    Check(TEXT("Never"), TEXT("Never"), true, false, false);
    Check(TEXT("Never"), TEXT("Never"), false, true, false);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderSparse, "SCBridge.Package.SparseAuthoredMaterialIndices", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderSparse::RunTest(const FString&)
{
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Synthetic","material_sidecar":"Data/material.materials.json"}})"));
    Source.Add(TEXT("Data/material.materials.json"), TEXT(R"({"submaterials":[{"index":1,"submaterial_name":"A"},{"index":10,"submaterial_name":"B"}]})"));
    FSCSceneManifest Scene; FString Error;
    const bool Read = FSCPackageReader::Read(Source, Scene, Error);
    TestTrue(*Error, Read);
    if (Scene.Materials.Num()) TestEqual(TEXT("Two ordinal slots despite sparse authored indices"), Scene.Materials[0].Submaterials.Num(), 2);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderPalette, "SCBridge.Package.PaletteResolution", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderPalette::RunTest(const FString&)
{
    // An instance's palette is its own `palette_id`, else (placements) its container's, else its material set's
    // `default_palette_id`, else the game's `palette/default`; never the one of the entity it is attached to. Ids are synthetic.
    FMemorySource Source;
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed",
        "root_entity":{"entity_name":"Host","material_sidecar":"Data/plain.materials.json","palette_id":"palette/host"},
        "children":[
          {"entity_name":"Own","parent_entity_name":"Host","material_sidecar":"Data/plain.materials.json","palette_id":"palette/own","source_transform_basis":"gltf_y_up"},
          {"entity_name":"Inherits","parent_entity_name":"Host","material_sidecar":"Data/plain.materials.json","source_transform_basis":"gltf_y_up"},
          {"entity_name":"SetDefault","parent_entity_name":"Host","material_sidecar":"Data/default.materials.json","source_transform_basis":"gltf_y_up"},
          {"entity_name":"SetDefaultAbsent","parent_entity_name":"Host","material_sidecar":"Data/absent.materials.json","source_transform_basis":"gltf_y_up"},
          {"entity_name":"UnknownOwn","parent_entity_name":"Host","material_sidecar":"Data/plain.materials.json","palette_id":"palette/not_exported","source_transform_basis":"gltf_y_up"},
          {"entity_name":"Follower","parent_entity_name":"Host","material_sidecar":"Data/default.materials.json","palette_id":"palette/host","follows_root_look":true,"source_transform_basis":"gltf_y_up"},
          {"entity_name":"Looks","parent_entity_name":"Host","material_sidecar":"Data/plain.materials.json","source_transform_basis":"gltf_y_up","paint_looks":[
            {"subgeometry_tag":"Paint_A","palette_id":"palette/own","material_sidecar":"Data/plain.materials.json"},
            {"subgeometry_tag":"Paint_B","palette_id":null,"material_sidecar":"Data/look.materials.json"},
            {"subgeometry_tag":"Paint_C","palette_id":"palette/own","material_sidecar":"Data/not_there.materials.json"},
            {"subgeometry_tag":"Paint_D","palette_id":null,"material_sidecar":"Data/plain.materials.json"}]},
          {"entity_name":"Assembly","id":"assembly-1","parent_entity_name":"Host","material_sidecar":"Data/plain.materials.json","palette_id":"palette/own","source_transform_basis":"gltf_y_up",
           "children":[{"entity_name":"Accessory","parent_entity_name":"Assembly","material_sidecar":"Data/plain.materials.json","source_transform_basis":"gltf_y_up"}]}],
        "interiors":[
          {"name":"Tinted","palette_id":"palette/own","placements":[
            {"cgf_path":"a.cgf","material_sidecar":"Data/plain.materials.json"},
            {"cgf_path":"b.cgf","material_sidecar":"Data/plain.materials.json","palette_id":"palette/set_default"}]},
          {"name":"Untinted","placements":[
            {"cgf_path":"c.cgf","material_sidecar":"Data/plain.materials.json"},
            {"cgf_path":"d.cgf","material_sidecar":"Data/default.materials.json"}]}],
        "controls":{"engine_glow":{"targets":[{"material_sidecar":"Data/plain.materials.json","source_material_index":0,"mesh_asset":"Data\\engine.glb"}]}}})"));
    Source.Add(TEXT("palettes.json"), TEXT(R"({"palettes":[{"id":"palette/host"},{"id":"palette/own"},{"id":"palette/set_default"},{"id":"palette/default"}]})"));
    Source.Add(TEXT("Data/plain.materials.json"), TEXT(R"({"submaterials":[{"index":0,"submaterial_name":"A"}]})"));
    Source.Add(TEXT("Data/default.materials.json"), TEXT(R"({"default_palette_id":"palette/set_default","submaterials":[{"index":0,"submaterial_name":"A"}]})"));
    Source.Add(TEXT("Data/look.materials.json"), TEXT(R"({"default_palette_id":"palette/set_default","submaterials":[{"index":4,"submaterial_name":"B"},{"index":7,"submaterial_name":"A"}]})"));
    Source.Add(TEXT("paints.json"), TEXT(R"({"paint_variants":[{"subgeometry_tag":"Paint_B","palette_id":"palette/own"}]})"));
    Source.Add(TEXT("Data/absent.materials.json"), TEXT(R"({"default_palette_id":"palette/not_exported","submaterials":[{"index":0,"submaterial_name":"A"}]})"));
    FSCSceneManifest Scene; FString Error;
    TestTrue(*Error, FSCPackageReader::Read(Source, Scene, Error));
    auto Child = [&](const TCHAR* Name) { const auto* I = Scene.Children.FindByPredicate([&](const FSCSceneInstance& C) { return C.EntityName == Name; }); return I ? I->PaletteId : FString(TEXT("<missing>")); };
    TestEqual(TEXT("root keeps its palette"), Scene.Root.PaletteId, FString(TEXT("palette/host")));
    TestEqual(TEXT("own palette wins"), Child(TEXT("Own")), FString(TEXT("palette/own")));
    TestEqual(TEXT("no palette, no set default: the game's default, not the host's"), Child(TEXT("Inherits")), FString(TEXT("palette/default")));
    TestEqual(TEXT("the material set's DefaultPalette"), Child(TEXT("SetDefault")), FString(TEXT("palette/set_default")));
    TestEqual(TEXT("a DefaultPalette the package does not carry: the game's default"), Child(TEXT("SetDefaultAbsent")), FString(TEXT("palette/default")));
    TestEqual(TEXT("an own palette the package does not carry: the game's default"), Child(TEXT("UnknownOwn")), FString(TEXT("palette/default")));
    TestEqual(TEXT("a nested assembly's entry: not the assembly's palette"), Child(TEXT("Accessory")), FString(TEXT("palette/default")));
    // A part that follows the ship's look wears its palette before its material file's; what its record names for a paint is read
    // with the material files only it needs, and a look without its file is dropped.
    TestEqual(TEXT("a follower: the ship's palette"), Child(TEXT("Follower")), FString(TEXT("palette/host")));
    const auto* Follower = Scene.Children.FindByPredicate([](const FSCSceneInstance& C) { return C.EntityName == TEXT("Follower"); });
    const auto* Looks = Scene.Children.FindByPredicate([](const FSCSceneInstance& C) { return C.EntityName == TEXT("Looks"); });
    TestTrue(TEXT("the root and the follower follow"), Scene.Root.bFollowsRootLook && Follower && Follower->bFollowsRootLook);
    if (TestTrue(TEXT("a part without the field does not"), Looks && !Looks->bFollowsRootLook) && TestEqual(TEXT("looks"), Looks->PaintLooks.Num(), 3))
    {
        TestEqual(TEXT("a look's own palette"), Looks->PaintLooks[0].PaletteId, FString(TEXT("palette/own")));
        TestEqual(TEXT("a look without one: its material file's"), Looks->PaintLooks[1].PaletteId, FString(TEXT("palette/set_default")));
        TestEqual(TEXT("a look without any: the game's default, not the ship's"), Looks->PaintLooks[2].PaletteId, FString(TEXT("palette/default")));
        TestTrue(TEXT("a look's material file is loaded"), Scene.Materials.ContainsByPredicate([](const FSCMaterialSet& Set) { return Set.Path == TEXT("Data/look.materials.json"); }));
    }
    // The engine glow is named on the parts' own material files; on a paint's file it is the submaterial that the slot draws.
    auto Glows = [&](const TCHAR* Sidecar, int32 Index) {
        return Scene.EngineGlow.Targets.ContainsByPredicate([&](const FSCEngineGlowTarget& T)
            { return T.MaterialSidecar == Sidecar && T.SourceMaterialIndex == Index && T.MeshAsset == TEXT("Data/engine.glb"); });
    };
    TestEqual(TEXT("glow targets"), Scene.EngineGlow.Targets.Num(), 2);
    TestTrue(TEXT("the ship's own glow, and the paint's by its name"), Glows(TEXT("Data/plain.materials.json"), 0) && Glows(TEXT("Data/look.materials.json"), 7));
    if (TestEqual(TEXT("interiors"), Scene.Interiors.Num(), 2) && TestEqual(TEXT("placements"), Scene.Interiors[0].Placements.Num() + Scene.Interiors[1].Placements.Num(), 4))
    {
        TestEqual(TEXT("placement takes its container's palette"), Scene.Interiors[0].Placements[0].PaletteId, FString(TEXT("palette/own")));
        TestEqual(TEXT("placement's own palette overrides the container's"), Scene.Interiors[0].Placements[1].PaletteId, FString(TEXT("palette/set_default")));
        TestEqual(TEXT("untinted container: the game's default"), Scene.Interiors[1].Placements[0].PaletteId, FString(TEXT("palette/default")));
        TestEqual(TEXT("untinted container: the set default first"), Scene.Interiors[1].Placements[1].PaletteId, FString(TEXT("palette/set_default")));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPaths, "SCBridge.Package.PathsAndTar", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPaths::RunTest(const FString&)
{
    FString P;
    TestTrue(TEXT("normalize"), FSCPackageSource::Normalize(TEXT("./Data\\Meshes//a.glb"), P));
    TestEqual(TEXT("canonical"), P, FString(TEXT("Data/Meshes/a.glb")));
    for (const FString Bad : {TEXT("../escape"), TEXT("Data/../../escape"), TEXT("/absolute"), TEXT("C:\\escape")}) TestFalse(*Bad, FSCPackageSource::Normalize(Bad, P));
    TArray<uint8> Empty; Empty.SetNumZeroed(1024); FSCTarPackageSource Tar(MoveTemp(Empty));
    TestTrue(TEXT("empty tar"), Tar.IsValid());
    TArray<uint8> Broken; Broken.Init(1,512); FSCTarPackageSource Bad(MoveTemp(Broken));
    TestFalse(TEXT("bad checksum"), Bad.IsValid()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCBasis, "SCBridge.Mesh.BasisAndAttributes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCBasis::RunTest(const FString&)
{
    auto Source = Triangle(); FSCDerivedMesh D; FString Error;
    if (!TestTrue(TEXT("derive triangle"), FSCMeshImporter::Derive(Source, TEXT("triangle.glb"), D, Error))) { AddError(Error); return false; }
    FStaticMeshConstAttributes A(D.Description);
    TestEqual(TEXT("triangles"), D.Description.Triangles().Num(), 1);
    TestTrue(TEXT("forward -Z becomes +X centimetres"), FSCMeshes::Position(FVector(0,0,-2)).Equals(FVector(200,0,0)));
    TestTrue(TEXT("up +Y becomes +Z"), FSCMeshes::Position(FVector(0,3,0)).Equals(FVector(0,0,300)));
    TestEqual(TEXT("UV channels"), A.GetVertexInstanceUVs().GetNumChannels(), 2);
    const FVertexInstanceID VI(0);
    TestTrue(TEXT("normal"), A.GetVertexInstanceNormals()[VI].Equals(FVector3f(-1,0,0)));
    TestTrue(TEXT("tangent"), A.GetVertexInstanceTangents()[VI].Equals(FVector3f(0,1,0)));
    TestEqual(TEXT("binormal sign"), A.GetVertexInstanceBinormalSigns()[VI], 1.0f);
    TestTrue(TEXT("UV1"), A.GetVertexInstanceUVs().Get(VI,1).Equals(FVector2f(0.2f,0.3f)));
    TestTrue(TEXT("colour"), A.GetVertexInstanceColors()[VI].Equals(FVector4f(1,0,0,1)));
    const FMatrix W = FSCMeshes::CryToGltf();
    const FMatrix HelperMatrix = FTranslationMatrix(FVector(0,5,1)) * W;
    const FMatrix Child = FSCMeshes::InstanceTransform(FTranslationMatrix(FVector(0,2,0)), W, true, false);
    const FMatrix ChildWorld = FSCMeshes::Transform(W) * Child * FSCMeshes::Transform(HelperMatrix);
    TestTrue(TEXT("Resolved child offsets are relative to source helper, one wrapper only"), FVector(ChildWorld.TransformPosition(FVector::ZeroVector)).Equals(FVector(700,0,100), 0.001));
    const FMatrix Container = FSCMeshes::Transform(FTranslationMatrix(FVector(0,1,0)));
    const FMatrix Placement = FSCMeshes::InstanceTransform(FTranslationMatrix(FVector(2,3,4)), W, true, true);
    const FMatrix InteriorWorld = FSCMeshes::Transform(W) * Placement * Container * FSCMeshes::Transform(HelperMatrix);
    TestTrue(TEXT("Interior placement composes in source helper frame"), FVector(InteriorWorld.TransformPosition(FVector::ZeroVector)).Equals(FVector(900,200,500), 0.001));
    // An object container's root-level entity (the hangar's ship elevator, 72 m below the roof hatch) stays below its parent.
    const FMatrix RootChild = FSCMeshes::InstanceTransform(FTranslationMatrix(FVector(0,0,-72)), W, false, FSCMeshes::InCryFrame(TEXT("gltf_y_up"), false));
    TestTrue(TEXT("Child on its parent entity is in the CryEngine frame"), FVector(RootChild.GetOrigin()).Equals(FVector(0,0,-7200), 0.001));
    TestFalse(TEXT("Child at a helper keeps the glTF frame"), FSCMeshes::InCryFrame(TEXT("gltf_y_up"), true));
    auto& Bytes = Source.Files[TEXT("triangle.glb")];
    FFileHelper::SaveArrayToFile(Bytes, *(FPaths::ProjectSavedDir() / TEXT("Import/synthetic.glb")));
    auto JsonOnly = [](const TCHAR* Json) {
        FTCHARToUTF8 Utf8(Json);
        TArray<uint8> Payload;
        Payload.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
        while (Payload.Num() % 4) Payload.Add(' ');
        TArray<uint8> Glb;
        Append32(Glb, 0x46546c67); Append32(Glb, 2); Append32(Glb, 20 + Payload.Num());
        Append32(Glb, Payload.Num()); Append32(Glb, 0x4e4f534a); Glb.Append(Payload);
        return Glb;
    };
    Source.Files.Add(TEXT("helper.glb"), JsonOnly(TEXT(R"({"asset":{"version":"2.0"},
        "buffers":[{"byteLength":0}],"bufferViews":[{"buffer":0,"byteLength":0}],
        "nodes":[{"name":"interaction_helper","translation":[0,1,0]}],"scenes":[{"nodes":[0]}]})")));
    Source.Files.Add(TEXT("missing-bin.glb"), JsonOnly(TEXT(R"({"asset":{"version":"2.0"},
        "buffers":[{"byteLength":12}],"nodes":[{"name":"invalid"}],"scenes":[{"nodes":[0]}]})")));
    FSCDerivedMesh Helper;
    TestTrue(TEXT("Hierarchy-only GLB with an empty buffer declaration needs no BIN"), FSCMeshImporter::Derive(Source, TEXT("helper.glb"), Helper, Error));
    TestTrue(TEXT("Named helper frame retained"), Helper.Nodes.Contains(TEXT("interaction_helper")));
    TestFalse(TEXT("GLB declaring binary data needs a BIN chunk"), FSCMeshImporter::Derive(Source, TEXT("missing-bin.glb"), Helper, Error));
    Source.Files[TEXT("triangle.glb")][8] = 0;
    TestFalse(TEXT("truncated header rejected"), FSCMeshImporter::Derive(Source, TEXT("triangle.glb"), D, Error));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlantMeshes, "SCBridge.Mesh.Plants",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCPlantMeshes::RunTest(const FString&)
{
    TestEqual(TEXT("Ten-centimetre voxels at 1080p and a 60-degree vertical FOV"),
        SCFoliageWind::ProjectedDistanceCm(10.0, 1080, 60.0, 1.0), 9353);
    TestEqual(TEXT("Higher resolution delays the transition"),
        SCFoliageWind::ProjectedDistanceCm(10.0, 2160, 60.0, 1.0), 18706);
    TestEqual(TEXT("Coarser edge budget brings the transition closer"),
        SCFoliageWind::ProjectedDistanceCm(10.0, 1080, 60.0, 2.0), 4676);
    TestEqual(TEXT("A wider FOV brings the transition closer"),
        SCFoliageWind::ProjectedDistanceCm(10.0, 1080, 100.0, 1.0), 4531);
    TestEqual(TEXT("Missing voxel size has no usable transition distance"),
        SCFoliageWind::ProjectedDistanceCm(0.0, 1080, 60.0, 1.0), 0);
    struct FLayout
    {
        const TCHAR* Family;
        const TCHAR* Wind;
        int32 PackedVertexData;
        bool bPlant;
        bool bPacked;
    };
    const FLayout Layouts[] = {
        {TEXT("Vegetation"), TEXT(""), 0, true, false},
        {TEXT("Vegetation"), TEXT(""), 1, true, true},
        {TEXT("Organic"), TEXT("ORGANIC_WIND_BENDING"), 0, true, true},
        {TEXT("Illum"), TEXT("WIND_BENDING_MAIN"), 0, true, false},
        {TEXT("Organic"), TEXT(""), 0, false, false},
    };
    const FVector4f Raw(99.0f / 255, 178.0f / 255, 218.0f / 255, 182.0f / 255);
    const auto Fixture = Triangle(Raw);
    for (const FLayout& Layout : Layouts)
    {
        FMemorySource Source;
        Source.Files.Add(TEXT("triangle.glb"), EditGLB(Fixture.Files[TEXT("triangle.glb")], [&](auto Json)
        {
            const auto Extras = MakeShared<FJsonObject>();
            Extras->SetStringField(TEXT("shader"), Layout.Family);
            const auto Semantic = MakeShared<FJsonObject>();
            Extras->SetObjectField(TEXT("semantic"), Semantic);
            Semantic->SetStringField(TEXT("shader_family"), Layout.Family);
            const auto Flags = MakeShared<FJsonObject>();
            Semantic->SetObjectField(TEXT("decoded_string_gen_mask"), Flags);
            if (*Layout.Wind)
                Flags->SetArrayField(TEXT("tokens"), {MakeShared<FJsonValueString>(Layout.Wind)});
            const auto Params = MakeShared<FJsonObject>();
            Params->SetNumberField(TEXT("PackedVertexData"), Layout.PackedVertexData);
            Semantic->SetObjectField(TEXT("public_params"), Params);
            const auto Material = MakeShared<FJsonObject>();
            Material->SetObjectField(TEXT("extras"), Extras);
            if (FCString::Strcmp(Layout.Family, TEXT("Vegetation")) == 0)
                Material->SetStringField(TEXT("alphaMode"), TEXT("MASK"));
            const auto Unused = MakeShared<FJsonObject>();
            const auto UnusedExtras = MakeShared<FJsonObject>();
            UnusedExtras->SetStringField(TEXT("shader"), TEXT("Vegetation"));
            Unused->SetObjectField(TEXT("extras"), UnusedExtras);
            Json->SetArrayField(TEXT("materials"), {MakeShared<FJsonValueObject>(Material), MakeShared<FJsonValueObject>(Unused)});
            const auto Mesh = Json->GetArrayField(TEXT("meshes"))[0]->AsObject();
            Mesh->GetArrayField(TEXT("primitives"))[0]->AsObject()->SetNumberField(TEXT("material"), 0);
        }));
        FSCDerivedMesh Data;
        FString Error;
        if (!TestTrue(TEXT("Derive triangle"), FSCMeshImporter::Derive(Source, TEXT("triangle.glb"), Data, Error)))
        {
            AddError(Error);
            return false;
        }
        TestEqual(Layout.Family, Data.bPlant, Layout.bPlant);
        FStaticMeshConstAttributes Attributes(Data.Description);
        const auto UVs = Attributes.GetVertexInstanceUVs();
        const FVertexInstanceID Corner(1);
        if (TestEqual(TEXT("UV channel count"), UVs.GetNumChannels(), Layout.bPlant ? 4 : 2) && Layout.bPlant)
        {
            TestTrue(TEXT("Flexibility and phase"), UVs.Get(Corner, 2).Equals(
                Layout.bPacked ? FVector2f(49.0f / 127, 182.0f / 224) : FVector2f(Raw.X, Raw.Y)));
            TestTrue(TEXT("Flutter and AO"), UVs.Get(Corner, 3).Equals(
                Layout.bPacked ? FVector2f(1, 5.0f / 7) : FVector2f(Raw.Z, Raw.W)));
        }
        TestTrue(TEXT("Original UV1"), UVs.Get(Corner, 1).Equals(FVector2f(0.4f, 0.5f)));
        FVector4f Color = Layout.bPlant
            ? (Layout.bPacked ? FVector4f(6.0f / 15, 9.0f / 15, 1, 1) : FVector4f(1, 1, 1, 1))
            : Raw;
        UE::Geometry::LinearColors::SRGBToLinear(Color);
        TestTrue(TEXT("Vertex colour"), Attributes.GetVertexInstanceColors()[Corner].Equals(Color));

        if (&Layout != &Layouts[0] && Layout.bPlant) continue;
        const FSCDerivedMesh Part = FSCMeshes::Select(Data, {FTriangleID(0)});
        FSCMeshBuildStats Stats;
        const UStaticMesh* Mesh = FSCMeshes::Instantiate(Part, GetTransientPackage(), NAME_None, false, nullptr, Stats, Error);
        if (!TestNotNull(TEXT("Build triangle"), Mesh)) { AddError(Error); return false; }
#if WITH_EDITOR
        const auto& Settings = Mesh->GetNaniteSettings();
        TestTrue(TEXT("Nanite stays enabled with explicit tangents"), Settings.bEnabled && Settings.bExplicitTangents);
        TestTrue(TEXT("Plant PreserveArea, rock default shape"), Settings.ShapePreservation ==
            (Layout.bPlant ? ENaniteShapePreservation::PreserveArea : ENaniteShapePreservation::None));
        TestTrue(TEXT("Plant relative-error fallback, rock full fallback"), Settings.FallbackTarget ==
            (Layout.bPlant ? ENaniteFallbackTarget::RelativeError : ENaniteFallbackTarget::PercentTriangles));
        TestEqual(TEXT("Fallback relative error"), Settings.FallbackRelativeError, Layout.bPlant ? 1.0f : 0.0f);
        TestEqual(TEXT("Fallback percent"), Settings.FallbackPercentTriangles, 1.0f);
        TestTrue(TEXT("Voxel sampling defaults"), Settings.NumRays == 64 && Settings.bVoxelNDF && !Settings.bVoxelOpacity);
#endif
    }

#if SC_WITH_MESH_BUILDER
    FSCDerivedMesh Leaves;
    Leaves.bPlant = Leaves.bVoxelizePlant = Leaves.bHasGeometry = true;
    Leaves.MaterialNames.Add(TEXT("Leaves"));
    Leaves.CutLeafSlots.Add(0);
    FStaticMeshAttributes LeafAttributes(Leaves.Description);
    LeafAttributes.Register();
    LeafAttributes.GetVertexInstanceUVs().SetNumChannels(4);
    const FPolygonGroupID LeafSlot = Leaves.Description.CreatePolygonGroup();
    for (int32 Layer = 0; Layer < 4; ++Layer)
    {
        for (int32 Leaf = 0; Leaf < 144; ++Leaf)
        {
            FVertexInstanceID Corners[3];
            const FVector3f Origin(Leaf % 12 * 8.f, Leaf / 12 * 8.f, Layer * 8.f);
            const FVector3f Tips[] = {Origin, Origin + FVector3f(6, 0, 0), Origin + FVector3f(1, 5, 0)};
            for (int32 Corner = 0; Corner < 3; ++Corner)
            {
                const FVertexID Vertex = Leaves.Description.CreateVertex();
                LeafAttributes.GetVertexPositions()[Vertex] = Tips[Corner];
                Corners[Corner] = Leaves.Description.CreateVertexInstance(Vertex);
                LeafAttributes.GetVertexInstanceNormals()[Corners[Corner]] = FVector3f::ZAxisVector;
                LeafAttributes.GetVertexInstanceTangents()[Corners[Corner]] = FVector3f::XAxisVector;
                LeafAttributes.GetVertexInstanceBinormalSigns()[Corners[Corner]] = 1.f;
            }
            Leaves.Description.CreateTriangle(LeafSlot, Corners);
        }
    }
    const auto LeafSettings = FSCMeshes::NaniteSettings(Leaves);
    TestTrue(TEXT("Runtime uses the plant fallback and sampling settings"),
        LeafSettings.FallbackTarget == ENaniteFallbackTarget::RelativeError && LeafSettings.FallbackRelativeError == 1.0f &&
        LeafSettings.NumRays == 64 && LeafSettings.bVoxelNDF && !LeafSettings.bVoxelOpacity);
    SCRuntimeMesh::Prepare();
    FString LeafError;
    const auto BuiltLeaves = FSCMeshes::BuildRuntimeNanite(Leaves, TEXT("Plant fixture"), LeafError);
    if (!TestNotNull(*LeafError, BuiltLeaves.Get())) return false;
    TestEqual(TEXT("Runtime encodes voxels when the project supports them"),
        BuiltLeaves->Render->GetNaniteResources()->VoxelMaterialsMask != 0, NaniteVoxelsSupported());
#endif

    IConsoleVariable* CutLeaves = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Import.CutLeaves"));
    if (!TestNotNull(TEXT("Leaf cutter switch"), CutLeaves)) return false;
    const int32 Saved = CutLeaves->GetInt();
    CutLeaves->SetWithCurrentPriority(0);
    const FString Uncut = SCProcessedMeshCache::RenderFormat();
    const IConsoleVariable* Foliage = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.Foliage"));
    if (TestNotNull(TEXT("Nanite foliage switch"), Foliage))
        TestTrue(TEXT("Render format includes the foliage setting"), Uncut.Contains(TEXT("|foliage=") + Foliage->GetString() + TEXT(",")));
    CutLeaves->SetWithCurrentPriority(1);
    TestNotEqual(TEXT("Cut leaves change the render cache namespace"), SCProcessedMeshCache::RenderFormat(), Uncut);
    CutLeaves->SetWithCurrentPriority(Saved);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReviewTar, "SCBridge.Review.TarPaths", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReviewTar::RunTest(const FString&)
{
    TArray<uint8> Bytes;
    TarEntry(Bytes, TEXT("Hull.glb"), TEXT("Data/Mesh"), '0', TEXT("upper"));
    TarEntry(Bytes, TEXT("hull.glb"), TEXT("Data/Mesh"), '0', TEXT("lower"));
    Bytes.AddZeroed(1024); FSCTarPackageSource Tar(MoveTemp(Bytes));
    TestTrue(TEXT("case-distinct ustar entries"), Tar.IsValid());
    FString Error; TArray<uint8> Read;
    TestTrue(TEXT("prefix/name read"), Tar.ReadBytes(TEXT("Data/Mesh/Hull.glb"), Read, Error));
    TestEqual(TEXT("exact case selects bytes"), Read.Num() ? int32(Read[0]) : -1, int32('u'));
    TestFalse(TEXT("wrong case absent"), Tar.Exists(TEXT("data/Mesh/Hull.glb")));
    const FString LongPath = TEXT("Data/") + FString::ChrN(180, 'a') + TEXT(".glb");
    TarEntry(Bytes, TEXT("PaxHeader"), TEXT(""), 'x', PaxPath(LongPath));
    TarEntry(Bytes, TEXT("placeholder"), TEXT(""), '0', TEXT("pax"));
    TarEntry(Bytes, TEXT("@LongLink"), TEXT(""), 'L', TEXT("Data/gnu.glb"));
    TarEntry(Bytes, TEXT("placeholder2"), TEXT(""), '0', TEXT("gnu"));
    Bytes.AddZeroed(1024); FSCTarPackageSource LongTar(MoveTemp(Bytes));
    TestTrue(TEXT("PAX path and GNU long-name records"), LongTar.IsValid());
    TestTrue(TEXT("PAX override"), LongTar.Exists(LongPath));
    TestTrue(TEXT("GNU override"), LongTar.Exists(TEXT("Data/gnu.glb")));
    TarEntry(Bytes, TEXT("huge"), TEXT(""), '0', TEXT(""), uint64(MAX_int32) + 1);
    FSCTarPackageSource Huge(MoveTemp(Bytes));
    TestTrue(TEXT("explicit 2 GiB size rejection"), Huge.GetError().Contains(TEXT("2 GiB")));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReviewPartial, "SCBridge.Review.PartialImport", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReviewPartial::RunTest(const FString&)
{
    auto Source = Triangle();
    Source.Add(TEXT("broken.glb"), TEXT("not a GLB"));
    Source.Add(TEXT("invalid.materials.json"), TEXT("not JSON"));
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Root","mesh_asset":"triangle.glb"},"children":[{"entity_name":"MissingMaterial","parent_entity_name":"Root","mesh_asset":"triangle.glb","material_sidecar":"missing.materials.json","source_transform_basis":"gltf_y_up"},{"entity_name":"InvalidMaterial","parent_entity_name":"Root","mesh_asset":"triangle.glb","material_sidecar":"invalid.materials.json","source_transform_basis":"gltf_y_up"},{"entity_name":"Broken","parent_entity_name":"Root","mesh_asset":"broken.glb","source_transform_basis":"gltf_y_up"},{"entity_name":"Grandchild","parent_entity_name":"Broken","mesh_asset":"triangle.glb","source_transform_basis":"gltf_y_up"},{"entity_name":"Good","parent_entity_name":"Root","mesh_asset":"triangle.glb","source_transform_basis":"gltf_y_up"},{"entity_name":"Missing","parent_entity_name":"Root","mesh_asset":"missing.glb","source_transform_basis":"gltf_y_up"},{"entity_name":"Orphan","parent_entity_name":"Absent","mesh_asset":"triangle.glb","source_transform_basis":"gltf_y_up"},{"entity_name":"OrphanChild","parent_entity_name":"Orphan","mesh_asset":"triangle.glb","source_transform_basis":"gltf_y_up"}]})"));
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FSCImportOptions Options; Options.World = World; Options.bBuildCollision = false;
    FSCImportResult Result;
    const bool OK = FSCImporter::Import(Source, Options, Result);
    TestTrue(TEXT("broken GLB and missing sidecar do not abort healthy instances"), OK);
    TestEqual(TEXT("root plus healthy sibling"), Result.InstanceCount, 2);
    TestTrue(TEXT("recoverable warnings returned to caller"), Result.Warnings.Num() >= 7);
    TestTrue(TEXT("no fatal error"), Result.Error.IsEmpty());
    if (Result.Vehicle.IsValid()) TestEqual(TEXT("unanimated assets do not create rigs"), Result.Vehicle->Rigs.Num(), 0);
    if (Result.Vehicle.IsValid())
    {
#if WITH_EDITOR
        TestTrue(TEXT("Nanite keeps explicit tangents"), Result.Vehicle->Meshes[0]->GetNaniteSettings().bExplicitTangents);
        TestEqual(TEXT("fallback fast path"), Result.Vehicle->Meshes[0]->GetNaniteSettings().FallbackRelativeError, 0.0f);
#endif
    }
    FSCImporter::Unload(World); World->DestroyWorld(false);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReviewScale, "SCBridge.Review.SmallAndZeroScale", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReviewScale::RunTest(const FString&)
{
    auto Source = Triangle();
    for (double Scale : {0.001, 0.0})
    {
        Source.Files.Add(TEXT("scaled.glb"), EditGLB(Source.Files[TEXT("triangle.glb")], [&](auto J)
        {
            TArray<TSharedPtr<FJsonValue>> S; for (int I=0; I<3; ++I) S.Add(MakeShared<FJsonValueNumber>(Scale));
            J->GetArrayField(TEXT("nodes"))[0]->AsObject()->SetArrayField(TEXT("scale"), S);
        }));
        FSCDerivedMesh Mesh; FString Error;
        TestTrue(TEXT("zero/small scale does not reject GLB"), FSCMeshImporter::Derive(Source, TEXT("scaled.glb"), Mesh, Error));
        TestEqual(TEXT("helper transform retained"), Mesh.Nodes.Num(), 1);
        TestEqual(TEXT("only truly degenerate geometry skipped"), Mesh.Description.Triangles().Num(), Scale == 0 ? 0 : 1);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReviewMaterials, "SCBridge.Review.MaterialSplit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCReviewMaterials::RunTest(const FString&)
{
    auto Source = MixedMaterials();
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Root","mesh_asset":"triangle.glb","material_sidecar":"mixed.json"}})"));
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false);
    FSCImportOptions Options; Options.World=World; Options.bBuildCollision=false; FSCImportResult Result;
    TestTrue(TEXT("mixed material import"),FSCImporter::Import(Source,Options,Result));
    TestEqual(TEXT("source asset count"),Result.MeshCount,1);
    TestEqual(TEXT("source instance count"),Result.InstanceCount,1);
    if (Result.Vehicle.IsValid())
    {
        TestEqual(TEXT("separate opaque and translucent meshes"),Result.Vehicle->Meshes.Num(),2);
        if (Result.Vehicle->Meshes.Num() == 2)
        {
            TestEqual(TEXT("opaque triangle count"), Result.MeshStats[TEXT("triangle.glb")].Triangles, 1);
            TestEqual(TEXT("glass, decal, blended triangle count"), Result.MeshStats[TEXT("triangle.glb_Translucent")].Triangles, 3);
            for (auto Mesh : Result.Vehicle->Meshes) TestEqual(TEXT("original material slot count"), Mesh->GetStaticMaterials().Num(), 4);
            bool bFoundOpaque = false, bFoundTranslucent = false;
            Result.Vehicle->ForEachComponent<UStaticMeshComponent>(false, [&](const UStaticMeshComponent* C) {
                if (C->GetStaticMesh() == Result.Vehicle->Meshes[0])
                {
                    bFoundOpaque = true;
                    TestTrue(TEXT("the opaque half casts shadows"), C->CastShadow);
                }
                if (C->GetStaticMesh() == Result.Vehicle->Meshes[1])
                {
                    bFoundTranslucent = true;
                    TestFalse(TEXT("the translucent half casts shadows"), C->CastShadow);
                }
            });
            TestTrue(TEXT("both halves have components"), bFoundOpaque && bFoundTranslucent);
            const auto& Sections = Result.Vehicle->Meshes[1]->GetRenderData()->LODResources[0].Sections;
#if WITH_EDITOR
            TestEqual(TEXT("all source sections retained"), Sections.Num(), 4);
#endif
            uint32 TrianglesBySlot[4] = {};
            for (const FStaticMeshSection& Section : Sections)
            {
                if (TestTrue(TEXT("section uses an original slot"), Section.MaterialIndex >= 0 && Section.MaterialIndex < 4))
                    TrianglesBySlot[Section.MaterialIndex] += Section.NumTriangles;
            }
            for (int32 Slot = 0; Slot < 4; ++Slot)
                TestEqual(TEXT("original translucent triangles by slot"), TrianglesBySlot[Slot], uint32(Slot == 0 ? 0 : 1));
            // WP-U2: no glass/decal/blended section of the split mesh may render with an opaque material.
            for (UActorComponent* Component : Result.Vehicle->GetComponents())
                if (auto* C = Cast<UStaticMeshComponent>(Component); C && C->GetStaticMesh() == Result.Vehicle->Meshes[1])
                    for (int32 Slot = 1; Slot < 4; ++Slot)
                    {
                        UMaterialInterface* M = C->GetMaterial(Slot);
                        TestTrue(FString::Printf(TEXT("split slot %d is decal or translucent"), Slot), M
                            && (M->GetMaterial()->MaterialDomain == MD_DeferredDecal || IsTranslucentBlendMode(M->GetBlendMode())));
                    }
        }
#if WITH_EDITOR
        int32 Nanite=0; for (auto Mesh:Result.Vehicle->Meshes) Nanite+=Mesh->GetNaniteSettings().bEnabled;
        TestEqual(TEXT("only opaque enables Nanite"),Nanite,1);
        TestTrue(TEXT("explicit tangents"),Result.Vehicle->Meshes[0]->GetNaniteSettings().bExplicitTangents);
        TestEqual(TEXT("zero fallback error"),Result.Vehicle->Meshes[0]->GetNaniteSettings().FallbackRelativeError,0.0f);
#endif
    }
    FSCImporter::Unload(World); World->DestroyWorld(false); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDeferredInstancingTest, "SCBridge.Import.DeferredInstancing",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCDeferredInstancingTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ASCVehicle* Vehicle = World->SpawnActor<ASCVehicle>();
    UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("static mesh fixture"), Mesh))
    {
        World->DestroyWorld(false);
        return false;
    }
    TArray<UStaticMeshComponent*> Parts;
    TArray<FTransform> Expected;
    for (const FVector& Position : {FVector(100, 200, 300), FVector(-200, 400, 0)})
    {
        auto* Component = NewObject<UStaticMeshComponent>(Vehicle);
        Vehicle->AddInstanceComponent(Component);
        Component->SetupAttachment(Vehicle->GetRootComponent());
        Component->SetStaticMesh(Mesh);
        Component->SetRelativeLocation(Position);
        Component->UpdateComponentToWorld();
        Parts.Add(Component);
        Expected.Add(FTransform(Position));
        TestFalse(TEXT("source component is still unregistered"), Component->IsRegistered());
    }
    // Two of the same under the anchors of usables (chairs): each is found by its own parts (FindUsableTarget).
    TArray<UStaticMeshComponent*> Chairs;
    for (int32 I = 0; I < 2; ++I)
    {
        auto* Anchor = NewObject<USceneComponent>(Vehicle);
        Anchor->SetupAttachment(Vehicle->GetRootComponent());
        Anchor->RegisterComponent();
        Vehicle->UsableTargets.Add(Anchor);
        auto* Chair = NewObject<UStaticMeshComponent>(Vehicle);
        Vehicle->AddInstanceComponent(Chair);
        Chair->SetupAttachment(Anchor);
        Chair->SetStaticMesh(Mesh);
        Chair->UpdateComponentToWorld();
        Chairs.Add(Chair);
        Parts.Add(Chair);
    }
    const FSCInstancingStats Stats = FSCInstancing::Consolidate(Vehicle, Parts);
    TestEqual(TEXT("both placements were batched"), Stats.Consolidated, 2);
    for (const UStaticMeshComponent* Chair : Chairs) TestTrue(TEXT("a usable's part stays a component"), IsValid(Chair));
    const auto* Instances = Vehicle->FindComponentByClass<UInstancedStaticMeshComponent>();
    if (TestNotNull(TEXT("resulting component"), Instances))
    {
        TestTrue(TEXT("result is registered"), Instances->IsRegistered());
        TestEqual(TEXT("result has both instances"), Instances->GetInstanceCount(), 2);
        for (int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index)
        {
            FTransform Actual;
            Instances->GetInstanceTransform(Index, Actual, true);
            TestTrue(TEXT("instance retained its world transform"), Expected.RemoveAll([&](const FTransform& T) { return T.Equals(Actual); }) == 1);
        }
    }
    World->DestroyWorld(false);
    return true;
}

// An actor assembled in slices, with a garbage collection in every pause, is the one that a blocking import makes; so is the
// one assembled from the first one's assets, also after an assembly from them was cancelled at any of its pauses.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSlicedAssemblyTest, "SCBridge.Import.SlicedAssembly",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSlicedAssemblyTest::RunTest(const FString&)
{
    FMemorySource Source = MixedMaterials();
    FString Children;
    for (int32 I = 0; I < 4; ++I)
        Children += FString::Printf(TEXT(R"(%s{"entity_name":"Part%d","parent_entity_name":"Root","mesh_asset":"triangle.glb","material_sidecar":"mixed.json",
            "source_transform_basis":"cryengine_z_up","local_transform_sc":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[%d,0,0,1]]})"), I ? TEXT(",") : TEXT(""), I, I + 1);
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"Root","mesh_asset":"triangle.glb",
        "material_sidecar":"mixed.json"},"children":[)") + Children + TEXT("]}"));
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { FSCImporter::Unload(World); World->DestroyWorld(false); };
    FSCImportOptions Options;
    Options.World = World;
    Options.bBuildCollision = false;
    Options.bPublish = false;
    Options.bRetainAssets = true;
    // Every part of an actor: where it is and what it draws.
    auto Describe = [](const ASCVehicle* Vehicle) {
        TArray<FString> Parts;
        for (const UActorComponent* Component : Vehicle->GetComponents())
        {
            const auto* Scene = Cast<USceneComponent>(Component);
            if (!Scene) continue;
            FString Part = Scene->GetClass()->GetName() + TEXT(" ") + Scene->GetComponentLocation().ToCompactString() + (Scene->IsRegistered() ? TEXT("") : TEXT(" not registered"));
            if (const auto* Drawn = Cast<UStaticMeshComponent>(Scene))
            {
                for (int32 Slot = 0; Slot < Drawn->GetNumMaterials(); ++Slot)
                    Part += TEXT(" ") + (Drawn->GetMaterial(Slot) ? Drawn->GetMaterial(Slot)->GetMaterial()->GetName() : FString(TEXT("-")));
                if (Drawn->bEvaluateWorldPositionOffset) Part += TEXT(" bends");
            }
            if (const auto* Instances = Cast<UInstancedStaticMeshComponent>(Scene)) Part += FString::Printf(TEXT(" x%d"), Instances->GetInstanceCount());
            Parts.Add(Part);
        }
        Parts.Sort();
        return FString::Join(Parts, TEXT("\n"));
    };
    // Runs a job a slice at a time and cancels it at pause number StopAt; the number of pauses its assembly made.
    auto Drive = [this](FSCImportJob& Job, int32 StopAt = MAX_int32) {
        int32 Pauses = 0;
        while (!Job.Tick(false, 0)) // stops at every pause
        {
            const ASCVehicle* Vehicle = Job.GetSpawnedVehicle();
            if (Job.GetStage() != ESCImportStage::Assembling || !Vehicle || !Vehicle->IsAppearing())
            {
                FPlatformProcess::Sleep(0.001f);
                continue;
            }
            TestTrue(TEXT("half an actor is not drawn"), Vehicle->IsHidden());
            if (++Pauses == StopAt) Job.Cancel();
            else if (StopAt == MAX_int32) CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        }
        return Pauses;
    };
    auto Gone = [this](const FSCImportJob& Job, const TCHAR* What) {
        TestEqual(FString(What) + TEXT(": cancelled"), int32(Job.GetStage()), int32(ESCImportStage::Cancelled));
        TestFalse(FString(What) + TEXT(": the partial actor is destroyed"), IsValid(Job.GetSpawnedVehicle()));
    };

    FSCImportResult Reference;
    if (!TestTrue(TEXT("blocking import"), FSCImporter::Import(Source, Options, Reference)) || !Reference.Vehicle.IsValid()) return false;
    const FString Expected = Describe(Reference.Vehicle.Get());
    TestTrue(TEXT("a slot of a Nanite mesh that none of its triangles use has no material"), Expected.Contains(TEXT(" -")));
    TestFalse(TEXT("nothing in an imported place bends in the wind"), Expected.Contains(TEXT(" bends")));
    TestFalse(TEXT("a blocking import's actor is there at once"), Reference.Vehicle->IsAppearing() || Reference.Vehicle->IsHidden());

    TSharedPtr<FSCImportedAssets> Assets;
    int32 Pauses = 0;
    {
        FSCImportJob Job(Source, Options);
        Pauses = Drive(Job);
        ASCVehicle* Vehicle = Job.GetResult().Vehicle.Get();
        if (!TestEqual(TEXT("sliced import"), int32(Job.GetStage()), int32(ESCImportStage::Succeeded)) || !TestNotNull(TEXT("its actor"), Vehicle)) return false;
        TestTrue(TEXT("the assembly paused"), Pauses > 5);
        TestEqual(TEXT("the sliced import's actor"), Describe(Vehicle), Expected);
        TestFalse(TEXT("the complete actor is not hidden"), Vehicle->IsHidden());
        TestTrue(TEXT("it appears in the frames that follow"), Vehicle->IsAppearing() && Vehicle->IsActorTickEnabled());
        for (int32 Frame = 0; Frame < 10 && Vehicle->IsAppearing(); ++Frame) Vehicle->Tick(0.01f);
        TestFalse(TEXT("it has appeared"), Vehicle->IsAppearing());
        Assets = Job.GetRetainedAssets();
    }
    if (!TestTrue(TEXT("its assets are retained"), Assets.IsValid())) return false;
    for (const int32 StopAt : {1, Pauses / 2, Pauses})
    {
        FSCImportJob Job(Source, Options);
        Drive(Job, StopAt);
        Gone(Job, *FString::Printf(TEXT("import, pause %d"), StopAt));
        TestFalse(TEXT("a cancelled import retains nothing"), Job.GetRetainedAssets().IsValid());
    }
    int32 FromAssets = 0;
    {
        FSCImportJob Job(Assets.ToSharedRef(), Options);
        FromAssets = Drive(Job);
        ASCVehicle* Vehicle = Job.GetResult().Vehicle.Get();
        if (!TestNotNull(TEXT("an actor from the retained assets"), Vehicle)) return false;
        TestEqual(TEXT("it is the same"), Describe(Vehicle), Expected);
    }
    for (int32 StopAt = 1; StopAt <= FromAssets; ++StopAt)
    {
        FSCImportJob Job(Assets.ToSharedRef(), Options);
        Drive(Job, StopAt);
        Gone(Job, *FString::Printf(TEXT("from assets, pause %d"), StopAt));
    }
    // With a processed cache, whose index a worker writes meanwhile: nobody holds the cache when a cancelled job is gone.
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("Tests") /
        FString::Printf(TEXT("SlicedAssembly-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
    for (int32 StopAt = 1; StopAt <= Pauses; ++StopAt)
    {
        const auto Cache = MakeShared<FSCProcessedCache, ESPMode::ThreadSafe>(Root, 1 << 24);
        {
            FSCImportOptions Cached = Options;
            Cached.ProcessedCache = Cache;
            Cached.CacheArchiveBuild = TEXT("test");
            FSCImportJob Job(Source, Cached);
            Drive(Job, StopAt);
            TestFalse(TEXT("no worker is left"), Job.HasPendingWorkers());
        }
        TestEqual(FString::Printf(TEXT("pause %d: the cache is the test's alone"), StopAt), Cache.GetSharedReferenceCount(), 1);
    }
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    FSCImportJob Last(Assets.ToSharedRef(), Options);
    Drive(Last);
    ASCVehicle* Vehicle = Last.GetResult().Vehicle.Get();
    if (TestNotNull(TEXT("an actor from the same assets after the cancelled ones"), Vehicle)) TestEqual(TEXT("it is the same"), Describe(Vehicle), Expected);
    return true;
}

#if SC_WITH_MESH_BUILDER
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSharedPlacementTest, "SCBridge.RuntimeMesh.RetainedPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
#else
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSharedPlacementTest, "SCBridge.Import.SharedPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
#endif
bool FSCSharedPlacementTest::RunTest(const FString&)
{
    FMemorySource Source = Triangle();
    Source.Add(TEXT("scene.json"), TEXT(R"({"version":1,"export_kind":"Decomposed","root_entity":{"entity_name":"PlacementTriangle","mesh_asset":"triangle.glb"}})"));
    USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
    if (!TestNotNull(TEXT("headless viewer"), Viewer)) return false;
    ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
    Viewer->SetEnvironment(TEXT("none"));
    FSCImportOptions Options;
    Options.World = Viewer->GetGameInstance()->GetWorld();
    Options.bRetainAssets = true;
    ASCVehicle* Primary = nullptr;
    TSharedPtr<FSCImportedAssets> Assets;
    {
        FSCImportJob Job(Source, Options);
        Job.Tick(true);
        Primary = Job.GetResult().Vehicle.Get();
        Assets = Job.GetRetainedAssets();
    }
    if (!TestNotNull(TEXT("imported primary"), Primary)) return false;
    if (!TestTrue(TEXT("primary assets are retained"), Assets.IsValid())) return false;
    Viewer->AdoptPackageVehicle(Primary, Assets);
    FSCVehicleInstances* Set = Viewer->GetVehicleInstanceSet();
    const int32 Duplicate = Viewer->SpawnVehicleInstance(TEXT("loaded"), FTransform::Identity, false);
    const int32 Crossing = Viewer->SpawnVehicleInstance(TEXT("loaded"), FTransform(FRotator(0, 90, 0), FVector(100, 50, 0)), false);
    // Both triangles occupy the same plane and their bounds overlap, but the second is beyond the first's diagonal.
    const int32 Clear = Viewer->SpawnVehicleInstance(TEXT("loaded"), FTransform(FVector(0, 150, 225)), false);
    const double Deadline = FPlatformTime::Seconds() + 10;
    while (Set->IsSpawning() && FPlatformTime::Seconds() < Deadline)
    {
        Set->Tick();
        FPlatformProcess::SleepNoStats(0.001f);
    }
    TestFalse(TEXT("all shared requests completed"), Set->IsSpawning());
    const TArray<FSCVehicleInstanceInfo> Infos = Set->GetInstances();
    auto Find = [&](int32 Id) { return Infos.FindByPredicate([Id](const FSCVehicleInstanceInfo& I) { return I.Id == Id; }); };
    for (const int32 Id : {Duplicate, Crossing})
    {
        const FSCVehicleInstanceInfo* Refused = Find(Id);
        TestTrue(FString::Printf(TEXT("overlapping collision triangles refuse the retained copy %d"), Id),
            Refused && Refused->bShared && Refused->State == ESCVehicleInstanceState::Failed && Refused->Error.Contains(TEXT("vehicle 0")));
    }
    const FSCVehicleInstanceInfo* Ready = Find(Clear);
    TestTrue(TEXT("nonintersecting triangles with overlapping bounds fit"), Ready && Ready->bShared && Ready->State == ESCVehicleInstanceState::Ready);
    if (const auto* Copy = Set->Find(Clear); TestNotNull(TEXT("retained copy without an archive"), Copy))
        TestTrue(TEXT("the copy uses the same render mesh"), Copy->Meshes.Num() == 1 && Copy->Meshes[0] == Primary->Meshes[0]);
    return !HasAnyErrors();
}

// (SCBridge.Package.FolderTarImport, a folder export against the tar of the same package, is retired: the archive
// library exports tars only; the import harness keeps the comparison, FSCImporter::Verify.)
#endif
#include "SCImporter.h"
bool USCImportLibrary::RunUnitTests()
{
#if WITH_DEV_AUTOMATION_TESTS
    bool Passed = true;
    TArray<FString> Names = {TEXT("FSCReaderSparse"), TEXT("FSCReaderPalette"), TEXT("FSCPaths"), TEXT("FSCBasis"), TEXT("FSCReviewTar"), TEXT("FSCReviewPartial"), TEXT("FSCReviewScale"), TEXT("FSCReviewMaterials"),
        TEXT("FSCMaterialsFamilies"), TEXT("FSCMaterialsMasters"), TEXT("FSCMaterialsMasterParameters"), TEXT("FSCMaterialsTextures"), TEXT("FSCMaterialsSmoothnessPng"), TEXT("FSCMaterialsDdsTextures"), TEXT("FSCRigMath"), TEXT("FSCSkinBuffers"), TEXT("FSCRigLights"), TEXT("FSCRigPlayback"), TEXT("FSCRigCyclic"), TEXT("FSCRigSourceTiming"), TEXT("FSCRigSourcePlayback"), TEXT("FSCLightDefaults"), TEXT("FSCLightAuthoredModel"),
        TEXT("FSCLightRoomVolumes"), TEXT("FSCLightAreaConfinement"), TEXT("FSCLightRoomChannels"), TEXT("FSCDirtExterior"), TEXT("FSCLightVerifier"),
        TEXT("FSCStarEngineFixture"), TEXT("FSCStarEngineDomain"), TEXT("FSCStarEngineRules"),
        TEXT("FSCViewerExposureSettings"), TEXT("FSCViewerExposureLut"), TEXT("FSCViewerExposureInstall"), TEXT("FSCFirstPersonSeatReach"), TEXT("FSCGamePhysicsClasses"), TEXT("FSCGamePhysicsGrid"), TEXT("FSCGamePhysicsFailedCollider"), TEXT("FSCHangarCapacityHolds"), TEXT("FSCPlayerAimPose"), TEXT("FSCPaintTarget")};
    FString Folder;
    if (FParse::Value(FCommandLine::Get(), TEXT("SCPackage="), Folder)) Names.Add(TEXT("FSCMaterialsPackageRules"));
    if (FParse::Param(FCommandLine::Get(), TEXT("SCFirstPersonTests"))) Names = {TEXT("FSCFirstPersonCollision")};
    if (FParse::Param(FCommandLine::Get(), TEXT("SCPlayerTests")))
    {
        Names = {TEXT("FSCPlayerBlendWeights"), TEXT("FSCPlayerAdditive"), TEXT("FSCPlayerWeaponStates"), TEXT("FSCPlayerFirstPersonScale"), TEXT("FSCPlayerAimPose")};
        if (FParse::Value(FCommandLine::Get(), TEXT("SCPlayerPackage="), Folder)) Names.Add(TEXT("FSCPlayerKitRig"));
    }
    for (const FString& Name : Names)
    {
        FAutomationTestFramework::Get().StartTestByName(Name, 0);
        if (!GIsAutomationTesting) return false;
        FAutomationTestExecutionInfo Info;
        const bool OK = FAutomationTestFramework::Get().StopTest(Info);
        UE_LOGF(LogSCImport, Display, "UNIT_TEST name=%ls passed=%d", *Name, OK);
        for (const auto& Entry : Info.GetEntries()) UE_LOGF(LogSCImport, Display, "UNIT_DETAIL %ls", *Entry.ToString());
        Passed &= OK;
    }
    return Passed;
#else
    return false;
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGamePhysicsFailedCollider, "SCBridge.GamePhysics.FailedCollider", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGamePhysicsFailedCollider::RunTest(const FString&)
{
    // WP-P3 review: a collider that cannot be built must not leave the render mesh non-blocking.
    auto Source = Triangle();
    auto Derived = [&](const TCHAR* Records, FSCDerivedMesh& D) {
        Source.Files.Add(TEXT("physics.glb"), EditGLB(Source.Files[TEXT("triangle.glb")], [&](TSharedPtr<FJsonObject> O) {
            TArray<TSharedPtr<FJsonValue>> List;
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Records), List);
            auto Extras = MakeShared<FJsonObject>();
            Extras->SetArrayField(TEXT("sc_physics"), List);
            O->GetArrayField(TEXT("nodes"))[0]->AsObject()->SetObjectField(TEXT("extras"), Extras);
        }));
        FString Error;
        return FSCMeshImporter::Derive(Source, TEXT("physics.glb"), D, Error);
    };
    const TCHAR* Box = TEXT(R"({"part":1,"kind":"box","center":[0,0,0],"half_size":[1,1,1],"axes":[[1,0,0],[0,1,0],[0,0,1]]})");
    FSCDerivedMesh Good, Broken, Damage;
    TestTrue(TEXT("box derives"), Derived(*FString::Printf(TEXT("[%s]"), Box), Good));
    TestEqual(TEXT("one collider"), Good.PhysicsShapes, 1);
    TestTrue(TEXT("complete game physics replaces render collision"), FSCMeshes::GamePhysicsReplacesRender(Good));
    TestTrue(TEXT("box + broken trimesh derives"), Derived(*FString::Printf(TEXT(R"([%s,{"part":1,"kind":"trimesh","mesh":7}])"), Box), Broken));
    TestEqual(TEXT("the box still builds"), Broken.PhysicsShapes, 1);
    TestEqual(TEXT("the broken collider is counted"), Broken.PhysicsFailedShapes, 1);
    TestFalse(TEXT("incomplete game physics keeps render collision"), FSCMeshes::GamePhysicsReplacesRender(Broken));
    TestTrue(TEXT("damage-only derives"), Derived(TEXT(R"([{"part":1,"kind":"damage_mesh","bytes":8}])"), Damage));
    TestTrue(TEXT("damage-only physics: no collider, as in the game"), Damage.bHasGamePhysics && Damage.PhysicsShapes == 0 && FSCMeshes::GamePhysicsReplacesRender(Damage));
    // A volume of the physics grid is no obstacle: kept apart, with the node it moves with.
    FSCDerivedMesh Grid;
    TestTrue(TEXT("grid volume derives"), Derived(TEXT(R"([{"part":0,"class":"grid_volume","kind":"box","center":[0,0,0],"half_size":[1,1,1],"axes":[[1,0,0],[0,1,0],[0,0,1]]}])"), Grid));
    TestTrue(TEXT("no collider, one volume of twelve triangles on its node"), Grid.PhysicsShapes == 0 && Grid.PhysicsFilteredShapes == 1 && Grid.PhysicsTriangles.IsEmpty() &&
             Grid.GridVolumes.Num() == 1 && Grid.GridVolumes[0].Triangles.Num() == 36 && Grid.RigNodes.IsValidIndex(Grid.GridVolumes[0].Node));
    FBox Extent(ForceInit);
    if (Grid.GridVolumes.Num() == 1) for (const FVector& P : Grid.GridVolumes[0].Triangles) Extent += P;
    TestTrue(TEXT("in cm"), Extent.GetSize().Equals(FVector(200), 0.01));
    return true;
}
#endif
