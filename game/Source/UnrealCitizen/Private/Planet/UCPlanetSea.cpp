#include "Planet/UCPlanetSea.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/SCPlanetSelection.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshResources.h"
#include <cmath>

namespace
{
constexpr int32 SeaSlot = 1;
constexpr int32 SkirtSlot = 2;
constexpr float TwoPi = 6.28318530717958647692f;

FVector4f NoiseCorner(const FIntVector& Cell)
{
    const uint32 X = uint32(Cell.X);
    const uint32 Y = uint32(Cell.Y);
    const uint32 Z = uint32(Cell.Z);
    uint32 H = (X * 1597334677u) ^ (Y * 3812015801u) ^ (Z * 2798796415u);
    H = (H ^ (H >> 16)) * 0x7feb352du;
    H = (H ^ (H >> 15)) * 0x846ca68bu;
    H ^= H >> 16;
    return FVector4f(float(H & 255u) / 255.f, float((H >> 8) & 255u) / 255.f,
                     float((H >> 16) & 255u) / 255.f, float(H >> 24) / 255.f);
}

FVector4f SampleNoise(const FIntVector& Origin, const FVector3f& Local)
{
    const FIntVector Fl(FMath::FloorToInt(Local.X), FMath::FloorToInt(Local.Y), FMath::FloorToInt(Local.Z));
    const FIntVector C = Origin + Fl;
    FVector3f T(Local.X - float(Fl.X), Local.Y - float(Fl.Y), Local.Z - float(Fl.Z));
    T = T * T * (FVector3f(3.f) - T * 2.f);
    const auto Lerp4 = [](const FVector4f& A, const FVector4f& B, float S) { return A + (B - A) * S; };
    const FVector4f A = Lerp4(NoiseCorner(C), NoiseCorner(C + FIntVector(1, 0, 0)), T.X);
    const FVector4f B = Lerp4(NoiseCorner(C + FIntVector(0, 1, 0)), NoiseCorner(C + FIntVector(1, 1, 0)), T.X);
    const FVector4f D = Lerp4(NoiseCorner(C + FIntVector(0, 0, 1)), NoiseCorner(C + FIntVector(1, 0, 1)), T.X);
    const FVector4f E = Lerp4(NoiseCorner(C + FIntVector(0, 1, 1)), NoiseCorner(C + FIntVector(1, 1, 1)), T.X);
    return Lerp4(Lerp4(A, B, T.Y), Lerp4(D, E, T.Y), T.Z);
}

float SmoothStep(float Edge0, float Edge1, float X)
{
    const float T = FMath::Clamp((X - Edge0) / FMath::Max(Edge1 - Edge0, 1e-6f), 0.f, 1.f);
    return T * T * (3.f - 2.f * T);
}

float Frac(float X)
{
    return X - FMath::FloorToFloat(X);
}

// High-precision fractional phase of dot(K, Origin + Local) across 256 m cell borders without float32 wrap seams.
float SplitCellPhase(const FVector3f& K, const FIntVector& Origin, const FVector3f& Local)
{
    const FVector3f KInt(FMath::RoundToFloat(K.X), FMath::RoundToFloat(K.Y), FMath::RoundToFloat(K.Z));
    const FVector3f KRem = K - KInt;
    const FVector3f KHi(FMath::FloorToFloat(KRem.X * 512.f) * (1.f / 512.f),
                        FMath::FloorToFloat(KRem.Y * 512.f) * (1.f / 512.f),
                        FMath::FloorToFloat(KRem.Z * 512.f) * (1.f / 512.f));
    const FVector3f KLo = KRem - KHi;
    const FVector3f O(float(Origin.X), float(Origin.Y), float(Origin.Z));
    const float CellFrac = Frac(KHi.X * O.X) + KLo.X * O.X +
                           Frac(KHi.Y * O.Y) + KLo.Y * O.Y +
                           Frac(KHi.Z * O.Z) + KLo.Z * O.Z;
    return Frac(CellFrac + FVector3f::DotProduct(K, Local));
}

void WindBasis(const FVector3f& WindDir, FVector3f& OutW0, FVector3f& OutB1, FVector3f& OutB2)
{
    OutW0 = WindDir.GetSafeNormal(1e-6f, FVector3f(0.453f, 0.731f, -0.511f).GetSafeNormal());
    const FVector3f Ref = FMath::Abs(OutW0.Z) < 0.9f ? FVector3f(0.f, 0.f, 1.f) : FVector3f(1.f, 0.f, 0.f);
    OutB1 = FVector3f::CrossProduct(Ref, OutW0).GetSafeNormal();
    OutB2 = FVector3f::CrossProduct(OutW0, OutB1);
}

// JONSWAP (Hasselmann et al., 1973) fetch-limited spectrum bounded in light/moderate wind by Pierson-Moskowitz (1964).
float CarrierPeakSlope(int32 Index, float WindSpeedMps)
{
    if (WindSpeedMps <= 0.05f) return 0.f;
    const float U = FMath::Max(WindSpeedMps, 0.25f);
    const float G = UCPlanetSea::GravityMps2;
    const float Wpm = 0.855f * G / U;
    const float Wfetch = 22.f * std::pow((G * G) / (U * UCPlanetSea::FetchM), 1.f / 3.f);
    const float Wp = FMath::Max(Wpm, Wfetch);
    const float AlphaJ = FMath::Max(0.0081f, 0.076f * std::pow((U * U) / (G * UCPlanetSea::FetchM), 0.22f));
    const float Gamma = 1.f + 2.3f * SmoothStep(9.f, 17.f, U);
    const bool bRipple = Index >= UCPlanetSea::WpoCarrierCount;
    const float Calm = bRipple ? (0.28f + 0.72f * SmoothStep(0.f, 7.f, U)) : SmoothStep(0.f, 2.5f, U);
    const float Gain = bRipple ? 0.38f : 1.00f;
    const UCPlanetSea::FCarrierSpec& C = UCPlanetSea::Carriers[Index];
    const float W = std::sqrt(G * TwoPi / C.WavelengthM);
    const float R = Wp / W;
    const float R2 = R * R;
    const float Pm = std::exp(-0.625f * R2 * R2);
    const float Sigma = W <= Wp ? 0.07f : 0.09f;
    const float D = (W - Wp) / (Sigma * Wp);
    const float Peak = std::pow(Gamma, 0.5f * std::exp(-0.5f * D * D));
    const float CosHalf = std::cos(0.5f * C.SpreadRad);
    const float DirWt = 0.45f + 0.55f * (CosHalf * CosHalf * CosHalf * CosHalf);
    return std::sqrt(2.f * AlphaJ * C.BinDlnW) * Pm * Peak * Calm * Gain * DirWt;
}
} // namespace

