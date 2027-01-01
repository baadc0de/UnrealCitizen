// WP-W6: the terrain tile (SCTerrainTile.h). WP-W9 §5.3 added what a planet tile needs; everything is optional, so the
// valley's tiles keep today's description (Same).
//   SCBridge.TerrainTile.Grid        a hill of 4 x 4 quads: its posts, metres, layer weights, faces and skirt; a neighbour
//                                    has the same normals along the common edge; the built mesh and how a component shows it
//   SCBridge.TerrainTile.Round       posts given by their places on a ball: every normal points away from its middle
//   SCBridge.TerrainTile.Same        a tile without the planet's fields gives the description of today's kind, built here by hand
//   SCBridge.TerrainTile.Leaf        a leaf 1,000 km out: UV0 from the centre within 25 m, Nanite's 14-bit UV step computed,
//                                    moisture and warmth on UV2 with UV1 left zero
//   SCBridge.TerrainTile.Period      neighbours across a multiple of P, across 0 and beyond int32, tiles of 1,536 m whose
//                                    size does not divide P: one material coordinate at the common edge, wrapped
//                                    positively, in the material's float precision, on both axes
//   SCBridge.TerrainTile.Skirt       the skirt has the depth the tile asked for
//   SCBridge.TerrainTile.RadialSkirt a planet tile's skirt drops toward the body's centre: the full depth nearer it, on
//                                    the same ray (the same latitude and longitude), its normals those of its edge — a
//                                    leaf with a 60-degree wall crossing its edge and a coarse tile spanning 40 degrees
//   SCBridge.TerrainTile.Planet      a planet tile's UVs, and how SetUpPlanet leaves its component
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "SCTerrainTile.h"
#include "SCMaterialBuilder.h"
#include "SCMeshes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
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

/** Bounded in the post indices, so it also serves places millions of posts out (Height squares X). */
int32 FarHeight(int32 X, int32 Y) { return 4100 + 90 * ((X % 41) - 20) - 35 * ((Y % 17) - 8); }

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

/** A tile of Quads x Quads quads whose centre sits at (CentreXmm, CentreYmm, 4096) of the whole ground, its heights
 *  from FarHeight, so that two tiles around the same post agree along a shared edge. The centre's X and Y are never
 *  read once the tile asks for UV0 from its centre, so places beyond int32 wrap there unread. */
FSCTerrainTile TileAt(int64 CentreXmm, int64 CentreYmm, int32 Quads, int32 StepMm)
{
    FSCTerrainTile Tile;
    Tile.Quads = Quads;
    Tile.StepMm = StepMm;
    Tile.CentreMm = FIntVector(int32(CentreXmm), int32(CentreYmm), 4096);
    const int64 LowX = CentreXmm / StepMm - Quads / 2, LowY = CentreYmm / StepMm - Quads / 2;
    for (int32 Y = -1; Y <= Quads + 1; ++Y)
        for (int32 X = -1; X <= Quads + 1; ++X)
        {
            Tile.Heights.Add(FarHeight(int32(LowX + X), int32(LowY + Y)));
            Tile.Weights.Add(FColor(77, 40, 3, 135));
        }
    return Tile;
}

/** A tile on a ball of RadiusCm whose centre looks along Face, its posts at the angles U and V (PostRad a post), with
 *  a wall of WallSlope degrees rising eastward from WallAtPosts inside the east edge, so that the wall crosses the
 *  tile's edge. Positions are from the tile's centre as a planet tile's are (WP-W9 §5.1), and the body's centre is
 *  named, as a planet tile's is. */
