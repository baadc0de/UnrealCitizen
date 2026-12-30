#include "SCTreeBoneGeometry.h"

#include "SCMeshes.h"
#include "SCTreeSkeleton.h"
#include "StaticMeshAttributes.h"

SCTreeSkeleton::FWeights SCTreeBoneGeometry::RootWeights(const SCTreeSkeleton::FTree& Tree, double HeightCm)
{
    const int32 Count = Tree.Bones.Num();
    const double Base = Tree.Bones[0].Pivot.Z;
    const double Height = Tree.Bones.Last().Pivot.Z - Base;
    const double T = FMath::Clamp((HeightCm - Base) / Height, 0., 1.) * (Count - 1);
    SCTreeSkeleton::FWeights Weights;
    Weights.Joints[0] = FMath::Min(Count - 2, FMath::FloorToInt(T));
    Weights.Joints[1] = Weights.Joints[0] + 1;
    Weights.Values[1] = float(T - Weights.Joints[0]);
    Weights.Values[0] = 1.f - Weights.Values[1];
    return Weights;
}

namespace
{
struct FCornerData
{
    FVector3d P;
    FVector3f N, T;
    FVector4f Color;
    FVector2f UV[4];
    float Sign;
    FVertexInstanceID Original;
};

using FPolygon = TArray<FCornerData, TInlineAllocator<5>>;

void Bisect(const FPolygon& Input, FVector3d Origin, FVector3d Axis, FPolygon& Near, FPolygon& Far)
{
    for (int32 I = 0; I < Input.Num(); ++I)
    {
        const auto& A = Input[I];
        const auto& B = Input[(I + 1) % Input.Num()];
        const double DA = FVector3d::DotProduct(A.P - Origin, Axis);
        const double DB = FVector3d::DotProduct(B.P - Origin, Axis);
        if (DA <= 0.) Near.Add(A);
        if (DA >= 0.) Far.Add(A);
        if (DA * DB >= 0.) continue;
        const float T = float(DA / (DA - DB));
        FCornerData C;
        C.P = FMath::Lerp(A.P, B.P, double(T));
        C.N = FMath::Lerp(A.N, B.N, T).GetSafeNormal();
        C.T = FMath::Lerp(A.T, B.T, T).GetSafeNormal();
        C.Color = FMath::Lerp(A.Color, B.Color, T);
        for (int32 U = 0; U < 4; ++U) C.UV[U] = FMath::Lerp(A.UV[U], B.UV[U], T);
        C.Sign = T < .5f ? A.Sign : B.Sign;
        C.Original = FVertexInstanceID(INDEX_NONE);
        Near.Add(C);
        Far.Add(C);
    }
}
}

