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
constexpr double Duration = double(FrameCount) / FrameRate;
constexpr double FarFov = 70., NearFov = 56.;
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

double WindGust(double Speed, double Detail)
{
    return FMath::Min(Speed, 1.) * FMath::Lerp(FMath::Max(Speed, 2.), FMath::Max(1., 10. * FMath::Pow(Speed * .1, .75)), Detail);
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
    const double Offset = FVector::DotProduct(Rest, FVector(.7));
    const FVector Oscillators = FVector(1.975, .793, .75) * (Time * M.NoiseRate) + FVector(1., 1., .5) * P + FVector(Offset);
    Bent += FVector(FMath::Sin(6.28319 * Oscillators.X), FMath::Sin(6.28319 * Oscillators.Y), FMath::Sin(6.28319 * Oscillators.Z))
        * FMath::Min(.025 * S.Flutter * M.Noise * WindGust(Speed, M.Detail), .10 / (6.28319 * .7 * 3.));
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

struct FContact
{
    FVector A, B;
    int32 BoneA, BoneB;
};

TArray<FContact> Contacts(const SCTreeSkeleton::FTree& Tree, const TBitArray<>& VisibleCards)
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
    TArray<FContact> Pairs;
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
            Pairs.Add({P, Q, Tree.Parts[A.Part].Fork.Joints[0], Tree.Parts[B.Part].Fork.Joints[0]});
        }
    }
    return Pairs;
}

void MeasureContacts(TConstArrayView<FContact> Pairs, TConstArrayView<FTransform> Pose, const TCHAR* Name)
{
    TArray<double> Gaps;
    Gaps.Reserve(Pairs.Num());
    for (const FContact& Pair : Pairs)
    {
        const FVector A = Pose.IsEmpty() ? Pair.A : Pose[Pair.BoneA].TransformPosition(Pair.A);
        const FVector B = Pose.IsEmpty() ? Pair.B : Pose[Pair.BoneB].TransformPosition(Pair.B);
        Gaps.Add(FVector::Dist(A, B));
    }
    if (Gaps.IsEmpty()) return;
    Gaps.Sort();
    UE_LOGF(LogTemp, Display, "TREECONTACT pose=%ls pairs=%d median_cm=%.3f p99_cm=%.3f", Name, Gaps.Num(),
        Gaps[Gaps.Num() / 2], Gaps[FMath::CeilToInt(.99 * Gaps.Num()) - 1]);
}

int32 WoodParent(const SCTreeSkeleton::FTree& Tree, int32 Part)
{
    while (Part != INDEX_NONE && Tree.Parts[Part].bCard) Part = Tree.Parts[Part].Parent;
    return Part;
}

struct FSprayWind
{
    double Weight = 0., Strength = 0., Rate = 0., Tune = 0., Phase = 0.;
    FBox Bounds{ForceInit};
    FVector Outer = FVector::ZeroVector;
    double OuterDistanceSq = -1.;
};

struct FMotionStats
{
    double Weight = 0., Squared = 0., ScreenSquared = 0.;
    void Add(FVector Delta, FVector ViewAxis, double W)
    {
        Weight += W;
        Squared += W * Delta.SquaredLength();
        ScreenSquared += W * (Delta - ViewAxis * FVector::DotProduct(Delta, ViewAxis)).SquaredLength();
    }
    double Rms() const { return Weight > 0. ? FMath::Sqrt(Squared / Weight) : 0.; }
    double Pixels(double Fov, double Distance) const
    {
        return Weight > 0. ? FMath::Sqrt(ScreenSquared / Weight) * 960. / (Distance * FMath::Tan(FMath::DegreesToRadians(Fov * .5))) : 0.;
    }
};

double ClosedRate(double Hertz, double Period = Duration)
{
    return FMath::RoundToDouble(Hertz * Period) / Period;
}

FTransform Around(FQuat Rotation, FVector Foot)
{
    return FTransform(Rotation, Foot - Rotation.RotateVector(Foot));
}

