#include "Planet/UCPlanetSea.h"
#include "Planet/SCPlanetLattice.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"

namespace
{
constexpr int32 SeaSlot = 1;
constexpr int32 SkirtSlot = 2;
}

UMaterialInstanceDynamic* UCPlanetSea::CreateMaterial(UObject& Owner)
{
    UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_PlanetSea.M_SC_PlanetSea"));
    return Master ? UMaterialInstanceDynamic::Create(Master, &Owner) : nullptr;
}

float UCPlanetSea::PhaseAtTick(uint64 Tick)
{
    // The shader rounds each frequency to whole cycles in these 64 seconds.
    constexpr uint64 PeriodTicks = 64 * 60;
    return float(Tick % PeriodTicks) / float(PeriodTicks);
}

void UCPlanetSea::Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
                        const FTransform& Placement, FSCDerivedMesh& Out)
{
    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    constexpr int32 Side = Quads + 1;
    constexpr double WaveCellCm = 25600.0;
    // Keep an exactly level beach out of the depth tie. The mesh remains inside the requested sea sphere.
    constexpr double ShoreBiasCm = 2.0;
    const double SeaRadiusCm = RadiusM * 100.0 + SeaMm * 0.1 - ShoreBiasCm;
    const double EdgeStepCm = SCPlanetLattice::NominalEdgeM(RadiusM, Tile.level) * 100.0 / Quads;
    // Drop below the coarser chord, then overlap the neighbour to cover raster precision gaps.
    const double SkirtCm = EdgeStepCm * EdgeStepCm / SeaRadiusCm + ShoreBiasCm;
    const double OverlapCm = FMath::Max(2.0, EdgeStepCm * 0.04);
    const FVector Centre = Placement.GetLocation();
    const FVector WaveCell(FMath::FloorToDouble(Centre.X / WaveCellCm), FMath::FloorToDouble(Centre.Y / WaveCellCm),
                           FMath::FloorToDouble(Centre.Z / WaveCellCm));

    Out.bHasGeometry = true;
    FMeshDescription& Mesh = Out.Description;
    FStaticMeshAttributes Attributes(Mesh);
    if (Out.MaterialNames.IsEmpty())
    {
        Attributes.Register();
        const FPolygonGroupID EmptyGround = Mesh.CreatePolygonGroup();
        Attributes.GetPolygonGroupMaterialSlotNames()[EmptyGround] = TEXT("Slot_0");
        Out.MaterialNames.Add(TEXT("Ground"));
    }
    Attributes.GetVertexInstanceUVs().SetNumChannels(3);
    Mesh.ReserveNewVertices(Side * Side + 4 * Quads);
    Mesh.ReserveNewVertexInstances(Side * Side + 4 * Quads);
    Mesh.ReserveNewTriangles(2 * Quads * Quads + 8 * Quads);
    const FPolygonGroupID Sea = Mesh.CreatePolygonGroup();
    check(Sea.GetValue() == SeaSlot);
    Attributes.GetPolygonGroupMaterialSlotNames()[Sea] = TEXT("Slot_1");
    Out.MaterialNames.Add(TEXT("Sea"));
    const FPolygonGroupID Skirt = Mesh.CreatePolygonGroup();
    check(Skirt.GetValue() == SkirtSlot);
    Attributes.GetPolygonGroupMaterialSlotNames()[Skirt] = TEXT("Slot_2");
    Out.MaterialNames.Add(TEXT("SeaSkirt"));
    Out.NoShadowSlots.Add(SkirtSlot);
    auto Positions = Attributes.GetVertexPositions();
    auto Normals = Attributes.GetVertexInstanceNormals();
    auto Tangents = Attributes.GetVertexInstanceTangents();
    auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    auto Colours = Attributes.GetVertexInstanceColors();
    auto UVs = Attributes.GetVertexInstanceUVs();
    const uint8 PostLevel = Tile.level + 6;

    const auto Vertex = [&](int32 X, int32 Y, double DropCm) {
        const FVector Up = SCPlanetLattice::PostDirection(Tile.face, PostLevel, Tile.i * Quads + X, Tile.j * Quads + Y);
        const FVector Surface = Up * SeaRadiusCm;
        FVector World = Surface;
        if (DropCm > 0)
        {
            const FVector Outward = FVector::VectorPlaneProject(Surface - Centre, Up).GetSafeNormal();
            World += Outward * OverlapCm - Up * DropCm;
        }
        const FVector3f Normal(Placement.InverseTransformVectorNoScale(Up));
        const FVector3f Tangent = FVector3f::VectorPlaneProject(FVector3f::XAxisVector, Normal).GetSafeNormal();
        const FVertexID Id = Mesh.CreateVertex();
        Positions[Id] = FVector3f(Placement.InverseTransformPositionNoScale(World));
        const FVertexInstanceID Corner = Mesh.CreateVertexInstance(Id);
        Normals[Corner] = Normal;
        Tangents[Corner] = Tangent;
        Signs[Corner] = 1.f;
        // Keep the fractional position precise for ripples and the cell address for continuous packet noise.
        const FVector Phase = (Surface - WaveCell * WaveCellCm) / WaveCellCm;
        UVs.Set(Corner, 0, FVector2f(float(Phase.X), float(Phase.Y)));
        UVs.Set(Corner, 1, FVector2f(float(Phase.Z), float(WaveCell.Z)));
        UVs.Set(Corner, 2, FVector2f(float(WaveCell.X), float(WaveCell.Y)));
        // RG stores signed depth in steps of 1/32 m. Decode before clamping so the depth crosses zero at the shore.
        const int32 HeightMm = Posts[(Y + 1) * UC_PLANET_TILE_SIDE + X + 1].height_mm;
        const int32 Depth = FMath::RoundToInt32(FMath::Clamp((double(SeaMm) - HeightMm) * 0.032, -32768., 32767.)) + 32768;
        Colours[Corner] = FVector4f(FLinearColor(FColor(uint8(Depth >> 8), uint8(Depth), 0, 255)));
        return Corner;
    };

    TArray<FVertexInstanceID> Grid;
    Grid.Reserve(Side * Side);
    for (int32 Y = 0; Y < Side; ++Y)
        for (int32 X = 0; X < Side; ++X)
            Grid.Add(Vertex(X, Y, 0.0));
    for (int32 Y = 0; Y < Quads; ++Y)
        for (int32 X = 0; X < Quads; ++X)
        {
            const int32 A = Y * Side + X;
            Mesh.CreateTriangle(Sea, {Grid[A], Grid[A + Side + 1], Grid[A + 1]});
            Mesh.CreateTriangle(Sea, {Grid[A], Grid[A + Side], Grid[A + Side + 1]});
        }

    TArray<FIntPoint> Edge;
    Edge.Reserve(4 * Quads);
    for (int32 I = 0; I < Quads; ++I) Edge.Add({I, 0});
    for (int32 I = 0; I < Quads; ++I) Edge.Add({Quads, I});
    for (int32 I = Quads; I > 0; --I) Edge.Add({I, Quads});
    for (int32 I = Quads; I > 0; --I) Edge.Add({0, I});
    TArray<FVertexInstanceID> Bottom;
    Bottom.Reserve(Edge.Num());
    for (const FIntPoint& P : Edge) Bottom.Add(Vertex(P.X, P.Y, SkirtCm));
    for (int32 I = 0; I < Edge.Num(); ++I)
    {
        const int32 Next = (I + 1) % Edge.Num();
        const FVertexInstanceID A = Grid[Edge[I].Y * Side + Edge[I].X];
        const FVertexInstanceID B = Grid[Edge[Next].Y * Side + Edge[Next].X];
        Mesh.CreateTriangle(Skirt, {A, B, Bottom[I]});
        Mesh.CreateTriangle(Skirt, {B, Bottom[Next], Bottom[I]});
    }
}

void UCPlanetSea::SetSectionFlags(FSCPlainMeshData& Mesh)
{
    // The flat surface closes the horizon. Only the skirts stay out of shadow maps.
    for (FStaticMeshSection& Section : Mesh.Render->LODResources[0].Sections)
        if (Section.MaterialIndex == SkirtSlot) Section.bCastShadow = false;
}