UMaterialInstanceDynamic* UCPlanetSea::CreateMaterial(UObject& Owner)
{
    UMaterialInterface* Master = LoadObject<UMaterialInterface>(nullptr, TEXT("/SCBridge/Materials/M_SC_PlanetSea.M_SC_PlanetSea"));
    return Master ? UMaterialInstanceDynamic::Create(Master, &Owner) : nullptr;
}

float UCPlanetSea::PhaseAtTick(uint64 Tick)
{
    // The shader rounds each frequency to whole cycles in these 64 seconds.
    constexpr uint64 PeriodTicks = 64 * 60;
    return float(Tick % PeriodTicks) / float(PeriodTicks);
}

int32 UCPlanetSea::WaveTierForLevel(uint8 Level, uint8 LeafLevel)
{
    if (Level >= LeafLevel) return 3;
    if (uint32(Level) + 1 >= uint32(LeafLevel)) return 2;
    if (uint32(Level) + 2 >= uint32(LeafLevel)) return 1;
    return 0;
}

void UCPlanetSea::WpoFadeRanges(double RadiusM, uint8 LeafLevel, float (&OutStartM)[WpoBandCount],
                                float (&OutEndM)[WpoBandCount])
{
    for (int32 B = 0; B < WpoBandCount; ++B)
    {
        OutStartM[B] = DefaultFadeStartM[B];
        OutEndM[B] = DefaultFadeEndM[B];
        // Band B runs on tiles with Level >= LeafLevel - (WpoBandCount - 1 - B).
        // Keep its WPO strictly inside that ring (<= 0.85 * K * edge of the outer coarser level) so no LOD border cracks.
        const int32 OuterLevel = int32(LeafLevel) - (WpoBandCount - B);
        if (RadiusM > 0.0 && OuterLevel >= 0)
        {
            const double OuterEdgeM = SCPlanetLattice::NominalEdgeM(RadiusM, uint8(OuterLevel));
            const double SafeEndM = 0.85 * SCPlanetSelection::SplitRatioK * OuterEdgeM;
            if (SafeEndM < double(OutEndM[B]))
            {
                OutEndM[B] = float(FMath::Max(1.0, SafeEndM));
                OutStartM[B] = OutEndM[B] * (DefaultFadeStartM[B] / DefaultFadeEndM[B]);
            }
        }
    }
}

