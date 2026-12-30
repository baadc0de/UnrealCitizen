#if WITH_EDITOR
#include "SCTreeWindFit.h"
#include "SCTreeBeam.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Distance/DistTriangle3Triangle3.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "SCMeshes.h"
#include "SCTreeSkeleton.h"
#include "StaticMeshAttributes.h"

namespace SCTreeWindFit
{
namespace
{
constexpr int32 FrameCount = 32 * FrameRate;
struct FWindMaterial
{
    float Flexibility = 0, Rate = 0, Scale2 = 0, Inertia = 0, Pivot = 0, NoiseRate = 0, Noise = 0, Detail = 0;
};
struct FSample
{
    FVector Position;
    double Flexibility, Phase, Flutter, Area;
    int32 Slot;
};

FWindMaterial WindMaterial(const UMaterialInterface* Material)
{
    FWindMaterial Wind;
    if (!Material) return Wind;
    Material->GetScalarParameterValue(FName(TEXT("Wind_AssetFlexibiliy")), Wind.Flexibility);
    Material->GetScalarParameterValue(FName(TEXT("Wind_AssetScale")), Wind.Rate);
    Wind.Rate = 10.f - Wind.Rate;
    Material->GetScalarParameterValue(FName(TEXT("Wind_AssetScale2")), Wind.Scale2);
    Material->GetScalarParameterValue(FName(TEXT("Wind_AssetInertia")), Wind.Inertia);
    Material->GetScalarParameterValue(FName(TEXT("Wind_PivotRotationInfluence")), Wind.Pivot);
    Material->GetScalarParameterValue(FName(TEXT("Wind_AssetNoiseFreq")), Wind.NoiseRate);
    Material->GetScalarParameterValue(FName(TEXT("Wind_AssetNoiseIntensity")), Wind.Noise);
    Material->GetScalarParameterValue(FName(TEXT("Wind_DetailWindResponse")), Wind.Detail);
    return Wind;
}

// Match M_SC_Vegetation's WIND at the reference instance phase (0, 0).
FVector MaterialOffset(const FSample& S, const FWindMaterial& M, FVector Along, double Speed, double Time)
{
    const FVector Across(-Along.Y, Along.X, 0.);
    const double P = 3.14159 * S.Phase - M.Inertia * S.Flexibility;
    const double T = Time * .875 * M.Rate;
    const double Wave = FMath::Sin(T + P) + FMath::Sin(1.57 * T + 1.3 * P) + FMath::Sin(M.Scale2 * T + 1.7 * P);
    const double Lever = FMath::Square(1. + .025 * Speed * M.Flexibility * FMath::Square(S.Flexibility));
    const double Push = .2 * M.Flexibility * Speed * Lever * (Lever - 1.);
    const FVector Rest = S.Position * .01;
    FVector Bent = Rest + Push * (Along * (.3 * Speed + Wave) + Across * FMath::Sin(.7 * T + 2. * P));
    Bent = FMath::Lerp(Bent, Bent * (Rest.Length() / FMath::Max(Bent.Length(), 1.e-4)), M.Pivot);
    const double Gust = FMath::Min(Speed, 1.) * FMath::Lerp(FMath::Max(Speed, 2.), FMath::Max(1., 10. * FMath::Pow(Speed * .1, .75)), M.Detail);
    const double Offset = FVector::DotProduct(Rest, FVector(.7));
    const FVector Oscillators = FVector(1.975, .793, .75) * (Time * M.NoiseRate) + FVector(1., 1., .5) * P + FVector(Offset);
    Bent += FVector(FMath::Sin(6.28319 * Oscillators.X), FMath::Sin(6.28319 * Oscillators.Y), FMath::Sin(6.28319 * Oscillators.Z))
        * (.025 * S.Flutter * M.Noise * Gust);
    return (Bent - Rest) * 100.;
}


struct FWeightedPoint
{
    FVector Position = FVector::ZeroVector;
    double Area = 0.;

