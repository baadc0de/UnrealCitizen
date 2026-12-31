// Trace the atlas once, then clip its silhouette to each distinct UV triangle.
#include "SCLeafOutline.h"
#include "Algo/Sort.h"
#include "CompGeom/Delaunay2.h"
#include "CompGeom/PolygonTriangulation.h"
#include "Curve/PolygonIntersectionUtils.h"
#include "Curve/PolygonOffsetUtils.h"
#include "Misc/ScopeLock.h"
#include "StaticMeshAttributes.h"

namespace
{
using namespace UE::Geometry;

int32 Wrap(int32 I, int32 Period)
{
    const int32 Remainder = I % Period;
    return Remainder < 0 ? Remainder + Period : Remainder;
}

double Sample(const FSCCoverage& Cover, const FVector2d& UV)
{
    const double X = (UV.X - FMath::FloorToDouble(UV.X)) * Cover.Width - 0.5;
    const double Y = (UV.Y - FMath::FloorToDouble(UV.Y)) * Cover.Height - 0.5;
    const int32 I = FMath::FloorToInt(X), J = FMath::FloorToInt(Y);
    auto At = [&](int32 A, int32 B) { return double(Cover.Alpha[Wrap(B, Cover.Height) * Cover.Width + Wrap(A, Cover.Width)]); };
    return FMath::Lerp(FMath::Lerp(At(I, J), At(I + 1, J), X - I),
                       FMath::Lerp(At(I, J + 1), At(I + 1, J + 1), X - I), Y - J);
}

struct FContourLink
{
    FIntPoint Next;
    FVector2d Position;
};

TArray<FPolygon2d> Trace(const FSCCoverage& Cover, FIntPoint Tiles, FVector2d Scale, uint8 Limit, double Error)
{
    // Pad past the clip rectangle so the transparent border only closes curves and cannot move an atlas seam.
    const FIntPoint Pad(FMath::CeilToInt((Error + 2) / Scale.X), FMath::CeilToInt((Error + 2) / Scale.Y));
    const FIntPoint End(Cover.Width * Tiles.X + Pad.X, Cover.Height * Tiles.Y + Pad.Y);
    const double Threshold = double(Limit) - 0.01; // A sample exactly at the limit is inside.
    TArray<double> Low, High;
    auto Row = [&](int32 Y, TArray<double>& Out) {
        Out.Init(-256.0, End.X + Pad.X + 2);
        if (Y < -Pad.Y || Y >= End.Y) return;
        const uint8* Alpha = Cover.Alpha.GetData() + Wrap(Y, Cover.Height) * Cover.Width;
        for (int32 X = -Pad.X; X < End.X; ++X)
            Out[X + Pad.X + 1] = Alpha[Wrap(X, Cover.Width)] - Threshold;
    };
    TMap<FIntPoint, FContourLink> Links;
    TArray<FIntPoint> Starts;
    Row(-Pad.Y - 1, Low);
    for (int32 Y = -Pad.Y - 1; Y < End.Y; ++Y)
    {
        Row(Y + 1, High);
        for (int32 X = -Pad.X - 1; X < End.X; ++X)
        {
            const int32 I = X + Pad.X + 1;
            const double A[] = {Low[I], Low[I + 1], High[I + 1], High[I]};
            const int32 Mask = (A[0] > 0) | ((A[1] > 0) << 1) | ((A[2] > 0) << 2) | ((A[3] > 0) << 3);
            if (Mask == 0 || Mask == 15) continue;

            const FIntPoint Keys[] = {{2*X+1, 2*Y}, {2*X+2, 2*Y+1}, {2*X+1, 2*Y+2}, {2*X, 2*Y+1}};
            const FVector2d Corners[] = {{X + 0.5, Y + 0.5}, {X + 1.5, Y + 0.5}, {X + 1.5, Y + 1.5}, {X + 0.5, Y + 1.5}};
            for (int32 E = 0; E < 4; ++E)
            {
                const int32 Next = (E + 1) % 4;
                if (A[E] < 0 || A[Next] > 0) continue;
                // At a saddle, use the cell centre to pick which corners connect.
                const bool bSeparate = (Mask == 5 || Mask == 10) && A[0] + A[1] + A[2] + A[3] < 0;
                int32 To = (E + (bSeparate ? 3 : 1)) % 4;
                while (A[To] > 0 || A[(To + 1) % 4] < 0) To = (To + 1) % 4;
                const FVector2d P = FMath::Lerp(Corners[E], Corners[Next], A[E] / (A[E] - A[Next]));
                Starts.Add(Keys[E]);
                Links.Add(Keys[E], {Keys[To], P * Scale});
            }
        }
        Swap(Low, High);
    }

    TArray<FPolygon2d> Loops;
    for (const FIntPoint Start : Starts)
    {
        if (!Links.Contains(Start)) continue;
        TArray<FVector2d> Points;
        FIntPoint At = Start;
        do
        {
            FContourLink Link;
            if (!Links.RemoveAndCopyValue(At, Link)) return {};
            Points.Add(Link.Position);
            At = Link.Next;
        }
        while (At != Start);
        Loops.Emplace(MoveTemp(Points));
    }
    return Loops;
}

// Check both directions. Each tested interval is shorter than half the margin left for sampling the segment.
bool LoopNear(const FPolygon2d& A, const FPolygon2d& B, double Error)
{
    const auto& AV = A.GetVertices();
    const auto& BV = B.GetVertices();
    const double SegmentStep = Error * 0.5;
    const double Distance2 = FMath::Square(Error - SegmentStep * 0.5);
    int32 Near = 0;
    for (int32 I = 0; I < AV.Num(); ++I)
    {
        const FVector2d Start = AV[I], End = AV[(I + 1) % AV.Num()];
        const int32 Steps = FMath::Max(1, FMath::CeilToInt((End - Start).Length() / SegmentStep));
        for (int32 J = 0; J < Steps; ++J)
        {
            const FVector2d Point = FMath::Lerp(Start, End, double(J) / Steps);
            bool bClose = false;
            for (int32 K = 0; K < BV.Num(); ++K)
            {
                const int32 Edge = (Near + K) % BV.Num();
                const FVector2d P = BV[Edge], Delta = BV[(Edge + 1) % BV.Num()] - P;
                const double T = FMath::Clamp(FVector2d::DotProduct(Point - P, Delta) / Delta.SquaredLength(), 0.0, 1.0);
                if ((Point - (P + Delta * T)).SquaredLength() <= Distance2)
                {
                    Near = Edge;
                    bClose = true;
                    break;
                }
            }
            if (!bClose) return false;
        }
    }
    return true;
}

bool SameOutline(const TArray<FPolygon2d>& Fine, const TArray<FPolygon2d>& Coarse, double Error)
{
    if (Fine.Num() != Coarse.Num()) return false;
    TBitArray<> Matched(false, Coarse.Num());
    for (const FPolygon2d& Loop : Fine)
    {
        const FAxisAlignedBox2d Bounds = Loop.Bounds();
        int32 Candidate = INDEX_NONE;
        for (int32 I = 0; I < Coarse.Num(); ++I)
        {
            const auto Other = Coarse[I].Bounds();
            if (!Matched[I] && Loop.IsClockwise() == Coarse[I].IsClockwise() &&
                Bounds.Min.Equals(Other.Min, Error) && Bounds.Max.Equals(Other.Max, Error) &&
                LoopNear(Loop, Coarse[I], Error) && LoopNear(Coarse[I], Loop, Error))
            {
                Candidate = I;
                break;
            }
        }
        if (Candidate == INDEX_NONE) return false;
        Matched[Candidate] = true;
    }
    return true;
}

struct FAtlas
{
    struct FRegions
    {
        TArray<FGeneralPolygon2d> Polygons;
        TArray<FAxisAlignedBox2d> Bounds;