void UCPlanetSea::ApplyMaterialParameters(UMaterialInstanceDynamic& Material, float WavePhase, float PrevWavePhase,
                                          const FVector& WindDir, float WindSpeedMps, const FVector& PrevWindDir,
                                          float PrevWindSpeedMps, const float (&FadeStartM)[WpoBandCount],
                                          const float (&FadeEndM)[WpoBandCount], const FVector& SunDir, float SunLux)
{
    const FVector Dir = WindDir.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector(0.453, 0.731, -0.511).GetSafeNormal());
    const FVector PrevDir = PrevWindDir.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Dir);
    const FVector Sun = SunDir.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::UpVector);
    Material.SetScalarParameterValue(TEXT("WavePhase"), WavePhase);
    Material.SetScalarParameterValue(TEXT("PrevWavePhase"), PrevWavePhase);
    Material.SetVectorParameterValue(TEXT("WindDirection"), FLinearColor(float(Dir.X), float(Dir.Y), float(Dir.Z), 0.f));
    Material.SetVectorParameterValue(TEXT("PrevWindDirection"), FLinearColor(float(PrevDir.X), float(PrevDir.Y), float(PrevDir.Z), 0.f));
    Material.SetScalarParameterValue(TEXT("WindSpeed"), FMath::Max(0.f, WindSpeedMps));
    Material.SetScalarParameterValue(TEXT("PrevWindSpeed"), FMath::Max(0.f, PrevWindSpeedMps));
    Material.SetVectorParameterValue(TEXT("WaveFadeStartM"), FLinearColor(FadeStartM[0], FadeStartM[1], FadeStartM[2], 0.f));
    Material.SetVectorParameterValue(TEXT("WaveFadeEndM"), FLinearColor(FadeEndM[0], FadeEndM[1], FadeEndM[2], 0.f));
    Material.SetVectorParameterValue(TEXT("SunDirection"), FLinearColor(float(Sun.X), float(Sun.Y), float(Sun.Z), 0.f));
    Material.SetScalarParameterValue(TEXT("SunLux"), FMath::Max(0.f, SunLux));
}