    void Add(FVector P, double W) { Position += P * W; Area += W; }
};

struct FBand
{
    TArray<FWeightedPoint> Bones;
    double Area = 0.;

    void Add(FVector P, const FSCVertexWeights& Skin, double Weight)
    {
        double Sum = 0.;
        for (const float W : Skin.Weights) Sum += W;
        if (Sum <= 0.) return;
        for (int32 I = 0; I < 4; ++I) Bones[Skin.Joints[I]].Add(P, Weight * Skin.Weights[I] / Sum);
        Area += Weight;
    }

    FVector Offset(TConstArrayView<FTransform> Pose) const
    {
        FVector Total = FVector::ZeroVector;
        for (int32 I = 0; I < Bones.Num(); ++I)
            Total += Pose[I].TransformVector(Bones[I].Position) - Bones[I].Position + Pose[I].GetTranslation() * Bones[I].Area;
        return Area > 0. ? Total / Area : FVector::ZeroVector;
    }
};

struct FSeries
{
    double Sum = 0., Squares = 0., AtPeak = 0.;
    void Add(double Value, bool bPeak)
    {
        Sum += Value;
        Squares += Value * Value;
        if (bPeak) AtPeak = Value;
    }
    double RMS() const
    {
        return FMath::Sqrt(FMath::Max(0., Squares / (FrameCount + 1) - FMath::Square(Sum / (FrameCount + 1))));
    }
};

void SampleArea(TArray<FSample>& Samples, double Area)
{
    constexpr int32 Count = 512;
    TArray<FSample> Chosen;
    Chosen.Reserve(Count);
    int32 Index = 0;
    double Covered = Samples[0].Area;
    for (int32 I = 0; I < Count; ++I)
    {
        const double Target = Area * (I + .5) / Count;
        while (Covered < Target && Index + 1 < Samples.Num()) Covered += Samples[++Index].Area;
        Chosen.Add(Samples[Index]);
    }
    Samples = MoveTemp(Chosen);
}

FVector SkinPoint(FVector Point, const SCTreeSkeleton::FWeights& Weights, TConstArrayView<FTransform> Pose)
{
    FVector Result = FVector::ZeroVector;
    for (int32 I = 0; I < 4; ++I) Result += Pose[Weights.Joints[I]].TransformPosition(Point) * Weights.Values[I];
    return Result;
}

void MeasureContacts(const SCTreeSkeleton::FTree& Tree, const TBitArray<>& VisibleCards,
                     TConstArrayView<FTransform> Old, TConstArrayView<FTransform> New)
{
    using namespace UE::Geometry;
    struct FCard
    {
        int32 Part = INDEX_NONE;
        FBox Bounds{ForceInit};
        TArray<TTriangle3<double>, TInlineAllocator<4>> Faces;
    };
    TMap<int32, FCard> Cards;
    for (const auto& Face : Tree.CardFaces)
    {
        if (!VisibleCards[Face.Part] || FVector::CrossProduct(Face.Points[1] - Face.Points[0],
            Face.Points[2] - Face.Points[0]).SizeSquared() <= UE_SMALL_NUMBER) continue;
        FCard& Card = Cards.FindOrAdd(Face.Part);
        Card.Part = Face.Part;
        Card.Faces.Emplace(Face.Points[0], Face.Points[1], Face.Points[2]);
        for (const FVector& P : Face.Points) Card.Bounds += P;
    }
    TArray<FCard> Ordered;
    Cards.GenerateValueArray(Ordered);
    Ordered.Sort([](const FCard& A, const FCard& B) { return A.Bounds.Min.X < B.Bounds.Min.X; });
    TArray<double> Gaps[3];
    for (int32 I = 0; I < Ordered.Num(); ++I)
    {
        const auto& A = Ordered[I];
        const FBox Search = A.Bounds.ExpandBy(10.);
        for (int32 J = I + 1; J < Ordered.Num() && Ordered[J].Bounds.Min.X <= Search.Max.X; ++J)
        {
            const auto& B = Ordered[J];
            if (!Search.Intersect(B.Bounds)) continue;
            double ClosestSq = 100. + UE_SMALL_NUMBER;
            FVector P = FVector::ZeroVector, Q = FVector::ZeroVector;
            for (const auto& TriangleA : A.Faces)
                for (const auto& TriangleB : B.Faces)
                {
                    TDistTriangle3Triangle3<double> Distance(TriangleA, TriangleB);
                    const double Squared = Distance.GetSquared();
                    if (Squared >= ClosestSq) continue;
                    ClosestSq = Squared;
                    P = Distance.TriangleClosest[0];
                    Q = Distance.TriangleClosest[1];
                }
            if (ClosestSq > 100.) continue;
            Gaps[0].Add(FMath::Sqrt(ClosestSq));
            const auto WA = Tree.Parts[A.Part].Fork, WB = Tree.Parts[B.Part].Fork;
            const TConstArrayView<FTransform> Poses[] = {Old, New};
            for (int32 Case = 0; Case < 2; ++Case)
                Gaps[Case + 1].Add(FVector::Dist(SkinPoint(P, WA, Poses[Case]), SkinPoint(Q, WB, Poses[Case])));
        }
    }
    for (int32 I = 0; I < UE_ARRAY_COUNT(Gaps); ++I)
    {
        auto& Values = Gaps[I];
        if (Values.IsEmpty()) continue;
        Values.Sort();
        UE_LOGF(LogTemp, Display, "TREECONTACT pose=%d pairs=%d median_cm=%.3f p99_cm=%.3f", I, Values.Num(),
            Values[Values.Num() / 2], Values[FMath::CeilToInt(.99 * Values.Num()) - 1]);
    }
}

int32 WoodParent(const SCTreeSkeleton::FTree& Tree, int32 Part)
{
    while (Part != INDEX_NONE && Tree.Parts[Part].bCard) Part = Tree.Parts[Part].Parent;
    return Part;
}

}
bool Measure(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
             FVector Direction, FFit& Fit)
{
    const FMeshDescription& D = Derived.Description;
    FStaticMeshConstAttributes Attr(D);
    const auto Positions = Attr.GetVertexPositions();
    const auto UVs = Attr.GetVertexInstanceUVs();
    const FBox Bounds = Static.GetStaticMesh()->GetBoundingBox();
    const double Height = Bounds.Max.Z - Bounds.Min.Z;
    const int32 NumBones = Tree.Bones.Num();
    if (Height <= 0. || NumBones < 2) return false;
    const FVector Origin(Tree.Bones[0].Pivot.X, Tree.Bones[0].Pivot.Y, Bounds.Min.Z);
    TArray<FWindMaterial> Materials;
    for (int32 Slot = 0; Slot < Static.GetNumMaterials(); ++Slot) Materials.Add(WindMaterial(Static.GetMaterial(Slot)));

    TSet<int32> LeafWood;
    for (const auto& Card : Tree.CardFaces)
    {
        const int32 Wood = WoodParent(Tree, Card.Part);
        if (Wood != INDEX_NONE && Tree.Parts[Wood].Parent != INDEX_NONE) LeafWood.Add(Wood);
    }
    TArray<int32> Longest = LeafWood.Array();
    Longest.Sort([&](int32 A, int32 B) {
        return Tree.Parts[A].Length == Tree.Parts[B].Length ? A < B : Tree.Parts[A].Length > Tree.Parts[B].Length;
    });
    Longest.SetNum(FMath::Min(3, Longest.Num()));
    TArray<int32> LeafBranch;
    LeafBranch.Init(INDEX_NONE, Tree.Parts.Num());
    TArray<FVector2d> BranchRanges;
    BranchRanges.Init(FVector2d(TNumericLimits<double>::Max(), -TNumericLimits<double>::Max()), Longest.Num());
    for (const auto& Card : Tree.CardFaces)
    {
        int32 P = Tree.Parts[Card.Part].Parent;
        int32 B = INDEX_NONE;
        while (P != INDEX_NONE && (B = Longest.IndexOfByKey(P)) == INDEX_NONE) P = Tree.Parts[P].Parent;
        if (B == INDEX_NONE) continue;
        LeafBranch[Card.Part] = B;
        const auto& Wood = Tree.Parts[P];
        for (const FVector& Point : Card.Points)
        {
            const double Along = FVector::DotProduct(Point - Wood.Foot, Wood.Axis);
            BranchRanges[B].X = FMath::Min(BranchRanges[B].X, Along);
            BranchRanges[B].Y = FMath::Max(BranchRanges[B].Y, Along);
        }
    }

    TArray<FBand> Bands;
    Bands.SetNum(13 + Longest.Num() * 3); // height deciles, pooled branch thirds, individual branch thirds
    for (auto& Band : Bands) Band.Bones.SetNum(NumBones);
    FBand Reference[2];
    for (auto& Band : Reference) Band.Bones.SetNum(NumBones);
    TArray<FSample> Samples[2];
    TBitArray<> VisibleCards(false, Tree.Parts.Num());
    for (FTriangleID Id : D.Triangles().GetElementIDs())
    {
        const int32 Slot = D.GetTrianglePolygonGroup(Id).GetValue();
        const auto* Part = Tree.RenderParts.Find(Id);
        if (!Part || !Materials.IsValidIndex(Slot)) return false;
        const auto Corners = D.GetTriangleVertexInstances(Id);
        FVector Points[3];
        for (int32 I = 0; I < 3; ++I) Points[I] = FVector(Positions[D.GetVertexInstanceVertex(Corners[I])]);
        const double Area = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).Length() / 6.;
        if (Area <= UE_SMALL_NUMBER) continue;
        if (Tree.Parts[*Part].bCard) VisibleCards[*Part] = true;
        for (int32 I = 0; I < 3; ++I)
        {
            const FVector P = Points[I];
            const auto* Skin = Derived.SkinWeights.Find(D.GetVertexInstanceVertex(Corners[I]));
            if (!Skin) continue;
            const double H = (P.Z - Origin.Z) / Height;
            Bands[FMath::Clamp(FMath::FloorToInt(H * 10.), 0, 9)].Add(P, *Skin, Area);
            const int32 B = LeafBranch[*Part];
            if (B != INDEX_NONE)
            {
                const auto& Wood = Tree.Parts[Longest[B]];
                const double Along = FVector::DotProduct(P - Wood.Foot, Wood.Axis);
                const auto Range = BranchRanges[B];
                const int32 Third = FMath::Clamp(FMath::FloorToInt(3. * (Along - Range.X) / FMath::Max(1., Range.Y - Range.X)), 0, 2);
                Bands[10 + Third].Add(P, *Skin, Area);
                Bands[13 + 3 * B + Third].Add(P, *Skin, Area);
            }
            const int32 R = H >= .9 ? 1 : (FMath::Abs(H - .5) <= .05 ? 0 : INDEX_NONE);
            if (R == INDEX_NONE) continue;
            Reference[R].Add(P, *Skin, Area);
            const FVector2f Wind = UVs.Get(Corners[I], 2);
            Samples[R].Add({P, Wind.X, Wind.Y, UVs.Get(Corners[I], 3).X, Area, Slot});
        }
    }
    TArray<FVector> Centres;
    TArray<FVector2d> OldBasis;
    for (int32 B = 0; B < NumBones; ++B)
    {
        FWeightedPoint Carried;
        for (int32 Band = 0; Band < 10; ++Band)
        {
            Carried.Position += Bands[Band].Bones[B].Position;
            Carried.Area += Bands[Band].Bones[B].Area;
        }
        Centres.Add(Carried.Area > 0. ? Carried.Position / Carried.Area : Tree.Bones[B].Pivot);
        const double H = FMath::Clamp((Tree.Bones[B].Pivot.Z - Origin.Z) / Height, 0., 1.);
        OldBasis.Add({H * H, H * H * H});
    }
    FVector2d OldBand[2] = {FVector2d::ZeroVector, FVector2d::ZeroVector};
    for (int32 I = 0; I < 2; ++I)
    {
        if (Samples[I].IsEmpty()) return false;
        SampleArea(Samples[I], Reference[I].Area);
        for (int32 B = 0; B < NumBones; ++B) OldBand[I] += OldBasis[B] * (Reference[I].Bones[B].Area / Reference[I].Area);
    }
    const double Det = OldBand[0].X * OldBand[1].Y - OldBand[0].Y * OldBand[1].X;
    if (FMath::Abs(Det) < UE_KINDA_SMALL_NUMBER) return false;

