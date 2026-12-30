// WP-W6: the terrain tile (SCTerrainTile.h).
//   SCBridge.TerrainTile.Grid   a hill of 4 x 4 quads: its posts, metres, layer weights, faces and skirt; a neighbour has the
//                               same normals along the common edge; the built mesh and how a component shows it
//   SCBridge.TerrainTile.Round  posts given by their places on a ball: every normal points away from its middle
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "SCTerrainTile.h"
#include "SCMeshes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

int32 Height(int32 X, int32 Y) { return 4100 + 90 * (X - 20) * (X - 20) - 35 * (X - 20) * (Y - 10) + 300 * (Y - 10); } // mm, X and Y in posts of the whole ground
FColor Share(int32 X, int32 Y) { return FColor(uint8(40 + X * 3), uint8(3 + Y), uint8(77), uint8(255 - 77 - 40 - X * 3 - 3 - Y)); }

/** 4 x 4 quads of 1 m whose lowest post is (OriginX, 10) of the whole ground. */
FSCTerrainTile Hill(int32 OriginX)
{
    FSCTerrainTile Tile;
    Tile.Quads = 4;
    Tile.StepMm = 1000;
    Tile.CentreMm = FIntVector((OriginX + 2) * 1000, 12000, 4000);
    for (int32 Y = -1; Y <= 5; ++Y)
        for (int32 X = -1; X <= 5; ++X)
        {
            Tile.Heights.Add(Height(OriginX + X, 10 + Y));
            Tile.Weights.Add(Share(OriginX + X, 10 + Y));
        }
    return Tile;
}

/** Every triangle's side, as the engine sees it, against its corners' normals; the skirt's walls are upright. */
int32 WrongFaces(FSCDerivedMesh& Data, int32 SurfaceTriangles)
{
    FStaticMeshAttributes Attributes(Data.Description);
    Attributes.RegisterTriangleNormalAndTangentAttributes();
    FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Data.Description);
    int32 Wrong = 0, Seen = 0;
    FVector3f Middle = FVector3f::ZeroVector;
    for (const FVertexID V : Data.Description.Vertices().GetElementIDs()) Middle += Attributes.GetVertexPositions()[V] / float(Data.Description.Vertices().Num());
    for (const FTriangleID T : Data.Description.Triangles().GetElementIDs())
    {
        const FVector3f Face = Attributes.GetTriangleNormals()[T];
        if (Seen++ < SurfaceTriangles)
        {
            for (const FVertexInstanceID C : Data.Description.GetTriangleVertexInstances(T)) Wrong += (Attributes.GetVertexInstanceNormals()[C] | Face) < 0.7f;
            continue;
        }
        FVector3f Out = Attributes.GetVertexPositions()[Data.Description.GetTriangleVertices(T)[0]] - Middle;
        Out.Z = 0;
        Wrong += (Face | Out) <= 0.f;
    }
    return Wrong;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTileGridTest, "SCBridge.TerrainTile.Grid", Flags)
