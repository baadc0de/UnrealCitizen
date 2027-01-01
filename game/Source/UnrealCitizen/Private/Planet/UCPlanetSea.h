#pragma once
#include "Planet/UCPlanetTileMesh.h"

class UMaterialInstanceDynamic;
class UStaticMeshComponent;
struct FSCSeaFrame;
namespace SCSeaSpectrum { struct FSeaState; }

namespace UCPlanetSea
{
inline constexpr float MaxWpoDisplacementCm = 800.f;
inline constexpr float ShallowDepthCapRatio = 0.55f;
inline constexpr double SurfaceBiasCm = 0.25;
inline constexpr int32 WpoBandCount = 3;
inline constexpr int32 WaveTierCpd = 7;
inline constexpr int32 GroundShoreCpd = 8;
// Surface tag in UcPlanetPost.reserved[0].
inline bool IsIce(const UcPlanetPost& Post) { return Post.reserved[0] == 1; }
inline constexpr float DefaultFadeStartM[WpoBandCount] = {220.f, 120.f, 60.f};
inline constexpr float DefaultFadeEndM[WpoBandCount] = {380.f, 210.f, 110.f};
inline constexpr float SurfaceFadeEndM = 3400.f;
inline constexpr float ShallowDepthM[WpoBandCount] = {16.f, 7.f, 2.5f};

UMaterialInstanceDynamic* CreateMaterial(UObject& Owner);
int32 WaveTierForLevel(uint8 Level, uint8 LeafLevel);
void WpoFadeRanges(double RadiusM, uint8 LeafLevel, float (&OutStartM)[WpoBandCount], float (&OutEndM)[WpoBandCount]);
float LeafSpacingM(double RadiusM, uint8 LeafLevel);
void ApplyShoreCoordinates(UStaticMeshComponent& Component, const FUCPlanetTilePlacement& Placement, bool bHasSea);
void ApplySpectrum(UMaterialInstanceDynamic& Material, const FSCSeaFrame& Frame, const SCSeaSpectrum::FSeaState& State,
                   uint64 Seed, const FVector& Wind, const FVector& PrevWind,
                   const float (&FadeStartM)[WpoBandCount], const float (&FadeEndM)[WpoBandCount]);
FVector EvaluateWave(const FVector& BodyPositionM, float DepthM, float CameraDistanceM, int32 WpoTier,
                     uint64 Seed, uint64 Tick, const FVector& Wind, float WindSpeedMps,
                     const float (&FadeStartM)[WpoBandCount] = DefaultFadeStartM,
                     const float (&FadeEndM)[WpoBandCount] = DefaultFadeEndM, const FVector& ShoreGradient = FVector::ZeroVector,
                     float ShoreExposure = 1.f, float LeafPostM = 1.f);
void DescribeShore(TConstArrayView<UcPlanetPost> Posts, int32 SeaMm, TArray<FVector2f>& Shore);
void Append(const UcPlanetTile& Tile, TConstArrayView<UcPlanetPost> Posts, double RadiusM, int32 SeaMm,
            const FTransform& Placement, FSCDerivedMesh& Mesh, TConstArrayView<FVector2f> Shore = {});
}
