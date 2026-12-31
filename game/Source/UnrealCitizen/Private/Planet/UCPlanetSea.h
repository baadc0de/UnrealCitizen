#pragma once
#include "Planet/UCPlanetTileMesh.h"

class UMaterialInstanceDynamic;

namespace UCPlanetSea
{
/** Single source of wave-packet numbers shared by C++ tests/evaluation and viewer/scripts/planet_sea.py.
 *  Wind-to-wave heights and lengths follow JONSWAP (Hasselmann et al., 1973) fetch-limited peak frequency
 *  and Phillips alpha, bounded in light/moderate wind by Pierson-Moskowitz (1964). */
struct FCarrierSpec
{
    float WavelengthM;
    float BinDlnW;
    float SpreadRad;
    float RollRad;
    float ChopQ;
};

inline constexpr float PeriodSeconds = 64.f;
inline constexpr float WaveCellM = 256.f;
inline constexpr float GravityMps2 = 9.80665f;
inline constexpr float FetchM = 300000.f;
inline constexpr float MaxWpoDisplacementCm = 800.f;
inline constexpr float StokesSharpness = 1.05f;
inline constexpr float LeeAsymmetryMax = 0.48f;
inline constexpr float ShallowDepthCapRatio = 0.55f;
inline constexpr float FoamFoldLow = 0.35f;
inline constexpr float FoamFoldHigh = 0.60f;
inline constexpr int32 BandCount = 4;
inline constexpr int32 WpoBandCount = 3;
inline constexpr int32 BandSizes[BandCount] = {5, 5, 5, 5};
inline constexpr int32 WpoCarrierCount = 15;
inline constexpr int32 CarrierCount = 20;
// Per-wavelength WPO fade ranges (long swells on Tier 1..3, mid wind sea on Tier 2..3, short chop on Tier 3).
inline constexpr float DefaultFadeStartM[WpoBandCount] = {220.f, 120.f, 60.f};
inline constexpr float DefaultFadeEndM[WpoBandCount] = {380.f, 210.f, 110.f};
// Spatial packet cells per 256 m cube: 85 m groups (short-crested swells), 32 m, 11.6 m, 2 m.
inline constexpr int32 BandCells[BandCount] = {3, 8, 22, 128};
// Per-band packet phase warp (cycles): curves crests organically while matching WPO to normal.
inline constexpr float BandPhaseWarp[BandCount] = {0.42f, 0.75f, 1.05f, 2.40f};
// Envelopes drift at roughly half the representative deep-water phase speed of each band.
inline constexpr float GroupSpeedMps[BandCount] = {6.20f, 3.20f, 1.45f, 0.55f};
inline constexpr float ShallowDepthM[BandCount] = {16.0f, 7.0f, 2.5f, 0.8f};
inline constexpr int32 FoamTapCount = 4;
// Now and three earlier moments (up to 5.5 s back) for persistent trailing foam wakes.
inline constexpr float FoamLagSeconds[FoamTapCount] = {0.0f, 1.4f, 3.2f, 5.5f};
inline constexpr float FoamLagWeights[FoamTapCount] = {1.0f, 0.78f, 0.54f, 0.30f};
inline constexpr FCarrierSpec Carriers[CarrierCount] = {
    // Band 0 (57-152 m): long open-ocean swells (Tier >= 1, WPO fade 220-380 m).
    {152.0f, 0.1300f, -0.1800f, 0.0000f, 2.05f},
    {118.0f, 0.1250f,  0.2400f, 2.3900f, 2.05f},
    { 92.0f, 0.1220f, -0.0900f, 4.7900f, 2.05f},
    { 72.5f, 0.1180f,  0.3800f, 0.9100f, 2.05f},
    { 57.0f, 0.1200f, -0.3500f, 3.3100f, 2.05f},
    // Band 1 (14.5-44.5 m): mid wind sea (Tier >= 2, WPO fade 120-210 m).
    { 44.5f, 0.1220f,  0.1400f, 5.7100f, 1.95f},
    { 34.2f, 0.1280f, -0.5100f, 0.5200f, 1.95f},
    { 26.1f, 0.1350f,  0.4700f, 2.9200f, 1.90f},
    { 19.6f, 0.1420f, -0.2600f, 5.3200f, 1.85f},
    { 14.5f, 0.1500f,  0.6400f, 1.4400f, 1.80f},
    // Band 2 (3.1-10.6 m): short wind chop (Tier >= 3, WPO fade 60-110 m).
    { 10.6f, 0.1550f, -0.7400f, 3.8400f, 1.65f},
    {  7.8f, 0.1550f,  0.6900f, 6.2400f, 1.60f},
    {  5.7f, 0.1520f, -0.4200f, 1.1800f, 1.55f},
    {  4.2f, 0.1480f,  0.8800f, 3.5800f, 1.48f},
    {  3.1f, 0.1450f, -0.9600f, 5.9800f, 1.40f},
    // Band 3 (0.38-2.25 m): broad-angle fine ripples (normal + roughness variance only, zero parallel fans).
    { 2.25f, 0.1450f, -1.2400f, 0.2600f, 0.0f},
    { 1.52f, 0.1400f,  1.0500f, 2.6600f, 0.0f},
    { 0.98f, 0.1350f, -0.6300f, 5.0600f, 0.0f},
    { 0.62f, 0.1280f,  1.4200f, 1.7200f, 0.0f},
    { 0.38f, 0.1180f, -1.5800f, 4.1200f, 0.0f},
};

struct FWaveSample
{
    FVector DisplacementM = FVector::ZeroVector;
    double HeightM = 0.0;
    FVector ChopM = FVector::ZeroVector;
    float JacobianDet = 1.f;
    float Folding = 0.f;
    float CrestFoam = 0.f;
    float LeeSlope = 0.f;
    float WpoFade = 0.f;
};

UMaterialInstanceDynamic* CreateMaterial(UObject& Owner);
float PhaseAtTick(uint64 Tick);
/** Returns the WPO band tier enabled on a tile of Level (0=none, 1=long, 2=long+mid, 3=all). */
int32 WaveTierForLevel(uint8 Level, uint8 LeafLevel);
/** Computes per-band WPO fade ranges [OutStartM[b], OutEndM[b]], each capped inside its tile ring on smaller bodies. */
void WpoFadeRanges(double RadiusM, uint8 LeafLevel, float (&OutStartM)[WpoBandCount], float (&OutEndM)[WpoBandCount]);
void ApplyMaterialParameters(UMaterialInstanceDynamic& Material, float WavePhase, float PrevWavePhase,
                             const FVector& WindDir, float WindSpeedMps, const FVector& PrevWindDir,
                             float PrevWindSpeedMps, const float (&FadeStartM)[WpoBandCount],
                             const float (&FadeEndM)[WpoBandCount], const FVector& SunDir, float SunLux);
/** Evaluates the merged Stokes-Gerstner wave packets (height, chop, Jacobian, folding, lasting foam) matching M_SC_PlanetSea. */
FWaveSample EvaluateWave(const FIntVector& CellOrigin, const FVector3f& CellLocal, float DepthM, float CameraDistanceM,
                         int32 WpoTier, uint64 Tick, const FVector& WindDir, float WindSpeedMps,
                         const float (&FadeStartM)[WpoBandCount] = DefaultFadeStartM,
                         const float (&FadeEndM)[WpoBandCount] = DefaultFadeEndM);
void Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
            const FTransform& Placement, FSCDerivedMesh& Mesh);
void SetSectionFlags(FSCPlainMeshData& Mesh);
}