        void SetBounds()
        {
            for (const auto& Polygon : Polygons) Bounds.Add(Polygon.GetOuter().Bounds());
        }
    };
    FRegions Outline, Reference;
    TArray<FRegions> Partitions;

    static FPolygon2d Reduced(const FPolygon2d& Loop, double Error)
    {
        FPolygon2d Simplified = Loop;
        Simplified.Simplify(0.0, Error);
        if (Simplified.IsClockwise() == Loop.IsClockwise() && FMath::Abs(Simplified.SignedArea()) > UE_DOUBLE_SMALL_NUMBER)
            return Simplified;
        return Loop;
    }

    static FGeneralPolygon2d Reduced(const FGeneralPolygon2d& Polygon, double Error)
    {
        FGeneralPolygon2d Simplified(Reduced(Polygon.GetOuter(), Error));
        for (const auto& Hole : Polygon.GetHoles()) Simplified.AddHole(Reduced(Hole, Error), false, false);
        return Simplified;
    }

    FAtlas() = default;

    FAtlas(const FSCCoverage& Cover, const FSCCoverage* Coarser, FIntPoint Tiles, uint8 Limit, double Error,
        bool bKeepSmallHoles = false)
    {
        TArray<FPolygon2d> Loops = Trace(Cover, Tiles, FVector2d(1, 1), Limit, Error);
        double Simplify = Error;
        if (Coarser && !Coarser->Alpha.IsEmpty() && Error >= 0.25 && !Loops.IsEmpty())
        {
            const FVector2d Scale(double(Cover.Width) / Coarser->Width, double(Cover.Height) / Coarser->Height);
            TArray<FPolygon2d> Coarse = Trace(*Coarser, Tiles, Scale, Limit, Error);
            if (SameOutline(Loops, Coarse, Error * 0.5))
            {
                Loops = MoveTemp(Coarse);
                Simplify *= 0.5;
            }
        }

        TArray<int32> OuterIndices, Parents;
        TArray<FAxisAlignedBox2d> RawBounds;
        TArray<double> OuterAreas;
        Parents.Init(INDEX_NONE, Loops.Num());
        for (int32 I = 0; I < Loops.Num(); ++I)
            if (!Loops[I].IsClockwise())
            {
                OuterIndices.Add(I);
                RawBounds.Add(Loops[I].Bounds());
                OuterAreas.Add(Loops[I].SignedArea());
            }
        for (int32 I = 0; I < Loops.Num(); ++I)
        {
            if (!Loops[I].IsClockwise() || (!bKeepSmallHoles && FMath::Abs(Loops[I].SignedArea()) <= 9.0)) continue;
            double Smallest = TNumericLimits<double>::Max();
            for (int32 J = 0; J < OuterIndices.Num(); ++J)
            {
                const FPolygon2d& Outer = Loops[OuterIndices[J]];
                const FVector2d Point = Loops[I].GetVertices()[0];
                if (OuterAreas[J] < Smallest && RawBounds[J].Contains(Point) && Outer.Contains(Point))
                {
                    Parents[I] = J;
                    Smallest = OuterAreas[J];
                }
            }
        }
        for (const int32 Index : OuterIndices)
            Outline.Polygons.Emplace(MoveTemp(Loops[Index]));
        for (int32 I = 0; I < Loops.Num(); ++I)
            if (Parents[I] != INDEX_NONE)
                Outline.Polygons[Parents[I]].AddHole(MoveTemp(Loops[I]), false, false);

        // Closing joins nearby leaves and fills gaps. Added coverage is within the offset radius of the mask.
        // Split the remaining error across simplification before and after the offsets.
        if (Simplify >= 2.0 && !Outline.Polygons.IsEmpty())
        {
            TArray<FGeneralPolygon2d> Input, Union, Closed;
            const double Radius = Simplify * 0.5;
            const double Before = Simplify * 0.25;
            for (const auto& Polygon : Outline.Polygons) Input.Add(Reduced(Polygon, Before));
            if (PolygonsUnion(Input, Union, false) &&
                PolygonsOffsets(Radius, -Radius, Union, Closed, false, 2.0,
                    EPolygonOffsetJoinType::Round, EPolygonOffsetEndType::Polygon, 2.0) &&
                !Closed.IsEmpty())
            {
                Reference.Polygons = MoveTemp(Outline.Polygons);
                Reference.SetBounds();
                Outline.Polygons = MoveTemp(Closed);
                Simplify -= Radius + Before;
            }
        }
        for (FGeneralPolygon2d& Polygon : Outline.Polygons)
            Polygon = Reduced(Polygon, Simplify);
        Outline.SetBounds();
    }
};

struct FUVTriangle
{
    FVector2d UV[3];
    bool operator==(const FUVTriangle& Other) const
    {
        return UV[0] == Other.UV[0] && UV[1] == Other.UV[1] && UV[2] == Other.UV[2];
    }
    friend uint32 GetTypeHash(const FUVTriangle& Key)
    {
        return HashCombine(GetTypeHash(Key.UV[0]), HashCombine(GetTypeHash(Key.UV[1]), GetTypeHash(Key.UV[2])));
    }
    double SignedArea2() const { return FVector2d::CrossProduct(UV[1] - UV[0], UV[2] - UV[0]); }
};

TOptional<bool> UniformCoverage(const FSCCoverage& Coverage, const FUVTriangle& Shape, uint8 Limit)
{
    const FVector2d* UV = Shape.UV;
    const int32 MinX = FMath::FloorToInt(FMath::Min3(UV[0].X, UV[1].X, UV[2].X) - 0.5);
    const int32 MinY = FMath::FloorToInt(FMath::Min3(UV[0].Y, UV[1].Y, UV[2].Y) - 0.5);
    const int32 MaxX = FMath::CeilToInt(FMath::Max3(UV[0].X, UV[1].X, UV[2].X) - 0.5);
    const int32 MaxY = FMath::CeilToInt(FMath::Max3(UV[0].Y, UV[1].Y, UV[2].Y) - 0.5);
    const bool bOpaque = Coverage.Alpha[Wrap(MinY, Coverage.Height) * Coverage.Width + Wrap(MinX, Coverage.Width)] >= Limit;
    for (int32 Y = MinY; Y <= MaxY; ++Y)
    {
        const uint8* Row = Coverage.Alpha.GetData() + Wrap(Y, Coverage.Height) * Coverage.Width;
        for (int32 X = MinX; X <= MaxX; ++X)
            if ((Row[Wrap(X, Coverage.Width)] >= Limit) != bOpaque) return {};
    }
    return bOpaque;
}

struct FPatch
{
    TArray<FVector2d> Points;
    TArray<FIndex3i> Triangles;
    TArray<int32> Labels;
    bool bKeep = false;
};

bool Clip(const FUVTriangle& Shape, const FAtlas& Atlas, FPatch& Patch)
{
    TArray<FVector2d> Corners{Shape.UV[0], Shape.UV[1], Shape.UV[2]};
    if (Shape.SignedArea2() < 0) Swap(Corners[1], Corners[2]);
    const FGeneralPolygon2d Triangle{FPolygon2d(MoveTemp(Corners))};
    const auto Bounds = Triangle.GetOuter().Bounds();
    TArray<FGeneralPolygon2d> Pieces;
    auto Intersect = [&](const FAtlas::FRegions& Regions) {
        TArray<FGeneralPolygon2d> Nearby;
        for (int32 I = 0; I < Regions.Polygons.Num(); ++I)
            if (Regions.Bounds[I].Intersects(Bounds))
                Nearby.Add(Regions.Polygons[I]);
        Pieces.Reset();
        return Nearby.IsEmpty() || PolygonsIntersection(Nearby, MakeArrayView(&Triangle, 1), Pieces);
    };
    auto Emit = [&](int32 Label) {
        for (const FGeneralPolygon2d& Piece : Pieces)
        {
            if (Piece.SignedArea() <= UE_DOUBLE_SMALL_NUMBER) continue;
            TArray<FIndex3i> Triangles;
            TArray<FVector2d> Points;
            if (Piece.GetHoles().IsEmpty())
            {
                Points = Piece.GetOuter().GetVertices();
                PolygonTriangulation::TriangulateSimplePolygon(Points, Triangles);
            }
            else
            {
                FDelaunay2 Delaunay;
                if (!Delaunay.Triangulate(Piece, &Triangles, &Points)) return false;
            }
            const int32 Base = Patch.Points.Num();
            for (auto T : Triangles)
            {
                const double Area = FVector2d::CrossProduct(Points[T.B] - Points[T.A], Points[T.C] - Points[T.A]);
                if (FMath::Abs(Area) <= UE_DOUBLE_SMALL_NUMBER) continue;
                if (Area * Shape.SignedArea2() < 0) Swap(T.B, T.C);
                Patch.Triangles.Emplace(Base + T.A, Base + T.B, Base + T.C);
                if (Label != INDEX_NONE) Patch.Labels.Add(Label);
            }
            Patch.Points.Append(MoveTemp(Points));
        }
        return true;
    };
    if (!Atlas.Partitions.IsEmpty())
    {
        for (int32 Label = 0; Label < Atlas.Partitions.Num(); ++Label)
            if (!Intersect(Atlas.Partitions[Label]) || !Emit(Label)) return false;
        return true;
    }

    auto Entire = [&] {
        return Pieces.Num() == 1 && Pieces[0].GetHoles().IsEmpty() && Pieces[0].GetOuter().VertexCount() == 3 &&
            FMath::IsNearlyEqual(Pieces[0].SignedArea(), Triangle.SignedArea(), Triangle.SignedArea() * 1e-8);
    };
    if (!Atlas.Reference.Polygons.IsEmpty())
    {
        if (!Intersect(Atlas.Reference)) return false;
        if (Pieces.IsEmpty() || Entire())
        {
            Patch.bKeep = !Pieces.IsEmpty();
            return true;
        }
    }
    if (!Intersect(Atlas.Outline)) return false;
    if (Entire())
    {
        Patch.bKeep = true;
        return true;
    }

    return Emit(INDEX_NONE);
}

struct FFace
{
    FTriangleID Triangle;
    FVertexInstanceID Corners[3];
    FUVTriangle Shape;
    int32 Patch;
    bool bReverse;
};

struct FEdgePoint
{
    FVertexID Low, High;
    int32 Along;
    int32 Label = INDEX_NONE;
    bool operator==(const FEdgePoint&) const = default;
    friend uint32 GetTypeHash(const FEdgePoint& P)
    {
        return HashCombine(GetTypeHash(P.Label), HashCombine(GetTypeHash(P.Low), HashCombine(GetTypeHash(P.High), GetTypeHash(P.Along))));
    }
};

int32 CutSlot(FMeshDescription& Mesh, int32 Slot, const FSCCoverage& Coverage, uint8 Limit, double Error,
    TFunctionRef<TSharedPtr<const FAtlas>(FIntPoint)> MakeAtlas, TMap<FTriangleID, int32>* TriangleNodes,
    TMap<FTriangleID, int32>* TriangleLabels = nullptr)
{
    const FPolygonGroupID Group(Slot);
    if (!Mesh.IsPolygonGroupValid(Group) || Coverage.Width <= 0 || Coverage.Height <= 0 ||
        Coverage.Alpha.Num() != int64(Coverage.Width) * Coverage.Height || !FMath::IsFinite(Error) || Error < 0 ||
        Error > SCLeafOutline::MaxErrorTexels)
        return INDEX_NONE;

    FStaticMeshAttributes Attr(Mesh);
    const auto UVs = Attr.GetVertexInstanceUVs();
    if (UVs.GetNumChannels() == 0) return INDEX_NONE;
    const auto SourceTriangles = Mesh.GetPolygonGroupTriangles(Group);
    const int32 OriginalCount = SourceTriangles.Num();
    if (!OriginalCount || Limit == 0) return OriginalCount;
    const bool bOpaque = !Coverage.Alpha.ContainsByPredicate([&](uint8 A) { return A < Limit; });
    if (bOpaque && !TriangleLabels) return OriginalCount;
    const bool bEmpty = !Coverage.Alpha.ContainsByPredicate([&](uint8 A) { return A >= Limit; });
    const FVector2d Dimensions(Coverage.Width, Coverage.Height);

    TMap<FIntPoint, TSharedPtr<const FAtlas>> Atlases;
    TMap<FUVTriangle, int32> PatchIndices;
    TArray<FPatch> Patches;
    TArray<FFace> Faces;
    for (const FTriangleID Triangle : SourceTriangles)
    {
        const auto Instances = Mesh.GetTriangleVertexInstances(Triangle);
        if (bEmpty)
        {
            if (Patches.IsEmpty()) Patches.AddDefaulted();
            Faces.Add({Triangle, {}, {}, 0, false});
            continue;
        }
        FVector2d Input[3] = {FVector2d(UVs.Get(Instances[0], 0)), FVector2d(UVs.Get(Instances[1], 0)), FVector2d(UVs.Get(Instances[2], 0))};
        if (Input[0].ContainsNaN() || Input[1].ContainsNaN() || Input[2].ContainsNaN()) return INDEX_NONE;
        const double X = FMath::FloorToDouble(FMath::Min3(Input[0].X, Input[1].X, Input[2].X));
        const double Y = FMath::FloorToDouble(FMath::Min3(Input[0].Y, Input[1].Y, Input[2].Y));
        const FVector2d Origin(X, Y);
        int32 Order[] = {0, 1, 2};
        Algo::Sort(Order, [&](int32 A, int32 B) {
            return Input[A].X < Input[B].X || (Input[A].X == Input[B].X && Input[A].Y < Input[B].Y);
        });
        FUVTriangle Shape{{(Input[Order[0]] - Origin) * Dimensions, (Input[Order[1]] - Origin) * Dimensions,
                          (Input[Order[2]] - Origin) * Dimensions}};
        const bool bPoint = Shape.UV[0] == Shape.UV[2];
        if (!bPoint && FMath::Abs(Shape.SignedArea2()) <= UE_DOUBLE_SMALL_NUMBER)
        {
            // A card can map to a line in the atlas. Give the clipping domain a subtexel width for barycentrics.
            // Output UVs still come from the original corners.
            const FVector2d Along = Shape.UV[2] - Shape.UV[0];
            Shape.UV[1] += FVector2d(-Along.Y, Along.X) * (1e-4 / Along.Length());
        }
        const bool bReverse = (Order[1] + 1) % 3 != Order[2];
        int32* Found = PatchIndices.Find(Shape);
        if (!Found)
        {
            const int32 Index = Patches.Num();
            FPatch& Patch = Patches.AddDefaulted_GetRef();
            if (bPoint)
            {
                Patch.bKeep = Sample(Coverage, Input[0]) >= double(Limit) - 0.01;
            }
            else
            {
                const double U = FMath::Max3(Shape.UV[0].X, Shape.UV[1].X, Shape.UV[2].X) / Dimensions.X;
                const double V = FMath::Max3(Shape.UV[0].Y, Shape.UV[1].Y, Shape.UV[2].Y) / Dimensions.Y;
                // Bound the raster for tiled UVs. Keep the masked material for a larger repeat domain.
                if (U > 2 || V > 2) return INDEX_NONE;
                if (const TOptional<bool> Uniform = TriangleLabels ? TOptional<bool>{} : UniformCoverage(Coverage, Shape, Limit); Uniform.IsSet())
                    Patch.bKeep = Uniform.GetValue();
                else
                {
                    const FIntPoint Tiles(FMath::Max(1, FMath::CeilToInt(U)), FMath::Max(1, FMath::CeilToInt(V)));
                    auto& Atlas = Atlases.FindOrAdd(Tiles);
                    if (!Atlas) Atlas = MakeAtlas(Tiles);
                    if (!Clip(Shape, *Atlas, Patch)) return INDEX_NONE;
                }
            }
            Found = &PatchIndices.Add(Shape, Index);
        }
        if (!Patches[*Found].bKeep)
            Faces.Add({Triangle, {Instances[Order[0]], Instances[Order[1]], Instances[Order[2]]}, Shape, *Found, bReverse});
    }
    if (Faces.IsEmpty()) return OriginalCount;

    int64 AddedTriangles = 0;
    for (const FFace& Face : Faces) AddedTriangles += Patches[Face.Patch].Triangles.Num();
    if (AddedTriangles > MAX_int32 / 3 - Mesh.Triangles().Num()) return INDEX_NONE;
    Mesh.ReserveNewTriangles(int32(AddedTriangles));
    Mesh.ReserveNewPolygons(int32(AddedTriangles));
    if (TriangleNodes) TriangleNodes->Reserve(TriangleNodes->Num() + int32(AddedTriangles));

    auto Positions = Attr.GetVertexPositions();
    auto Normals = Attr.GetVertexInstanceNormals();
    auto Tangents = Attr.GetVertexInstanceTangents();
    auto Signs = Attr.GetVertexInstanceBinormalSigns();
    auto Colors = Attr.GetVertexInstanceColors();
    TMap<FEdgePoint, FVertexID> EdgeVertices;
    TArray<FVertexID> OrphanedVertices;
    int32 Count = OriginalCount - Faces.Num();
    // The slot has already been read. Let the group index rebuild once after all its triangles have changed.
    Mesh.SuspendPolygonGroupIndexing();
    for (const FFace& Face : Faces)
    {
        const FPatch& Patch = Patches[Face.Patch];
        if (Patch.Triangles.IsEmpty()) continue;
        const FVector2d A = Face.Shape.UV[0], AB = Face.Shape.UV[1] - A, AC = Face.Shape.UV[2] - A;
        const double Det = FVector2d::CrossProduct(AB, AC);
        const FVertexID Vertices[] = {Mesh.GetVertexInstanceVertex(Face.Corners[0]), Mesh.GetVertexInstanceVertex(Face.Corners[1]),
                                      Mesh.GetVertexInstanceVertex(Face.Corners[2])};
        TArray<FVertexInstanceID> Instances;
        Instances.Init(FVertexInstanceID(INDEX_NONE), Patch.Points.Num());
        auto Instance = [&](int32 Index, int32 Label) {
            FVertexInstanceID& New = Instances[Index];
            if (New.GetValue() != INDEX_NONE) return New;

            const FVector2d UV = Patch.Points[Index] - A;
            const double B = FVector2d::CrossProduct(UV, AC) / Det, C = FVector2d::CrossProduct(AB, UV) / Det;
            FVector3d Weights(1.0 - B - C, B, C);
            FVertexID Vertex(INDEX_NONE);
            for (int32 I = 0; I < 3; ++I)
            {
                if (Weights[I] >= 1.0 - 1e-8)
                {
                    Vertex = Vertices[I];
                    if (Label != INDEX_NONE)
                    {
                        const FEdgePoint Key{Vertex, Vertex, 0, Label};
                        if (const auto* Shared = EdgeVertices.Find(Key)) Vertex = *Shared;
                        else
                        {
                            const FVector3f Position = Positions[Vertex];
                            Vertex = Mesh.CreateVertex();
                            Positions[Vertex] = Position;
                            EdgeVertices.Add(Key, Vertex);
                        }
                    }
                    Weights = FVector3d::ZeroVector;
                    Weights[I] = 1.0;
                    break;
                }
                if (FMath::Abs(Weights[I]) > 1e-8) continue;
                // The two halves of a card must share the same position along their common edge.
                int32 L = (I + 1) % 3, H = (I + 2) % 3;
                if (Vertices[L].GetValue() > Vertices[H].GetValue()) Swap(L, H);
                constexpr int32 Steps = 10'000'000;
                const int32 T = FMath::Clamp(FMath::RoundToInt(Weights[H] * Steps), 0, Steps);
                const FEdgePoint Key{Vertices[L], Vertices[H], T, Label};
                FVertexID* Shared = EdgeVertices.Find(Key);
                if (Shared) Vertex = *Shared;
                else
                {
                    Vertex = Mesh.CreateVertex();
                    Positions[Vertex] = FVector3f(FMath::Lerp(FVector3d(Positions[Vertices[L]]), FVector3d(Positions[Vertices[H]]), double(T) / Steps));
                    EdgeVertices.Add(Key, Vertex);
                }
                break;
            }
            const FVector3f W(Weights);
            if (Vertex.GetValue() == INDEX_NONE)
            {
                Vertex = Mesh.CreateVertex();
                Positions[Vertex] = Positions[Vertices[0]] * W.X + Positions[Vertices[1]] * W.Y + Positions[Vertices[2]] * W.Z;
            }
            New = Mesh.CreateVertexInstance(Vertex);
            const auto I = Face.Corners[0], J = Face.Corners[1], K = Face.Corners[2];
            Normals[New] = (Normals[I] * W.X + Normals[J] * W.Y + Normals[K] * W.Z).GetSafeNormal();
            Tangents[New] = (Tangents[I] * W.X + Tangents[J] * W.Y + Tangents[K] * W.Z).GetSafeNormal();
            Signs[New] = FMath::Sign(Signs[I] * W.X + Signs[J] * W.Y + Signs[K] * W.Z);
            Colors[New] = Colors[I] * W.X + Colors[J] * W.Y + Colors[K] * W.Z;
            for (int32 Channel = 0; Channel < UVs.GetNumChannels(); ++Channel)
                UVs.Set(New, Channel, UVs.Get(I, Channel) * W.X + UVs.Get(J, Channel) * W.Y + UVs.Get(K, Channel) * W.Z);
            return New;
        };
        for (int32 Index = 0; Index < Patch.Triangles.Num(); ++Index)
        {
            auto T = Patch.Triangles[Index];
            const int32 Label = TriangleLabels ? Patch.Labels[Index] : INDEX_NONE;
            if (Face.bReverse) Swap(T.B, T.C);
            const FVertexInstanceID New[] = {Instance(T.A, Label), Instance(T.B, Label), Instance(T.C, Label)};
            const auto VA = Mesh.GetVertexInstanceVertex(New[0]), VB = Mesh.GetVertexInstanceVertex(New[1]), VC = Mesh.GetVertexInstanceVertex(New[2]);
            if (VA == VB || VB == VC || VC == VA) continue;
            const FTriangleID Added = Mesh.CreateTriangle(Group, New);
            if (TriangleNodes) TriangleNodes->Add(Added, TriangleNodes->FindRef(Face.Triangle));
            if (TriangleLabels) TriangleLabels->Add(Added, Label);
            ++Count;
        }
        // A numerically collapsed patch can leave unused vertex instances.
        for (const auto VI : Instances)
            if (VI.GetValue() != INDEX_NONE && Mesh.GetNumVertexInstanceConnectedTriangles(VI) == 0)
                Mesh.DeleteVertexInstance(VI, &OrphanedVertices);
    }
    for (const FFace& Face : Faces)
    {
        TArray<FEdgeID> Edges;
        TArray<FVertexInstanceID> OrphanedInstances;
        TArray<FVertexID> Vertices;
        Mesh.DeleteTriangle(Face.Triangle, &Edges, &OrphanedInstances);
        if (TriangleNodes) TriangleNodes->Remove(Face.Triangle);
        for (const FVertexInstanceID VI : OrphanedInstances) Mesh.DeleteVertexInstance(VI, &Vertices);
        for (const FEdgeID Edge : Edges) Mesh.DeleteEdge(Edge, &Vertices);
        for (const FVertexID Vertex : Vertices) Mesh.DeleteVertex(Vertex);
    }
    for (const FVertexID Vertex : OrphanedVertices)
        if (Mesh.IsVertexValid(Vertex) && Mesh.GetVertexVertexInstanceIDs(Vertex).IsEmpty() && Mesh.GetVertexConnectedEdgeIDs(Vertex).IsEmpty())
            Mesh.DeleteVertex(Vertex);
    Mesh.ResumePolygonGroupIndexing();
    return Count;
}
}