void ConstrainSprays(TConstArrayView<FContact> Pairs, TArray<FTransform>& Pose,
    TConstArrayView<SCTreeSkeleton::FBone> Bones = {}, bool bPinFeet = false)
{
    const bool bAdjustRoll = !Bones.IsEmpty();
    const double LimitCm = bAdjustRoll ? 10. : 13.5;
    const int32 Passes = bAdjustRoll && !bPinFeet ? 96 : 24;
    const TArray<FTransform> Desired = bAdjustRoll ? Pose : TArray<FTransform>{};
    auto Nudge = [&](int32 Bone, FVector Move, FVector Turn) {
        FTransform& Current = Pose[Bone];
        const FTransform& Base = Desired[Bone];
        const FVector Pivot = Bones[Bone].Pivot;
        const FVector Foot = Current.TransformPosition(Pivot) + Move;
        const double Angle = Turn.Length();
        FQuat Rotation = Angle > UE_SMALL_NUMBER ? FQuat(Turn / Angle, Angle) * Current.GetRotation() : Current.GetRotation();
        const FQuat Rest = Base.GetRotation();
        constexpr double MaxCorrection = UE_DOUBLE_PI / 22.5;
        const double Correction = Rest.AngularDistance(Rotation);
        if (Correction > MaxCorrection) Rotation = FQuat::Slerp(Rest, Rotation, MaxCorrection / Correction);
        Current = FTransform(Rotation, Foot - Rotation.RotateVector(Pivot));
    };
    for (int32 Iteration = 0; Iteration < Passes; ++Iteration)
    {
        bool bSeparated = false;
        for (const FContact& Pair : Pairs)
        {
            if (Pair.BoneA == Pair.BoneB) continue;
            FTransform& A = Pose[Pair.BoneA];
            FTransform& B = Pose[Pair.BoneB];
            const FVector Delta = B.TransformPosition(Pair.B) - A.TransformPosition(Pair.A);
            const double Gap = Delta.Length();
            if (Gap <= LimitCm) continue;
            if (bAdjustRoll)
            {
                // Resolve the overlap around each spray's foot before translating it away from its branch.
                const FVector Direction = Delta / Gap;
                const FVector TurnA = FVector::CrossProduct(A.TransformVector(Pair.A - Bones[Pair.BoneA].Pivot), Direction);
                const FVector TurnB = FVector::CrossProduct(B.TransformVector(Pair.B - Bones[Pair.BoneB].Pivot), Direction);
                const double TravelWeight = bPinFeet ? 0. : 50. * 50.;
                const double Leverage = TurnA.SizeSquared() + TurnB.SizeSquared() + 2. * TravelWeight;
                if (Leverage <= 1.) continue;
                const double Force = .65 * (Gap - LimitCm) / Leverage;
                const FVector Step = Direction * (Force * TravelWeight);
                Nudge(Pair.BoneA, Step, TurnA * Force);
                Nudge(Pair.BoneB, -Step, -TurnB * Force);
            }
            else
            {
                const FVector Step = Delta * ((Gap - LimitCm) / Gap * .5);
                A.AddToTranslation(Step);
                B.AddToTranslation(-Step);
            }
            bSeparated = true;
        }
        if (!bSeparated) break;
    }
}