    TArray<FTransform> Pose;
    Pose.Init(FTransform::Identity, NumBones);
    auto Apply = [&](FVector Angle) {
        const SCTreeBeam::FBeam Beam{Origin, Height, Angle};
        // The common root holds the foot of the tree fixed.
        for (int32 B = 1; B < NumBones; ++B) Pose[B] = Beam.At(Centres[B]);
    };
    Apply(Direction * .001);
    const double Elasticity = FVector::DotProduct(Reference[1].Offset(Pose), Direction) / .001;
    if (Elasticity <= UE_SMALL_NUMBER) return false;

    const double Speeds[] = {6., 10.};
    for (int32 Speed = 0; Speed < 2; ++Speed)
    {
        TArray<FVector> Target[2];
        int32 Peak = 0;
        FSeries Expected;
        for (int32 Frame = 0; Frame <= FrameCount; ++Frame)
        {
            for (int32 R = 0; R < 2; ++R)
            {
                FVector Sum = FVector::ZeroVector;
                for (const auto& S : Samples[R]) Sum += MaterialOffset(S, Materials[S.Slot], Direction, Speeds[Speed], double(Frame) / FrameRate);
                Target[R].Add(Sum / Samples[R].Num());
            }
            const double X = FVector::DotProduct(Target[1].Last(), Direction);
            Expected.Add(X, false);
            if (X > FVector::DotProduct(Target[1][Peak], Direction)) Peak = Frame;
        }
        if (Speed == 1) Fit.PeakFrame = Peak;
        const double Mean = Expected.Sum / (FrameCount + 1);
        TArray<FSeries> Stats[2];
        for (auto& Set : Stats) Set.SetNum(Bands.Num());
        TArray<FTransform> OldPose;
        OldPose.Init(FTransform::Identity, NumBones);
        TArray<FTransform> PeakPose[2];
        double MaxTopError = 0.;
        for (int32 Frame = 0; Frame <= FrameCount; ++Frame)
        {
            const FVector U = Target[0][Frame], V = Target[1][Frame];
            if (Speed == 1)
            {
                // Recreate the previous pivot-sampled translation fit on exactly the same skinned vertices.
                const FVector A = (U * OldBand[1].Y - V * OldBand[0].Y) / Det;
                const FVector B = (V * OldBand[0].X - U * OldBand[1].X) / Det;
                for (int32 J = 0; J < NumBones; ++J) OldPose[J].SetTranslation(A * OldBasis[J].X + B * OldBasis[J].Y);
                Fit.Tracks[2].Append(OldPose);
                for (int32 J = 0; J < Bands.Num(); ++J)
                    Stats[0][J].Add(FVector::DotProduct(Bands[J].Offset(OldPose), Direction), Frame == Peak);
                if (Frame == Peak) PeakPose[0] = OldPose;
            }
            const FVector TargetXY(V.X, V.Y, 0.);
            FVector Angle = TargetXY / Elasticity;
            for (int32 Iteration = 0; Iteration < 10; ++Iteration)
            {
                Apply(Angle);
                const FVector Error = TargetXY - Reference[1].Offset(Pose);
                const FVector Horizontal(Error.X, Error.Y, 0.);
                if (Horizontal.SizeSquared() < .0001 || Iteration == 9)
                {
                    MaxTopError = FMath::Max(MaxTopError, Horizontal.Length());
                    break;
                }
                Angle += Horizontal / Elasticity;
            }
            Fit.Tracks[Speed].Append(Pose);
            if (Speed != 1) continue;
            for (int32 J = 0; J < Bands.Num(); ++J)
                Stats[1][J].Add(FVector::DotProduct(Bands[J].Offset(Pose), Direction), Frame == Peak);
            if (Frame == Peak) PeakPose[1] = Pose;
        }
        UE_LOGF(LogTemp, Display, "TREEBEAM speed=%.0f peak_s=%.3f top_mean_m=%.3f top_rms_m=%.3f fit_error_cm=%.3f",
            Speeds[Speed], double(Peak) / FrameRate, Mean * .01, Expected.RMS() * .01, MaxTopError);
        if (Speed != 1) continue;
        for (int32 J = 0; J < Bands.Num(); ++J)
            UE_LOGF(LogTemp, Display, "TREEBAND band=%d old_m=%.3f %.3f beam_m=%.3f %.3f area=%.0f",
                J, Stats[0][J].AtPeak * .01, Stats[0][J].RMS() * .01, Stats[1][J].AtPeak * .01, Stats[1][J].RMS() * .01,
                Bands[J].Area);
        for (int32 J = 0; J < Longest.Num(); ++J)
            UE_LOGF(LogTemp, Display, "TREEBRANCH index=%d length_m=%.2f", J, Tree.Parts[Longest[J]].Length * .01);
        MeasureContacts(Tree, VisibleCards, PeakPose[0], PeakPose[1]);
    }
    return true;
}

