// WP-W9 §5.8, §5.9 (J1): UCPlanet::Up and UCPlanet::PoseAt.
#include "Planet/UCPlanetPose.h"
#include <cmath>

namespace
{
struct FKeyFrame
{
    FVector Up;
    FVector Heading;
};

FKeyFrame KeyFrame(const FUCPlanetKey& Key)
{
    const double LatRad = FMath::DegreesToRadians(FMath::Clamp(Key.LatitudeDeg, -90.0, 90.0));
    const double LonRad = FMath::DegreesToRadians(Key.LongitudeDeg);
    const double SinLat = std::sin(LatRad), CosLat = std::cos(LatRad);
    const double SinLon = std::sin(LonRad), CosLon = std::cos(LonRad);

    // Exact analytical orthonormal basis (North, East, Up) of Dir(Lat, Lon) = (cosLat*cosLon, -cosLat*sinLon, sinLat).
    // Remains unit-length and mutually orthogonal even at Lat = +-90 deg, using LongitudeDeg as the meridian.
    const FVector Up(CosLat * CosLon, -CosLat * SinLon, SinLat);
    const FVector North(-SinLat * CosLon, SinLat * SinLon, CosLat);
    const FVector East(-SinLon, -CosLon, 0.0);

    const double HeadRad = FMath::DegreesToRadians(Key.HeadingDeg);
    const FVector Heading = (North * std::cos(HeadRad) + East * std::sin(HeadRad)).GetSafeNormal();
    return {Up, Heading};
}

FUCPlanetPose MakePose(double BodyRadiusM, const FVector& UpDir, const FVector& ForwardLevel, double PitchDeg, double RollDeg, double AltitudeM,
                       TFunctionRef<double(const FVector&)> GroundHeightM)
{
    FUCPlanetPose Out;
    Out.Up = UpDir.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
    Out.Heading = (ForwardLevel - Out.Up * (ForwardLevel | Out.Up)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::ForwardVector);
    const FVector RightLevel = FVector::CrossProduct(Out.Up, Out.Heading).GetSafeNormal();
    const FQuat QLevel = FMatrix(Out.Heading, RightLevel, Out.Up, FVector::ZeroVector).ToQuat();
    Out.Rotation = (QLevel * FRotator(PitchDeg, 0.0, RollDeg).Quaternion()).GetNormalized();
    Out.GroundHeightM = GroundHeightM(Out.Up);
    Out.AltitudeM = AltitudeM;
    Out.PositionM = Out.Up * (BodyRadiusM + Out.GroundHeightM + AltitudeM);
    return Out;
}

FUCPlanetPose EvaluateKey(double BodyRadiusM, const FUCPlanetKey& Key, TFunctionRef<double(const FVector&)> GroundHeightM)
{
    const FKeyFrame Frame = KeyFrame(Key);
    return MakePose(BodyRadiusM, Frame.Up, Frame.Heading, Key.PitchDeg, Key.RollDeg, Key.AltitudeM, GroundHeightM);
}
} // namespace