void BakeCanopy(const SCTreeSkeleton::FTree& Tree, TConstArrayView<FVector> Centres, TConstArrayView<FSprayWind> Sprays,
    TConstArrayView<FContact> Pairs, FVector Wind, double Height, int32 Rate, double Speed, int32 Peak,
    TArray<FTransform>& Track, bool bLog, bool bRollProof = false, bool bPinFeet = false)
{
    const int32 Count = Tree.Bones.Num();
    const int32 LastFrame = Track.Num() / Count - 1;
    const double Period = double(LastFrame) / Rate;
    const FVector ViewAxis(-Wind.Y, Wind.X, 0.);
    struct FBranch
    {
        double Rate = 0.;
        double RollRate = 0.;
        double RollScale = 0.;
        FVector Axes[2];
    };
    TArray<FBranch> Branches;
    Branches.SetNumZeroed(Tree.Parts.Num());
    double LengthSum = 0., ThicknessSum = 0.;
    int32 WoodCount = 0;
    for (const auto& Part : Tree.Parts)
        if (!Part.bCard && Part.Parent != INDEX_NONE && !Part.Bones.IsEmpty())
        {
            LengthSum += Part.Length;
            ThicknessSum += Part.Thickness;
            ++WoodCount;
        }
    double SprayArea = 0., SprayStrength = 0.;
    for (const FSprayWind& Sample : Sprays)
    {
        SprayArea += Sample.Weight;
        SprayStrength += Sample.Strength;
    }
    if (SprayArea <= 0.) return;
    // Let a limb swing a little farther at its tip than a spray does across its own width.
    const double BranchReach = 2.5 * 1.6 * SprayStrength / FMath::Max(1., SprayArea);
    for (int32 I = 0; I < Tree.Parts.Num(); ++I)
    {
        const auto& Part = Tree.Parts[I];
        if (Part.bCard || Part.Parent == INDEX_NONE || Part.Bones.IsEmpty() || Part.Length <= UE_SMALL_NUMBER) continue;
        FBranch& B = Branches[I];
        const double SlenderRate = .78 * FMath::Sqrt((LengthSum / WoodCount) / FMath::Max(1., Part.Length))
            * FMath::Pow(FMath::Max(.1, Part.Thickness * WoodCount / FMath::Max(1., ThicknessSum)), .15);
        B.Rate = ClosedRate(FMath::Clamp(SlenderRate, .5, 1.65), Period);
        if (bRollProof)
        {
            B.RollRate = ClosedRate(B.Rate * 1.71 + .17, Period);
            B.RollScale = FMath::Clamp(FMath::Sqrt(Part.Length * ThicknessSum /
                FMath::Max(UE_SMALL_NUMBER, Part.Thickness * LengthSum)), .4, 1.17);
        }
        B.Axes[0] = FVector::CrossProduct(Part.Axis, FVector::UpVector).GetSafeNormal();
        if (B.Axes[0].IsNearlyZero()) B.Axes[0] = ViewAxis;
        B.Axes[1] = FVector::CrossProduct(Part.Axis, B.Axes[0]).GetSafeNormal();
    }
    int32 Stem = 0;
    for (int32 I = 1; I < Count; ++I)
        if (Tree.Bones[I].Group == SCTreeSkeleton::EWindGroup::Trunk && Centres[I].Z > Centres[Stem].Z)
            Stem = I;
    TArray<double> TrunkGusts;
    double Low = TNumericLimits<double>::Max(), High = -Low;
    for (int32 Frame = 0; Frame < LastFrame; ++Frame)
    {
        const FVector Bent = Track[Frame * Count + Stem].TransformPosition(Centres[Stem]);
        const double Along = FVector::DotProduct(Bent - Centres[Stem], Wind);
        TrunkGusts.Add(Along);
        Low = FMath::Min(Low, Along);
        High = FMath::Max(High, Along);
    }
    for (double& Gust : TrunkGusts) Gust = High > Low ? FMath::Lerp(.82, 1.18, (Gust - Low) / (High - Low)) : 1.;
    FMotionStats Stats[2];
    TArray<FVector> BranchAngles;
    BranchAngles.SetNumZeroed(Tree.Parts.Num());
    double RollBefore = 0., RollAfter = 0.;
    TArray<FTransform> BranchPose, Desired, Final;
    BranchPose.SetNum(Count);
    Desired.SetNum(Count);
    Final.SetNum(Count);
    TArray<SCTreeSkeleton::FWeights> FootWeights;
    if (bPinFeet)
    {
        FootWeights.SetNum(Count);
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const auto& Bone = Tree.Bones[Index];
            if (Bone.bSpray) FootWeights[Index] = Tree.Weigh(Bone.Part, Bone.Pivot);
        }
    }
    auto BranchAt = [&](int32 PartIndex, FVector Point, bool bApplyRoll = true) {
        FTransform Transform = FTransform::Identity;
        while (PartIndex != INDEX_NONE)
        {
            const auto& Part = Tree.Parts[PartIndex];
            const FBranch& B = Branches[PartIndex];
            if (B.Rate > 0.)
            {
                const double U = FMath::Clamp(FVector::DotProduct(Point - Part.Foot, Part.Axis) / Part.Length, 0., 1.);
                const auto A = BranchAngles[PartIndex];
                Transform *= Around(FQuat(B.Axes[0], A.X * U) * FQuat(B.Axes[1], A.Y * U) *
                    FQuat(Part.Axis, bApplyRoll ? A.Z * U : 0.), Part.Foot);
                Point = Part.Foot;
            }
            PartIndex = Part.Parent;
        }
        return Transform;
    };
    for (int32 Frame = 0; Frame <= LastFrame; ++Frame)
    {
        auto Beam = MakeArrayView(Track).Slice(Frame * Count, Count);
        const double T = double(Frame % LastFrame) / Rate;
        const int32 Delayed = (Frame + LastFrame - FMath::RoundToInt(.23 * Rate)) % LastFrame;
        const double BranchGust = WindGust(Speed, 0.) * TrunkGusts[Delayed];
        for (int32 PartIndex = 0; PartIndex < Tree.Parts.Num(); ++PartIndex)
        {
            const FBranch& B = Branches[PartIndex];
            if (B.Rate <= 0.) continue;
            const auto& Part = Tree.Parts[PartIndex];
            const double Phase = FVector::DotProduct(Part.Foot, FVector(.005)) - .23 * B.Rate;
            // A slender limb uses a share of the material's wind reach at its tip.
            const double Amp = FMath::Min(.22, FMath::Min(CanopyMotionGain * BranchReach * BranchGust, Height * .075) / Part.Length);
            const double CrossWave = FMath::Sin(2. * UE_DOUBLE_PI * (ClosedRate(B.Rate * 1.23, Period) * T + Phase + .31));
            const double RollDegrees = FMath::Clamp(Speed - 2., 0., 8.) * SCTreeWindFit::BranchRollDegreesPerMps *
                B.RollScale * (TrunkGusts[Delayed] / 1.18);
            const double RollWave = .82 * FMath::Sin(2. * UE_DOUBLE_PI * (B.RollRate * T + Phase * 1.79 + .17)) + .18 * CrossWave;
            BranchAngles[PartIndex] = {Amp * FMath::Sin(2. * UE_DOUBLE_PI * (B.Rate * T + Phase)),
                .7 * Amp * CrossWave, FMath::DegreesToRadians(RollDegrees * RollWave)};
        }
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const auto& Bone = Tree.Bones[Index];
            const FVector Pivot = Bone.bSpray ? Bone.Pivot : Centres[Index];
            BranchPose[Index] = BranchAt(Bone.Part, Pivot) * Beam[Index];
            if (bPinFeet && Bone.bSpray)
            {
                FVector Foot = FVector::ZeroVector;
                const auto& Weights = FootWeights[Index];
                for (int32 I = 0; I < 4; ++I)
                    Foot += Weights.Values[I] * BranchPose[Weights.Joints[I]].TransformPosition(Pivot);
                BranchPose[Index].SetTranslation(Foot - BranchPose[Index].TransformVector(Pivot));
            }
            Desired[Index] = BranchPose[Index];
            const FSprayWind& Sample = Sprays[Index];
            if (!Bone.bSpray || Sample.Weight <= 0.) continue;
            const FVector Phases = FVector(1., 1., .5) * (Sample.Phase / Sample.Weight)
                + FVector(FVector::DotProduct(Centres[Index] * .01, FVector(.7)));
            const double NoiseRate = Sample.Rate / Sample.Weight;
            const auto Osc = [&](double Frequency, double Phase) {
                return FMath::Sin(2. * UE_DOUBLE_PI * (ClosedRate(Frequency * NoiseRate, Period) * T + Phase));
            };
            const FVector Fast(Osc(1.975, Phases.X), Osc(.793, Phases.Y), Osc(.75, Phases.Z));
            const FVector Delta = (Fast * (CanopyMotionGain * 2.5 * Sample.Strength / Sample.Weight
                * WindGust(Speed, Sample.Tune / Sample.Weight))).GetClampedToMaxSize(Height * .055);
            const FVector Arm = Centres[Index] - Pivot;
            const FVector Turn = FVector::CrossProduct(Arm, Delta) / FMath::Max(100., Arm.SquaredLength());
            const double Radians = FMath::Min(.34, Turn.Length());
            if (Radians > UE_SMALL_NUMBER)
            {
                Desired[Index] = Around(FQuat(Turn.GetSafeNormal(), Radians), Pivot) * BranchPose[Index];
                const FVector Centre = Centres[Index];
                const FVector MovedCentre = Desired[Index].TransformPosition(Centre);
                const double Reach = (Sample.Bounds.GetExtent() + (Sample.Bounds.GetCenter() - Centre).GetAbs()).Length();
                FQuat Base = Beam[Index].GetRotation();
                if (bRollProof)
                    Base = BranchPose[Index].GetRotation() * (BranchAt(Bone.Part, Pivot, false) * Beam[Index]).GetRotation().Inverse() * Base;
                const FQuat Rotation = Desired[Index].GetRotation();
                // Bound differential rotation across the spray. The centre still follows its branch and flutter.
                const double Allowed = FMath::Min(2., Height * .01) / FMath::Max(10., Reach);
                const double Blend = FMath::Min(1., Allowed / FMath::Max(UE_SMALL_NUMBER, Base.AngularDistance(Rotation)));
                const FQuat Joint = FQuat::Slerp(Base, Rotation, Blend);
                Desired[Index] = bPinFeet
                    ? FTransform(Joint, BranchPose[Index].TransformPosition(Pivot) - Joint.RotateVector(Pivot))
                    : FTransform(Joint, MovedCentre - Joint.RotateVector(Centre));
            }
        }
        Final = Desired;
        ConstrainSprays(Pairs, Final, bRollProof ? MakeArrayView(Tree.Bones) : TConstArrayView<SCTreeSkeleton::FBone>{}, bPinFeet);
        for (int32 I = 0; I < Count; ++I)
            if (Tree.Bones[I].bSpray && Sprays[I].Weight > 0.)
                Stats[1].Add(Final[I].TransformPosition(Centres[I]) - BranchPose[I].TransformPosition(Centres[I]),
                    ViewAxis, Sprays[I].Weight);
        for (int32 PartIndex = 0; PartIndex < Tree.Parts.Num(); ++PartIndex)
        {
            const auto& Part = Tree.Parts[PartIndex];
            if (Branches[PartIndex].Rate <= 0.) continue;
            const FVector Tip = Part.Foot + Part.Axis * Part.Length;
            Stats[0].Add(BranchAt(PartIndex, Tip).TransformPosition(Tip) - Tip, ViewAxis, Part.Length);
            if (bRollProof)
            {
                const int32 Joint = Part.Bones.Last();
                const FQuat Constraint = Desired[Joint].GetRotation().Inverse() * Final[Joint].GetRotation();
                const FQuat TipRoll(Part.Axis, BranchAngles[PartIndex].Z);
                RollBefore = FMath::Max(RollBefore, FMath::Abs(FMath::RadiansToDegrees(TipRoll.GetTwistAngle(Part.Axis))));
                RollAfter = FMath::Max(RollAfter, FMath::Abs(FMath::RadiansToDegrees((TipRoll * Constraint).GetTwistAngle(Part.Axis))));
            }
        }
        if (bLog && Frame == Peak)
        {
            MeasureContacts(Pairs, Final, TEXT("flutter"));
            TArray<double> Feet;
            for (const auto& Card : Tree.Parts)
            {
                if (!Card.bCard || !Tree.Bones[Card.Fork.Joints[0]].bSpray) continue;
                const int32 Wood = WoodParent(Tree, Card.Parent);
                if (Wood == INDEX_NONE) continue;
                const auto Weights = Tree.Weigh(Wood, Card.Foot);
                FVector Foot = FVector::ZeroVector;
                for (int32 I = 0; I < 4; ++I)
                    Foot += Weights.Values[I] * Final[Weights.Joints[I]].TransformPosition(Card.Foot);
                Feet.Add(FVector::Distance(Foot, Final[Card.Fork.Joints[0]].TransformPosition(Card.Foot)));
            }
            if (!Feet.IsEmpty())
            {
                Feet.Sort();
                UE_LOGF(LogTemp, Display, "TREE_CARD_BRANCH feet=%d p99_cm=%.3f", Feet.Num(), Feet[FMath::CeilToInt(.99 * Feet.Num()) - 1]);
            }
        }
        for (int32 I = 0; I < Count; ++I) Beam[I] = Final[I];
    }
    if (bLog)
    {
        if (bRollProof) UE_LOGF(LogTemp, Display, "TREE_ROLL speed=%.0f tip_before_deg=%.3f tip_after_deg=%.3f", Speed, RollBefore, RollAfter);
        UE_LOGF(LogTemp, Display, "TREEFLUTTER look_gain=%.2f", CanopyMotionGain);
        for (int32 Level = 0; Level < 2; ++Level)
            UE_LOGF(LogTemp, Display, "TREEFLUTTER speed=%.0f level=%ls rms_cm=%.3f px50=%.3f px15=%.3f",
                Speed, Level ? TEXT("spray") : TEXT("branch"), Stats[Level].Rms(),
                Stats[Level].Pixels(FarFov, 5000.), Stats[Level].Pixels(NearFov, 1500.));
    }
}

}
bool Measure(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
             FVector Direction, FFit& Fit, bool bRollProof, bool bPinFeet)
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
    TArray<FSprayWind> Sprays;
    Sprays.SetNum(NumBones);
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
        const auto& Piece = Tree.Parts[*Part];
        if (Piece.bCard) VisibleCards[*Part] = true;
        for (int32 I = 0; I < 3; ++I)
        {
            const FVector P = Points[I];
            const auto* Skin = Derived.SkinWeights.Find(D.GetVertexInstanceVertex(Corners[I]));
            if (!Skin) continue;
            if (Piece.bCard && (Skin->Joints[0] != Piece.Fork.Joints[0] || !FMath::IsNearlyEqual(Skin->Weights[0], 1.f)))
            {
                UE_LOGF(LogTemp, Error, "TREEFLUTTER a rendered card does not use its spray exclusively");
                return false;
            }
            const FVector2f Wind = UVs.Get(Corners[I], 2);
            const double Flutter = UVs.Get(Corners[I], 3).X;
            if (Tree.Bones[Skin->Joints[0]].bSpray)
            {
                if (!FMath::IsNearlyEqual(Skin->Weights[0], 1.f)) return false;
                FSprayWind& Sample = Sprays[Skin->Joints[0]];
                const FWindMaterial& Material = Materials[Slot];
                Sample.Weight += Area;
                Sample.Strength += Area * Flutter * Material.Noise;
                Sample.Rate += Area * Material.NoiseRate;
                Sample.Tune += Area * Material.Detail;
                Sample.Phase += Area * (.5 * Wind.Y - Material.Inertia * Wind.X / (2. * UE_DOUBLE_PI));
                Sample.Bounds += P;
                if (bRollProof)
                {
                    const auto& Branch = Tree.Parts[Tree.Bones[Skin->Joints[0]].Part];
                    const FVector Delta = P - Branch.Foot;
                    const double RadiusSq = (Delta - Branch.Axis * FVector::DotProduct(Delta, Branch.Axis)).SquaredLength();
                    if (Branch.Parent != INDEX_NONE && RadiusSq > Sample.OuterDistanceSq)
                    {
                        Sample.OuterDistanceSq = RadiusSq;
                        Sample.Outer = P;
                    }
                }
            }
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
            Samples[R].Add({P, Wind.X, Wind.Y, Flutter, Area, Slot});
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
    const TArray<FContact> Pairs = Contacts(Tree, VisibleCards);
    for (int32 Speed = 0; Speed < 2; ++Speed)
    {
        TArray<FVector> Target[2];
        int32 Peak = 0;
        FSeries Expected;
        for (int32 Frame = 0; Frame <= FrameCount; ++Frame)
        {
            const double Time = double(Frame % FrameCount) / FrameRate;
            const double Seam = FMath::SmoothStep(Duration - 2., Duration, Time);
            for (int32 R = 0; R < 2; ++R)
            {
                FVector Sum = FVector::ZeroVector;
                for (const auto& S : Samples[R])
                {
                    FVector Offset = MaterialOffset(S, Materials[S.Slot], Direction, Speeds[Speed], Time);
                    if (Seam > 0.) Offset = FMath::Lerp(Offset,
                        MaterialOffset(S, Materials[S.Slot], Direction, Speeds[Speed], Time - Duration), Seam);
                    Sum += Offset;
                }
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
        TArray<FTransform> PeakPose;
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
            if (Frame == Peak) PeakPose = Pose;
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
        MeasureContacts(Pairs, {}, TEXT("rest"));
        MeasureContacts(Pairs, PeakPose, TEXT("beam"));
    }
    for (int32 Speed = 0; Speed < 2; ++Speed)
    {
        if (bRollProof)
        {
            Fit.BeforeRoll[Speed] = Fit.Tracks[Speed];
            BakeCanopy(Tree, Centres, Sprays, Pairs, Direction, Height, FrameRate, Speeds[Speed],
                INDEX_NONE, Fit.BeforeRoll[Speed], false);
        }
        BakeCanopy(Tree, Centres, Sprays, Pairs, Direction, Height, FrameRate, Speeds[Speed],
            Speed == 1 ? Fit.PeakFrame : INDEX_NONE, Fit.Tracks[Speed], true, bRollProof, bPinFeet);
        if (bRollProof)
        {
            double PeakCm = 0., PeakScreenCm = 0.;
            FMotionStats Motion;
            const FVector ViewAxis(-Direction.Y, Direction.X, 0.);
            for (int32 Frame = 0; Frame < FrameCount; ++Frame)
                for (int32 Bone = 0; Bone < NumBones; ++Bone)
                {
                    const auto& Spray = Sprays[Bone];
                    if (Spray.OuterDistanceSq < 0.) continue;
                    const int32 Index = Frame * NumBones + Bone;
                    const FVector Delta = Fit.Tracks[Speed][Index].TransformPosition(Spray.Outer)
                        - Fit.BeforeRoll[Speed][Index].TransformPosition(Spray.Outer);
                    Motion.Add(Delta, ViewAxis, 1.);
                    PeakCm = FMath::Max(PeakCm, Delta.Length());
                    PeakScreenCm = FMath::Max(PeakScreenCm, (Delta - ViewAxis * FVector::DotProduct(Delta, ViewAxis)).Length());
                }
            // The branch comparison is framed at 58 degrees, 15 metres away, in a 3840-pixel view.
            constexpr double ComparisonFov = 58.;
            const double PixelScale = 1920. / (1500. * FMath::Tan(FMath::DegreesToRadians(ComparisonFov * .5)));
            UE_LOGF(LogTemp, Display, "TREE_ROLL_SPRAYS speed=%.0f rms_cm=%.3f rms_px15_4k=%.3f peak_cm=%.3f peak_px15_4k=%.3f",
                Speeds[Speed], Motion.Rms(), 2. * Motion.Pixels(ComparisonFov, 1500.), PeakCm, PeakScreenCm * PixelScale);
        }
    }
    return true;
}

bool MeasurePlant(const FSCDerivedMesh& Derived, const SCTreeSkeleton::FTree& Tree, const UStaticMeshComponent& Static,
    double ReferenceHeight, FPlantFit& Fit, bool bBranchRoll)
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
    TArray<FSprayWind> Sprays;
    Sprays.SetNum(NumBones);
    TBitArray<> VisibleCards(false, Tree.Parts.Num());
    for (FTriangleID Id : Description.Triangles().GetElementIDs())
    {
        const auto Corners = Description.GetTriangleVertexInstances(Id);
        FVector P[3];
        for (int32 I = 0; I < 3; ++I) P[I] = FVector(Positions[Description.GetVertexInstanceVertex(Corners[I])]);
        const double Area = FVector::CrossProduct(P[1] - P[0], P[2] - P[0]).Length() / 6.;
        if (Area <= UE_SMALL_NUMBER) continue;
        const int32 Slot = Description.GetTrianglePolygonGroup(Id).GetValue();
        if (!Materials.IsValidIndex(Slot)) return false;
        if (const auto* Part = Tree.RenderParts.Find(Id); Part && Tree.Parts.IsValidIndex(*Part))
            VisibleCards[*Part] = Tree.Parts[*Part].bCard;
        for (int32 I = 0; I < 3; ++I)
        {
            const auto* Skin = Derived.SkinWeights.Find(Description.GetVertexInstanceVertex(Corners[I]));
            if (!Skin) continue;
            const FVector2f Wind = UVs.Get(Corners[I], 2);
            const double Flutter = UVs.Get(Corners[I], 3).X;
            if (Tree.Bones[Skin->Joints[0]].bSpray)
            {
                FSprayWind& Sample = Sprays[Skin->Joints[0]];
                const FWindMaterial& Material = Materials[Slot];
                Sample.Weight += Area;
                Sample.Strength += Area * Flutter * Material.Noise;
                Sample.Rate += Area * Material.NoiseRate;
                Sample.Tune += Area * Material.Detail;
                Sample.Phase += Area * (.5 * Wind.Y - Material.Inertia * Wind.X / (2. * UE_DOUBLE_PI));
                Sample.Bounds += P[I];
            }
            Whole.Add(P[I], *Skin, Area);
            if (P[I].Z < Fit.Origin.Z + .9 * Fit.Height) continue;
            Crown.Add(P[I], *Skin, Area);
            Samples.Add({P[I], Wind.X, Wind.Y, Flutter, Area, Slot});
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
    const TArray<FContact> Pairs = Contacts(Tree, VisibleCards);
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
        if (K == 0 || !Sprays.ContainsByPredicate([](const FSprayWind& Sample) { return Sample.Weight > 0.; })) continue;
        TArray<FTransform>& Canopy = Fit.Canopy[K];
        Canopy.Reserve(Frames.Num() * NumBones);
        for (const FVector& Angle : Frames)
        {
            Apply(Angle);
            Canopy.Append(Pose);
        }
        int32 Peak = INDEX_NONE;
        if (K == UE_ARRAY_COUNT(FPlantFit::Speeds) - 1)
        {
            Peak = 0;
            for (int32 Frame = 1; Frame < FPlantFit::Frames; ++Frame)
                if (Frames[Frame].X > Frames[Peak].X) Peak = Frame;
        }
        BakeCanopy(Tree, Fit.Centres, Sprays, Pairs, FVector::ForwardVector, Fit.Height, FPlantFit::Rate,
            FPlantFit::Speeds[K], Peak, Canopy, Peak != INDEX_NONE, bBranchRoll, bBranchRoll);
        for (int32 Frame = 0; Frame < Frames.Num(); ++Frame)
        {
            Apply(Frames[Frame]);
            for (int32 Bone = 0; Bone < NumBones; ++Bone)
            {
                auto& Sway = Canopy[Frame * NumBones + Bone];
                Sway = Sway.GetRelativeTransform(Pose[Bone]);
            }
        }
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
        : MakeSequence(Mesh, Outer, NAME_None, RF_Transient, FrameRate, FrameCount,
            WindIndex < UE_ARRAY_COUNT(Fit.Tracks) ? Fit.Tracks[WindIndex] : Fit.BeforeRoll[WindIndex - UE_ARRAY_COUNT(Fit.Tracks)]);
}

UAnimSequence* PlantSequence(USkeletalMesh& Mesh, UObject& Outer, FName Name, const FPlantFit& Fit, int32 Speed, double DirectionRadians)
{
    const FQuat Orient(FVector::UpVector, DirectionRadians);
    TArray<FTransform> Poses;
    Poses.Reserve((FPlantFit::Frames + 1) * Fit.Centres.Num());
    for (int32 Frame = 0; Frame < Fit.TipAngles[Speed].Num(); ++Frame)
    {
        const FVector Angle = Fit.TipAngles[Speed][Frame];
        const SCTreeBeam::FBeam Beam{Fit.Origin, Fit.Height, Orient.RotateVector(Angle)};
        Poses.Add(FTransform::Identity);
        for (int32 B = 1; B < Fit.Centres.Num(); ++B)
        {
            const FTransform Bend = Beam.At(Fit.Centres[B]);
            Poses.Add(Fit.Canopy[Speed].IsEmpty() ? Bend : Fit.Canopy[Speed][Frame * Fit.Centres.Num() + B] * Bend);
        }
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCTreeFlutterCycleTest, "SCBridge.Viewer.TreeFlutterCycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSCTreeFlutterCycleTest::RunTest(const FString&)
{
    const double Rate = ClosedRate(1.975 * .85);
    const double Phase = .31;
    TestTrue(TEXT("the authored flutter phase closes at the loop seam"),
        FMath::IsNearlyEqual(FMath::Sin(2. * UE_DOUBLE_PI * Phase),
            FMath::Sin(2. * UE_DOUBLE_PI * (Rate * Duration + Phase)), 1.e-9));
    const FContact Contact{FVector::ZeroVector, FVector(10, 0, 0), 0, 1};
    TArray<FTransform> Desired{FTransform(FVector(-8, 0, 0)), FTransform(FVector(8, 0, 0))};
    TArray<FTransform> Pose = Desired;
    ConstrainSprays(MakeArrayView(&Contact, 1), Pose);
    TestTrue(TEXT("contact keeps the two rigid sprays within the gap limit"),
        FVector::Dist(Pose[0].TransformPosition(Contact.A), Pose[1].TransformPosition(Contact.B)) < 15.);
    return true;
}
#endif
}
#endif
