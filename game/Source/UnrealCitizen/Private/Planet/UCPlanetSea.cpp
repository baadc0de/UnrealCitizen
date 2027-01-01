#include "Planet/UCPlanetSea.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/SCPlanetSelection.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "SCSeaGpu.h"
#include "SCSeaShore.h"
#include "SCSeaSpectrum.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include <cmath>

namespace
{
constexpr int32 SeaSlot = 1;
constexpr int32 SkirtSlot = 2;
constexpr double WaveCellCm = double(SCSeaSpectrum::MeshCellM) * 100.0;

FVector IntegralWaveCell(const FVector& PositionCm)
{
    const FVector Centre = PositionCm / WaveCellCm;
    return FVector(FMath::FloorToDouble(Centre.X), FMath::FloorToDouble(Centre.Y), FMath::FloorToDouble(Centre.Z));
}
}

UMaterialInstanceDynamic* UCPlanetSea::CreateMaterial(UObject& Owner)
{
    UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_PlanetSea.M_SC_PlanetSea"));
    return Master ? UMaterialInstanceDynamic::Create(Master, &Owner) : nullptr;
}

int32 UCPlanetSea::WaveTierForLevel(uint8 Level, uint8 LeafLevel)
{
    if (Level >= LeafLevel) return 3;
    if (uint32(Level) + 1 >= uint32(LeafLevel)) return 2;
    if (uint32(Level) + 2 >= uint32(LeafLevel)) return 1;
    return 0;
}

void UCPlanetSea::WpoFadeRanges(double RadiusM, uint8 LeafLevel, float (&OutStartM)[WpoBandCount],
                                float (&OutEndM)[WpoBandCount])
{
    for (int32 B = 0; B < WpoBandCount; ++B)
    {
        OutStartM[B] = DefaultFadeStartM[B];
        OutEndM[B] = DefaultFadeEndM[B];
        // Band B runs on tiles with Level >= LeafLevel - (WpoBandCount - 1 - B).
        // Keep its WPO strictly inside that ring (<= 0.85 * K * edge of the outer coarser level) so no LOD border cracks.
        const int32 OuterLevel = int32(LeafLevel) - (WpoBandCount - B);
        if (RadiusM > 0.0 && OuterLevel >= 0)
        {
            const double OuterEdgeM = SCPlanetLattice::NominalEdgeM(RadiusM, uint8(OuterLevel));
            const double SafeEndM = 0.85 * SCPlanetSelection::SplitRatioK * OuterEdgeM;
            if (SafeEndM < double(OutEndM[B]))
            {
                OutEndM[B] = float(FMath::Max(1.0, SafeEndM));
                OutStartM[B] = OutEndM[B] * (DefaultFadeStartM[B] / DefaultFadeEndM[B]);
            }
        }
    }
}

float UCPlanetSea::LeafSpacingM(double RadiusM, uint8 LeafLevel)
{
    return float(SCPlanetLattice::NominalEdgeM(RadiusM, LeafLevel) / (UC_PLANET_TILE_SIDE - 3));
}

void UCPlanetSea::ApplyShoreCoordinates(UStaticMeshComponent& Component, const FUCPlanetTilePlacement& Placement, bool bHasSea)
{
    if (!Placement.bGroundHasShore && !bHasSea) return;

    const FVector PositionCm = Placement.RelativeTransform.GetLocation();
    const FVector Cell = IntegralWaveCell(PositionCm);
    if (!Placement.bGroundHasShore)
    {
        const float WaveCell[] = {float(Cell.X), float(Cell.Y), float(Cell.Z)};
        Component.SetCustomPrimitiveDataFloatArray(GroundShoreCpd + 1, MakeArrayView(WaveCell));
        return;
    }
    const FVector Offset = PositionCm / WaveCellCm - Cell;
    const FVector X = Placement.RelativeTransform.GetUnitAxis(EAxis::X);
    const FVector Y = Placement.RelativeTransform.GetUnitAxis(EAxis::Y);
    // Keep the frame body-relative even when the actor or world origin moves.
    const float Data[] = {1.f, float(Cell.X), float(Cell.Y), float(Cell.Z), float(Offset.X), float(Offset.Y), float(Offset.Z),
                          float(X.X), float(X.Y), float(X.Z), float(Y.X), float(Y.Y), float(Y.Z)};
    Component.SetCustomPrimitiveDataFloatArray(GroundShoreCpd, MakeArrayView(Data));
}

