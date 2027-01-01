#pragma once

#include "CoreMinimal.h"

namespace SCSeaSpectrum
{
inline constexpr int32 Side = 256;
inline constexpr int32 CascadeCount = 3;
inline constexpr double TwoPi = 6.28318530717958647692;
inline constexpr double Gravity = 9.80665;
inline constexpr uint32 PeriodSeconds = 1024;
inline constexpr uint32 PeriodTicks = 60 * PeriodSeconds;
inline constexpr float LengthM[CascadeCount] = {503.f, 61.f, 8.f};
inline constexpr float BandEdges[CascadeCount + 1] = {0.f, 0.42f, 1.9f, 88.f};
inline constexpr float Chop = 1.2f;
inline constexpr uint32 FoamStepTicks = 12;
inline constexpr int32 FoamHistorySlots = 25;
inline constexpr int32 MeshCellM = 256;
inline constexpr int32 MeshCellsPerPatch = 6;

struct SCBRIDGESHADERS_API FSeaState
{
    explicit FSeaState(float WindMps);

    float PeakOmega = 0.f;
    float WindMps = 0.f;
    float SignificantHeightM = 0.f;
    float LogGamma = 0.f;
    float Energy = 0.f;
    float TailEnergy = 0.f;
    float TotalSlopeVariance = 0.f;
    float UnresolvedSlopeVariance = 0.f;
    float FoamCoverage = 0.f;
    FVector3f BandSlopeVariance = FVector3f::ZeroVector;
};

struct FCell
{
    FIntVector Index = FIntVector::ZeroValue;
    FVector3d RelativeM = FVector3d::ZeroVector;
    double Weight = 0.0;
};

struct FCellBlend
{
    FCell Cells[4];
};

// Coordinates use the split mesh origin in 256 m units and a local offset in the same units.
SCBRIDGESHADERS_API FCellBlend CellBlend(const FIntVector& Origin, const FVector3f& Local);
SCBRIDGESHADERS_API FVector2d PatchOffset(const FIntVector& Index, uint64 Seed, int32 Cascade);
SCBRIDGESHADERS_API FVector3d PatchWind(const FVector3d& Up, const FVector3d& Wind);

SCBRIDGESHADERS_API double ModeVariance(const FSeaState& State, int32 Cascade, int32 X, int32 Y);
SCBRIDGESHADERS_API uint32 ModeCycles(int32 Cascade, int32 X, int32 Y);
SCBRIDGESHADERS_API FVector2d InitialMode(const FSeaState& State, uint64 Seed, int32 Cascade, int32 X, int32 Y);

// XYZ are along wind, across wind, and height, in metres. UV wraps at the patch edges.
SCBRIDGESHADERS_API FVector3d SampleDisplacement(const FSeaState& State, uint64 Seed, int32 Cascade,
                                                 const FVector2d& UV, uint64 Tick, bool bGeometry = false);
}