bool MeasurePlant(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
    double ReferenceHeight, FPlantFit& Fit)
{
    const auto& Description = Derived.Description;
    const FStaticMeshConstAttributes Attributes(Description);
    const auto Positions = Attributes.GetVertexPositions();
    const auto UVs = Attributes.GetVertexInstanceUVs();
    const FBox Bounds = Static.GetStaticMesh()->GetBoundingBox();
    const int32 NumBones = Tree.Bones.Num();
    if (NumBones < 2 || UVs.GetNumChannels() < 4) return false;
    Fit.Origin = Tree.Bones[0].Pivot;
    Fit.Height = Bounds.Max.Z - Fit.Origin.Z;
    if (Fit.Height <= 0.) return false;

    TArray<FWindMaterial> Materials;
    for (int32 Slot = 0; Slot < Static.GetNumMaterials(); ++Slot) Materials.Add(WindMaterial(Static.GetMaterial(Slot)));
    FBand Whole, Crown;
    Whole.Bones.SetNum(NumBones);
    Crown.Bones.SetNum(NumBones);
    TArray<FSample> Samples;
    for (FTriangleID Id : Description.Triangles().GetElementIDs())
    {
        const auto Corners = Description.GetTriangleVertexInstances(Id);
        FVector P[3];
        for (int32 I = 0; I < 3; ++I) P[I] = FVector(Positions[Description.GetVertexInstanceVertex(Corners[I])]);
        const double Area = FVector::CrossProduct(P[1] - P[0], P[2] - P[0]).Length() / 6.;
        if (Area <= UE_SMALL_NUMBER) continue;
        const int32 Slot = Description.GetTrianglePolygonGroup(Id).GetValue();
        if (!Materials.IsValidIndex(Slot)) return false;
        for (int32 I = 0; I < 3; ++I)
        {
            const auto* Skin = Derived.SkinWeights.Find(Description.GetVertexInstanceVertex(Corners[I]));
            if (!Skin) continue;
            Whole.Add(P[I], *Skin, Area);
            if (P[I].Z < Fit.Origin.Z + .9 * Fit.Height) continue;
            Crown.Add(P[I], *Skin, Area);
            const FVector2f Wind = UVs.Get(Corners[I], 2);
            Samples.Add({P[I], Wind.X, Wind.Y, UVs.Get(Corners[I], 3).X, Area, Slot});
        }
    }
    if (Samples.IsEmpty() || Crown.Area <= 0.) return false;
    SampleArea(Samples, Crown.Area);
    for (int32 B = 0; B < NumBones; ++B)
    {
        const FWeightedPoint& Carried = Whole.Bones[B];
        Fit.Centres.Add(Carried.Area > 0. ? Carried.Position / Carried.Area : Tree.Bones[B].Pivot);
    }

    TArray<FTransform> Pose;
    Pose.Init(FTransform::Identity, NumBones);
    auto Apply = [&](FVector Angle) {
        const SCTreeBeam::FBeam Beam{Fit.Origin, Fit.Height, Angle};
        for (int32 B = 1; B < NumBones; ++B) Pose[B] = Beam.At(Fit.Centres[B]);
    };
    Apply(FVector(.001, 0, 0));
    const double Elasticity = Crown.Offset(Pose).X / .001;
    if (Elasticity <= UE_SMALL_NUMBER) return false;
    const double Rate = FMath::Clamp(FMath::Sqrt(ReferenceHeight / Fit.Height), 1., 1.6);
    for (int32 K = 0; K < UE_ARRAY_COUNT(FPlantFit::Speeds); ++K)
    {
        TArray<FVector>& Frames = Fit.TipAngles[K];
        Frames.Reserve(FPlantFit::Frames + 1);
        for (int32 I = 0; I < FPlantFit::Frames; ++I)
        {
            const double T = double(I) / FPlantFit::Rate;
            // Blend into the preceding cycle only where the two ends of the clip meet.
            constexpr double SeamSeconds = 1.5;
            const double LoopBlend = FMath::SmoothStep(FPlantFit::Seconds - SeamSeconds, double(FPlantFit::Seconds), T);
            FVector Target = FVector::ZeroVector;
            for (const FSample& Sample : Samples)
            {
                const FWindMaterial& Material = Materials[Sample.Slot];
                FVector Motion = MaterialOffset(Sample, Material, FVector::ForwardVector, FPlantFit::Speeds[K], T * Rate);
                if (LoopBlend > 0.)
                    Motion = FMath::Lerp(Motion, MaterialOffset(Sample, Material, FVector::ForwardVector, FPlantFit::Speeds[K],
                        (T - FPlantFit::Seconds) * Rate), LoopBlend);
                Target += FVector(Motion.X, Motion.Y, 0.);
            }
            Target /= Samples.Num();
            FVector Angle = (Target / Elasticity).GetClampedToMaxSize(1.0);
            for (int32 Iteration = 0; Iteration < 6; ++Iteration)
            {
                Apply(Angle);
                const FVector Error = Target - Crown.Offset(Pose);
                Angle = (Angle + FVector(Error.X, Error.Y, 0.) / Elasticity).GetClampedToMaxSize(1.0);
            }
            Frames.Add(Angle);
        }
        const FVector First = Frames[0];
        Frames.Add(First);
    }
    return true;
}

