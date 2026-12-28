// WP-P3 headless tests: collider classes, inline grid shapes, the physics-grid volume test. Synthetic fixtures only.
#include "Misc/AutomationTest.h"
#include "SCMeshes.h"
#include "SCPackageReader.h"
#include "SCPackageSource.h"
#include "SCRigComponent.h"
#include "SCSkeletonBuilder.h"
#include "SCVehicle.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
TSharedPtr<FJsonObject> Parse(const FString& Text)
{
    TSharedPtr<FJsonObject> O;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O);
    return O;
}
class FSceneSource : public FSCPackageSource
{
public:
    TArray<uint8> Scene;
    explicit FSceneSource(const FString& Text) { FTCHARToUTF8 U(*Text); Scene.Append(reinterpret_cast<const uint8*>(U.Get()), U.Length()); }
    bool Exists(const FString& Path) const override { return Path == TEXT("scene.json"); }
    bool ReadBytes(const FString& Path, TArray<uint8>& Out, FString& Error) const override
    { if (Path != TEXT("scene.json")) { Error = TEXT("Missing fixture"); return false; } Out = Scene; return true; }
    TArray<FString> ListFiles(const FString&) const override { return {TEXT("scene.json")}; }
};
// A synthetic 2 m cube from (0,0,0) to (2,2,2) in the SC frame, outward-wound.
const TCHAR* CubeShape = TEXT(R"({"kind":"trimesh","part":1,"vertices":[[0,0,0],[2,0,0],[2,2,0],[0,2,0],[0,0,2],[2,0,2],[2,2,2],[0,2,2]],)"
    R"("triangles":[[0,2,1],[0,3,2],[4,5,6],[4,6,7],[0,1,5],[0,5,4],[1,2,6],[1,6,5],[2,3,7],[2,7,6],[3,0,4],[3,4,7]]})");
