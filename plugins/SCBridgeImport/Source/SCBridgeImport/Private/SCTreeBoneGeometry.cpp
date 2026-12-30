#include "SCTreeBoneGeometry.h"

#include "SCMeshes.h"
#include "SCTreeSkeleton.h"
#include "StaticMeshAttributes.h"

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

bool SCTreeBoneGeometry::Prepare(FSCDerivedMesh& Mesh, const TSet<int32>& CardSlots, SCTreeSkeleton::FTree& Tree, FString& Error)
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
    if (CardSlots.IsEmpty() || UVs.GetNumChannels() != 5)
    {
        Error = TEXT("tree proof needs wood and masked cards with authored plant phase");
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
    if (!Build(Corners, Triangles, Tree.Budget, Tree))
    {
        Error = TEXT("could not derive a tree skeleton from the plant geometry");
        return false;
    }

    UVs.SetNumChannels(8);
    auto Encode = [&](FVertexInstanceID Corner, FWeights W) {
        // Every corner in a card carries identical data through the outline interpolation.
        UVs.Set(Corner, 4, FVector2f(W.Joints[0], W.Joints[1]));
        UVs.Set(Corner, 5, FVector2f(W.Joints[2], W.Joints[3]));
        UVs.Set(Corner, 6, FVector2f(W.Values[0], W.Values[1]));
        UVs.Set(Corner, 7, FVector2f(W.Values[2], W.Values[3]));
    };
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

void SCTreeBoneGeometry::ReadWeights(FSCDerivedMesh& Mesh)
{
    FStaticMeshAttributes Attr(Mesh.Description);
    auto UVs = Attr.GetVertexInstanceUVs();
    for (const FVertexID V : Mesh.Description.Vertices().GetElementIDs())
    {
        const auto Instances = Mesh.Description.GetVertexVertexInstanceIDs(V);
        if (Instances.IsEmpty()) continue;
        FSCVertexWeights W;
        for (int32 I = 0; I < 4; ++I)
        {
            W.Joints[I] = FMath::RoundToInt(UVs.Get(Instances[0], 4 + I / 2)[I % 2]);
            W.Weights[I] = FMath::Clamp(UVs.Get(Instances[0], 6 + I / 2)[I % 2], 0.f, 1.f);
        }
        Mesh.SkinWeights.Add(V, W);
    }
    UVs.SetNumChannels(4);
}
