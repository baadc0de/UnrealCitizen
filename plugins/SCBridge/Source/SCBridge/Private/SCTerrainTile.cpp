// SCTerrainTile (SCTerrainTile.h): a square of posts to a mesh description, and that to a static mesh.
#include "SCTerrainTile.h"
#include "SCMeshes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshAttributes.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCTerrainTile, Log, All);

namespace
{
/** Metres of a place in the whole ground, reduced to one period: 0 <= out < P, right on either side of zero. */
float WrapPeriodM(int64 Mm)
{
    int64 Wrapped = Mm % SCTerrainTile::PeriodMm;
    if (Wrapped < 0) Wrapped += SCTerrainTile::PeriodMm;
    return float(Wrapped) / 1000.f;
}
}

FVector2f SCTerrainTile::OffsetM(int64 Xmm, int64 Ymm)
{
    return FVector2f(WrapPeriodM(Xmm), WrapPeriodM(Ymm));
}

bool SCTerrainTile::Describe(const FSCTerrainTile& Tile, FSCDerivedMesh& Out, FString& Error)
{
    const int32 Stride = Tile.Stride();
    const int32 Posts = Stride * Stride;
    const bool bPlaced = !Tile.Positions.IsEmpty();
    const bool bCover = !Tile.Cover.IsEmpty();
    const bool bClimate = !Tile.Climate.IsEmpty();
    const bool bShore = !Tile.Shore.IsEmpty();
    const bool bGeology = !Tile.Geology.IsEmpty();
    if (Tile.Quads < 1 || Tile.Quads > 1024 || Tile.StepMm < 1 || Tile.Weights.Num() != Posts ||
        (bCover && Tile.Cover.Num() != Posts) || (bClimate && Tile.Climate.Num() != Posts) ||
        (bShore && Tile.Shore.Num() != Posts) || (bGeology && Tile.Geology.Num() != Posts) ||
        (bPlaced ? Tile.Positions.Num() : Tile.Heights.Num()) != Posts)
    {
        Error = FString::Printf(TEXT("a tile of %d quads of %d mm needs %d posts: %d heights, %d weights, %d positions, %d cover, %d climate, %d shore, %d geology"),
                                Tile.Quads, Tile.StepMm, Posts, Tile.Heights.Num(), Tile.Weights.Num(), Tile.Positions.Num(),
                                Tile.Cover.Num(), Tile.Climate.Num(), Tile.Shore.Num(), Tile.Geology.Num());
        return false;
    }
    Out = FSCDerivedMesh();
    Out.MaterialNames.Add(TEXT("Ground"));
    Out.bHasGeometry = true;

    // A post by its place in the tile, -1 to Quads + 1.
    const auto Index = [Stride](int32 X, int32 Y) { return (Y + 1) * Stride + X + 1; };
    const auto Along = [&Tile](int32 Post) { return Post * Tile.StepMm - Tile.Quads * Tile.StepMm / 2.0; }; // mm from the centre
    const auto Place = [&](int32 X, int32 Y) {
        const int32 Post = Index(X, Y);
        return bPlaced ? FVector(Tile.Positions[Post])
                       : FVector(Along(X), Along(Y), double(Tile.Heights[Post]) - Tile.CentreMm.Z) / 10.0;
    };

    FMeshDescription& Mesh = Out.Description;
    FStaticMeshAttributes Attributes(Mesh);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(bGeology ? 5 : bShore ? 4 : bClimate ? 3 : bCover ? 2 : 1);
    const int32 Edge = 4 * Tile.Quads;
    const int32 Vertices = (Tile.Quads + 1) * (Tile.Quads + 1) + Edge;
    const int32 Triangles = 2 * Tile.Quads * Tile.Quads + 2 * Edge;
    Mesh.ReserveNewVertices(Vertices);
    Mesh.ReserveNewVertexInstances(Vertices);
    Mesh.ReserveNewTriangles(Triangles);
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Slot_0");
    auto Positions = Attributes.GetVertexPositions();
    auto Normals = Attributes.GetVertexInstanceNormals();
    auto Tangents = Attributes.GetVertexInstanceTangents();
    auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    auto Colors = Attributes.GetVertexInstanceColors();
    auto UVs = Attributes.GetVertexInstanceUVs();

    // One vertex per post. The skirt's Drop goes toward the body's centre when the tile names one (a planet tile:
    // down is radial, and a coarse tile bends by tens of degrees, so the direction is taken per vertex) and along the
    // post's own normal otherwise, as before.
    const bool bRadialSkirt = !Tile.BodyCentreCm.IsZero();
    const auto Vertex = [&](int32 X, int32 Y, double Drop) {
        const FVector DX = Place(X + 1, Y) - Place(X - 1, Y);
        const FVector Normal = FVector::CrossProduct(DX, Place(X, Y + 1) - Place(X, Y - 1)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
        const FVector Tangent = (DX - Normal * FVector::DotProduct(DX, Normal)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::ForwardVector);
        const FVector Here = Place(X, Y);
        const FVertexID Id = Mesh.CreateVertex();
        Positions[Id] = FVector3f(Here + (bRadialSkirt && Drop > 0.0 ? (Tile.BodyCentreCm - Here).GetSafeNormal() : -Normal) * Drop);
        const FVertexInstanceID Corner = Mesh.CreateVertexInstance(Id);
        Normals[Corner] = FVector3f(Normal);
        Tangents[Corner] = FVector3f(Tangent);
        Signs[Corner] = 1.f; // V grows along +Y
        UVs.Set(Corner, 0, Tile.bUV0FromCentre
            ? FVector2f(float(Along(X) / 1000.0), float(Along(Y) / 1000.0))
            : FVector2f(float((Tile.CentreMm.X + Along(X)) / 1000.0), float((Tile.CentreMm.Y + Along(Y)) / 1000.0)));
        if (bCover) UVs.Set(Corner, 1, Tile.Cover[Index(X, Y)]);
        else if (bClimate || bShore || bGeology) UVs.Set(Corner, 1, FVector2f::ZeroVector);
        if (bClimate) UVs.Set(Corner, 2, Tile.Climate[Index(X, Y)]);
        else if (bShore || bGeology) UVs.Set(Corner, 2, FVector2f::ZeroVector);
        if (bShore) UVs.Set(Corner, 3, Drop > 0.0 ? FVector2f::ZeroVector : Tile.Shore[Index(X, Y)]);
        else if (bGeology) UVs.Set(Corner, 3, FVector2f::ZeroVector);
        if (bGeology) UVs.Set(Corner, 4, Tile.Geology[Index(X, Y)]);
        // A mesh description holds linear colours and the build encodes them as sRGB: decoded here, the shares arrive as they are.
        Colors[Corner] = FVector4f(FLinearColor(Tile.Weights[Index(X, Y)]));
        return Corner;
    };
    TArray<FVertexInstanceID> Surface;
    Surface.Reserve((Tile.Quads + 1) * (Tile.Quads + 1));
    for (int32 Y = 0; Y <= Tile.Quads; ++Y)
        for (int32 X = 0; X <= Tile.Quads; ++X) Surface.Add(Vertex(X, Y, 0.0));
    const auto At = [&Surface, &Tile](const FIntPoint& P) { return Surface[P.Y * (Tile.Quads + 1) + P.X]; };
    for (int32 Y = 0; Y < Tile.Quads; ++Y)
        for (int32 X = 0; X < Tile.Quads; ++X)
        {
            // Split from the lowest post to the highest, as the contact's triangles are.
            const FVertexInstanceID A = At({X, Y}), B = At({X + 1, Y}), C = At({X + 1, Y + 1}), D = At({X, Y + 1});
            Mesh.CreateTriangle(Group, {A, C, B});
            Mesh.CreateTriangle(Group, {A, D, C});
        }
    // The skirt, counterclockwise around the edge as seen from above. Its depth is the tile's own when it has one
    // (a planet tile passes what it measured, WP-W9 §5.3), a quarter of a step otherwise.
    const double SkirtCm = Tile.SkirtMm > 0 ? Tile.SkirtMm / 10.0 : Tile.StepMm / 40.0;
    TArray<FIntPoint> Loop;
    Loop.Reserve(Edge);
    for (int32 I = 0; I < Tile.Quads; ++I) Loop.Add({I, 0});
    for (int32 I = 0; I < Tile.Quads; ++I) Loop.Add({Tile.Quads, I});
    for (int32 I = 0; I < Tile.Quads; ++I) Loop.Add({Tile.Quads - I, Tile.Quads});
    for (int32 I = 0; I < Tile.Quads; ++I) Loop.Add({0, Tile.Quads - I});
    TArray<FVertexInstanceID> Bottom;
    Bottom.Reserve(Edge);
    for (const FIntPoint& P : Loop) Bottom.Add(Vertex(P.X, P.Y, SkirtCm));
    for (int32 I = 0; I < Edge; ++I)
    {
        const int32 Next = (I + 1) % Edge;
        Mesh.CreateTriangle(Group, {At(Loop[I]), At(Loop[Next]), Bottom[I]});
        Mesh.CreateTriangle(Group, {At(Loop[Next]), Bottom[Next], Bottom[I]});
    }
    return true;
}

UStaticMesh* SCTerrainTile::Build(const FSCTerrainTile& Tile, UObject* Outer, FName Name)
{
    FSCDerivedMesh Data;
    FSCMeshBuildStats Stats;
    FString Error;
    UStaticMesh* Mesh = Describe(Tile, Data, Error) ? FSCMeshes::Instantiate(Data, Outer, Name, /*bBuildCollision*/ false, nullptr, Stats, Error) : nullptr;
    if (!Mesh) UE_LOGF(LogSCTerrainTile, Error, "TERRAIN_TILE %ls: %ls", *Name.ToString(), *Error);
    return Mesh;
}

void SCTerrainTile::SetUp(UStaticMeshComponent& Component, UMaterialInterface* Material)
{
    if (Material) Component.SetMaterial(0, Material);
    Component.SetCollisionProfileName(TEXT("NoCollision"));
    Component.bLumenHeightfield = true;
    Component.SetVisibleInRayTracing(true);
    Component.MarkRenderStateDirty();
}

void SCTerrainTile::SetUpPlanet(UStaticMeshComponent& Component, UMaterialInterface* Material, int64 CentreXmm, int64 CentreYmm, int64 RadialMm)
{
    if (Material) Component.SetMaterial(0, Material);
    Component.SetMobility(EComponentMobility::Static);
    // The valley leaves the engine's default (Auto) because its tiles are re-posed; a planet tile never moves.
    Component.ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Static;
    Component.SetCollisionProfileName(TEXT("NoCollision"));
    Component.bLumenHeightfield = false;
    Component.SetVisibleInRayTracing(true);
    const FVector2f Offset = OffsetM(CentreXmm, CentreYmm);
    Component.SetCustomPrimitiveDataFloat(0, Offset.X);
    Component.SetCustomPrimitiveDataFloat(1, Offset.Y);
    Component.SetCustomPrimitiveDataFloat(2, WrapPeriodM(RadialMm)); // the radial height, modulo P in the same way
    Component.MarkRenderStateDirty();
}