void UCPlanetSea::ApplySpectrum(UMaterialInstanceDynamic& Material, const FSCSeaFrame& Frame, const SCSeaSpectrum::FSeaState& State,
                               uint64 Seed, const FVector& Wind, const FVector& PrevWind,
                               const float (&FadeStartM)[WpoBandCount], const float (&FadeEndM)[WpoBandCount])
{
    Material.SetScalarParameterValue(TEXT("WaveReady"), Frame.Displacement ? 1.f : 0.f);
    Material.SetVectorParameterValue(TEXT("WaveFadeStartM"), FLinearColor(FadeStartM[0], FadeStartM[1], FadeStartM[2]));
    Material.SetVectorParameterValue(TEXT("WaveFadeEndM"), FLinearColor(FadeEndM[0], FadeEndM[1], FadeEndM[2]));
    Material.SetScalarParameterValue(TEXT("WaveUnresolvedSlope"), Frame.Displacement ? State.UnresolvedSlopeVariance : State.TotalSlopeVariance);
    Material.SetScalarParameterValue(TEXT("WaveFoamCover"), Frame.Foam.MeanCover);
    Material.SetScalarParameterValue(TEXT("ShoreCausticSun"), Frame.Caustics.DirectSun);
    Material.SetVectorParameterValue(TEXT("WindDirection"), FLinearColor(float(Wind.X), float(Wind.Y), float(Wind.Z)));
    Material.SetVectorParameterValue(TEXT("WaveBandSlope"), FLinearColor(State.BandSlopeVariance.X, State.BandSlopeVariance.Y, State.BandSlopeVariance.Z));
    if (!Frame.Displacement) return;

    Material.SetVectorParameterValue(TEXT("WaveSeed"), FLinearColor(float(Seed & 65535), float((Seed >> 16) & 65535),
        float((Seed >> 32) & 65535), float(Seed >> 48)));
    Material.SetVectorParameterValue(TEXT("PrevWindDirection"), FLinearColor(float(PrevWind.X), float(PrevWind.Y), float(PrevWind.Z)));
    Material.SetTextureParameterValue(TEXT("WaveDisplacement"), Frame.Displacement);
    Material.SetTextureParameterValue(TEXT("PrevWaveDisplacement"), Frame.PreviousDisplacement);
    Material.SetTextureParameterValue(TEXT("WaveSurface"), Frame.Surface);
    Material.SetTextureParameterValue(TEXT("WaveBreaking"), Frame.Breaking);
    if (Frame.Caustics.Texture)
    {
        const auto& Caustics = Frame.Caustics;
        Material.SetTextureParameterValue(TEXT("ShoreCaustics"), Caustics.Texture);
        Material.SetVectorParameterValue(TEXT("ShoreCausticCell"), FLinearColor(FVector(Caustics.Cell)));
        Material.SetVectorParameterValue(TEXT("ShoreCausticOffset"), FLinearColor(Caustics.Offset));
        Material.SetVectorParameterValue(TEXT("ShoreCausticX"), FLinearColor(Caustics.AxisX));
        Material.SetVectorParameterValue(TEXT("ShoreCausticY"), FLinearColor(Caustics.AxisY));
        Material.SetVectorParameterValue(TEXT("ShoreCausticPhases"),
            FLinearColor(Caustics.Phases.X, Caustics.Phases.Y, Caustics.Phases.Z, Caustics.Phases.W));
    }
    if (Frame.Foam.Texture)
    {
        const auto& Foam = Frame.Foam;
        Material.SetTextureParameterValue(TEXT("WaveFoamMap"), Foam.Texture);
        Material.SetVectorParameterValue(TEXT("WaveFoamAnchor"), FLinearColor(FVector(Foam.AnchorCell)));
        Material.SetVectorParameterValue(TEXT("WaveFoamOffset"), FLinearColor(Foam.AnchorOffset));
        Material.SetVectorParameterValue(TEXT("WaveFoamAlong"), FLinearColor(Foam.Along));
        Material.SetVectorParameterValue(TEXT("WaveFoamAcross"), FLinearColor(Foam.Across));
        Material.SetVectorParameterValue(TEXT("WaveFoamOrigins"), FLinearColor(Foam.Origins));
        Material.SetScalarParameterValue(TEXT("WaveFoamDrift"), Foam.DriftM);
    }
}