static UAnimSequence* MakeSequence(USkeletalMesh& Mesh, UObject& Outer, FName Name, EObjectFlags Flags,
    int32 Rate, int32 Frames, TConstArrayView<FTransform> SkinPoses)
{
    UAnimSequence* Sequence = NewObject<UAnimSequence>(&Outer, Name, Flags);
    Sequence->SetSkeleton(Mesh.GetSkeleton());
    Sequence->Interpolation = EAnimInterpolationType::Linear;
    auto& Controller = Sequence->GetController();
    Controller.OpenBracket(FText::FromString(TEXT("Tree wind")), false);
    Controller.InitializeModel();
    Controller.SetFrameRate(FFrameRate(Rate, 1), false);
    Controller.SetNumberOfFrames(FFrameNumber(Frames), false);
    const auto& Ref = Mesh.GetRefSkeleton();
    TArray<FTransform> GlobalRest;
    for (int32 B = 0; B < Ref.GetNum(); ++B)
    {
        const int32 Parent = Ref.GetParentIndex(B);
        const FTransform Local = Ref.GetRefBonePose()[B];
        GlobalRest.Add(Parent == INDEX_NONE ? Local : Local * GlobalRest[Parent]);
    }
    for (int32 B = 0; B < Ref.GetNum(); ++B)
    {
        const int32 Parent = Ref.GetParentIndex(B);
        TArray<FVector3f> Positions, Scales;
        TArray<FQuat4f> Rotations;
        for (int32 Frame = 0; Frame <= Frames; ++Frame)
        {
            FTransform Local = Ref.GetRefBonePose()[B];
            if (!SkinPoses.IsEmpty())
            {
                const auto* Skin = SkinPoses.GetData() + Frame * Ref.GetNum();
                const FTransform Global = GlobalRest[B] * Skin[B];
                Local = Parent == INDEX_NONE ? Global : Global.GetRelativeTransform(GlobalRest[Parent] * Skin[Parent]);
            }
            Positions.Add(FVector3f(Local.GetTranslation()));
            Scales.Add(FVector3f(Local.GetScale3D()));
            Rotations.Add(FQuat4f(Local.GetRotation()));
        }
        const FName Name = Ref.GetBoneName(B);
        Controller.AddBoneCurve(Name, false);
        Controller.SetBoneTrackKeys(Name, Positions, Rotations, Scales, false);
    }
    Controller.NotifyPopulated();
    Controller.CloseBracket(false);
    return Sequence;
}