struct SCLeafOutline::FCache::FState
{
    struct FEntry
    {
        FCriticalSection Mutex;
        TSharedPtr<const FAtlas> Atlas;
    };
    FCriticalSection Mutex;
    TMap<FString, TSharedPtr<FEntry>> Entries;

    TSharedPtr<const FAtlas> Get(const FString& TextureHash, const FSCCoverage& Coverage, const FSCCoverage* Coarser,
        FIntPoint Tiles, uint8 Limit, float Error)
    {
        const FString Key = FString::Printf(TEXT("%s|%d,%d|%d|%.9g"), *TextureHash, Tiles.X, Tiles.Y, Limit, Error);
        TSharedPtr<FEntry> Entry;
        {
            FScopeLock Lock(&Mutex);
            auto& Found = Entries.FindOrAdd(Key);
            if (!Found) Found = MakeShared<FEntry>();
            Entry = Found;
        }
        FScopeLock Lock(&Entry->Mutex);
        if (!Entry->Atlas) Entry->Atlas = MakeShared<FAtlas>(Coverage, Coarser, Tiles, Limit, Error);
        return Entry->Atlas;
    }
};

SCLeafOutline::FCache::FCache() : State(MakeUnique<FState>()) {}
SCLeafOutline::FCache::~FCache() = default;