FVector UCPlanetSea::EvaluateWave(const FVector& BodyPositionM, float DepthM, float CameraDistanceM, int32 WpoTier,
                                 uint64 Seed, uint64 Tick, const FVector& Wind, float WindSpeedMps,
                                 const float (&FadeStartM)[WpoBandCount], const float (&FadeEndM)[WpoBandCount],
                                 const FVector& ShoreGradient, float ShoreExposure, float LeafPostM)
{
    using namespace SCSeaSpectrum;
    if (DepthM < -SCSeaShore::RunupLimitM || WpoTier <= 0) return FVector::ZeroVector;

    const FVector Grid = BodyPositionM / MeshCellM;
    const FIntVector Origin(FMath::FloorToInt(Grid.X), FMath::FloorToInt(Grid.Y), FMath::FloorToInt(Grid.Z));
    const FCellBlend Blend = CellBlend(Origin, FVector3f(Grid - FVector(Origin.X, Origin.Y, Origin.Z)));
    const FSeaState State(WindSpeedMps);
    const double ExposedSwell = SCSeaShore::ExposedSwell(DepthM, ShoreExposure);
    const float ShoreDrive = SCSeaShore::Drive(ShoreExposure);
    const FVector Up = BodyPositionM.GetSafeNormal();
    const float Slope = float(ShoreGradient.Size());
    const FVector Refraction = -ShoreGradient.GetSafeNormal() * (SCSeaShore::PhaseShift(DepthM, Slope) * ShoreDrive);
    FVector ChopM = FVector::ZeroVector;
    double HeightM = 0.0;
    for (const FCell& Cell : Blend.Cells)
    {
        if (Cell.Weight <= 0.0 || DepthM <= 0.f || State.Energy <= 0.f) continue;
        const FVector PatchUp = FVector(Cell.Index.X, Cell.Index.Y, Cell.Index.Z).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Up);
        const FVector Along = PatchWind(PatchUp, Wind);
        const FVector Across = FVector::CrossProduct(PatchUp, Along);
        const FVector2d Local(FVector::DotProduct(Cell.RelativeM + Refraction, Along),
                              FVector::DotProduct(Cell.RelativeM + Refraction, Across));
        for (int32 Cascade = 0; Cascade < WpoTier && Cascade < WpoBandCount; ++Cascade)
        {
            const double Fade = 1.0 - FMath::SmoothStep(FadeStartM[Cascade], FadeEndM[Cascade], CameraDistanceM);
            if (Fade <= 0.0) continue;
            const double Scale = Cell.Weight * Fade * ExposedSwell * SCSeaShore::WaveAmplitude(DepthM, ShallowDepthM[Cascade]);
            const FVector2d UV = Local / LengthM[Cascade] + PatchOffset(Cell.Index, Seed, Cascade);
            const FVector Wave = SampleDisplacement(State, Seed, Cascade, UV, Tick, true);
            HeightM += Wave.Z * Scale;
            if (Cascade < 2) ChopM += (Along * Wave.X + Across * Wave.Y) * Scale;
        }
    }

    const double DepthCap = ShallowDepthCapRatio * FMath::Max(0.f, DepthM);
    const double Damp = DepthCap / FMath::Sqrt(DepthCap * DepthCap + HeightM * HeightM + 1e-6);
    HeightM *= Damp * FMath::Lerp(0.32f, 1.f, FMath::SmoothStep(2.0f, 5.0f, DepthM));
    if (DepthM < 4.f && Slope > 0.002f)
    {
        const float PostM = SCSeaShore::PostSpacing(LeafPostM,
            FMath::SmoothStep(FadeStartM[2], FadeEndM[2], CameraDistanceM),
            FMath::SmoothStep(FadeStartM[1], FadeEndM[1], CameraDistanceM));
        HeightM += (1.0 - FMath::SmoothStep(FadeStartM[0], FadeEndM[0], CameraDistanceM))
            * SCSeaShore::Elevation(BodyPositionM, DepthM, Slope, WindSpeedMps * ShoreDrive,
                                    State.SignificantHeightM * ShoreDrive,
                                    float(Tick % PeriodTicks) / 60.f, PostM, 1.f - FMath::SmoothStep(70.f, 170.f, CameraDistanceM));
    }
    const FVector Choppy = FVector::VectorPlaneProject(ChopM, Up) * (Damp * SCSeaShore::Horizontal(DepthM));
    return (Up * HeightM + Choppy).GetClampedToMaxSize(MaxWpoDisplacementCm * 0.01);
}

