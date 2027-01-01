#include "SCLeafWind.h"
#include "SCTreeBoneGeometry.h"
#include "SCTreeSkeleton.h"
#include "StaticMeshAttributes.h"

namespace SCLeafWind
{
FAtlas Split(const FSCCoverage& Coverage, uint8 Limit)
{
    FAtlas Atlas;
    Atlas.Separated = Coverage;
    Atlas.Islands.AddDefaulted();
    const int32 W = Coverage.Width, H = Coverage.Height;
    const int32 Radius = FMath::Max(2, FMath::RoundToInt(FMath::Min(W, H) / 205.));
    const int32 Count = W * H;
    TArray<int32> Distance;
    Distance.SetNumUninitialized(Count);
    Atlas.Labels.Init(0, Count);
    for (int32 I = 0; I < Count; ++I)
        Distance[I] = Coverage.Alpha[I] >= Limit ? W + H : 0;
    for (int32 Y = 0; Y < H; ++Y)
        for (int32 X = 0; X < W; ++X)
        {
            const int32 I = Y * W + X;
            Distance[I] = FMath::Min3(Distance[I], X ? Distance[I - 1] + 1 : 1, Y ? Distance[I - W] + 1 : 1);
        }
    for (int32 Y = H - 1; Y >= 0; --Y)
        for (int32 X = W - 1; X >= 0; --X)
        {
            const int32 I = Y * W + X;
            Distance[I] = FMath::Min3(Distance[I], X + 1 < W ? Distance[I + 1] + 1 : 1, Y + 1 < H ? Distance[I + W] + 1 : 1);
        }

    auto Neighbours = [W, H](int32 I, auto&& Visit) {
        const int32 X = I % W, Y = I / W;
        if (X > 0) Visit(I - 1);
        if (X + 1 < W) Visit(I + 1);
        if (Y > 0) Visit(I - W);
        if (Y + 1 < H) Visit(I + W);
    };
    auto Point = [W](int32 I) { return FVector2d(I % W + .5, I / W + .5); };
    TBitArray<> Visited(false, Count);
    TArray<int32> Queue, Frontier;
    // Leaf blades have a wide core. Keep the thin connecting strokes for the twig.
    for (int32 I = 0; I < Count; ++I)
    {
        if (Visited[I] || Distance[I] <= Radius) continue;
        Queue.Reset();
        Queue.Add(I);
        Visited[I] = true;
        FVector2d Min = Point(I), Max = Min, Sum = FVector2d::ZeroVector;
        for (int32 Head = 0; Head < Queue.Num(); ++Head)
        {
            const int32 At = Queue[Head];
            const FVector2d P = Point(At);
            Sum += P;
            Min = FVector2d(FMath::Min(Min.X, P.X), FMath::Min(Min.Y, P.Y));
            Max = FVector2d(FMath::Max(Max.X, P.X), FMath::Max(Max.Y, P.Y));
            Neighbours(At, [&](int32 N) {
                if (!Visited[N] && Distance[N] > Radius) { Visited[N] = true; Queue.Add(N); }
            });
        }
        const FVector2d Extent = Max - Min + FVector2d(1, 1);
        if (Queue.Num() < Radius * Radius || FMath::Max(Extent.X, Extent.Y) > 4. * FMath::Min(Extent.X, Extent.Y)
            || Queue.Num() < .32 * Extent.X * Extent.Y) continue;
        const int32 Id = Atlas.Islands.Add({Sum / Queue.Num(), FVector2d::ZeroVector, Extent + FVector2d(2 * Radius)});
        for (int32 At : Queue) Atlas.Labels[At] = Id;
        Frontier.Append(Queue);
    }

    int32 Start = 0;
    for (int32 Step = 0; Step < 2 * Radius && Start < Frontier.Num(); ++Step)
    {
        const int32 End = Frontier.Num();
        for (; Start < End; ++Start)
        {
            const int32 At = Frontier[Start];
            Neighbours(At, [&](int32 N) {
                if (Distance[N] > 0 && !Atlas.Labels[N]) { Atlas.Labels[N] = Atlas.Labels[At]; Frontier.Add(N); }
            });
        }
    }
    TArray<int32> Contacts;
    Contacts.Init(0, Atlas.Islands.Num());
    for (int32 I : Frontier)
    {
        const int32 Id = Atlas.Labels[I];
        Neighbours(I, [&](int32 N) {
            if (Distance[N] <= 0 || Atlas.Labels[N] == Id) return;
            // The one-texel seam keeps the cutter from triangulating across the hinge.
            if (!Atlas.Labels[N])
            {
                Atlas.Separated.Alpha[N] = 0;
                Atlas.Islands[Id].Foot += (Point(I) + Point(N)) * .5;
                ++Contacts[Id];
            }
            else if (Id < Atlas.Labels[N]) Atlas.Separated.Alpha[I] = 0;
        });
    }
    for (int32 Id = 1; Id < Atlas.Islands.Num(); ++Id)
        if (Contacts[Id])
        {
            Atlas.Islands[Id].Foot /= Contacts[Id];
            Atlas.Islands[Id].bAttached = true;
        }
    return Atlas;
}

int32 Apply(FMeshDescription& Mesh, FPolygonGroupID Group, const FAtlas& Atlas,
    const TMap<FTriangleID, int32>& Faces, const TMap<FTriangleID, int32>& Owners,
    TConstArrayView<FIntPoint> Tags, const SCTreeSkeleton::FTree* Tree, bool bStalkOnly, bool bLegacy, bool& bUnsafe)
{
    FStaticMeshAttributes Attr(Mesh);
    auto UVs = Attr.GetVertexInstanceUVs();
    auto Positions = Attr.GetVertexPositions();
    auto Normals = Attr.GetVertexInstanceNormals();
    auto Tangents = Attr.GetVertexInstanceTangents();
    auto Signs = Attr.GetVertexInstanceBinormalSigns();
    auto Colors = Attr.GetVertexInstanceColors();
    const int32 W = Atlas.Separated.Width, H = Atlas.Separated.Height;
    const FVector2d Size(W, H);
    auto UV = [&](FVertexInstanceID V) { return FVector2d(UVs.Get(V, 0)) * Size; };
    auto Pos = [&](FVertexInstanceID V) { return FVector(Positions[Mesh.GetVertexInstanceVertex(V)]); };
    auto LegacyOwner = [&](FVector2d P) {
        const int32 X = (FMath::FloorToInt(P.X) % W + W) % W, Y = (FMath::FloorToInt(P.Y) % H + H) % H;
        return Atlas.Labels[Y * W + X];
    };
    struct FChart
    {
        TArray<FTriangleID> Triangles;
        FTriangleID Reference;
        int32 Part = INDEX_NONE;
        double Area = 0.;
    };
    TArray<int32> Connected;
    auto Find = [&](int32 V) {
        while (Connected[V] != V)
        {
            Connected[V] = Connected[Connected[V]];
            V = Connected[V];
        }
        return V;
    };
    if (!bLegacy && (bStalkOnly || !Tree))
    {
        // The cutter shares vertices across each blade and separates the atlas islands.
        // Multiple cards can use the same atlas in a single source node.
        Connected.SetNumUninitialized(Mesh.Vertices().GetArraySize());
        for (int32 I = 0; I < Connected.Num(); ++I) Connected[I] = I;
        for (const FTriangleID Id : Mesh.GetPolygonGroupTriangles(Group))
        {
            if (!Owners.FindRef(Id)) continue;
            const auto Points = Mesh.GetTriangleVertices(Id);
            const int32 First = Find(Points[0].GetValue());
            Connected[Find(Points[1].GetValue())] = First;
            Connected[Find(Points[2].GetValue())] = First;
        }
    }
    TMap<FIntPoint, FChart> Charts;
    for (const FTriangleID Id : Mesh.GetPolygonGroupTriangles(Group))
    {
        const auto V = Mesh.GetTriangleVertexInstances(Id);
        for (auto Corner : V)
        {
            FVector4f Color = Colors[Corner];
            Color.W = UVs.Get(Corner, 3).Y;
            Colors[Corner] = Color;
            UVs.Set(Corner, 2, FVector2f::ZeroVector);
            UVs.Set(Corner, 3, FVector2f(0, UVs.Get(Corner, 3).Y));
        }
        const FVector2d A = UV(V[0]), B = UV(V[1]), C = UV(V[2]);
        const int32 Island = bLegacy ? LegacyOwner((A + B + C) / 3.) : Owners.FindRef(Id);
        const int32 Tag = Faces.FindRef(Id);
        if (!Island || !Tags.IsValidIndex(Tag)) continue;
        const int32 Region = Connected.IsEmpty() ? Tag : Find(Mesh.GetVertexInstanceVertex(V[0]).GetValue());
        FChart& Chart = Charts.FindOrAdd({Region, Island});
        Chart.Triangles.Add(Id);
        const double Area = FMath::Abs(FVector2d::CrossProduct(B - A, C - A));
        if (Area > Chart.Area) { Chart.Area = Area; Chart.Reference = Id; Chart.Part = Tags[Tag].Y; }
    }
    int32 Animated = 0;
    double Residual = 0.;
    for (const auto& Pair : Charts)
    {
        const FChart& Chart = Pair.Value;
        if (Chart.Area <= UE_DOUBLE_SMALL_NUMBER) continue;
        const auto V = Mesh.GetTriangleVertexInstances(Chart.Reference);
        const FVector2d A = UV(V[0]), B = UV(V[1]) - A, C = UV(V[2]) - A;
        const FVector P = Pos(V[0]), E = Pos(V[1]) - P, F = Pos(V[2]) - P;
        const double Det = FVector2d::CrossProduct(B, C);
        const FVector Du = (E * C.Y - F * B.Y) / Det, Dv = (F * B.X - E * C.X) / Det;
        const FIsland& Island = Atlas.Islands[Pair.Key.Y];
        if (bStalkOnly && !Island.bAttached) continue;
        const FVector2d Repeat(FMath::RoundToDouble((A.X - Island.Centre.X) / W) * W,
            FMath::RoundToDouble((A.Y - Island.Centre.Y) / H) * H);
        auto OnCard = [&](FVector2d Pixel) { const FVector2d D = Pixel + Repeat - A; return P + Du * D.X + Dv * D.Y; };
        FVector Z = FVector::CrossProduct(Du, Dv).GetSafeNormal();
        if (FVector::DotProduct(Z, FVector(Normals[V[0]])) < 0) Z = -Z;
        const FVector Centre = OnCard(Island.Centre);
        const int32 Part = Chart.Part;
        const FVector Base = Tree ? Tree->Bones[0].Pivot : FVector::ZeroVector;
        const FVector PartFoot = !Tree ? Centre : Tree->Parts.IsValidIndex(Part) ? Tree->Parts[Part].Foot : Base;
        const FVector Foot = Island.bAttached ? OnCard(Island.Foot) : PartFoot - Z * FVector::DotProduct(PartFoot - P, Z);
        const FVector X = (Centre - Foot).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Dv.GetSafeNormal());
        const FVector Y = FVector::CrossProduct(Z, X).GetSafeNormal();
        if (X.IsNearlyZero() || Y.IsNearlyZero()) continue;
        // A leaf growing out of a stem has a raised foot and points away from the stem.
        if (bStalkOnly && (Foot.Z - Base.Z <= FVector::Distance(Centre, Foot) || FMath::Abs(X.Z) > UE_DOUBLE_INV_SQRT_2)) continue;
        double Error = 0.;
        for (const FTriangleID Id : Chart.Triangles)
            for (const auto Corner : Mesh.GetTriangleVertexInstances(Id))
            {
                const FVector Delta = Pos(Corner) - Foot;
                Error = FMath::Max(Error, FMath::Abs(FVector::DotProduct(Delta, Z)));
            }
        Residual = FMath::Max(Residual, Error);
        if (Error > .05) { bUnsafe = true; continue; }
        const auto StalkWeights = bStalkOnly ? SCTreeBoneGeometry::RootWeights(*Tree, Foot.Z) : SCTreeSkeleton::FWeights{};
        const uint32 Seed = HashCombineFast(GetTypeHash(FIntPoint(Part, Pair.Key.Y)),
            GetTypeHash(FIntVector(FMath::RoundToInt(Foot.X * .25), FMath::RoundToInt(Foot.Y * .25),
                FMath::RoundToInt(Foot.Z * .25)))) & 31;
        const double Reach = FMath::Max(Du.Length() * Island.Extent.X, Dv.Length() * Island.Extent.Y);
        const int32 Rate = FMath::Clamp(FMath::RoundToInt((4 * FMath::Sqrt(12. / FMath::Max(Reach, 1.)) - 2.) * 7. / 3.), 0, 7);
        const double Phase = FVector::DotProduct(Foot, FVector(.005, .006, .004));
        const int32 Gust = FMath::FloorToInt(8. * (Phase - FMath::FloorToDouble(Phase)));
        const float Code = 1.f + float(256 * Rate + 32 * Gust + Seed);
        for (const FTriangleID Id : Chart.Triangles)
            for (const auto Corner : Mesh.GetTriangleVertexInstances(Id))
            {
                const FVector Delta = Pos(Corner) - Foot;
                UVs.Set(Corner, 2, FVector2f(FVector::DotProduct(Delta, X), FVector::DotProduct(Delta, Y)));
                UVs.Set(Corner, 3, FVector2f(Code, bLegacy ? 0. : FVector::DotProduct(Delta, Z)));
                if (bStalkOnly)
                    for (int32 I = 0; I < 2; ++I)
                    {
                        UVs.Set(Corner, 4 + I, FVector2f(StalkWeights.Joints[2 * I], StalkWeights.Joints[2 * I + 1]));
                        UVs.Set(Corner, 6 + I, FVector2f(StalkWeights.Values[2 * I], StalkWeights.Values[2 * I + 1]));
                    }
                Tangents[Corner] = FVector3f(X);
                Normals[Corner] = FVector3f(Z);
                Signs[Corner] = 1;
            }
        ++Animated;
    }
    UE_LOGF(LogTemp, Verbose, "LEAF_WIND atlas_islands=%d charts=%d rotating=%d worst_plane_cm=%.4f",
        Atlas.Islands.Num() - 1, Charts.Num(), Animated, Residual);
    return Animated;
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLeafWindAtlasTest, "SCBridge.Viewer.LeafWindAtlas",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLeafWindAtlasTest::RunTest(const FString&)
{
    FSCCoverage Coverage;
    Coverage.Width = 48;
    Coverage.Height = 24;
    Coverage.Alpha.Init(0, 48 * 24);
    for (int32 X = 1; X < 47; ++X) Coverage.Alpha[12 * 48 + X] = 255;
    for (const int32 X0 : {9, 35})
        for (int32 Y = 6; Y <= 18; ++Y)
            for (int32 X = X0 - 6; X <= X0 + 6; ++X)
                if (FIntPoint(X - X0, Y - 12).SizeSquared() <= 36) Coverage.Alpha[Y * 48 + X] = 255;
    const auto Atlas = SCLeafWind::Split(Coverage, 128);
    TestEqual(TEXT("two blades share a twig"), Atlas.Islands.Num() - 1, 2);
    TestEqual(TEXT("twig stays attached to its card"), Atlas.Labels[12 * 48 + 24], 0);
    if (Atlas.Islands.Num() == 3)
        TestTrue(TEXT("each blade has a hinge at its stalk"), Atlas.Islands[1].bAttached && Atlas.Islands[2].bAttached);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLeafWindPatchCardTest, "SCBridge.Viewer.LeafWindPatchCard",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLeafWindPatchCardTest::RunTest(const FString&)
{
    FMeshDescription Mesh;
    FStaticMeshAttributes Attr(Mesh);
    Attr.Register();
    auto UVs = Attr.GetVertexInstanceUVs();
    UVs.SetNumChannels(4);
    const FPolygonGroupID Group = Mesh.CreatePolygonGroup();
    TMap<FTriangleID, int32> Faces, Owners;
    FVertexInstanceID Cards[2][4];
    for (int32 Card = 0; Card < 2; ++Card)
    {
        for (int32 Corner = 0; Corner < 4; ++Corner)
        {
            const FVector2f UV(Corner % 2, Corner / 2);
            const FVertexID Vertex = Mesh.CreateVertex();
            Attr.GetVertexPositions()[Vertex] = FVector3f(Card * 100 + UV.X * 8, UV.Y * 8, Card * 10);
            const FVertexInstanceID Instance = Mesh.CreateVertexInstance(Vertex);
            Cards[Card][Corner] = Instance;
            Attr.GetVertexInstanceNormals()[Instance] = FVector3f::UpVector;
            UVs.Set(Instance, 0, UV);
        }
        const auto& V = Cards[Card];
        for (const FTriangleID Id : {Mesh.CreateTriangle(Group, {V[0], V[1], V[2]}),
                                     Mesh.CreateTriangle(Group, {V[1], V[3], V[2]})})
        {
            Faces.Add(Id, 0);
            Owners.Add(Id, 1);
        }
    }
    SCLeafWind::FAtlas Atlas;
    Atlas.Separated.Width = Atlas.Separated.Height = 8;
    Atlas.Islands.AddDefaulted();
    Atlas.Islands.Add({{4, 4}, {2, 4}, {4, 4}, true});
    const FIntPoint Tags[] = {{0, 0}};
    bool bUnsafe = false;
    TestEqual(TEXT("both cards turn even when they share an atlas and source node"),
        SCLeafWind::Apply(Mesh, Group, Atlas, Faces, Owners, Tags, nullptr, false, false, bUnsafe), 2);
    for (int32 Card = 0; Card < 2; ++Card)
    {
        const float Code = UVs.Get(Cards[Card][0], 3).X;
        for (const auto V : Cards[Card])
        {
            const FVector3f X = Attr.GetVertexInstanceTangents()[V], Z = Attr.GetVertexInstanceNormals()[V];
            const FVector2f Offset = UVs.Get(V, 2);
            const FVector3f Pivot = Attr.GetVertexPositions()[Mesh.GetVertexInstanceVertex(V)] -
                X * Offset.X - FVector3f::CrossProduct(Z, X) * Offset.Y - Z * UVs.Get(V, 3).Y;
            TestTrue(TEXT("every corner reconstructs the card's hinge"), Pivot.Equals({Card * 100.f + 2, 4, Card * 10.f}, .001f));
            TestTrue(TEXT("every corner has the same active wind phase"), Code > 0 && UVs.Get(V, 3).X == Code);
        }
    }
    return true;
}
#endif