FSCTerrainTile BallTile(const FVector& Face, double RadiusCm, int32 Quads, double PostRad, double WallSlope, int32 WallAtPosts)
{
    const FVector East = FVector::CrossProduct(FVector::UpVector, Face).GetSafeNormal();
    const FVector North = FVector::CrossProduct(Face, East).GetSafeNormal();
    FSCTerrainTile Tile;
    Tile.Quads = Quads;
    Tile.StepMm = 750; // only UV0 and the skirt's default read it, and this tile asks for its own depth
    const double WallAt = (Quads / 2 - WallAtPosts) * PostRad;
    for (int32 Y = -1; Y <= Quads + 1; ++Y)
        for (int32 X = -1; X <= Quads + 1; ++X)
        {
            const double U = (X - Quads / 2) * PostRad, V = (Y - Quads / 2) * PostRad;
            const FVector Direction = FQuat(East, -V).RotateVector(FQuat(North, U).RotateVector(Face)); // -V so that the grid keeps the ball's handedness
            const double Rise = FMath::Max(0.0, FMath::Sin(U) - FMath::Sin(WallAt)) * RadiusCm * FMath::Tan(FMath::DegreesToRadians(WallSlope));
            Tile.Positions.Add(FVector3f(Direction * (RadiusCm + Rise) - Face * RadiusCm));
            Tile.Weights.Add(FColor(77, 40, 3, 135));
        }
    Tile.BodyCentreCm = -Face * RadiusCm;
    return Tile;
}

/** The description Describe made for a tile of today's kind (WP-W6), built here by hand from the rules: if the tile
 *  learning the sphere (WP-W9 §5.3) moves the old output, this stops matching. 4 x 4 quads of 1 m from (OriginX, 10). */
