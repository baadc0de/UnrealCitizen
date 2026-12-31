#pragma once
#include "Planet/UCPlanetTileMesh.h"

class UMaterialInstanceDynamic;

namespace UCPlanetSea
{
/** Single source of wave-packet numbers shared by C++ tests/evaluation and viewer/scripts/planet_sea.py.
 *  Wind-to-wave heights and lengths follow JONSWAP (Hasselmann et al., 1973) fetch-limited peak frequency
 *  and Phillips alpha, bounded in light wind by the fully-developed Pierson-Moskowitz (1964) spectrum. */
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
inline constexpr float FetchM = 30000.f;
inline constexpr float DefaultFadeStartM = 60.f;
inline constexpr float DefaultFadeEndM = 110.f;
inline constexpr float MaxWpoDisplacementCm = 350.f;
inline constexpr float FoamFoldLow = 0.17f;
inline constexpr float FoamFoldHigh = 0.36f;
inline constexpr int32 BandCount = 3;
inline constexpr int32 BandSizes[BandCount] = {6, 6, 5};
inline constexpr int32 WpoCarrierCount = 12;
inline constexpr int32 CarrierCount = 17;
inline constexpr int32 BandCells[BandCount] = {6, 20, 256};
// Per-band packet phase warp (cycles): enough to curve crests organically without breaking WPO-to-normal match.
inline constexpr float BandPhaseWarp[BandCount] = {0.65f, 1.05f, 1.65f};
// Envelopes drift at half the representative deep-water phase speed of each band.
inline constexpr float GroupSpeedMps[BandCount] = {3.50f, 1.55f, 0.55f};
inline constexpr float ShallowDepthM[BandCount] = {6.0f, 2.5f, 1.0f};
inline constexpr int32 FoamTapCount = 4;
// Now and three earlier moments with ~1.3 s half-life falling weights for lasting crest foam.
inline constexpr float FoamLagSeconds[FoamTapCount] = {0.0f, 0.8f, 1.8f, 3.2f};
inline constexpr float FoamLagWeights[FoamTapCount] = {1.0f, 0.65f, 0.40f, 0.20f};
inline constexpr FCarrierSpec Carriers[CarrierCount] = {
    // Band 0 (12.6-68 m): non-commensurate wavelengths and asymmetric spread angles (no checkerboard lattice).
    {68.0f, 0.1782f, -0.5934f, 0.0000f, 1.15f},
    {45.5f, 0.1945f,  0.4014f, 2.3999f, 1.15f},
    {31.2f, 0.1811f, -0.2269f, 4.7999f, 1.15f},
    {22.1f, 0.1610f,  0.6807f, 0.9167f, 1.15f},
    {16.4f, 0.1404f, -0.0698f, 3.3167f, 1.15f},
    {12.6f, 0.1286f,  0.2793f, 5.7166f, 1.15f},
    // Band 1 (3.35-9.8 m): medium wind chop (WPO + normal + folding).
    { 9.8f, 0.1260f, -0.8552f, 0.5236f, 0.95f},
    { 7.6f, 0.1185f,  0.5934f, 2.9236f, 0.95f},
    { 6.1f, 0.1072f, -0.3665f, 5.3235f, 0.95f},
    {4.95f, 0.1025f,  0.9250f, 1.4403f, 0.95f},
    {4.05f, 0.0980f,  0.1920f, 3.8403f, 0.95f},
    {3.35f, 0.1350f, -0.6458f, 6.2402f, 0.95f},
    // Band 2 (0.28-2.15 m): gentle capillary/wind ripples without corduroy stripes (normal + roughness variance only).
    {2.15f, 0.1450f, -1.1694f, 0.2618f, 0.0f},
    {1.34f, 0.1320f,  0.7156f, 2.6618f, 0.0f},
    {0.82f, 0.1180f, -0.2967f, 5.0617f, 0.0f},
    {0.49f, 0.1040f,  1.0821f, 1.1785f, 0.0f},
    {0.28f, 0.0880f, -0.5760f, 3.5785f, 0.0f},
};

struct FWaveSample
{
    FVector DisplacementM = FVector::ZeroVector;
    double HeightM = 0.0;
    FVector ChopM = FVector::ZeroVector;
    float Folding = 0.f;
    float CrestFoam = 0.f;
    float WpoFade = 0.f;
};

UMaterialInstanceDynamic* CreateMaterial(UObject& Owner);
float PhaseAtTick(uint64 Tick);
/** Computes the WPO fade range [OutStartM, OutEndM], capped inside the leaf-tile ring on smaller bodies. */
void WpoFadeRange(double RadiusM, uint8 LeafLevel, float& OutStartM, float& OutEndM);
void ApplyMaterialParameters(UMaterialInstanceDynamic& Material, float WavePhase, float PrevWavePhase,
                             const FVector& WindDir, float WindSpeedMps, const FVector& PrevWindDir,
                             float PrevWindSpeedMps, float FadeStartM, float FadeEndM);
/** Evaluates the merged Gerstner wave packets (height, chop, folding, lasting crest foam) matching M_SC_PlanetSea. */
FWaveSample EvaluateWave(const FIntVector& CellOrigin, const FVector3f& CellLocal, float DepthM, float CameraDistanceM,
                         bool bLeafTile, uint64 Tick, const FVector& WindDir, float WindSpeedMps,
                         float FadeStartM = DefaultFadeStartM, float FadeEndM = DefaultFadeEndM);
void Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
            const FTransform& Placement, FSCDerivedMesh& Mesh);
void SetSectionFlags(FSCPlainMeshData& Mesh);
}