bool SCTreeBoneGeometry::Prepare(FSCDerivedMesh& Mesh, const TSet<int32>& CardSlots, SCTreeSkeleton::FTree& Tree,
    int32 Budget, int32 SprayBudget, FString& Error)
{
    using namespace SCTreeSkeleton;
    auto& D = Mesh.Description;
    FStaticMeshAttributes Attr(D);
    auto Positions = Attr.GetVertexPositions();
    auto UVs = Attr.GetVertexInstanceUVs();
    auto Normals = Attr.GetVertexInstanceNormals();
    auto Tangents = Attr.GetVertexInstanceTangents();
    auto Signs = Attr.GetVertexInstanceBinormalSigns();
    auto Colors = Attr.GetVertexInstanceColors();
    if (UVs.GetNumChannels() != 5)
    {
        Error = TEXT("the plant has no authored wind channels");
        return false;
    }
    TArray<FTriangleID> Faces;
    TArray<FTriangle> Triangles;
    TArray<FCorner> Corners;
    for (const FTriangleID Id : D.Triangles().GetElementIDs())
    {
        const int32 Slot = D.GetTrianglePolygonGroup(Id).GetValue();
        FTriangle Face{FIntVector(Corners.Num(), Corners.Num() + 1, Corners.Num() + 2), Slot, CardSlots.Contains(Slot)};
        for (const auto Corner : D.GetTriangleVertexInstances(Id))
            Corners.Add({FVector3d(Positions[D.GetVertexInstanceVertex(Corner)]), UVs.Get(Corner, 0), uint8(UVs.Get(Corner, 4).X)});
        Triangles.Add(Face);
        Faces.Add(Id);
    }
    const bool bBranches = Budget > 3 && Build(Corners, Triangles, Budget, Tree, SprayBudget) && Tree.Bones.Num() > 1;
    UVs.SetNumChannels(8);
    auto Encode = [&](FVertexInstanceID Corner, FWeights W) {
        // Every corner in a card carries identical data through the outline interpolation.
        UVs.Set(Corner, 4, FVector2f(W.Joints[0], W.Joints[1]));
        UVs.Set(Corner, 5, FVector2f(W.Joints[2], W.Joints[3]));
        UVs.Set(Corner, 6, FVector2f(W.Values[0], W.Values[1]));
        UVs.Set(Corner, 7, FVector2f(W.Values[2], W.Values[3]));
    };
    if (!bBranches)
    {
        FBox Bounds(ForceInit);
        for (const FCorner& Corner : Corners) Bounds += Corner.Position;
        const double Height = Bounds.GetSize().Z;
        if (!Bounds.IsValid || Height <= UE_SMALL_NUMBER)
        {
            Error = TEXT("cannot skin a plant with no height");
            return false;
        }
        Tree = FTree();
        const FVector Base(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z);
        const int32 Count = FMath::Min(6, Budget);
        for (int32 B = 0; B < Count; ++B)
            Tree.Bones.Add({Base + FVector::UpVector * (Height * B / (Count - 1)), FVector::UpVector,
                B - 1, EWindGroup::Trunk});
        for (const FVertexInstanceID Corner : D.VertexInstances().GetElementIDs())
            Encode(Corner, RootWeights(Tree, Positions[D.GetVertexInstanceVertex(Corner)].Z));
        return true;
    }
    for (int32 I = 0; I < Faces.Num(); ++I)
    {
        const int32 PartIndex = Tree.TriangleParts[I];
        const FPart& Part = Tree.Parts[PartIndex];
        const FTriangleID Id = Faces[I];
        Tree.RenderParts.Add(Id, PartIndex);
        if (Part.bCard)
        {
            const auto Keys = Triangles[I].Corners;
            Tree.CardFaces.Add({PartIndex, {Corners[Keys.X].Position, Corners[Keys.Y].Position, Corners[Keys.Z].Position}});
        }
        const auto Group = D.GetTrianglePolygonGroup(Id);
        FPolygon Seed;
        for (const auto Corner : D.GetTriangleVertexInstances(Id))
        {
            const FVector3d P(Positions[D.GetVertexInstanceVertex(Corner)]);
            Encode(Corner, Tree.Weigh(PartIndex, P));
            if (!Part.bCard && !Part.Bones.IsEmpty())
            {
                auto& Data = Seed.AddDefaulted_GetRef();
                Data.P = P;
                Data.N = Normals[Corner];
                Data.T = Tangents[Corner];
                Data.Sign = Signs[Corner];
                Data.Color = Colors[Corner];
                Data.Original = Corner;
                for (int32 U = 0; U < 4; ++U) Data.UV[U] = UVs.Get(Corner, U);
            }
        }
        if (Seed.IsEmpty()) continue;
        TArray<FPolygon, TInlineAllocator<4>> Slabs;
        for (const int32 B : Part.Bones)
        {
            const FVector3d Pivot = Tree.Bones[B].Pivot;
            bool bNear = false, bFar = false;
            for (const auto& Vertex : Seed)
            {
                const double Delta = FVector3d::DotProduct(Vertex.P - Pivot, Part.Axis);
                bNear |= Delta < -UE_SMALL_NUMBER;
                bFar |= Delta > UE_SMALL_NUMBER;
            }
            if (!bNear || !bFar) continue;
            FPolygon Remaining;
            Bisect(Seed, Pivot, Part.Axis, Slabs.Emplace_GetRef(), Remaining);
            Seed = MoveTemp(Remaining);
        }
        if (Slabs.IsEmpty()) continue;
        Slabs.Add(MoveTemp(Seed));
        const int32 Node = Mesh.TriangleNodes.FindRef(Id);
        for (const auto& Slab : Slabs)
        {
            TArray<FVertexInstanceID, TInlineAllocator<5>> Instances;
            for (const auto& Data : Slab)
            {
                if (Data.Original != FVertexInstanceID(INDEX_NONE))
                {
                    Instances.Add(Data.Original);
                    continue;
                }
                const FVertexID Vertex = D.CreateVertex();
                Positions[Vertex] = FVector3f(Data.P);
                const FVertexInstanceID Corner = D.CreateVertexInstance(Vertex);
                Normals[Corner] = Data.N;
                Tangents[Corner] = Data.T;
                Signs[Corner] = Data.Sign;
                Colors[Corner] = Data.Color;
                for (int32 U = 0; U < 4; ++U) UVs.Set(Corner, U, Data.UV[U]);
                Encode(Corner, Tree.Weigh(PartIndex, Data.P));
                Instances.Add(Corner);
            }
            for (int32 K = 1; K + 1 < Instances.Num(); ++K)
            {
                const FVertexInstanceID Triangle[] = {Instances[0], Instances[K], Instances[K + 1]};
                const FTriangleID New = D.CreateTriangle(Group, Triangle);
                Mesh.TriangleNodes.Add(New, Node);
                Tree.RenderParts.Add(New, PartIndex);
            }
        }
        D.DeleteTriangle(Id);
        Mesh.TriangleNodes.Remove(Id);
        Tree.RenderParts.Remove(Id);
    }
    return true;
}

