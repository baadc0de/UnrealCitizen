#if WITH_EDITOR
#include "SCTreeWindFit.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "SCMeshes.h"
#include "SCTreeSkeleton.h"
#include "StaticMeshAttributes.h"

namespace SCTreeWindFit
{
namespace
{
constexpr int32 FrameRate = 60;
constexpr int32 FrameCount = 12 * FrameRate;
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

// Evaluate the vegetation master's WIND expression at the witness's zero instance phases.
FVector MaterialOffset(const FSample& S, const FWindMaterial& M, FVector Along, double Speed, double Time)
{
    const FVector Across(-Along.Y, Along.X, 0.);
    const double P = 3.14159 * S.Phase - M.Inertia * S.Flexibility;
    const double T = Time * .875 * M.Rate;
    const double Wave = FMath::Sin(T + P) + FMath::Sin(1.57 * T + 1.3 * P) + FMath::Sin(M.Scale2 * T + 1.7 * P);
    const double Lever = FMath::Square(1. + .025 * Speed * M.Flexibility * FMath::Square(S.Flexibility));
    const double Push = .2 * S.Flexibility * Speed * Lever * (Lever - 1.);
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

struct FBand
{
    TArray<FSample> Samples;
    FVector2d Basis = FVector2d::ZeroVector;
    double TotalArea = 0.;

    void SampleArea()
    {
        constexpr int32 Count = 512;
        TArray<FSample> Chosen;
        Chosen.Reserve(Count);
        int32 Index = 0;
        double Covered = Samples[0].Area;
        for (int32 I = 0; I < Count; ++I)
        {
            const double Target = TotalArea * (I + .5) / Count;
            while (Covered < Target && Index + 1 < Samples.Num()) Covered += Samples[++Index].Area;
            Chosen.Add(Samples[Index]);
        }
        Samples = MoveTemp(Chosen);
        Basis /= TotalArea;
    }
};
}

bool Measure(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
             FVector Direction, FFit& Fit)
{
    const FMeshDescription& D = Derived.Description;
    FStaticMeshConstAttributes Attr(D);
    const auto Positions = Attr.GetVertexPositions();
    const auto UVs = Attr.GetVertexInstanceUVs();
    const FBox Bounds = Static.GetStaticMesh()->GetBoundingBox();
    const double Base = Bounds.Min.Z;
    const double Height = Bounds.Max.Z - Base;
    if (Height <= 0.) return false;
    for (const auto& Bone : Tree.Bones)
    {
        const double H = FMath::Clamp((Bone.Pivot.Z - Base) / Height, 0., 1.);
        Fit.BoneBasis.Add({H * H, H * H * H});
    }
    TArray<FWindMaterial> Materials;
    for (int32 Slot = 0; Slot < Static.GetNumMaterials(); ++Slot) Materials.Add(WindMaterial(Static.GetMaterial(Slot)));
    double DisplacementLimit = 0.;
    for (int32 Slot = 0; Slot < Static.GetNumMaterials(); ++Slot)
        if (const auto* Material = Static.GetMaterial(Slot))
            DisplacementLimit = FMath::Max(DisplacementLimit, double(Material->GetMaxWorldPositionOffsetDisplacement()));

    FBand Bands[2];
    for (FTriangleID Id : D.Triangles().GetElementIDs())
    {
        const int32 Slot = D.GetTrianglePolygonGroup(Id).GetValue();
        if (!Materials.IsValidIndex(Slot)) continue;
        const auto Corners = D.GetTriangleVertexInstances(Id);
        FVector Points[3];
        for (int32 I = 0; I < 3; ++I) Points[I] = FVector(Positions[D.GetVertexInstanceVertex(Corners[I])]);
        const double Area = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).Length() / 6.;
        if (Area <= UE_SMALL_NUMBER) continue;
        for (int32 I = 0; I < 3; ++I)
        {
            const double H = (Points[I].Z - Base) / Height;
            const int32 Band = H >= .9 ? 1 : (FMath::Abs(H - .5) <= .05 ? 0 : INDEX_NONE);
            if (Band == INDEX_NONE) continue;
            const auto* Skin = Derived.SkinWeights.Find(D.GetVertexInstanceVertex(Corners[I]));
            if (!Skin) continue;
            FVector2d Basis = FVector2d::ZeroVector;
            for (int32 J = 0; J < 4; ++J) Basis += Fit.BoneBasis[Skin->Joints[J]] * Skin->Weights[J];
            const FVector2f Wind = UVs.Get(Corners[I], 2);
            Bands[Band].Basis += Basis * Area;
            Bands[Band].TotalArea += Area;
            Bands[Band].Samples.Add({Points[I], Wind.X, Wind.Y, UVs.Get(Corners[I], 3).X, Area, Slot});
        }
    }
    for (auto& Band : Bands)
    {
        if (Band.Samples.IsEmpty()) return false;
        Band.SampleArea();
    }
    const auto A = Bands[0].Basis, B = Bands[1].Basis;
    const double Determinant = A.X * B.Y - A.Y * B.X;
    if (FMath::Abs(Determinant) < UE_KINDA_SMALL_NUMBER) return false;
    const double Speeds[] = {6., 10.};
    for (int32 I = 0; I < 2; ++I)
    {
        TArray<FVector> Reference[2];
        TArray<FVector> Clamped[2];
        for (int32 Frame = 0; Frame <= FrameCount; ++Frame)
        {
            FVector Target[2] = {FVector::ZeroVector, FVector::ZeroVector};
            for (int32 Band = 0; Band < 2; ++Band)
            {
                FVector RawSum = FVector::ZeroVector;
                for (const auto& Sample : Bands[Band].Samples)
                {
                    const FVector P = MaterialOffset(Sample, Materials[Sample.Slot], Direction, Speeds[I], double(Frame) / FrameRate);
                    RawSum += P;
                    Target[Band] += DisplacementLimit > 0. ? P.BoundToCube(DisplacementLimit) : P;
                }
                Target[Band] /= Bands[Band].Samples.Num();
                Reference[Band].Add(RawSum / Bands[Band].Samples.Num());
                Clamped[Band].Add(Target[Band]);
                Target[Band] = Reference[Band].Last();
            }
            // Solve for one shared, smooth height curve using the actual skin weights in both bands.
            Fit.First[I].Add((Target[0] * B.Y - Target[1] * A.Y) / Determinant);
            Fit.Second[I].Add((Target[1] * A.X - Target[0] * B.X) / Determinant);
        }
        for (int32 Band = 0; Band < 2; ++Band)
        {
            const FVector Across(-Direction.Y, Direction.X, 0.);
            auto Stats = [&](const TArray<FVector>& Positions, FVector Axis) {
                double Total = 0., SquareTotal = 0.;
                for (const FVector& Position : Positions)
                {
                    const double Projected = FVector::DotProduct(Position, Axis) * .01;
                    Total += Projected;
                    SquareTotal += FMath::Square(Projected);
                }
                const double Mean = Total / Positions.Num();
                return FVector2d(Mean, FMath::Sqrt(FMath::Max(0., SquareTotal / Positions.Num() - Mean * Mean)));
            };
            TArray<FVector> Fitted;
            for (int32 Frame = 0; Frame <= FrameCount; ++Frame)
                Fitted.Add(Fit.First[I][Frame] * Bands[Band].Basis.X + Fit.Second[I][Frame] * Bands[Band].Basis.Y);
            const auto RefAlong = Stats(Reference[Band], Direction), RefAcross = Stats(Reference[Band], Across);
            const auto FitAlong = Stats(Fitted, Direction), FitAcross = Stats(Fitted, Across);
            const auto ClampedAlong = Stats(Clamped[Band], Direction), ClampedAcross = Stats(Clamped[Band], Across);
            UE_LOGF(LogTemp, Display, "TREEFIT speed=%.0f band=%d clamped=%.3f %.3f %.3f material=%.3f %.3f %.3f fit=%.3f %.3f %.3f limit_cm=%.1f",
                Speeds[I], Band, ClampedAlong.X, ClampedAlong.Y, ClampedAcross.Y, RefAlong.X, RefAlong.Y, RefAcross.Y,
                FitAlong.X, FitAlong.Y, FitAcross.Y, DisplacementLimit);
        }
    }
    return true;
}

UAnimSequence* Sequence(USkeletalMesh& Mesh, UObject& Outer, const FFit& Fit, int32 WindIndex)
{
    UAnimSequence* Sequence = NewObject<UAnimSequence>(&Outer, NAME_None, RF_Transient);
    Sequence->SetSkeleton(Mesh.GetSkeleton());
    Sequence->Interpolation = EAnimInterpolationType::Linear;
    auto& Controller = Sequence->GetController();
    Controller.OpenBracket(FText::FromString(TEXT("Tree wind proof")), false);
    Controller.InitializeModel();
    Controller.SetFrameRate(FFrameRate(FrameRate, 1), false);
    const int32 Frames = WindIndex == INDEX_NONE ? 1 : FrameCount;
    Controller.SetNumberOfFrames(FFrameNumber(Frames), false);
    const auto& Ref = Mesh.GetRefSkeleton();
    TArray<FQuat> WorldRotations;
    for (int32 Bone = 0; Bone < Ref.GetNum(); ++Bone)
    {
        const auto& Local = Ref.GetRefBonePose()[Bone];
        const int32 Parent = Ref.GetParentIndex(Bone);
        const FQuat ParentRotation = Parent == INDEX_NONE ? FQuat::Identity : WorldRotations[Parent];
        WorldRotations.Add(ParentRotation * Local.GetRotation());
        const FVector2d ParentBasis = Parent == INDEX_NONE ? FVector2d::ZeroVector : Fit.BoneBasis[Parent];
        const FVector2d Difference = Fit.BoneBasis[Bone] - ParentBasis;
        TArray<FVector3f> Positions, Scales;
        TArray<FQuat4f> Rotations;
        for (int32 Frame = 0; Frame <= Frames; ++Frame)
        {
            FVector Translation = Local.GetTranslation();
            // Only bend by translation. Neighbouring card clusters share the same height curve and bind angles.
            if (WindIndex != INDEX_NONE)
                Translation += ParentRotation.UnrotateVector(Fit.First[WindIndex][Frame] * Difference.X + Fit.Second[WindIndex][Frame] * Difference.Y);
            Positions.Add(FVector3f(Translation));
            Scales.Add(FVector3f(Local.GetScale3D()));
            Rotations.Add(FQuat4f(Local.GetRotation()));
        }
        const FName Name = Ref.GetBoneName(Bone);
        Controller.AddBoneCurve(Name, false);
        Controller.SetBoneTrackKeys(Name, Positions, Rotations, Scales, false);
    }
    Controller.NotifyPopulated();
    Controller.CloseBracket(false);
    return Sequence;
}
}
#endif