int32 SCLeafOutline::Cut(FMeshDescription& Mesh, int32 Slot, const FSCCoverage& Coverage, uint8 Limit, float Error)
{
    auto MakeAtlas = [&](FIntPoint Tiles) -> TSharedPtr<const FAtlas> {
        return MakeShared<FAtlas>(Coverage, nullptr, Tiles, Limit, Error);
    };
    return CutSlot(Mesh, Slot, Coverage, Limit, Error, MakeAtlas, nullptr);
}

int32 SCLeafOutline::Cut(FMeshDescription& Mesh, int32 Slot, const FSCCoverage& Coverage, uint8 Limit, float Error,
    const FSCCoverage* Coarser, TMap<FTriangleID, int32>& TriangleNodes, FCache* Cache, const FString& TextureHash)
{
    auto MakeAtlas = [&](FIntPoint Tiles) -> TSharedPtr<const FAtlas> {
        if (Cache && !TextureHash.IsEmpty()) return Cache->State->Get(TextureHash, Coverage, Coarser, Tiles, Limit, Error);
        return MakeShared<FAtlas>(Coverage, Coarser, Tiles, Limit, Error);
    };
    return CutSlot(Mesh, Slot, Coverage, Limit, Error, MakeAtlas, &TriangleNodes);
}