namespace UCPlanet
{
FVector Up(const FVector& Position)
{
    return Position.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
}

FVector DirectionFromLatLon(double LatitudeDeg, double LongitudeDeg)
{
    const double LatRad = FMath::DegreesToRadians(FMath::Clamp(LatitudeDeg, -90.0, 90.0));
    const double LonRad = FMath::DegreesToRadians(LongitudeDeg);
    const double SinLat = std::sin(LatRad), CosLat = std::cos(LatRad);
    return FVector(CosLat * std::cos(LonRad), -CosLat * std::sin(LonRad), SinLat);
}

FUCPlanetPose PoseAt(const FUCPlanetLeg& Leg, double TimeS, TFunctionRef<double(const FVector&)> GroundHeightM)
{
    if (Leg.Keys.IsEmpty())
    {
        return MakePose(Leg.BodyRadiusM, FVector::XAxisVector, FVector::UpVector, 0.0, 0.0, 0.0, GroundHeightM);
    }
    if (Leg.Keys.Num() == 1 || TimeS <= Leg.Keys[0].TimeS)
    {
        return EvaluateKey(Leg.BodyRadiusM, Leg.Keys[0], GroundHeightM);
    }
    if (TimeS >= Leg.Keys.Last().TimeS)
    {
        return EvaluateKey(Leg.BodyRadiusM, Leg.Keys.Last(), GroundHeightM);
    }

    int32 Seg = 0;
    for (int32 I = 0; I + 1 < Leg.Keys.Num(); ++I)
    {
        if (TimeS <= Leg.Keys[I + 1].TimeS)
        {
            Seg = I;
            break;
        }
    }
    const FUCPlanetKey& K0 = Leg.Keys[Seg];
    const FUCPlanetKey& K1 = Leg.Keys[Seg + 1];
    const double Dt = K1.TimeS - K0.TimeS;
    if (Dt <= 0.0)
    {
        return EvaluateKey(Leg.BodyRadiusM, K1, GroundHeightM);
    }

    const double U = FMath::Clamp((TimeS - K0.TimeS) / Dt, 0.0, 1.0);
    // Cubic smoothstep easing by default (C1-smooth, zero velocity at keys); linear when constant flight speed is asked.
    const double S = Leg.bLinear ? U : (U * U * (3.0 - 2.0 * U));

    const FKeyFrame F0 = KeyFrame(K0);
    const FKeyFrame F1 = KeyFrame(K1);

    // Great-circle rotation carrying F0.Up to F1.Up. Rotating F0.Heading by the same quaternion is exact
    // Levi-Civita parallel transport along the geodesic, so poles require no special case.
    const double CosTheta = FMath::Clamp(F0.Up | F1.Up, -1.0, 1.0);
    const FVector Cross = FVector::CrossProduct(F0.Up, F1.Up);
    const double SinTheta = Cross.Size();
    const double Theta = std::atan2(SinTheta, CosTheta);

    FQuat QFull = FQuat::Identity;
    FQuat QStep = FQuat::Identity;
    if (Theta > 1e-12)
    {
        FVector Axis;
        if (SinTheta > 1e-12)
        {
            Axis = Cross / SinTheta;
        }
        else
        {
            // Exact antipodal endpoints: fly forward along the starting heading.
            Axis = FVector::CrossProduct(F0.Up, F0.Heading).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
        }
        QFull = FQuat(Axis, Theta);
        QStep = FQuat(Axis, Theta * S);
    }

    // Signed heading adjustment between the parallel-transported start heading and the end key's heading.
    const FVector H0At1Raw = QFull.RotateVector(F0.Heading);
    const FVector H0At1 = (H0At1Raw - F1.Up * (H0At1Raw | F1.Up)).GetSafeNormal();
    const FVector Right0At1 = FVector::CrossProduct(F1.Up, H0At1).GetSafeNormal();
    const double DeltaHeadingRad = std::atan2(FMath::Clamp(F1.Heading | Right0At1, -1.0, 1.0), FMath::Clamp(F1.Heading | H0At1, -1.0, 1.0));

    const FVector UpS = QStep.RotateVector(F0.Up).GetSafeNormal();
    const FVector HCarriedRaw = QStep.RotateVector(F0.Heading);
    const FVector HCarried = (HCarriedRaw - UpS * (HCarriedRaw | UpS)).GetSafeNormal();
    const FVector RightCarried = FVector::CrossProduct(UpS, HCarried).GetSafeNormal();
    const double TurnRad = DeltaHeadingRad * S;
    const FVector ForwardLevel = (HCarried * std::cos(TurnRad) + RightCarried * std::sin(TurnRad)).GetSafeNormal();

    const double PitchDeg = FMath::Lerp(K0.PitchDeg, K1.PitchDeg, S);
    const double RollDeg = K0.RollDeg + FMath::FindDeltaAngleDegrees(K0.RollDeg, K1.RollDeg) * S;
    const double AltitudeM = FMath::Lerp(K0.AltitudeM, K1.AltitudeM, S);
    return MakePose(Leg.BodyRadiusM, UpS, ForwardLevel, PitchDeg, RollDeg, AltitudeM, GroundHeightM);
}
} // namespace UCPlanet