bool FSCTerrainTileGridTest::RunTest(const FString&)
{
    FSCDerivedMesh Data, Next;
    FString Error;
    FSCTerrainTile Covered = Hill(20);
    Covered.Cover.Init(FVector2f(0.25f, 0.75f), Covered.Weights.Num());
    if (!TestTrue(TEXT("the tile: ") + Error, SCTerrainTile::Describe(Covered, Data, Error)) || !TestTrue(TEXT("its neighbour"), SCTerrainTile::Describe(Hill(24), Next, Error)))
        return false;
    TestEqual(TEXT("vertices: posts and the skirt's lower edge"), Data.Description.Vertices().Num(), 25 + 16);
    TestEqual(TEXT("triangles: ground and skirt"), Data.Description.Triangles().Num(), 32 + 32);
    const FStaticMeshAttributes A(Data.Description), B(Next.Description);
    for (int32 Y = 0; Y <= 4; ++Y)
        for (int32 X = 0; X <= 4; ++X)
        {
            const FVertexInstanceID Corner(Y * 5 + X);
            const FVector3f P = A.GetVertexPositions()[FVertexID(Y * 5 + X)];
            const FVector3f Want(X * 100.f - 200.f, Y * 100.f - 200.f, (Height(20 + X, 10 + Y) - 4000) / 10.f);
            if (!P.Equals(Want, 1e-3f)) AddError(FString::Printf(TEXT("post %d %d at %s, not %s"), X, Y, *P.ToString(), *Want.ToString()));
            if (A.GetVertexInstanceUVs().Get(Corner, 0) != FVector2f(20.f + X, 10.f + Y)) AddError(TEXT("a post's metres"));
            if (A.GetVertexInstanceUVs().Get(Corner, 1) != FVector2f(0.25f, 0.75f)) AddError(TEXT("cover and litter on UV1"));
        }
    for (int32 Y = 0; Y <= 4; ++Y)
        TestTrue(TEXT("the common edge has one normal"),
                 A.GetVertexInstanceNormals()[FVertexInstanceID(Y * 5 + 4)].Equals(B.GetVertexInstanceNormals()[FVertexInstanceID(Y * 5)], 1e-6f));
    const FVector3f Down = A.GetVertexPositions()[FVertexID(25)] - A.GetVertexPositions()[FVertexID(0)];
    TestTrue(TEXT("the skirt goes a quarter of a step down"), Down.Equals(A.GetVertexInstanceNormals()[FVertexInstanceID(0)] * -25.f, 0.01f));
    TestEqual(TEXT("faces that look the wrong way"), WrongFaces(Data, 32), 0);

    UStaticMesh* Mesh = SCTerrainTile::Build(Hill(20), GetTransientPackage(), NAME_None);
    if (!TestNotNull(TEXT("the mesh"), Mesh)) return false;
    TestTrue(TEXT("the mesh is Nanite"), Mesh->HasValidNaniteData());
    const FStaticMeshVertexBuffers& Buffers = Mesh->GetRenderData()->LODResources[0].VertexBuffers;
    int32 Colours = 0;
    for (uint32 V = 0; V < Buffers.StaticMeshVertexBuffer.GetNumVertices(); ++V)
    {
        const FVector2f Metres = Buffers.StaticMeshVertexBuffer.GetVertexUV(V, 0);
        Colours += Buffers.ColorVertexBuffer.VertexColor(V) == Share(FMath::RoundToInt(Metres.X), FMath::RoundToInt(Metres.Y));
    }
    TestEqual(TEXT("vertices whose colour is the post's weights, byte for byte"), Colours, int32(Buffers.StaticMeshVertexBuffer.GetNumVertices()));

    UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>();
    Component->SetStaticMesh(Mesh);
    SCTerrainTile::SetUp(*Component, nullptr);
    TestTrue(TEXT("a height field for Lumen"), Component->bLumenHeightfield);
    TestTrue(TEXT("in ray tracing"), Component->bVisibleInRayTracing);
    TestFalse(TEXT("no collision"), Component->IsCollisionEnabled());

    FSCTerrainTile Short = Hill(20);
    Short.Weights.Pop();
    TestFalse(TEXT("a tile with a weight missing is refused"), SCTerrainTile::Describe(Short, Data, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTileRoundTest, "SCBridge.TerrainTile.Round", Flags)
bool FSCTerrainTileRoundTest::RunTest(const FString&)
{
    // A face of a cube blown up to a ball of 20 m, leaning far from the vertical: only the places say where the ground is.
    constexpr double Radius = 2000.0;
    const FVector Face = FVector(1, 0.4, 0.3).GetSafeNormal();
    const FQuat Turn = FQuat::FindBetweenNormals(FVector::UpVector, Face);
    FSCTerrainTile Tile;
    Tile.Quads = 8;
    Tile.StepMm = 1000;
    for (int32 Y = -1; Y <= 9; ++Y)
        for (int32 X = -1; X <= 9; ++X)
        {
            const FVector Direction = Turn.RotateVector(FVector((X - 4) * 0.05, (Y - 4) * 0.05, 1).GetSafeNormal());
            Tile.Positions.Add(FVector3f((Direction - Face) * Radius));
            Tile.Weights.Add(FColor(255, 0, 0, 0));
        }
    FSCDerivedMesh Data;
    FString Error;
    if (!TestTrue(TEXT("the tile: ") + Error, SCTerrainTile::Describe(Tile, Data, Error))) return false;
    const FStaticMeshAttributes A(Data.Description);
    double Worst = 1;
    for (int32 I = 0; I < 81; ++I)
    {
        const FVector Out = FVector(A.GetVertexPositions()[FVertexID(I)]) + Face * Radius;
        TestTrue(TEXT("a post on the ball"), FMath::IsNearlyEqual(Out.Size(), Radius, 0.01));
        Worst = FMath::Min(Worst, FVector(A.GetVertexInstanceNormals()[FVertexInstanceID(I)]) | Out.GetSafeNormal());
    }
    TestTrue(FString::Printf(TEXT("normals point away from the ball's middle (cosine %.6f)"), Worst), Worst > 0.9999);
    for (int32 I = 81; I < 81 + 32; ++I)
        TestTrue(TEXT("the skirt goes into the ball"), (FVector(A.GetVertexPositions()[FVertexID(I)]) + Face * Radius).Size() < Radius - 20.0);
    FStaticMeshAttributes Faces(Data.Description);
    Faces.RegisterTriangleNormalAndTangentAttributes();
    FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Data.Description);
    int32 Seen = 0, Wrong = 0;
    for (const FTriangleID T : Data.Description.Triangles().GetElementIDs())
        if (Seen++ < 128) Wrong += (FVector(Faces.GetTriangleNormals()[T]) | Face) < 0.9;
    TestEqual(TEXT("faces that look the wrong way"), Wrong, 0);
    return true;
}
#endif
