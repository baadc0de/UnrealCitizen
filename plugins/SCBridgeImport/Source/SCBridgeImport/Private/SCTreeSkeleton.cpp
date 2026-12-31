#include "SCTreeSkeleton.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"

namespace SCTreeSkeleton
{
namespace
{
struct FPiece
{
    TArray<int32> Corners;
    double Area = 0;
    double Length = 0;
    double HangingArea = 0;
    int32 Slot = 0;
    int32 Foot = INDEX_NONE;
    int32 Depth = 0;
};

FIntPoint Texel(const FCorner& Corner)
{
    return FIntPoint(FMath::RoundToInt(Corner.UV.X * 2048), FMath::RoundToInt(Corner.UV.Y * 2048));
}

struct FCandidate
{
    int32 Part;
    double Along;
    double Priority;
};

FWeights Blend(const FWeights& A, const FWeights& B, float Alpha)
{
    TArray<TPair<int32, float>, TInlineAllocator<8>> Parts;
    auto Append = [&](const FWeights& W, float Scale) {
        for (int32 I = 0; I < 4; ++I)
        {
            const float Value = W.Values[I] * Scale;
            if (Value <= 0.f) continue;
            if (auto* Entry = Parts.FindByPredicate([&](const auto& Pair) { return Pair.Key == W.Joints[I]; }))
                Entry->Value += Value;
            else Parts.Emplace(W.Joints[I], Value);
        }
    };
    Append(A, 1.f - Alpha);
    Append(B, Alpha);
    Parts.Sort([](const auto& L, const auto& R) { return L.Value == R.Value ? L.Key < R.Key : L.Value > R.Value; });
    const int32 Count = FMath::Min(4, Parts.Num());
    float Total = 0.f;
    for (int32 I = 0; I < Count; ++I) Total += Parts[I].Value;
    FWeights Out;
    for (int32 I = 0; I < Count; ++I)
    {
        Out.Joints[I] = Parts[I].Key;
        Out.Values[I] = Parts[I].Value / Total;
    }
    return Out;
}
}

FWeights FTree::Weigh(int32 Index, const FVector3d& Point) const
{
    const FPart& Part = Parts[Index];
    if (Part.Bones.IsEmpty()) return Part.Fork;
    const double Along = FVector3d::DotProduct(Point - Part.Foot, Part.Axis);
    const auto Project = [&](int32 Bone) { return FVector3d::DotProduct(Bones[Bone].Pivot - Part.Foot, Part.Axis); };
    int32 Previous = Part.Bones[0];
    double Start = Project(Previous);
    const double ForkEnd = Part.Bones.Num() > 1 ? Project(Part.Bones[1]) : Part.Length;
    FWeights Span;
    for (const int32 Bone : Part.Bones)
    {
        const double End = Project(Bone);
        if (Along < End && End > Start)
        {
            const float T = float(FMath::Clamp((Along - Start) / (End - Start), 0., 1.));
            Span = {{Previous, Bone}, {1.f - T, T}};
            break;
        }
        Previous = Bone;
        Start = End;
        Span = {{Previous}};
    }
    // At a fork the new branch starts in the same skinning pose as the wood it touches.
    if (ForkEnd > 0. && Along < ForkEnd)
        return Blend(Part.Fork, Span, float(FMath::Clamp(Along / ForkEnd, 0., 1.)));
    return Span;
}

bool Build(TConstArrayView<FCorner> Corners, TConstArrayView<FTriangle> Triangles, int32 Budget, FTree& Out, int32 SprayBudget)
{
    using namespace UE::Geometry;
    Out = {};
    if (Corners.IsEmpty() || Triangles.IsEmpty() || Budget < 2) return false;

    TMap<TPair<int32, FIntVector>, int32> Welded;
    TArray<int32> Links;
    Links.Init(INDEX_NONE, Corners.Num());
    auto Find = [&Links](int32 Index) {
        while (Links[Index] != Index)
        {
            Links[Index] = Links[Links[Index]];
            Index = Links[Index];
        }
        return Index;
    };
    auto Unite = [&](int32 A, int32 B) { Links[Find(A)] = Find(B); };
    FDynamicMesh3 Surface;
    for (const FTriangle& Face : Triangles)
    {
        FIndex3i SurfaceVertices;
        for (int32 K = 0; K < 3; ++K)
        {
            const int32 Index = Face.Corners[K];
            if (!Corners.IsValidIndex(Index)) return false;
            const FVector3d P = Corners[Index].Position;
            if (P.ContainsNaN()) return false;
            if (Links[Index] == INDEX_NONE) Links[Index] = Index;
            const FIntVector Q(FMath::RoundToInt(P.X * 10), FMath::RoundToInt(P.Y * 10), FMath::RoundToInt(P.Z * 10));
            Unite(Index, Welded.FindOrAdd({Face.Slot, Q}, Index));
            SurfaceVertices[K] = Surface.AppendVertex(P);
        }
        Unite(Face.Corners.X, Face.Corners.Y);
        Unite(Face.Corners.X, Face.Corners.Z);
        Surface.AppendTriangle(SurfaceVertices);
    }

    TMap<int32, int32> ByRoot;
    TArray<FPiece> Pieces;
    TBitArray<> Used(false, Corners.Num());
    for (const FTriangle& Face : Triangles)
    {
        const int32 Root = Find(Face.Corners.X);
        const int32 Part = ByRoot.FindOrAdd(Root, Pieces.Num());
        if (Part == Pieces.Num())
        {
            Pieces.Emplace();
            Pieces.Last().Slot = Face.Slot;
            Out.Parts.Emplace();
            Out.Parts.Last().bCard = Face.bCard;
        }
        FPiece& Piece = Pieces[Part];
        const FVector3d P = Corners[Face.Corners.X].Position;
        Piece.Area += FVector3d::CrossProduct(Corners[Face.Corners.Y].Position - P, Corners[Face.Corners.Z].Position - P).Length() * .5;
        for (int32 K = 0; K < 3; ++K)
            if (!Used[Face.Corners[K]])
            {
                Used[Face.Corners[K]] = true;
                Piece.Corners.Add(Face.Corners[K]);
            }
        Out.TriangleParts.Add(Part);
    }

    TArray<int32> Order;
    for (int32 I = 0; I < Pieces.Num(); ++I) Order.Add(I);
    Order.StableSort([&](int32 A, int32 B) {
        if (Out.Parts[A].bCard != Out.Parts[B].bCard) return !Out.Parts[A].bCard;
        return Pieces[A].Area > Pieces[B].Area;
    });
    int32 Trunk = Order[0];
    const bool bCardOnly = Out.Parts[Trunk].bCard;
    if (bCardOnly)
    {
        if (SprayBudget <= 0) return false;
        // A plant made of cards has a support axis for the sprays even without drawn wood.
        Trunk = Pieces.Num();
        Order.Insert(Trunk, 0);
        FPiece& Support = Pieces.AddDefaulted_GetRef();
        for (int32 I = 0; I < Corners.Num(); ++I)
            if (Used[I]) Support.Corners.Add(I);
        Out.Parts.Emplace();
    }

    FDynamicMeshAABBTree3 Tree(&Surface, true);
    auto Nearest = [&](const FVector3d& At, TFunction<bool(int32)> Filter, double Limit, double& Distance) {
        IMeshSpatial::FQueryOptions Options;
        Options.MaxDistance = Limit;
        Options.TriangleFilterF = MoveTemp(Filter);
        double Squared = 0;
        const int32 T = Tree.FindNearestTriangle(At, Squared, Options);
        Distance = T == INDEX_NONE ? Limit : FMath::Sqrt(Squared);
        return T;
    };
    TMap<FString, TArray<int32>> Templates;
    for (int32 P = 0; P < Pieces.Num(); ++P)
    {
        if (!Out.Parts[P].bCard) continue;
        TArray<FIntPoint> UV;
        for (const int32 C : Pieces[P].Corners) UV.AddUnique(Texel(Corners[C]));
        UV.Sort([](const FIntPoint& A, const FIntPoint& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; });
        FString Key = LexToString(Pieces[P].Slot);
        for (const FIntPoint& P2 : UV) Key += P2.ToString();
        Templates.FindOrAdd(Key).Add(P);
    }
    for (const auto& Entry : Templates)
    {
        TMap<FIntPoint, TArray<double>> Scores;
        for (int32 P : Entry.Value)
            for (int32 C : Pieces[P].Corners)
            {
                double Gap;
                Nearest(Corners[C].Position, [&](int32 T) {
                    const int32 Parent = Out.TriangleParts[T];
                    return Parent != P && (!Out.Parts[Parent].bCard || Pieces[Parent].Area > Pieces[P].Area);
                }, 100., Gap);
                Scores.FindOrAdd(Texel(Corners[C])).Add(Gap);
            }
        FIntPoint Best = FIntPoint::ZeroValue;
        double BestScore = TNumericLimits<double>::Max();
        for (auto& Pair : Scores)
        {
            auto& Gaps = Pair.Value;
            Gaps.Sort();
            const double Score = Gaps[Gaps.Num() / 2];
            if (Score < BestScore || (Score == BestScore && (Pair.Key.X < Best.X || (Pair.Key.X == Best.X && Pair.Key.Y < Best.Y))))
            {
                Best = Pair.Key;
                BestScore = Score;
            }
        }
        for (const int32 P : Entry.Value)
            for (const int32 C : Pieces[P].Corners)
                if (Texel(Corners[C]) == Best)
                {
                    Pieces[P].Foot = C;
                    break;
                }
    }

    TBitArray<> Attached(false, Pieces.Num());
    for (int32 P : Order)
    {
        FPiece& Piece = Pieces[P];
        FPart& Part = Out.Parts[P];
        double Lowest = TNumericLimits<double>::Max();
        FVector3d Mean = FVector3d::ZeroVector;
        for (int32 C : Piece.Corners)
        {
            Lowest = FMath::Min(Lowest, Corners[C].Position.Z);
            Mean += Corners[C].Position;
        }
        Mean /= Piece.Corners.Num();
        Part.Centre = Mean;
        const auto Eligible = [&](int32 T) { return Attached[Out.TriangleParts[T]]; };
        if (Piece.Foot == INDEX_NONE)
        {
            Piece.Foot = Piece.Corners[0];
            double BestGap = TNumericLimits<double>::Max();
            for (const int32 C : Piece.Corners)
            {
                double Gap = Corners[C].Position.Z - Lowest;
                if (P != Trunk) Nearest(Corners[C].Position, Eligible, 150., Gap);
                if (Gap < BestGap)
                {
                    BestGap = Gap;
                    Piece.Foot = C;
                }
            }
        }
        Part.Foot = Corners[Piece.Foot].Position;
        if (P == Trunk)
        {
            FVector3d Base = FVector3d::ZeroVector;
            int32 Count = 0;
            for (int32 C : Piece.Corners)
                if (Corners[C].Position.Z <= Lowest + 1.)
                {
                    Base += Corners[C].Position;
                    ++Count;
                }
            Part.Foot = Base / Count;
        }
        else
        {
            double Gap;
            int32 Hit = Nearest(Part.Foot, Eligible, 150., Gap);
            if (Hit != INDEX_NONE)
            {
                auto PhaseGap = [&](int32 T) {
                    return FMath::Min3(FMath::Abs(int32(Corners[Triangles[T].Corners.X].Phase) - Corners[Piece.Foot].Phase),
                        FMath::Abs(int32(Corners[Triangles[T].Corners.Y].Phase) - Corners[Piece.Foot].Phase),
                        FMath::Abs(int32(Corners[Triangles[T].Corners.Z].Phase) - Corners[Piece.Foot].Phase));
                };
                int32 BestPhase = PhaseGap(Hit);
                const FAxisAlignedBox3d Contact(Part.Foot - FVector3d(Gap + 1.), Part.Foot + FVector3d(Gap + 1.));
                // Contact distance admits candidates. Only the phase orders candidates in that band.
                IMeshSpatial::FQueryOptions Options;
                Options.TriangleFilterF = Eligible;
                Tree.ForEachTriangleInLeavesOverlappingBox(Contact, [&](int32 T, bool) {
                    const auto& F = Triangles[T];
                    const FVector3d Closest = FMath::ClosestPointOnTriangleToPoint(Part.Foot, Corners[F.Corners.X].Position,
                        Corners[F.Corners.Y].Position, Corners[F.Corners.Z].Position);
                    const int32 Phase = PhaseGap(T);
                    if (Phase < BestPhase && FVector3d::DistSquared(Part.Foot, Closest) <= FMath::Square(Gap + 1.))
                    {
                        Hit = T;
                        BestPhase = Phase;
                    }
                }, Options);
                Part.Parent = Out.TriangleParts[Hit];
                Piece.Depth = Pieces[Part.Parent].Depth + 1;
            }
            else if (bCardOnly) Part.Parent = Trunk;
        }
        Part.Axis = (Mean - Part.Foot).GetSafeNormal();
        if (Part.Axis.IsNearlyZero()) Part.Axis = FVector3d::UpVector;
        for (int32 C : Piece.Corners)
            Piece.Length = FMath::Max(Piece.Length, FVector3d::DotProduct(Corners[C].Position - Part.Foot, Part.Axis));
        Part.Length = Piece.Length;
        double RadiusSquared = 0.;
        for (int32 C : Piece.Corners)
        {
            const FVector3d Offset = Corners[C].Position - Part.Foot;
            RadiusSquared += FVector3d::CrossProduct(Offset, Part.Axis).SquaredLength();
        }
        Part.Thickness = 2. * FMath::Sqrt(RadiusSquared / Piece.Corners.Num());
        Piece.HangingArea = Piece.Area;
        Attached[P] = true;
    }
    for (int32 I = Order.Num() - 1; I >= 0; --I)
    {
        const int32 P = Order[I];
        if (Out.Parts[P].Parent != INDEX_NONE) Pieces[Out.Parts[P].Parent].HangingArea += Pieces[P].HangingArea;
    }

    const double Step = FMath::Max(2., Pieces[Trunk].Length / FMath::Max(2, Budget / 4));
    TArray<FCandidate> Candidates;
    for (int32 P : Order)
    {
        if (Out.Parts[P].bCard) continue;
        const FPiece& Piece = Pieces[P];
        const int32 Count = FMath::Clamp(FMath::CeilToInt(Piece.Length / Step), 1, Budget);
        for (int32 K = P == Trunk ? 1 : 0; K < Count; ++K)
            Candidates.Add({P, K * Step, P == Trunk ? TNumericLimits<double>::Max() : Piece.HangingArea / (K + 1)});
    }
    Candidates.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Priority > B.Priority; });
    int32 Selected = FMath::Min(Budget - 1, Candidates.Num());
    for (;;)
    {
        TArray<TArray<double>> Segments;
        Segments.SetNum(Pieces.Num());
        for (int32 I = 0; I < Selected; ++I) Segments[Candidates[I].Part].Add(Candidates[I].Along);

        Out.Bones.Reset();
        Out.Bones.Add({Out.Parts[Trunk].Foot, Out.Parts[Trunk].Axis, INDEX_NONE, EWindGroup::Trunk, Trunk});
        for (int32 P : Order)
        {
            FPart& Part = Out.Parts[P];
            Part.Bones.Reset();
            Part.Fork = Part.Parent != INDEX_NONE ? Out.Weigh(Part.Parent, Part.Foot) : FWeights();
            int32 Parent = 0;
            float Dominance = 0.f;
            for (int32 J = 0; J < 4; ++J)
                if (Part.Fork.Values[J] > Dominance)
                {
                    Parent = Part.Fork.Joints[J];
                    Dominance = Part.Fork.Values[J];
                }
            Segments[P].Sort();
            for (double Along : Segments[P])
            {
                if (Out.Bones.Num() == Budget) break;
                const FVector3d Pivot = Part.Foot + Part.Axis * Along;
                if (FVector3d::DistSquared(Pivot, Out.Bones[Parent].Pivot) < 1.) continue;
                const EWindGroup Group = P == Trunk ? EWindGroup::Trunk : Pieces[P].Depth > 1 ? EWindGroup::Twig : EWindGroup::Limb;
                Parent = Out.Bones.Add({Pivot, Part.Axis, Parent, Group, P});
                Part.Bones.Add(Parent);
            }
        }
        if (Out.Bones.Num() == Budget || Selected == Candidates.Num()) break;
        // Fill slots freed by coincident pivots. Rebind descendants to the final set of bones.
        Selected = FMath::Min(Candidates.Num(), Selected + Budget - Out.Bones.Num());
    }
    if (SprayBudget <= 0) return true;
    struct FSpray
    {
        int32 Wood;
        TArray<int32> Cards;
        FBox Bounds{ForceInit};
    };
    TArray<FSpray> Sprays;
    TMap<int32, int32> ByWood;
    for (int32 P : Order)
    {
        if (!Out.Parts[P].bCard) continue;
        int32 Wood = Out.Parts[P].Parent;
        while (Wood != INDEX_NONE && (Out.Parts[Wood].bCard || (Wood != Trunk && Out.Parts[Wood].Bones.IsEmpty())))
            Wood = Out.Parts[Wood].Parent;
        if (Wood == INDEX_NONE) Wood = Trunk;
        const int32 Index = ByWood.FindOrAdd(Wood, Sprays.Num());
        if (Index == Sprays.Num()) Sprays.Add({Wood});
        Sprays[Index].Cards.Add(P);
        Sprays[Index].Bounds += Out.Parts[P].Centre;
    }
    // Keep an independent spray on each animated branch. Divide the largest remaining groups in space.
    while (Sprays.Num() < SprayBudget)
    {
        int32 BestSpray = INDEX_NONE;
        double LargestSpread = 0.;
        for (int32 I = 0; I < Sprays.Num(); ++I)
        {
            const double Spread = Sprays[I].Bounds.GetSize().GetMax() * FMath::Sqrt(double(Sprays[I].Cards.Num()));
            if (Sprays[I].Cards.Num() > 1 && Spread > LargestSpread)
            {
                BestSpray = I;
                LargestSpread = Spread;
            }
        }
        if (BestSpray == INDEX_NONE) break;
        FSpray& A = Sprays[BestSpray];
        const FVector Range = A.Bounds.GetSize();
        const int32 Axis = Range.X >= Range.Y && Range.X >= Range.Z ? 0 : Range.Y >= Range.Z ? 1 : 2;
        A.Cards.StableSort([&](int32 Left, int32 Right) { return Out.Parts[Left].Centre[Axis] < Out.Parts[Right].Centre[Axis]; });
        FSpray B{A.Wood};
        const int32 Half = A.Cards.Num() / 2;
        B.Cards.Append(A.Cards.GetData() + Half, A.Cards.Num() - Half);
        A.Cards.SetNum(Half);
        A.Bounds = FBox(ForceInit);
        for (int32 Card : A.Cards) A.Bounds += Out.Parts[Card].Centre;
        for (int32 Card : B.Cards) B.Bounds += Out.Parts[Card].Centre;
        Sprays.Add(MoveTemp(B));
    }
    for (const FSpray& Spray : Sprays)
    {
        FVector Anchor = FVector::ZeroVector, Centre = FVector::ZeroVector;
        for (int32 Card : Spray.Cards)
        {
            Anchor += Out.Parts[Card].Foot;
            Centre += Out.Parts[Card].Centre;
        }
        Anchor /= Spray.Cards.Num();
        Centre /= Spray.Cards.Num();
        int32 Limb = Spray.Wood;
        if (bCardOnly)
        {
            FPart Support;
            Support.Parent = Trunk;
            Support.Foot = Out.Parts[Trunk].Foot;
            Support.Centre = Centre;
            const FVector Offset = Anchor - Support.Foot;
            Support.Length = Offset.Length();
            Support.Axis = Offset.GetSafeNormal(SMALL_NUMBER, FVector::UpVector);
            Support.Thickness = FMath::Sqrt(Spray.Bounds.GetSize().SquaredLength() / 3.);
            Limb = Out.Parts.Num();
            const int32 Bone = Out.Bones.Add({Anchor, Support.Axis, 0, EWindGroup::Limb, Limb});
            Support.Bones.Add(Bone);
            Out.Parts.Add(MoveTemp(Support));
        }
        const FWeights ParentWeights = Out.Weigh(Spray.Wood, Anchor);
        int32 Strongest = 0;
        for (int32 I = 1; I < 4; ++I)
            if (ParentWeights.Values[I] > ParentWeights.Values[Strongest]) Strongest = I;
        FVector Axis = (Centre - Anchor).GetSafeNormal();
        if (Axis.IsNearlyZero()) Axis = Out.Parts[Limb].Axis;
        const int32 ParentBone = bCardOnly ? Out.Parts[Limb].Bones[0] : ParentWeights.Joints[Strongest];
        const int32 Bone = Out.Bones.Add({Anchor, Axis, ParentBone, EWindGroup::Twig, Limb, true});
        for (int32 Card : Spray.Cards) Out.Parts[Card].Fork = FWeights{{Bone, 0, 0, 0}, {1, 0, 0, 0}};
    }
    return true;
}
}