UAnimSequence* Sequence(USkeletalMesh& Mesh, UObject& Outer, const FFit& Fit, int32 WindIndex)
{
    return WindIndex == INDEX_NONE ? MakeSequence(Mesh, Outer, NAME_None, RF_Transient, FrameRate, 1, {})
        : MakeSequence(Mesh, Outer, NAME_None, RF_Transient, FrameRate, FrameCount, Fit.Tracks[WindIndex]);
}

UAnimSequence* PlantSequence(USkeletalMesh& Mesh, UObject& Outer, FName Name, const FPlantFit& Fit, int32 Speed, double DirectionRadians)
{
    const FQuat Orient(FVector::UpVector, DirectionRadians);
    TArray<FTransform> Poses;
    Poses.Reserve((FPlantFit::Frames + 1) * Fit.Centres.Num());
    for (const FVector& Angle : Fit.TipAngles[Speed])
    {
        const SCTreeBeam::FBeam Beam{Fit.Origin, Fit.Height, Orient.RotateVector(Angle)};
        Poses.Add(FTransform::Identity);
        for (int32 B = 1; B < Fit.Centres.Num(); ++B) Poses.Add(Beam.At(Fit.Centres[B]));
    }
    return MakeSequence(Mesh, Outer, Name, RF_Public | RF_Standalone, FPlantFit::Rate, FPlantFit::Frames, Poses);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTreeWindCalibrationTest, "SCBridge.Viewer.TreeWindCalibration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCTreeWindCalibrationTest::RunTest(const FString&)
{
    const FSample Tip{FVector(0, 0, 1000), 1., 0., 0., 1., 0};
    FWindMaterial Material;
    Material.Flexibility = .5f;
    // At time zero this sample has no phase, flutter or pivot correction.
    const FVector Offset = MaterialOffset(Tip, Material, FVector::ForwardVector, 8., 0.);
    TestTrue(TEXT("Mean push uses asset flexibility and the lever uses vertex flexibility"),
        Offset.Equals(FVector(48.7872, 0, 0), 1.e-4));
    return true;
}
#endif
}
#endif