int32 SCLeafOutline::CutPartitioned(FMeshDescription& Mesh, int32 Slot, const FSCCoverage& Coverage, uint8 Limit, float Error,
    TConstArrayView<int32> Labels, TMap<FTriangleID, int32>& TriangleNodes, TMap<FTriangleID, int32>& TriangleLabels)
{
    TArray<TArray<int32>> Pixels;
    Pixels.AddDefaulted();
    for (int32 I = 0; I < Labels.Num(); ++I)
    {
        if (Coverage.Alpha[I] == 0) continue;
        const int32 Label = Labels[I];
        if (Label >= Pixels.Num()) Pixels.SetNum(Label + 1);
        Pixels[Label].Add(I);
    }
    auto MakeAtlas = [&](FIntPoint Tiles) -> TSharedPtr<const FAtlas> {
        auto Atlas = MakeShared<FAtlas>();
        FSCCoverage Layer{Coverage.Width, Coverage.Height, {}};
        Layer.Alpha.Init(0, Labels.Num());
        for (const auto& Region : Pixels)
        {
            for (int32 I : Region) Layer.Alpha[I] = Coverage.Alpha[I];
            FAtlas Part(Layer, nullptr, Tiles, Limit, Error, true);
            Atlas->Partitions.Add(MoveTemp(Part.Outline));
            for (int32 I : Region) Layer.Alpha[I] = 0;
        }
        return Atlas;
    };
    return CutSlot(Mesh, Slot, Coverage, Limit, Error, MakeAtlas, &TriangleNodes, &TriangleLabels);
}