UCPlanetSea::FWaveSample UCPlanetSea::EvaluateWave(const FIntVector& CellOrigin, const FVector3f& CellLocal, float DepthM,
                                                   float CameraDistanceM, int32 WpoTier, uint64 Tick, const FVector& WindDir,
                                                   float WindSpeedMps, const float (&FadeStartM)[WpoBandCount],
                                                   const float (&FadeEndM)[WpoBandCount])
{
    FWaveSample Out;
    float BandFade[WpoBandCount] = {0.f, 0.f, 0.f};
    for (int32 B = 0; B < WpoBandCount; ++B)
    {
        BandFade[B] = (WpoTier > B) ? (1.f - SmoothStep(FadeStartM[B], FadeEndM[B], CameraDistanceM)) : 0.f;
    }
    Out.WpoFade = BandFade[0];
    if (WindSpeedMps <= 0.05f || DepthM <= 0.f) return Out;

    const float WavePhase = PhaseAtTick(Tick);
    const FVector3f Up = (FVector3f(float(CellOrigin.X), float(CellOrigin.Y), float(CellOrigin.Z)) + CellLocal).GetSafeNormal();
    // Orthonormal tangent frame around Up for the 2D horizontal Jacobian determinant and lee-side slope.
    const FVector3f TanRef = FMath::Abs(Up.Z) < 0.9f ? FVector3f(0.f, 0.f, 1.f) : FVector3f(1.f, 0.f, 0.f);
    const FVector3f TanX = FVector3f::CrossProduct(TanRef, Up).GetSafeNormal();
    const FVector3f TanY = FVector3f::CrossProduct(Up, TanX);

    FVector3f W0, B1, B2;
    WindBasis(FVector3f(float(WindDir.X), float(WindDir.Y), float(WindDir.Z)), W0, B1, B2);
    const FVector3f WindHoriz = (W0 - Up * FVector3f::DotProduct(W0, Up)).GetSafeNormal(1e-6f, TanX);
    const float Beta = LeeAsymmetryMax * SmoothStep(6.f, 16.f, WindSpeedMps);

    float HeightM = 0.f;
    FVector3f ChopM = FVector3f::ZeroVector;
    FVector3f GradH = FVector3f::ZeroVector;
    float Jxx[FoamTapCount], Jyy[FoamTapCount], Jxy[FoamTapCount];
    for (int32 Tap = 0; Tap < FoamTapCount; ++Tap)
    {
        Jxx[Tap] = 1.f;
        Jyy[Tap] = 1.f;
        Jxy[Tap] = 0.f;
    }

    int32 CarrierIdx = 0;
    for (int32 Band = 0; Band < WpoBandCount; ++Band)
    {
        const FVector3f Travel = W0 * (PeriodSeconds * GroupSpeedMps[Band] / WaveCellM);
        const FVector3f SampleAt = (CellLocal - Travel * WavePhase) * float(BandCells[Band]);
        const FIntVector NoiseCell = CellOrigin * BandCells[Band];
        FVector4f Packet = SampleNoise(NoiseCell, SampleAt);
        if (WavePhase > 0.875f)
        {
            const FVector4f Wrapped = SampleNoise(NoiseCell, SampleAt + Travel * float(BandCells[Band]));
            const float Blend = SmoothStep(0.875f, 1.f, WavePhase);
            Packet = Packet + (Wrapped - Packet) * Blend;
        }
        const float Damping = SmoothStep(0.04f, ShallowDepthM[Band], DepthM);
        const float GateLo = (Band == 0) ? 0.12f : 0.10f;
        const float GateHi = (Band == 0) ? 1.72f : 1.62f;

        for (int32 W = 0; W < BandSizes[Band]; ++W, ++CarrierIdx)
        {
            const FCarrierSpec& C = Carriers[CarrierIdx];
            const float KMagCell = WaveCellM / C.WavelengthM;
            const FVector3f Dir3 = W0 * std::cos(C.SpreadRad) +
                                   (B1 * std::cos(C.RollRad) + B2 * std::sin(C.RollRad)) * std::sin(C.SpreadRad);
            const FVector3f WVec = Dir3 * KMagCell;
            const FVector3f KProj = WVec - Up * FVector3f::DotProduct(WVec, Up);
            const float KProjLenSq = FVector3f::DotProduct(KProj, KProj);
            if (KProjLenSq < 1e-8f) continue;
            const float KProjLen = std::sqrt(KProjLenSq);
            const FVector3f KHat = KProj / KProjLen;
            const float ProjRatio = KProjLen / KMagCell;

            const float Gate = FMath::Lerp(GateLo, GateHi, SmoothStep(0.14f, 0.86f, Packet[(W + 1) & 3]));
            const float PeakSlope = CarrierPeakSlope(CarrierIdx, WindSpeedMps) * Damping * Gate * ProjRatio;
            if (PeakSlope <= 1e-6f) continue;

            const float KRadPerM = TwoPi / C.WavelengthM;
            const float AmpM = PeakSlope / KRadPerM;
            const float Cycles = FMath::RoundToFloat(PeriodSeconds * std::sqrt(1.5607765f * KMagCell / WaveCellM));
            const float BasePhase = SplitCellPhase(WVec, CellOrigin, CellLocal) + BandPhaseWarp[Band] * (Packet[W & 3] - 0.5f);

            const float Phase0 = BasePhase - Frac(WavePhase * Cycles);
            const float Angle0 = TwoPi * Phase0;
            const float Cos0 = std::cos(Angle0);
            const float Sin0 = std::sin(Angle0);

            if (BandFade[Band] > 0.f)
            {
                const float StokesH = Cos0 + 0.5f * StokesSharpness * PeakSlope * (2.f * Cos0 * Cos0 - 1.f);
                HeightM += AmpM * StokesH * BandFade[Band];
                ChopM -= KHat * (C.ChopQ * AmpM * (Sin0 - Beta * Cos0) * BandFade[Band]);
            }

            const float DhDtheta = -PeakSlope * (Sin0 + 2.f * StokesSharpness * PeakSlope * Sin0 * Cos0);
            GradH += KHat * DhDtheta;

            const float Kx = FVector3f::DotProduct(KHat, TanX);
            const float Ky = FVector3f::DotProduct(KHat, TanY);
            const float QS = C.ChopQ * PeakSlope;
            const float Asym0 = Cos0 + Beta * Sin0;
            Jxx[0] -= QS * Asym0 * Kx * Kx;
            Jyy[0] -= QS * Asym0 * Ky * Ky;
            Jxy[0] -= QS * Asym0 * Kx * Ky;

            if (Band < 2)
            {
                for (int32 Tap = 1; Tap < FoamTapCount; ++Tap)
                {
                    const float PastPhase = Frac(WavePhase - FoamLagSeconds[Tap] / PeriodSeconds);
                    const float AngT = TwoPi * (BasePhase - Frac(PastPhase * Cycles));
                    const float AsymT = std::cos(AngT) + Beta * std::sin(AngT);
                    Jxx[Tap] -= QS * AsymT * Kx * Kx;
                    Jyy[Tap] -= QS * AsymT * Ky * Ky;
                    Jxy[Tap] -= QS * AsymT * Kx * Ky;
                }
            }
        }
    }

    // Shallow-water breaking cap: smooth ceiling strictly below 0.6 * Depth so waves never run over land.
    const float MaxAmpM = FMath::Max(0.f, ShallowDepthCapRatio * DepthM);
    const float DispCap = MaxAmpM > 1e-4f ? (MaxAmpM / std::sqrt(MaxAmpM * MaxAmpM + HeightM * HeightM + 1e-6f)) : 0.f;
    HeightM *= DispCap;
    ChopM *= DispCap;

    const float Det0 = Jxx[0] * Jyy[0] - Jxy[0] * Jxy[0];
    Out.JacobianDet = Det0;
    Out.Folding = FMath::Max(0.f, 1.f - Det0);
    // True displaced slope along the wind direction: negative values are the front (lee) face.
    const float WindX = FVector3f::DotProduct(WindHoriz, TanX);
    const float WindY = FVector3f::DotProduct(WindHoriz, TanY);
    const float JWind = Jxx[0] * WindX * WindX + 2.f * Jxy[0] * WindX * WindY + Jyy[0] * WindY * WindY;
    Out.LeeSlope = (FVector3f::DotProduct(GradH, WindHoriz) * DispCap) / FMath::Max(0.10f, JWind);

    float Lasting = 0.f;
    for (int32 Tap = 0; Tap < FoamTapCount; ++Tap)
    {
        const float Fold = FMath::Max(0.f, 1.f - (Jxx[Tap] * Jyy[Tap] - Jxy[Tap] * Jxy[Tap]));
        const float Crest = SmoothStep(FoamFoldLow, FoamFoldHigh, Fold);
        Lasting = FMath::Max(Lasting, Crest * FoamLagWeights[Tap]);
    }
    Out.CrestFoam = Lasting * SmoothStep(0.05f, 1.5f, DepthM);
    Out.HeightM = double(HeightM);
    Out.ChopM = FVector(ChopM);
    Out.DisplacementM = FVector(Up) * double(HeightM) + FVector(ChopM);
    return Out;
}