// The same cube moved by (1, 1, 1) m: overlaps the first in (1..2)^3.
const TCHAR* ShiftedCubeShape = TEXT(R"({"kind":"trimesh","part":1,"vertices":[[1,1,1],[3,1,1],[3,3,1],[1,3,1],[1,1,3],[3,1,3],[3,3,3],[1,3,3]],)"
    R"("triangles":[[0,2,1],[0,3,2],[4,5,6],[4,6,7],[0,1,5],[0,5,4],[1,2,6],[1,6,5],[2,3,7],[2,7,6],[3,0,4],[3,4,7]]})");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGamePhysicsClasses, "SCBridge.GamePhysics.Classes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGamePhysicsClasses::RunTest(const FString&)
{
    TestTrue(TEXT("Part 0 without a class blocks"), FSCMeshes::PhysicsBlocksActor(Parse(TEXT(R"({"kind":"box","part":0})"))));
    TestTrue(TEXT("Player-only blocks"), FSCMeshes::PhysicsBlocksActor(Parse(TEXT(R"({"kind":"box","part":0,"class":"player_only"})"))));
    TestTrue(TEXT("No-terrain blocks"), FSCMeshes::PhysicsBlocksActor(Parse(TEXT(R"({"kind":"box","part":0,"class":"no_terrain"})"))));
    for (const TCHAR* Class : {TEXT("interaction"), TEXT("tires_only"), TEXT("grid_volume"), TEXT("no_surface")})
        TestFalse(FString::Printf(TEXT("%s does not block"), Class),
                  FSCMeshes::PhysicsBlocksActor(Parse(FString::Printf(TEXT(R"({"kind":"box","part":1,"class":"%s"})"), Class))));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGamePhysicsGrid, "SCBridge.GamePhysics.Grid", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGamePhysicsGrid::RunTest(const FString&)
{
    TArray<FVector> Tris;
    FString Error;
    TestTrue(TEXT("Inline trimesh tessellates"), FSCMeshes::PhysicsShapeTriangles(Parse(CubeShape), Tris, [](int32, TArray<FVector>&) { return false; }, Error));
    TestEqual(TEXT("Twelve triangles"), Tris.Num(), 36);
    TestFalse(TEXT("Out-of-range index rejected"), FSCMeshes::PhysicsShapeTriangles(
        Parse(TEXT(R"({"kind":"trimesh","vertices":[[0,0,0]],"triangles":[[0,0,1]]})")), Tris, [](int32, TArray<FVector>&) { return false; }, Error));

    const FSceneSource Source(FString(TEXT(R"({"version":2,"export_kind":"Decomposed","root_entity":{"entity_name":"Synthetic","physics_grid":{"source_path":"g.cgf","shapes":[)"))
                              + CubeShape + TEXT("]}}}"));
    FSCSceneManifest Scene;
    TestTrue(*Error, FSCPackageReader::Read(Source, Scene, Error));
    TestEqual(TEXT("Grid triangles"), Scene.PhysicsGrid.Num(), 36);
    // SC (x, y, z) m -> UE (y, x, z) cm.
    FBox Bounds(ForceInit);
    for (const FVector& P : Scene.PhysicsGrid) Bounds += P;
    TestTrue(TEXT("Grid in UE cm"), Bounds.Min.Equals(FVector::ZeroVector) && Bounds.Max.Equals(FVector(200)));

    ASCVehicle* Vehicle = NewObject<ASCVehicle>(GetTransientPackage());
    Vehicle->PhysicsGridTriangles = Scene.PhysicsGrid;
    for (const FVector& P : Scene.PhysicsGrid) Vehicle->PhysicsGridBounds += P;
    TestTrue(TEXT("Centre inside"), Vehicle->IsInPhysicsGrid(FVector(100, 100, 100)));
    TestFalse(TEXT("Beside outside"), Vehicle->IsInPhysicsGrid(FVector(300, 100, 100)));
    TestTrue(TEXT("Axis whose head is inside touches"), Vehicle->IsInPhysicsGrid(FVector(100, 100, -50), FVector(100, 100, 50)));
    TestFalse(TEXT("Axis above the volume does not"), Vehicle->IsInPhysicsGrid(FVector(100, 100, 250), FVector(100, 100, 400)));
    // WP-P3 review: a ray through an edge shared by two triangles must not decide the parity. The +X face (UE x = 200)
    // is split along y + z = 200; points whose first ray meets that diagonal are inside.
    for (int32 K = -50; K <= 50; ++K)
    {
        const FVector OnEdge(100, 100, 99.8 + K * 1e-7);
        if (!Vehicle->IsInPhysicsGrid(OnEdge)) { AddError(FString::Printf(TEXT("Shared-edge point %s classified outside"), *OnEdge.ToString())); break; }
    }
    // Two overlapping shapes: a point inside both is inside (each shape is its own closed volume).
    const FSceneSource Two(FString(TEXT(R"({"version":2,"export_kind":"Decomposed","root_entity":{"entity_name":"Synthetic","physics_grid":{"source_path":"g.cgf","shapes":[)"))
                           + CubeShape + TEXT(",") + ShiftedCubeShape + TEXT("]}}}"));
    FSCSceneManifest Overlap;
    TestTrue(*Error, FSCPackageReader::Read(Two, Overlap, Error));
    TestEqual(TEXT("Shape ranges"), Overlap.PhysicsGridShapeEnds, TArray<int32>{36, 72});
    Vehicle->PhysicsGridTriangles = Overlap.PhysicsGrid;
    Vehicle->PhysicsGridShapeEnds = Overlap.PhysicsGridShapeEnds;
    Vehicle->PhysicsGridBounds.Init();
    for (const FVector& P : Overlap.PhysicsGrid) Vehicle->PhysicsGridBounds += P;
    TestTrue(TEXT("Inside both shapes"), Vehicle->IsInPhysicsGrid(FVector(150, 150, 150)));
    TestTrue(TEXT("Inside the second only"), Vehicle->IsInPhysicsGrid(FVector(250, 250, 250)));
    TestTrue(TEXT("Axis wholly inside the overlap touches"), Vehicle->IsInPhysicsGrid(FVector(150, 150, 120), FVector(150, 150, 180)));
    TestFalse(TEXT("Outside both"), Vehicle->IsInPhysicsGrid(FVector(350, 150, 150)));
    Vehicle->PhysicsGridTriangles.Reset();
    Vehicle->PhysicsGridShapeEnds.Reset();
    TestFalse(TEXT("No volume, never inside"), Vehicle->IsInPhysicsGrid(FVector(100, 100, 100)));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGamePhysicsGridVolumes, "SCBridge.GamePhysics.GridVolumes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGamePhysicsGridVolumes::RunTest(const FString&)
{
    // A ship with a lift: the cabin's volume (2 m cube, from the platform's joint up) moves with the joint and extends the grid.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    Ship->SetActorLocationAndRotation(FVector(5000, 3000, 1000), FRotator(0, 90, 0)); // the volumes are the ship's, not the world's
    FSCDerivedMesh Data;
    Data.RigNodes.AddDefaulted_GetRef().SourceName = TEXT("Lift");
    FSCRigNode& Platform = Data.RigNodes.AddDefaulted_GetRef();
    Platform.SourceName = TEXT("Platform");
    Platform.Parent = 0;
    USkeleton* Skeleton = nullptr;
    USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, Ship, Skeleton);
    FString Error;
    if (!TestTrue(TEXT("The rig builds: ") + Error, Mesh && FSCSkeletalMeshImporter::Build(Data, Mesh, Error))) return false;
    auto* Rig = NewObject<USCRigComponent>(Ship);
    Rig->SetupAttachment(Ship->GetRootComponent());
    Rig->SetSkeletalMesh(Mesh);
    Rig->RegisterComponent();
    Rig->ResetPose();

    TArray<FVector> Box;
    TestTrue(TEXT("The box tessellates"), FSCMeshes::PhysicsShapeTriangles(
        Parse(TEXT(R"({"kind":"box","center":[0,0,100],"half_size":[100,100,100],"axes":[[1,0,0],[0,1,0],[0,0,1]]})")), Box, [](int32, TArray<FVector>&) { return false; }, Error));
    FSCGridVolume& Volume = Ship->GridVolumes.AddDefaulted_GetRef();
    Volume.Part = Rig;
    Volume.Joint = FSCSkeletonBuilder::BoneName(Data, 1);
    for (const FVector& P : Box) Volume.Bounds += Volume.Triangles.Add_GetRef(P);
    // An upright capsule axis of 1.8 m, feet at a ship-relative point.
    const auto Inside = [Ship](const FVector& Feet) {
        const FTransform& T = Ship->GetActorTransform();
        return Ship->IsInPhysicsGrid(T.TransformPosition(Feet), T.TransformPosition(Feet + FVector(0, 0, 180)));
    };
    TestTrue(TEXT("Raised: a player on the platform is in the grid"), Inside(FVector(50, -30, 1)));
    TestFalse(TEXT("Raised: one beside it is not"), Inside(FVector(150, -30, 1)));
    TestFalse(TEXT("Raised: one on the ground below is not"), Inside(FVector(50, -30, -400)));
    Rig->LocalPose.Last().SetTranslation(FVector(0, 0, -400)); // the platform on the ground
    Rig->RefreshBoneTransforms();
    TestTrue(TEXT("Lowered: a player on the platform is in the grid"), Inside(FVector(50, -30, -399)));
    TestFalse(TEXT("Lowered: one beside it is not"), Inside(FVector(150, -30, -399)));
    TestFalse(TEXT("Lowered: the shaft it left is not"), Inside(FVector(50, -30, 1)));
    // It adds to the ship's own volume, which stays where it is.
    Ship->PhysicsGridTriangles = Box;
    for (const FVector& P : Box) Ship->PhysicsGridBounds += P;
    TestTrue(TEXT("Lowered, with the ship's own volume: in the shaft"), Inside(FVector(50, -30, 1)));
    TestTrue(TEXT("Lowered, with the ship's own volume: on the platform"), Inside(FVector(50, -30, -399)));
    TestFalse(TEXT("Between the two"), Ship->IsInPhysicsGrid(Ship->GetActorTransform().TransformPosition(FVector(50, -30, -100))));
    // A volume whose place cannot be told does not count, wherever the player is.
    Ship->PhysicsGridTriangles.Reset();
    const auto Nowhere = [&Inside] { return !Inside(FVector(50, -30, -399)) && !Inside(FVector(50, -30, 1)) && !Inside(FVector(0, 0, -400)); };
    const FName Joint = Volume.Joint;
    Volume.Joint = TEXT("NoSuchJoint");
    TestTrue(TEXT("A joint that the rig does not have"), Nowhere());
    Volume.Joint = Joint;
    Rig->LocalPose.Last().SetScale3D(FVector::ZeroVector);
    Rig->RefreshBoneTransforms();
    TestTrue(TEXT("A joint scaled to nothing"), Nowhere());
    Rig->LocalPose.Last().SetScale3D(FVector::OneVector);
    Rig->RefreshBoneTransforms();
    TestTrue(TEXT("The joint back in place"), Inside(FVector(50, -30, -399)));
    Rig->DestroyComponent();
    TestTrue(TEXT("A part that is gone"), Nowhere());
    World->DestroyWorld(false);
    return true;
}
#endif