FSCDerivedMesh TodayTile(int32 OriginX, bool bCover)
{
    constexpr int32 Quads = 4, StepMm = 1000, Edge = 4 * Quads;
    FSCDerivedMesh Out;
    Out.MaterialNames.Add(TEXT("Ground"));
    Out.bHasGeometry = true;
    FMeshDescription& Mesh = Out.Description;
    FStaticMeshAttributes A(Mesh);
    A.Register();
    A.GetVertexInstanceUVs().SetNumChannels(bCover ? 2 : 1);
    Mesh.ReserveNewVertices(25 + Edge);
    Mesh.ReserveNewVertexInstances(25 + Edge);
    Mesh.ReserveNewTriangles(32 + 2 * Edge);
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    A.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Slot_0");
    auto Positions = A.GetVertexPositions();
    auto UVs = A.GetVertexInstanceUVs();
    auto Colors = A.GetVertexInstanceColors();
    // A post's place from the tile's centre in cm; the skirt's posts a quarter of a step below, along their own normal.
    const auto Place = [&](int32 X, int32 Y) {
        return FVector((X - 2) * 100.0, (Y - 2) * 100.0, (Height(OriginX + X, 10 + Y) - 4000) / 10.0);
    };
    const auto Vertex = [&](int32 X, int32 Y, double Drop) {
        const FVector DX = Place(X + 1, Y) - Place(X - 1, Y);
        const FVector Normal = FVector::CrossProduct(DX, Place(X, Y + 1) - Place(X, Y - 1)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
        const FVertexID Id = Mesh.CreateVertex();
        Positions[Id] = FVector3f(Place(X, Y) - Normal * Drop);
        const FVertexInstanceID Corner = Mesh.CreateVertexInstance(Id);
        UVs.Set(Corner, 0, FVector2f(float(OriginX + X), float(10 + Y))); // metres from the whole ground's origin
        if (bCover) UVs.Set(Corner, 1, FVector2f(0.25f, 0.75f));
        Colors[Corner] = FVector4f(FLinearColor(Share(OriginX + X, 10 + Y)));
        return Corner;
    };
    TArray<FVertexInstanceID> Surface;
    for (int32 Y = 0; Y <= Quads; ++Y)
        for (int32 X = 0; X <= Quads; ++X) Surface.Add(Vertex(X, Y, 0.0));
    const auto At = [&Surface](const FIntPoint& P) { return Surface[P.Y * (Quads + 1) + P.X]; };
    for (int32 Y = 0; Y < Quads; ++Y)
        for (int32 X = 0; X < Quads; ++X)
        {
            const FVertexInstanceID Aa = At({X, Y}), B = At({X + 1, Y}), C = At({X + 1, Y + 1}), D = At({X, Y + 1});
            Mesh.CreateTriangle(Group, {Aa, C, B});
            Mesh.CreateTriangle(Group, {Aa, D, C});
        }
    FIntPoint Loop[Edge];
    for (int32 I = 0; I < Quads; ++I) Loop[I] = {I, 0};
    for (int32 I = 0; I < Quads; ++I) Loop[Quads + I] = {Quads, I};
    for (int32 I = 0; I < Quads; ++I) Loop[2 * Quads + I] = {Quads - I, Quads};
    for (int32 I = 0; I < Quads; ++I) Loop[3 * Quads + I] = {0, Quads - I};
    TArray<FVertexInstanceID> Bottom;
    for (const FIntPoint& P : Loop) Bottom.Add(Vertex(P.X, P.Y, StepMm / 40.0));
    for (int32 I = 0; I < Edge; ++I)
    {
        const int32 Next = (I + 1) % Edge;
        Mesh.CreateTriangle(Group, {At(Loop[I]), At(Loop[Next]), Bottom[I]});
        Mesh.CreateTriangle(Group, {At(Loop[Next]), Bottom[Next], Bottom[I]});
    }
    return Out;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTileSameTest, "SCBridge.TerrainTile.Same", Flags)
bool FSCTerrainTileSameTest::RunTest(const FString&)
{
    // A tile without the planet's fields (WP-W9 §5.3) must give the description of today's kind, built here by hand.
    for (const bool bCover : {false, true})
    {
        FSCTerrainTile Tile = Hill(20);
        if (bCover) Tile.Cover.Init(FVector2f(0.25f, 0.75f), Tile.Weights.Num());
        FSCDerivedMesh Data, Want;
        FString Error;
        if (!TestTrue(TEXT("the tile: ") + Error, SCTerrainTile::Describe(Tile, Data, Error))) return false;
        Want = TodayTile(20, bCover);
        TestTrue(TEXT("the material it names"), Data.MaterialNames == Want.MaterialNames && Data.bHasGeometry == Want.bHasGeometry);
        if (!TestEqual(TEXT("vertices"), Data.Description.Vertices().Num(), Want.Description.Vertices().Num()) ||
            !TestEqual(TEXT("triangles"), Data.Description.Triangles().Num(), Want.Description.Triangles().Num()))
            return false;
        const FStaticMeshAttributes A(Data.Description), W(Want.Description);
        TestEqual(TEXT("UV channels"), A.GetVertexInstanceUVs().GetNumChannels(), W.GetVertexInstanceUVs().GetNumChannels());
        for (const FVertexID V : Data.Description.Vertices().GetElementIDs())
            if (!A.GetVertexPositions()[V].Equals(W.GetVertexPositions()[V], 1e-4f))
                AddError(FString::Printf(TEXT("vertex %d at %s, not %s"), V.GetValue(),
                                         *A.GetVertexPositions()[V].ToString(), *W.GetVertexPositions()[V].ToString()));
        for (const FVertexInstanceID I : Data.Description.VertexInstances().GetElementIDs())
        {
            for (int32 Channel = 0; Channel < A.GetVertexInstanceUVs().GetNumChannels(); ++Channel)
                if (A.GetVertexInstanceUVs().Get(I, Channel) != W.GetVertexInstanceUVs().Get(I, Channel))
                    AddError(FString::Printf(TEXT("instance %d channel %d at %s, not %s"), I.GetValue(), Channel,
                                             *A.GetVertexInstanceUVs().Get(I, Channel).ToString(), *W.GetVertexInstanceUVs().Get(I, Channel).ToString()));
            if (A.GetVertexInstanceColors()[I] != W.GetVertexInstanceColors()[I]) AddError(TEXT("an instance's colour"));
        }
        TArray<FTriangleID> Triangles, WantTriangles;
        for (const FTriangleID T : Data.Description.Triangles().GetElementIDs()) Triangles.Add(T);
        for (const FTriangleID T : Want.Description.Triangles().GetElementIDs()) WantTriangles.Add(T);
        for (int32 T = 0; T < WantTriangles.Num(); ++T)
        {
            const auto Here = Data.Description.GetTriangleVertexInstances(Triangles[T]), There = Want.Description.GetTriangleVertexInstances(WantTriangles[T]);
            if (Here.Num() != There.Num() || Here[0] != There[0] || Here[1] != There[1] || Here[2] != There[2])
                AddError(FString::Printf(TEXT("triangle %d"), T));
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTileLeafTest, "SCBridge.TerrainTile.Leaf", Flags)
bool FSCTerrainTileLeafTest::RunTest(const FString&)
{
    // A planet tile's leaf (WP-W9 §5.1): 64 quads of 750 mm, its centre 1,000 km out on both axes. UV0 from the
    // centre keeps the coordinate small enough that Nanite's UV precision holds; moisture and warmth ride in UV2.
    constexpr int32 Quads = 64, StepMm = 750;
    FSCTerrainTile Tile = TileAt(999999750, 999999750, Quads, StepMm);
    Tile.bUV0FromCentre = true;
    Tile.Climate.Init(FVector2f(0.3f, 0.7f), Tile.Weights.Num()); // UV2 without Cover: UV1 stays zero
    FSCDerivedMesh Data;
    FString Error;
    if (!TestTrue(TEXT("the tile: ") + Error, SCTerrainTile::Describe(Tile, Data, Error))) return false;
    const FStaticMeshAttributes A(Data.Description);
    if (!TestEqual(TEXT("three UV channels: the grid, cover left zero, the climate"), A.GetVertexInstanceUVs().GetNumChannels(), 3)) return false;
    float Worst = 0;
    for (const FVertexInstanceID I : Data.Description.VertexInstances().GetElementIDs())
    {
        const FVector2f UV0 = A.GetVertexInstanceUVs().Get(I, 0);
        Worst = FMath::Max(Worst, FMath::Max(FMath::Abs(UV0.X), FMath::Abs(UV0.Y)));
        if (A.GetVertexInstanceUVs().Get(I, 1) != FVector2f::ZeroVector) AddError(TEXT("UV1 without cover"));
        if (A.GetVertexInstanceUVs().Get(I, 2) != FVector2f(0.3f, 0.7f)) AddError(TEXT("moisture and warmth on UV2"));
    }
    TestTrue(FString::Printf(TEXT("every UV0 within %.1f m of the centre (25 m allowed)"), Worst), Worst <= 25.f);
    for (int32 Y = 0; Y <= Quads; ++Y)
        for (int32 X = 0; X <= Quads; ++X)
        {
            const FVertexInstanceID Corner(Y * (Quads + 1) + X);
            if (A.GetVertexInstanceUVs().Get(Corner, 0) != FVector2f((X - Quads / 2) * (StepMm / 1000.f), (Y - Quads / 2) * (StepMm / 1000.f)))
                AddError(FString::Printf(TEXT("the post %d %d's metres from the centre"), X, Y));
        }
    // Nanite keeps every UV with a 14-bit mantissa, with no switch (Engine/Shaders/Shared/NaniteDefinitions.h,
    // NANITE_UV_FLOAT_NUM_MANTISSA_BITS): the finest step a coordinate of this tile's size can take there.
    constexpr double NaniteUvMantissaBits = 14.;
    const double Farthest = double(Quads) * StepMm / 2000.; // the leaf's half edge in metres: the farthest UV0
    const double Step = FMath::Exp2(FMath::FloorToInt32(FMath::Log2(Farthest)) - NaniteUvMantissaBits);
    TestTrue(FString::Printf(TEXT("Nanite's UV step at %.0f m is %.3f mm, at most 1.6"), Farthest, Step * 1000.), Step <= 0.0016);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainGroundParentTest, "SCBridge.TerrainTile.GroundParent", Flags)
bool FSCTerrainGroundParentTest::RunTest(const FString&)
{
    const FString Flat = FSCMaterialBuilder::ParentPath(ESCMaster::Ground, ESCBlend::Opaque, false);
    const FString Round = FSCMaterialBuilder::ParentPath(ESCMaster::Ground, ESCBlend::Opaque, true);
    TestTrue(TEXT("valley keeps its ground master"), Flat.EndsWith(TEXT("M_SC_Ground.M_SC_Ground")));
    if (auto* Material = LoadObject<UMaterialInterface>(nullptr, *Flat))
    {
        float Wrap = -1.f, Macro = -1.f;
        TestTrue(TEXT("the valley has no wrap"), Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GroundWrapM")), Wrap) && Wrap == 0.f);
        TestTrue(TEXT("the valley keeps its macro length"), Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GroundMacroM")), Macro) && Macro == 235.f);
    }
    else AddError(TEXT("the valley ground master is missing"));
    TestTrue(TEXT("planet selects the two-sided instance"), Round.EndsWith(TEXT("MI_SC_Ground_TwoSided.MI_SC_Ground_TwoSided")));
    if (auto* Material = LoadObject<UMaterialInterface>(nullptr, *Round))
        TestTrue(TEXT("the saved instance is two-sided"), Material->IsTwoSided());
    else
        AddError(TEXT("the two-sided ground instance is missing"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTilePeriodTest, "SCBridge.TerrainTile.Period", Flags)
bool FSCTerrainTilePeriodTest::RunTest(const FString&)
{
    // The material coordinate is (offset + UV0) wrapped positively into one period, in the material's own precision:
    // the offset and UV0 are floats and their sum is a float. Two neighbours give one value for it at their common
    // edge, on both axes, on both sides of a period and of zero, for tiles whose size divides the period and for
    // tiles of 1,536 m whose size does not (9,984 / 1,536 = 6.5), and for places beyond the range of int32 on both
    // sides of zero.
    const float P = float(SCTerrainTile::PeriodMm) / 1000.f;
    const auto Lifted = [P](float Value) { const float A = FMath::Fmod(Value, P); return A < 0.f ? A + P : A; };
    const auto Expected = [](double Metres) { const double A = FMath::Fmod(Metres, 9984.); return A < 0. ? A + 9984. : A; }; // the same rule, in double
    const FVector2f Near = SCTerrainTile::OffsetM(-2000, -9985000);
    TestTrue(TEXT("a small negative place, lifted into [0, P)"), Near.Equals(FVector2f(float(Expected(-2.)), float(Expected(-9985.))), 1e-3f));
    const FVector2f Far = SCTerrainTile::OffsetM(-2156544500, -5000000000); // 216 periods and more, negative, beyond int32
    TestTrue(TEXT("a negative place beyond int32, lifted into [0, P)"), Far.Equals(FVector2f(float(Expected(-2156544.5)), float(Expected(-5000000.))), 1e-3f));
    TestTrue(TEXT("a positive place beyond int32, wrapped into [0, P)"),
             SCTerrainTile::OffsetM(2156544500, 10000000000).Equals(FVector2f(float(Expected(2156544.5)), float(Expected(10000000.))), 1e-3f));
    const auto ShareEdge = [&](int32 Axis, int64 LowMm, int64 HighMm, int64 OtherMm, int32 StepMm, const TCHAR* What) {
        const int64 LowX = Axis == 0 ? LowMm : OtherMm, LowY = Axis == 0 ? OtherMm : LowMm;
        const int64 HighX = Axis == 0 ? HighMm : OtherMm, HighY = Axis == 0 ? OtherMm : HighMm;
        FSCTerrainTile Low = TileAt(LowX, LowY, 4, StepMm), High = TileAt(HighX, HighY, 4, StepMm);
        Low.bUV0FromCentre = High.bUV0FromCentre = true;
        FSCDerivedMesh L, H;
        FString Error;
        if (!TestTrue(FString::Printf(TEXT("%s: the low tile: %s"), What, *Error), SCTerrainTile::Describe(Low, L, Error)) ||
            !TestTrue(FString::Printf(TEXT("%s: the high tile: %s"), What, *Error), SCTerrainTile::Describe(High, H, Error)))
            return;
        const FVector2f OffsetL = SCTerrainTile::OffsetM(LowX, LowY), OffsetH = SCTerrainTile::OffsetM(HighX, HighY);
        for (int32 AxisIndex = 0; AxisIndex < 2; ++AxisIndex)
            TestTrue(FString::Printf(TEXT("%s: axis %d's offset in [0, P)"), What, AxisIndex),
                     OffsetL[AxisIndex] >= 0.f && OffsetL[AxisIndex] < P && OffsetH[AxisIndex] >= 0.f && OffsetH[AxisIndex] < P);
        const FStaticMeshAttributes LA(L.Description), HA(H.Description);
        for (int32 Row = 0; Row <= 4; ++Row) // along the shared edge
        {
            const FVertexInstanceID LowCorner(Axis == 0 ? Row * 5 + 4 : 4 * 5 + Row); // the low tile's far edge
            const FVertexInstanceID HighCorner(Axis == 0 ? Row * 5 : Row);           // the high tile's near edge
            const FVector2f UVL = LA.GetVertexInstanceUVs().Get(LowCorner, 0), UVH = HA.GetVertexInstanceUVs().Get(HighCorner, 0);
            for (int32 AxisIndex = 0; AxisIndex < 2; ++AxisIndex)
            {
                const float Here = Lifted((AxisIndex == 0 ? OffsetL.X : OffsetL.Y) + (AxisIndex == 0 ? UVL.X : UVL.Y));
                const float There = Lifted((AxisIndex == 0 ? OffsetH.X : OffsetH.Y) + (AxisIndex == 0 ? UVH.X : UVH.Y));
                // A true distance on the circle: both values already lie in [0, P).
                const float Apart = FMath::Min(FMath::Abs(Here - There), P - FMath::Abs(Here - There));
                if (Apart > 0.001f)
                    AddError(FString::Printf(TEXT("%s: the material coordinate at the common edge, row %d, axis %d, is apart by %.2f mm"),
                                             What, Row, AxisIndex, Apart * 1000.f));
            }
        }
    };
    ShareEdge(0, SCTerrainTile::PeriodMm - 2000, SCTerrainTile::PeriodMm + 2000, 3000000, 1000, TEXT("4 m tiles across a multiple of P"));
    ShareEdge(0, -2000, 2000, 3000000, 1000, TEXT("4 m tiles across 0"));
    ShareEdge(0, SCTerrainTile::PeriodMm - 768000, SCTerrainTile::PeriodMm + 768000, 3000000, 384000,
              TEXT("1,536 m tiles across a multiple of P (their size does not divide it)"));
    ShareEdge(0, 216 * SCTerrainTile::PeriodMm - 768000, 216 * SCTerrainTile::PeriodMm + 768000, 3000000, 384000,
              TEXT("1,536 m tiles across a multiple of P beyond int32"));
    ShareEdge(0, -216 * SCTerrainTile::PeriodMm - 768000, -216 * SCTerrainTile::PeriodMm + 768000, 3000000, 384000,
              TEXT("1,536 m tiles across a negative multiple of P beyond int32"));
    ShareEdge(0, SCTerrainTile::PeriodMm - 1536000, SCTerrainTile::PeriodMm, 3000000, 384000,
              TEXT("1,536 m tiles, the high one lying across a multiple of P"));
    ShareEdge(1, SCTerrainTile::PeriodMm - 768000, SCTerrainTile::PeriodMm + 768000, 5000000, 384000,
              TEXT("1,536 m tiles across a multiple of P, north-south"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTileSkirtTest, "SCBridge.TerrainTile.Skirt", Flags)
bool FSCTerrainTileSkirtTest::RunTest(const FString&)
{
    // The skirt's depth is the tile's own when it has one (WP-W9 §5.1); the default stays a quarter of a step (Grid).
    FSCTerrainTile Tile = Hill(20);
    Tile.SkirtMm = 2500;
    FSCDerivedMesh Data;
    FString Error;
    if (!TestTrue(TEXT("the tile: ") + Error, SCTerrainTile::Describe(Tile, Data, Error))) return false;
    const FStaticMeshAttributes A(Data.Description);
    FIntPoint Loop[16];
    for (int32 I = 0; I < 4; ++I) Loop[I] = {I, 0};
    for (int32 I = 0; I < 4; ++I) Loop[4 + I] = {4, I};
    for (int32 I = 0; I < 4; ++I) Loop[8 + I] = {4 - I, 4};
    for (int32 I = 0; I < 4; ++I) Loop[12 + I] = {0, 4 - I};
    for (int32 I = 0; I < 16; ++I)
    {
        const FVertexInstanceID Top(Loop[I].Y * 5 + Loop[I].X); // the surface post; the skirt's post follows it, 25 + I
        const FVector3f Down = A.GetVertexPositions()[FVertexID(25 + I)] - A.GetVertexPositions()[Data.Description.GetVertexInstanceVertex(Top)];
        if (!Down.Equals(A.GetVertexInstanceNormals()[Top] * -250.f, 0.01f))
            AddError(FString::Printf(TEXT("the skirt post %d %d is %.1f cm below its edge post, not 250 along its normal"),
                                     Loop[I].X, Loop[I].Y, Down.Size()));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTileRadialSkirtTest, "SCBridge.TerrainTile.RadialSkirt", Flags)
bool FSCTerrainTileRadialSkirtTest::RunTest(const FString&)
{
    // A planet tile's skirt goes to the body's centre (WP-W9 §5.3): a leaf with a wall of 60 degrees crossing its
    // edge on a ball of 1,000 km, and one coarse tile that spans 40 degrees of the same ball. Every skirt vertex is
    // the asked depth nearer to the body's centre than the edge vertex it hangs from, on the same ray out of that
    // centre (the same latitude and longitude), and the skirt's normals stay those of its edge. With today's drop
    // along the surface normal the wall's posts fall short by the depth times (1 - cos 60) and lean off their ray.
    const FVector Face = FVector(1, 0.3, 0.2).GetSafeNormal();
    constexpr double RadiusCm = 1e8; // a ball of 1,000 km
    const auto OnBall = [&](int32 Quads, double PostRad, const TCHAR* What) {
        FSCTerrainTile Tile = BallTile(Face, RadiusCm, Quads, PostRad, 60, 4);
        Tile.SkirtMm = 100000;
        FSCDerivedMesh Data;
        FString Error;
        if (!TestTrue(FString::Printf(TEXT("%s: the tile: %s"), What, *Error), SCTerrainTile::Describe(Tile, Data, Error))) return;
        const FStaticMeshAttributes A(Data.Description);
        TArray<FIntPoint> Loop;
        for (int32 I = 0; I < Quads; ++I) Loop.Add({I, 0});
        for (int32 I = 0; I < Quads; ++I) Loop.Add({Quads, I});
        for (int32 I = 0; I < Quads; ++I) Loop.Add({Quads - I, Quads});
        for (int32 I = 0; I < Quads; ++I) Loop.Add({0, Quads - I});
        const int32 Side = Quads + 1, Edge = 4 * Quads;
        double Widest = 0;
        for (const FIntPoint& P : Loop) Widest = FMath::Max(Widest, FVector(A.GetVertexPositions()[FVertexID(P.Y * Side + P.X)]).Size());
        // The leaf's places are exact to its own scale (within 1 mm); the coarse tile's places are float32 from its
        // centre, so its check allows four steps of the float at its half width (say which: the tolerance below).
        const double Tolerance = FMath::Max(0.1, 4 * FMath::Exp2(FMath::FloorToInt32(FMath::Log2(Widest)) - 23.));
        for (int32 I = 0; I < Edge; ++I)
        {
            const FIntPoint& P = Loop[I];
            const FVector Top = Face * RadiusCm + FVector(A.GetVertexPositions()[FVertexID(P.Y * Side + P.X)]);
            const FVector Bottom = Face * RadiusCm + FVector(A.GetVertexPositions()[FVertexID(Side * Side + I)]);
            if (FMath::Abs(Top.Size() - Bottom.Size() - 10000.) > Tolerance)
                AddError(FString::Printf(TEXT("%s: the skirt post %d %d is %.1f cm nearer the body's centre, not 10000"), What, P.X, P.Y, Top.Size() - Bottom.Size()));
            if (FMath::Acos(FMath::Clamp(Top.GetSafeNormal() | Bottom.GetSafeNormal(), -1., 1.)) > 1e-6)
                AddError(FString::Printf(TEXT("%s: the skirt post %d %d leaves the ray out of the body's centre (its latitude and longitude)"), What, P.X, P.Y));
            if (!A.GetVertexInstanceNormals()[FVertexInstanceID(Side * Side + I)].Equals(A.GetVertexInstanceNormals()[FVertexInstanceID(P.Y * Side + P.X)], 1e-6f))
                AddError(FString::Printf(TEXT("%s: the skirt post %d %d does not keep its edge's normal"), What, P.X, P.Y));
        }
    };
    OnBall(64, 0.75 / 1e6, TEXT("the leaf"));                     // 48 m across
    OnBall(64, FMath::DegreesToRadians(40.) / 64, TEXT("the coarse tile")); // 40 degrees across
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTerrainTilePlanetTest, "SCBridge.TerrainTile.Planet", Flags)
bool FSCTerrainTilePlanetTest::RunTest(const FString&)
{
    // A planet tile's own description (cover and climate together, UV0 from the centre) and how SetUpPlanet leaves
    // its component: static, its shadow cache never invalidated, no collision, no Lumen height field, in ray tracing,
    // the tile's offset as custom primitive data.
    FSCTerrainTile Tile = Hill(20);
    Tile.bUV0FromCentre = true;
    Tile.Cover.Init(FVector2f(0.25f, 0.75f), Tile.Weights.Num());
    Tile.Climate.Init(FVector2f(0.3f, 0.7f), Tile.Weights.Num());
    FSCDerivedMesh Data;
    FString Error;
    if (!TestTrue(TEXT("the tile: ") + Error, SCTerrainTile::Describe(Tile, Data, Error))) return false;
    const FStaticMeshAttributes A(Data.Description);
    if (!TestEqual(TEXT("three UV channels"), A.GetVertexInstanceUVs().GetNumChannels(), 3)) return false;
    TestTrue(TEXT("the first post's metres from the centre"), A.GetVertexInstanceUVs().Get(FVertexInstanceID(0), 0).Equals(FVector2f(-2.f, -2.f), 1e-5f));
    TestTrue(TEXT("the last post's metres from the centre"), A.GetVertexInstanceUVs().Get(FVertexInstanceID(24), 0).Equals(FVector2f(2.f, 2.f), 1e-5f));
    for (const FVertexInstanceID I : Data.Description.VertexInstances().GetElementIDs())
    {
        if (A.GetVertexInstanceUVs().Get(I, 1) != FVector2f(0.25f, 0.75f)) AddError(TEXT("cover and litter on UV1"));
        if (A.GetVertexInstanceUVs().Get(I, 2) != FVector2f(0.3f, 0.7f)) AddError(TEXT("moisture and warmth on UV2"));
    }

    FSCTerrainTile Coast = Tile;
    Coast.Shore.Init(FVector2f(0.4f, 0.2f), Tile.Weights.Num());
    Coast.Geology.Init(FVector2f(1.0f, -7.0f), Tile.Weights.Num());
    FSCDerivedMesh CoastalData;
    if (!TestTrue(TEXT("the coastal tile: ") + Error, SCTerrainTile::Describe(Coast, CoastalData, Error))) return false;
    const auto UV = FStaticMeshAttributes(CoastalData.Description).GetVertexInstanceUVs();
    if (!TestEqual(TEXT("five coastal UV channels"), UV.GetNumChannels(), 5)) return false;
    TestTrue(TEXT("shore depth and slope on UV3"), UV.Get(FVertexInstanceID(0), 3) == FVector2f(0.4f, 0.2f));
    TestTrue(TEXT("limestone and tint on UV4"), UV.Get(FVertexInstanceID(0), 4) == FVector2f(1.0f, -7.0f));

    UStaticMesh* Mesh = SCTerrainTile::Build(Tile, GetTransientPackage(), NAME_None);
    if (!TestNotNull(TEXT("the mesh"), Mesh)) return false;
    UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>();
    Component->SetStaticMesh(Mesh); // the mesh before registration, as the header says
    SCTerrainTile::SetUpPlanet(*Component, nullptr, 999999750, 4000000, 1000000750);
    TestTrue(TEXT("static mobility"), Component->Mobility == EComponentMobility::Static);
    TestTrue(TEXT("the shadow cache is never invalidated"), Component->ShadowCacheInvalidationBehavior == EShadowCacheInvalidationBehavior::Static);
    TestFalse(TEXT("no collision"), Component->IsCollisionEnabled());
    TestFalse(TEXT("no height field for Lumen"), Component->bLumenHeightfield);
    TestTrue(TEXT("in ray tracing"), Component->bVisibleInRayTracing);
    const TArray<float>& Custom = Component->GetCustomPrimitiveData().Data;
    if (!TestEqual(TEXT("three values of custom primitive data"), Custom.Num(), 3)) return false;
    const double P = double(SCTerrainTile::PeriodMm) / 1000.;
    const double Want[] = {FMath::Fmod(999999.75, P), FMath::Fmod(4000., P), FMath::Fmod(1000000.75, P)}; // the tile's offset and radial height
    for (int32 I = 0; I < 3; ++I)
        TestTrue(FString::Printf(TEXT("custom primitive data %d is %.3f m, modulo one period"), I, Want[I]),
                 FMath::Abs(Custom[I] - float(Want[I])) < 0.01f);
    return true;
}
#endif