void UCPlanetSea::DescribeShore(TConstArrayView<UcPlanetPost> Posts, int32 SeaMm, TArray<FVector2f>& Shore)
{
    constexpr int32 Stride = UC_PLANET_TILE_SIDE;
    Shore.SetNumZeroed(Stride * Stride);
    const auto Span = [](const UcPlanetPost& A, const UcPlanetPost& B)
    {
        const FVector3d Delta = FVector3d(A.position_mm[0], A.position_mm[1], A.position_mm[2])
            - FVector3d(B.position_mm[0], B.position_mm[1], B.position_mm[2]);
        const double Rise = double(A.height_mm) - B.height_mm;
        return FVector2d(Rise, FMath::Sqrt(FMath::Max(1.0, Delta.SizeSquared() - Rise * Rise)));
    };
    for (int32 Y = 1; Y < Stride - 1; ++Y)
        for (int32 X = 1; X < Stride - 1; ++X)
        {
            const int32 P = Y * Stride + X;
            const FVector2d Dx = Span(Posts[P + 1], Posts[P - 1]);
            const FVector2d Dy = Span(Posts[P + Stride], Posts[P - Stride]);
            const float Slope = IsIce(Posts[P]) ? 0.f
                : float(FMath::Min(2.0, FVector2d(Dx.X / Dx.Y, Dy.X / Dy.Y).Size()));
            Shore[P] = FVector2f(float((double(SeaMm) - Posts[P].height_mm) * 0.001), Slope);
        }
}