void UCPlanetSea::Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
                        const FTransform& Placement, FSCDerivedMesh& Out)
{
    constexpr int32 Quads = UC_PLANET_TILE_SIDE - 3;
    constexpr int32 Side = Quads + 1;
    constexpr double WaveCellCm = double(WaveCellM) * 100.0;
    // Keep an exactly level beach out of the depth tie. The mesh remains inside the requested sea sphere.
    constexpr double ShoreBiasCm = 2.0;
    const double SeaRadiusCm = RadiusM * 100.0 + SeaMm * 0.1 - ShoreBiasCm;
    const double EdgeStepCm = SCPlanetLattice::NominalEdgeM(RadiusM, Tile.level) * 100.0 / Quads;
    // Drop below the coarser chord, then overlap the neighbour to cover raster precision gaps.
    const double SkirtCm = EdgeStepCm * EdgeStepCm / SeaRadiusCm + ShoreBiasCm;
    const double OverlapCm = FMath::Max(2.0, EdgeStepCm * 0.04);
    const FVector Centre = Placement.GetLocation();
    const FVector WaveCell(FMath::FloorToDouble(Centre.X / WaveCellCm), FMath::FloorToDouble(Centre.Y / WaveCellCm),
                           FMath::FloorToDouble(Centre.Z / WaveCellCm));

    Out.bHasGeometry = true;
    FMeshDescription& Mesh = Out.Description;
    FStaticMeshAttributes Attributes(Mesh);
    if (Out.MaterialNames.IsEmpty())
    {
        Attributes.Register();
        const FPolygonGroupID EmptyGround = Mesh.CreatePolygonGroup();
        Attributes.GetPolygonGroupMaterialSlotNames()[EmptyGround] = TEXT("Slot_0");
        Out.MaterialNames.Add(TEXT("Ground"));
    }
    Attributes.GetVertexInstanceUVs().SetNumChannels(3);
    Mesh.ReserveNewVertices(Side * Side + 4 * Quads);
    Mesh.ReserveNewVertexInstances(Side * Side + 4 * Quads);
    Mesh.ReserveNewTriangles(2 * Quads * Quads + 8 * Quads);
    const FPolygonGroupID Sea = Mesh.CreatePolygonGroup();
    check(Sea.GetValue() == SeaSlot);
    Attributes.GetPolygonGroupMaterialSlotNames()[Sea] = TEXT("Slot_1");
    Out.MaterialNames.Add(TEXT("Sea"));
    const FPolygonGroupID Skirt = Mesh.CreatePolygonGroup();
    check(Skirt.GetValue() == SkirtSlot);
    Attributes.GetPolygonGroupMaterialSlotNames()[Skirt] = TEXT("Slot_2");
    Out.MaterialNames.Add(TEXT("SeaSkirt"));
    Out.NoShadowSlots.Add(SkirtSlot);
    auto Positions = Attributes.GetVertexPositions();
    auto Normals = Attributes.GetVertexInstanceNormals();
    auto Tangents = Attributes.GetVertexInstanceTangents();
    auto Signs = Attributes.GetVertexInstanceBinormalSigns();
    auto Colours = Attributes.GetVertexInstanceColors();
    auto UVs = Attributes.GetVertexInstanceUVs();
    const uint8 PostLevel = Tile.level + 6;

    const auto Vertex = [&](int32 X, int32 Y, double DropCm) {
        const FVector Up = SCPlanetLattice::PostDirection(Tile.face, PostLevel, Tile.i * Quads + X, Tile.j * Quads + Y);
        const FVector Surface = Up * SeaRadiusCm;
        FVector World = Surface;
        if (DropCm > 0)
        {
            const FVector Outward = FVector::VectorPlaneProject(Surface - Centre, Up).GetSafeNormal();
            World += Outward * OverlapCm - Up * DropCm;
        }
        const FVector3f Normal(Placement.InverseTransformVectorNoScale(Up));
        const FVector3f Tangent = FVector3f::VectorPlaneProject(FVector3f::XAxisVector, Normal).GetSafeNormal();
        const FVertexID Id = Mesh.CreateVertex();
        Positions[Id] = FVector3f(Placement.InverseTransformPositionNoScale(World));
        const FVertexInstanceID Corner = Mesh.CreateVertexInstance(Id);
        Normals[Corner] = Normal;
        Tangents[Corner] = Tangent;
        Signs[Corner] = 1.f;
        // Keep the fractional position precise for ripples and the cell address for continuous packet noise.
        const FVector Phase = (Surface - WaveCell * WaveCellCm) / WaveCellCm;
        UVs.Set(Corner, 0, FVector2f(float(Phase.X), float(Phase.Y)));
        UVs.Set(Corner, 1, FVector2f(float(Phase.Z), float(WaveCell.Z)));
        UVs.Set(Corner, 2, FVector2f(float(WaveCell.X), float(WaveCell.Y)));
        // RG stores signed depth in steps of 1/32 m. Decode before clamping so the depth crosses zero at the shore.
        const int32 HeightMm = Posts[(Y + 1) * UC_PLANET_TILE_SIDE + X + 1].height_mm;
        const int32 Depth = FMath::RoundToInt32(FMath::Clamp((double(SeaMm) - HeightMm) * 0.032, -32768., 32767.)) + 32768;
        Colours[Corner] = FVector4f(FLinearColor(FColor(uint8(Depth >> 8), uint8(Depth), 0, 255)));
        return Corner;
    };

    TArray<FVertexInstanceID> Grid;
    Grid.Reserve(Side * Side);
    for (int32 Y = 0; Y < Side; ++Y)
        for (int32 X = 0; X < Side; ++X)
            Grid.Add(Vertex(X, Y, 0.0));
    for (int32 Y = 0; Y < Quads; ++Y)
        for (int32 X = 0; X < Quads; ++X)
        {
            const int32 A = Y * Side + X;
            Mesh.CreateTriangle(Sea, {Grid[A], Grid[A + Side + 1], Grid[A + 1]});
            Mesh.CreateTriangle(Sea, {Grid[A], Grid[A + Side], Grid[A + Side + 1]});
        }

    TArray<FIntPoint> Edge;
    Edge.Reserve(4 * Quads);
    for (int32 I = 0; I < Quads; ++I) Edge.Add({I, 0});
    for (int32 I = 0; I < Quads; ++I) Edge.Add({Quads, I});
    for (int32 I = Quads; I > 0; --I) Edge.Add({I, Quads});
    for (int32 I = Quads; I > 0; --I) Edge.Add({0, I});
    TArray<FVertexInstanceID> Bottom;
    Bottom.Reserve(Edge.Num());
    for (const FIntPoint& P : Edge) Bottom.Add(Vertex(P.X, P.Y, SkirtCm));
    for (int32 I = 0; I < Edge.Num(); ++I)
    {
        const int32 Next = (I + 1) % Edge.Num();
        const FVertexInstanceID A = Grid[Edge[I].Y * Side + Edge[I].X];
        const FVertexInstanceID B = Grid[Edge[Next].Y * Side + Edge[Next].X];
        Mesh.CreateTriangle(Skirt, {A, B, Bottom[I]});
        Mesh.CreateTriangle(Skirt, {B, Bottom[Next], Bottom[I]});
    }
}

void UCPlanetSea::SetSectionFlags(FSCPlainMeshData& Mesh)
{
    // The flat surface closes the horizon. Only the skirts stay out of shadow maps.
    // Keep sea sections out of the static ray-tracing BLAS so WPO wave troughs never self-intersect the flat proxy.
    for (FStaticMeshSection& Section : Mesh.Render->LODResources[0].Sections)
    {
        if (Section.MaterialIndex == SkirtSlot) Section.bCastShadow = false;
        if (Section.MaterialIndex == SeaSlot || Section.MaterialIndex == SkirtSlot)
            Section.bVisibleInRayTracing = false;
    }
}