void SCTreeBoneGeometry::ReadWeights(FSCDerivedMesh& Mesh, SCTreeSkeleton::FTree& Tree, bool bSeparateSprays)
{
    auto& D = Mesh.Description;
    FStaticMeshAttributes Attr(D);
    auto UVs = Attr.GetVertexInstanceUVs();
    auto Decode = [&](FVertexInstanceID Corner) {
        FSCVertexWeights W;
        for (int32 I = 0; I < 4; ++I)
        {
            W.Joints[I] = FMath::RoundToInt(UVs.Get(Corner, 4 + I / 2)[I % 2]);
            W.Weights[I] = FMath::Clamp(UVs.Get(Corner, 6 + I / 2)[I % 2], 0.f, 1.f);
            if (FMath::IsNearlyEqual(W.Weights[I], 1.f, UE_KINDA_SMALL_NUMBER)) W.Weights[I] = 1.f;
            if (FMath::IsNearlyZero(W.Weights[I], UE_KINDA_SMALL_NUMBER)) W.Weights[I] = 0.f;
        }
        return W;
    };
    for (const FVertexID V : D.Vertices().GetElementIDs())
    {
        const auto Instances = D.GetVertexVertexInstanceIDs(V);
        if (!Instances.IsEmpty()) Mesh.SkinWeights.Add(V, Decode(Instances[0]));
    }
    if (bSeparateSprays)
    {
        auto SameWeights = [](const FSCVertexWeights& A, const FSCVertexWeights& B) {
            for (int32 I = 0; I < 4; ++I)
                if (!FMath::IsNearlyEqual(A.Weights[I], B.Weights[I]) || (A.Weights[I] > 0.f && A.Joints[I] != B.Joints[I]))
                    return false;
            return true;
        };
        auto Positions = Attr.GetVertexPositions();
        auto Normals = Attr.GetVertexInstanceNormals();
        auto Tangents = Attr.GetVertexInstanceTangents();
        auto Signs = Attr.GetVertexInstanceBinormalSigns();
        auto Colors = Attr.GetVertexInstanceColors();
        TArray<FTriangleID> Faces;
        Faces.Reserve(D.Triangles().Num());
        for (FTriangleID Face : D.Triangles().GetElementIDs()) Faces.Add(Face);
        TMap<FVertexID, TArray<FVertexID, TInlineAllocator<2>>> Splits;
        int32 Replaced = 0;
        for (FTriangleID Face : Faces)
        {
            const int32 PartIndex = Tree.RenderParts.FindChecked(Face);
            const auto& Part = Tree.Parts[PartIndex];
            const auto Original = D.GetTriangleVertexInstances(Face);
            FVertexInstanceID Corners[3] = {Original[0], Original[1], Original[2]};
            bool bSplit = false;
            for (FVertexInstanceID& Corner : Corners)
            {
                const FVertexID V = D.GetVertexInstanceVertex(Corner);
                FSCVertexWeights Desired = Part.bCard ? FSCVertexWeights() : Decode(Corner);
                if (Part.bCard)
                {
                    Desired.Joints[0] = Part.Fork.Joints[0];
                }
                if (SameWeights(Mesh.SkinWeights.FindChecked(V), Desired)) continue;
                auto& Variants = Splits.FindOrAdd(V);
                const FVertexID* Existing = Variants.FindByPredicate([&](FVertexID Other) {
                    return SameWeights(Mesh.SkinWeights.FindChecked(Other), Desired);
                });
                FVertexID Replacement;
                if (Existing) Replacement = *Existing;
                else
                {
                    const FVector3f Position = Positions[V];
                    Replacement = D.CreateVertex();
                    Positions[Replacement] = Position;
                    Mesh.SkinWeights.Add(Replacement, Desired);
                    Variants.Add(Replacement);
                }
                const FVertexInstanceID Copy = D.CreateVertexInstance(Replacement);
                Normals[Copy] = Normals[Corner];
                Tangents[Copy] = Tangents[Corner];
                Signs[Copy] = Signs[Corner];
                Colors[Copy] = Colors[Corner];
                for (int32 U = 0; U < UVs.GetNumChannels(); ++U) UVs.Set(Copy, U, UVs.Get(Corner, U));
                Corner = Copy;
                bSplit = true;
            }
            if (!bSplit) continue;
            const int32 Node = Mesh.TriangleNodes.FindRef(Face);
            const FTriangleID New = D.CreateTriangle(D.GetTrianglePolygonGroup(Face), Corners);
            Tree.RenderParts.Add(New, PartIndex);
            Mesh.TriangleNodes.Add(New, Node);
            Tree.RenderParts.Remove(Face);
            Mesh.TriangleNodes.Remove(Face);
            TArray<FEdgeID> Edges;
            TArray<FVertexInstanceID> Instances;
            TArray<FVertexID> Vertices;
            D.DeleteTriangle(Face, &Edges, &Instances);
            for (const auto V : Instances) D.DeleteVertexInstance(V, &Vertices);
            for (const auto Edge : Edges) D.DeleteEdge(Edge, &Vertices);
            for (const auto V : Vertices)
            {
                if (!D.IsVertexValid(V)) continue;
                D.DeleteVertex(V);
                Mesh.SkinWeights.Remove(V);
                Splits.Remove(V);
            }
            ++Replaced;
        }
        UE_LOGF(LogTemp, Display, "TREEFLUTTER split skin at %d triangle seams", Replaced);
    }
    UVs.SetNumChannels(4);
}