void UCPlanetSea::Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
                        const FTransform& Placement, FSCDerivedMesh& Out, TConstArrayView<FVector2f> Shore)
{
    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    constexpr int32 Side = Quads + 1;
    // Keep an exactly level beach out of the depth tie. The mesh remains inside the requested sea sphere.
    const double SeaRadiusCm = RadiusM * 100.0 + SeaMm * 0.1 - SurfaceBiasCm;
    const double EdgeStepCm = SCPlanetLattice::NominalEdgeM(RadiusM, Tile.level) * 100.0 / Quads;
    // Drop below the coarser chord, then overlap the neighbour to cover raster precision gaps.
    const double SkirtCm = EdgeStepCm * EdgeStepCm / SeaRadiusCm + 2.0;
    const double OverlapCm = FMath::Max(2.0, EdgeStepCm * 0.04);
    const FVector Centre = Placement.GetLocation();
    const FVector WaveCell = IntegralWaveCell(Centre);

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
    auto UVs = Attributes.GetVertexInstanceUVs();
    UVs.SetNumChannels(FMath::Max(4, UVs.GetNumChannels()));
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
    Out.NoShadowSlots.Add(SeaSlot);
    Out.NoShadowSlots.Add(SkirtSlot);
    // The flat ray-tracing proxy would intersect displaced troughs.
    Out.NoRayTracingSlots.Add(SeaSlot);
    Out.NoRayTracingSlots.Add(SkirtSlot);
    auto Positions = Attributes.GetVertexPositions();
    auto Normals = Attributes.GetVertexInstanceNormals();
    auto Tangents = Attributes.GetVertexInstanceTangents();
    auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    auto Colours = Attributes.GetVertexInstanceColors();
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
        const int32 PostIndex = (Y + 1) * UC_PLANET_TILE_SIDE + X + 1;
        const FVector3f Tangent = FVector3f::VectorPlaneProject(FVector3f::XAxisVector, Normal).GetSafeNormal();
        FVector2f ShoreGradient = FVector2f::ZeroVector;
        if (!Shore.IsEmpty() && Shore[PostIndex].Y > 0.f)
        {
            const auto Place = [&](int32 I)
            {
                const auto& P = Posts[I].position_mm;
                return FVector3f(P[0], P[1], P[2]);
            };
            const FVector3f TerrainNormal = FVector3f::CrossProduct(Place(PostIndex + 1) - Place(PostIndex - 1),
                Place(PostIndex + UC_PLANET_TILE_SIDE) - Place(PostIndex - UC_PLANET_TILE_SIDE));
            const FVector3f Downhill = FVector3f::VectorPlaneProject(TerrainNormal, Normal).GetSafeNormal();
            const FVector3f Across = FVector3f::CrossProduct(Normal, Tangent);
            ShoreGradient = FVector2f(Downhill | Tangent, Downhill | Across) * Shore[PostIndex].Y;
        }
        const FVertexID Id = Mesh.CreateVertex();
        Positions[Id] = FVector3f(Placement.InverseTransformPositionNoScale(World));
        const FVertexInstanceID Corner = Mesh.CreateVertexInstance(Id);
        Normals[Corner] = Normal;
        Tangents[Corner] = Tangent;
        Signs[Corner] = 1.f;
        // Keep the local offset precise across tiles at planetary distances.
        const FVector Phase = (Surface - WaveCell * WaveCellCm) / WaveCellCm;
        UVs.Set(Corner, 0, FVector2f(float(Phase.X), float(Phase.Y)));
        // The primitive supplies the integral cell. The vertex supplies only the local offset.
        UVs.Set(Corner, 2, ShoreGradient);
        const UcPlanetPost& Post = Posts[PostIndex];
        const float Depth = Shore.IsEmpty()
            ? float(FMath::Clamp((double(SeaMm) - Post.height_mm) * 0.001, -1024.0, 1024.0))
            : Shore[PostIndex].X;
        UVs.Set(Corner, 1, FVector2f(float(Phase.Z), Depth));
        // Extend the lead mask under the ice so it reaches the visible rim.
        UVs.Set(Corner, 3, FVector2f(IsIce(Post) || Post.reserved[1] != 0 ? 1.f : 0.f, 0.f));
        Colours[Corner] = FVector4f(FLinearColor(FColor(Post.record[0], Post.record[1], Post.record[2], Post.record[3])));
        return Corner;
    };

    TArray<FVertexInstanceID> Grid;
    Grid.Reserve(Side * Side);
    for (int32 Y = 0; Y < Side; ++Y)
        for (int32 X = 0; X < Side; ++X)
            Grid.Add(Vertex(X, Y, 0.0));
    const auto Frozen = [&](int32 X, int32 Y) {
        return IsIce(Posts[(Y + 1) * UC_PLANET_TILE_SIDE + X + 1]);
    };
    for (int32 Y = 0; Y < Quads; ++Y)
        for (int32 X = 0; X < Quads; ++X)
        {
            const int32 A = Y * Side + X;
            if (!Frozen(X, Y) || !Frozen(X + 1, Y + 1) || !Frozen(X + 1, Y))
                Mesh.CreateTriangle(Sea, {Grid[A], Grid[A + Side + 1], Grid[A + 1]});
            if (!Frozen(X, Y) || !Frozen(X, Y + 1) || !Frozen(X + 1, Y + 1))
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
        if (Frozen(Edge[I].X, Edge[I].Y) && Frozen(Edge[Next].X, Edge[Next].Y)) continue;
        const FVertexInstanceID A = Grid[Edge[I].Y * Side + Edge[I].X];
        const FVertexInstanceID B = Grid[Edge[Next].Y * Side + Edge[Next].X];
        Mesh.CreateTriangle(Skirt, {A, B, Bottom[I]});
        Mesh.CreateTriangle(Skirt, {B, Bottom[Next], Bottom[I]});
    }
}
