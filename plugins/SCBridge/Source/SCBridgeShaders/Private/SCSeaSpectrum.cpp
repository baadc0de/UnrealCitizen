#include "SCSeaSpectrum.h"

#include <cmath>

namespace SCSeaSpectrum
{
namespace
{
constexpr double FetchM = 300000.0;
constexpr double TailStart = 8.0;
constexpr double TailFull = 16.0;
constexpr double TailFalloff = 60.0;

double Smooth(double Lo, double Hi, double Value)
{
    const double T = FMath::Clamp((Value - Lo) / (Hi - Lo), 0.0, 1.0);
    return T * T * (3.0 - 2.0 * T);
}

double TailWindow(double K)
{
    return Smooth(TailStart, TailFull, K) * (1.0 - Smooth(TailFalloff, BandEdges[CascadeCount], K));
}

// JONSWAP density per log wavenumber. Deep-water dispersion gives d omega / d log k = omega / 2.
double LogDensity(double K, double Omega, double PeakOmega, double LogGamma, double Energy)
{
    const double Ratio = PeakOmega / Omega;
    const double Delta = (Omega - PeakOmega) / (PeakOmega * (Omega <= PeakOmega ? 0.07 : 0.09));
    return Energy * std::exp(-1.25 * FMath::Square(Ratio * Ratio) + LogGamma * std::exp(-0.5 * Delta * Delta)) / (K * K);
}

uint32 Mix(uint32 Value)
{
    Value = (Value ^ (Value >> 16)) * 0x7feb352du;
    Value = (Value ^ (Value >> 15)) * 0x846ca68bu;
    return Value ^ (Value >> 16);
}

uint32 SeedHash(uint64 Seed, int32 Cascade)
{
    return Mix(uint32(Seed) ^ Mix(uint32(Seed >> 32)) ^ (uint32(Cascade) * 0x9e3779b9u));
}

double Unit(uint32 Value)
{
    return double(Value >> 8) * (1.0 / 16777216.0);
}

// Returns the integer-grid and interpolation parts of each Fourier axis for a bilinear texture lookup.
void GridPhases(FVector2d (&Out)[Side], double Coordinate)
{
    const double Grid = (Coordinate - std::floor(Coordinate)) * Side;
    const int32 Lo = FMath::FloorToInt(Grid);
    const double Blend = Grid - Lo;
    for (int32 Bin = 1 - Side / 2; Bin < Side / 2; ++Bin)
    {
        const double Step = TwoPi * Bin / Side;
        const double Phase = TwoPi * ((Bin * Lo) % Side) / Side;
        FVector2d A(std::cos(Phase), std::sin(Phase));
        FVector2d B(std::cos(Phase + Step), std::sin(Phase + Step));
        Out[Bin + Side / 2] = FMath::Lerp(A, B, Blend);
    }
}

FVector2d Multiply(const FVector2d& A, const FVector2d& B)
{
    return FVector2d(A.X * B.X - A.Y * B.Y, A.X * B.Y + A.Y * B.X);
}
}

FSeaState::FSeaState(float WindMps)
{
    if (WindMps <= 0.05f || !FMath::IsFinite(WindMps)) return;
    this->WindMps = WindMps;
    const double U = WindMps;
    const double Fetch = Gravity * FetchM / (U * U);
    const double DevelopedHeight = 0.21 * U * U / Gravity;
    // Hasselmann et al. (1973), eq. 2.4.7. Retain the fully developed cap and peak from the packet sea.
    const double FetchHeight = 4.0 * std::sqrt(1.6e-7 * Fetch) * U * U / Gravity;
    const double Height = FMath::Min(DevelopedHeight, FetchHeight);
    SignificantHeightM = float(Height);
    PeakOmega = float(FMath::Max(0.855 * Gravity / U, 22.0 * std::cbrt(Gravity * Gravity / (U * FetchM))));
    LogGamma = float(std::log(1.0 + 2.3 * Smooth(9.0, 17.0, U)));
    TotalSlopeVariance = float(0.003 + 0.00512 * U); // Cox and Munk (1954).
    FoamCoverage = float(FMath::Min(1.0, 3.84e-6 * std::pow(U, 3.41))); // Monahan and O'Muircheartaigh (1980).

    // Normalize the JONSWAP shape to fetch-limited height and allocate part of the missing slope
    // energy to a short-wave tail. The rest is finer than the transform and goes straight to the BRDF.
    constexpr int32 Steps = 128;
    const double LogMin = std::log(TwoPi / LengthM[0]);
    const double Step = (std::log(BandEdges[CascadeCount]) - LogMin) / Steps;
    double HeightIntegral = 0.0;
    double BandSlopeIntegral[CascadeCount] = {};
    double TailIntegral = 0.0;
    for (int32 Bin = 0; Bin < Steps; ++Bin)
    {
        const double K = std::exp(LogMin + (Bin + 0.5) * Step);
        const double Value = LogDensity(K, std::sqrt(Gravity * K), PeakOmega, LogGamma, 1.0);
        HeightIntegral += Value * Step;
        const int32 Cascade = K < BandEdges[1] ? 0 : (K < BandEdges[2] ? 1 : 2);
        BandSlopeIntegral[Cascade] += Value * K * K * Step;
        TailIntegral += TailWindow(K) * Step;
    }
    Energy = float(FMath::Square(0.25 * Height) / FMath::Max(HeightIntegral, 1e-20));
    const double SlopeIntegral = BandSlopeIntegral[0] + BandSlopeIntegral[1] + BandSlopeIntegral[2];
    if (Energy * SlopeIntegral > TotalSlopeVariance)
        Energy = float(TotalSlopeVariance / SlopeIntegral);
    const double MissingSlope = FMath::Max(0.0, TotalSlopeVariance - Energy * SlopeIntegral);
    TailEnergy = float(0.75 * MissingSlope / TailIntegral);
    UnresolvedSlopeVariance = float(0.25 * MissingSlope);
    BandSlopeVariance = FVector3f(float(Energy * BandSlopeIntegral[0]), float(Energy * BandSlopeIntegral[1]),
        float(Energy * BandSlopeIntegral[2] + TailEnergy * TailIntegral));
}

double ModeVariance(const FSeaState& State, int32 Cascade, int32 X, int32 Y)
{
    // One travelling wave per conjugate pair. Fixed spectral magnitudes and random phases keep the
    // sampled variance independent of the seed and tick, even in the sparsely populated swell peak.
    if (X <= 0 || X >= Side / 2 || FMath::Abs(Y) >= Side / 2 || State.Energy <= 0.f) return 0.0;
    const double KStep = TwoPi / LengthM[Cascade];
    const double K = KStep * std::sqrt(double(X * X + Y * Y));
    if (K < BandEdges[Cascade] || K >= BandEdges[Cascade + 1]) return 0.0;
    const double CosSquared = FMath::Square(KStep * X / K);
    const double Broad = CosSquared * (4.0 / TwoPi);
    // Donelan, Hamilton & Hui (1985), with Banner (1990) above f/fp = 1.6.
    const double Ratio = std::sqrt(Gravity * K) / State.PeakOmega;
    const double LogRatio = std::log(Ratio);
    const double Beta = Ratio < 0.95 ? 2.61 * std::pow(Ratio, 1.3) :
        Ratio < 1.6 ? 2.28 * std::pow(Ratio, -1.3) :
        std::pow(10.0, -0.4 + 0.8393 * std::exp(-0.567 * LogRatio * LogRatio));
    const double Angle = std::atan2(double(Y), double(X));
    const double Direction = Beta / (2.0 * std::tanh(0.25 * TwoPi * Beta) * FMath::Square(std::cosh(Beta * Angle)));
    const double Tail = State.TailEnergy * TailWindow(K) / (K * K);
    return (Direction * LogDensity(K, std::sqrt(Gravity * K), State.PeakOmega, State.LogGamma, State.Energy)
        + Broad * Tail) * FMath::Square(KStep / K);
}

uint32 ModeCycles(int32 Cascade, int32 X, int32 Y)
{
    const double K = TwoPi / LengthM[Cascade] * std::sqrt(double(X * X + Y * Y));
    return uint32(FMath::RoundToInt32(PeriodSeconds * std::sqrt(Gravity * K) / TwoPi));
}

FVector2d InitialMode(const FSeaState& State, uint64 Seed, int32 Cascade, int32 X, int32 Y)
{
    const double Variance = ModeVariance(State, Cascade, X, Y);
    if (Variance <= 0.0) return FVector2d::ZeroVector;
    const uint32 Hash = Mix(SeedHash(Seed, Cascade) ^ (uint32(X) * 1597334677u) ^ (uint32(Y) * 3812015801u));
    const double Phase = TwoPi * Unit(Hash);
    const double Amplitude = std::sqrt(0.5 * Variance);
    return Amplitude * FVector2d(std::cos(Phase), std::sin(Phase));
}

FVector3d SampleDisplacement(const FSeaState& State, uint64 Seed, int32 Cascade, const FVector2d& UV, uint64 Tick,
                             bool bGeometry)
{
    if (State.Energy <= 0.f) return FVector3d::ZeroVector;
    FVector2d XFactors[Side], YFactors[Side];
    GridPhases(XFactors, UV.X);
    GridPhases(YFactors, UV.Y);
    const uint32 LoopTick = uint32(Tick % PeriodTicks);
    // The evaluating camera only needs the active disk. The texture's unused modes are implicit zeros.
    const bool bFiltered = bGeometry && Cascade == 2;
    const double KMax = bFiltered ? 4.0 : BandEdges[Cascade + 1];
    const int32 Limit = FMath::Min(Side / 2 - 1, FMath::CeilToInt(KMax * LengthM[Cascade] / TwoPi));
    FVector3d Displacement = FVector3d::ZeroVector;
    for (int32 Y = -Limit; Y <= Limit; ++Y)
    {
        for (int32 X = 1; X <= Limit; ++X)
        {
            const FVector2d Initial = InitialMode(State, Seed, Cascade, X, Y);
            if (Initial.IsZero()) continue;
            const uint32 Turns = (ModeCycles(Cascade, X, Y) * LoopTick) % PeriodTicks;
            const double Phase = -TwoPi * Turns / PeriodTicks;
            const FVector2d Spatial = Multiply(XFactors[X + Side / 2], YFactors[Y + Side / 2]);
            const FVector2d H = 2.0 * Multiply(Multiply(Initial, Spatial), FVector2d(std::cos(Phase), std::sin(Phase)));
            const double BinLength = std::sqrt(double(X * X + Y * Y));
            const double ChopScale = bFiltered ? 0.0 : -Chop * H.Y / BinLength;
            const double Height = bFiltered ? H.X * (1.0 - Smooth(2.6, 4.0, TwoPi * BinLength / LengthM[Cascade])) : H.X;
            Displacement += FVector3d(ChopScale * X, ChopScale * Y, Height);
        }
    }
    return Displacement;
}

FCellBlend CellBlend(const FIntVector& Origin, const FVector3f& Local)
{
    const FVector3d Grid = (FVector3d(Origin.X, Origin.Y, Origin.Z) + FVector3d(Local)) / double(MeshCellsPerPatch);
    const FIntVector Base(FMath::FloorToInt(Grid.X), FMath::FloorToInt(Grid.Y), FMath::FloorToInt(Grid.Z));
    const FVector3d Fraction = Grid - FVector3d(Base.X, Base.Y, Base.Z);
    int32 Axis[3] = {0, 1, 2};
    if (Fraction[Axis[0]] < Fraction[Axis[1]]) Swap(Axis[0], Axis[1]);
    if (Fraction[Axis[1]] < Fraction[Axis[2]]) Swap(Axis[1], Axis[2]);
    if (Fraction[Axis[0]] < Fraction[Axis[1]]) Swap(Axis[0], Axis[1]);
    const double Weights[4] = {1.0 - Fraction[Axis[0]], Fraction[Axis[0]] - Fraction[Axis[1]],
        Fraction[Axis[1]] - Fraction[Axis[2]], Fraction[Axis[2]]};
    constexpr double PatchLengthM = MeshCellM * MeshCellsPerPatch;
    FCellBlend Result;
    FIntVector Index = Base;
    double SumSquared = 0.0;
    for (int32 Corner = 0; Corner < 4; ++Corner)
    {
        FCell& Cell = Result.Cells[Corner];
        Cell.Index = Index;
        Cell.RelativeM = (Grid - FVector3d(Index.X, Index.Y, Index.Z)) * PatchLengthM;
        Cell.Weight = FMath::Square(FMath::Max(0.0, Weights[Corner] - 0.1));
        SumSquared += FMath::Square(Cell.Weight);
        if (Corner < 3) ++Index[Axis[Corner]];
    }
    const double Normalize = 1.0 / std::sqrt(SumSquared);
    for (FCell& Cell : Result.Cells) Cell.Weight *= Normalize;
    return Result;
}

FVector2d PatchOffset(const FIntVector& Index, uint64 Seed, int32 Cascade)
{
    const uint32 Hash = Mix(SeedHash(Seed, Cascade) ^ (uint32(Index.X) * 1597334677u)
        ^ (uint32(Index.Y) * 3812015801u) ^ (uint32(Index.Z) * 2798796415u));
    return FVector2d(Unit(Hash), Unit(Mix(Hash + 0x9e3779b9u)));
}

FVector3d PatchWind(const FVector3d& Up, const FVector3d& Wind)
{
    const FVector3d Along = FVector3d::VectorPlaneProject(Wind, Up);
    if (Along.SizeSquared() > 1e-8) return Along.GetSafeNormal();
    const FVector3d Ref = FMath::Abs(Up.Z) < 0.9 ? FVector3d::UpVector : FVector3d::XAxisVector;
    return FVector3d::CrossProduct(Ref, Up).GetSafeNormal();
}
}
