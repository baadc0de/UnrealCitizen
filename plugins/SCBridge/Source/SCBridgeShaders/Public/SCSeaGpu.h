#pragma once

#include "CoreMinimal.h"

class UTextureRenderTarget2DArray;
namespace SCSeaSpectrum { struct FSeaState; }

struct FSCSeaShorePatch
{
    static constexpr int32 Side = 97;
    static constexpr float StepM = 4.f;
    FVector CentreM = FVector::ZeroVector;
    FVector AxisX = FVector::ForwardVector;
    FVector AxisY = FVector::RightVector;
    // Signed depth in metres and the exposure to open water.
    TArray<FVector2f> DepthExposure;
    bool bHasNearShallows = false;
    SCBRIDGESHADERS_API bool SampleDepth(TFunctionRef<bool(float, float, float&)> Depth);
    SCBRIDGESHADERS_API void BuildExposure();
    float RefreshDistanceM() const { return DepthExposure.IsEmpty() ? StepM : 48.f; }
    SCBRIDGESHADERS_API float ExposureAt(const FVector& BodyPositionM) const;
};

struct FSCSeaFoamView
{
    FVector CameraM = FVector::ZeroVector;
    FVector Wind = FVector::ForwardVector;
    double SeaRadiusM = 0.0;
    TSharedPtr<const FSCSeaShorePatch> Shore;
    float ShoreInfluence = 1.f;
    FVector Sun = FVector::UpVector;
    float DirectSun = 1.f;
    float ShoreLeafPostM = 0.f;
    FVector4f ShorePostFades = FVector4f(0.f, 1.f, 0.f, 1.f);
};

struct FSCSeaFoamFrame
{
    UTextureRenderTarget2DArray* Texture = nullptr;
    FIntVector AnchorCell = FIntVector::ZeroValue;
    FVector3f AnchorOffset = FVector3f::ZeroVector;
    FVector3f Along = FVector3f::ForwardVector;
    FVector3f Across = FVector3f::RightVector;
    FVector4f Origins = FVector4f(0.f);
    float DriftM = 0.f;
    float MeanCover = 0.f;
};

struct FSCSeaFrame
{
    UTextureRenderTarget2DArray* Displacement = nullptr;
    UTextureRenderTarget2DArray* PreviousDisplacement = nullptr;
    UTextureRenderTarget2DArray* Surface = nullptr;
    UTextureRenderTarget2DArray* Breaking = nullptr;
    FSCSeaFoamFrame Foam;
    struct
    {
        UTextureRenderTarget2DArray* Texture = nullptr;
        FIntVector Cell = FIntVector::ZeroValue;
        FVector3f Offset = FVector3f::ZeroVector;
        FVector3f AxisX = FVector3f::ForwardVector;
        FVector3f AxisY = FVector3f::RightVector;
        FVector4f Phases = FVector4f(0.f, 0.f, 0.f, 0.f);
        float DirectSun = 0.f;
    } Caustics;
};

class SCBRIDGESHADERS_API FSCSeaGpu
{
public:
    FSCSeaGpu();
    ~FSCSeaGpu();

    // Called on the game thread before the view is submitted. The render command owns the graph.
    FSCSeaFrame Update(UObject& Owner, uint64 Seed, uint64 Tick, const SCSeaSpectrum::FSeaState& State,
                       const FSCSeaFoamView& View = {});
    void Invalidate();
    void InvalidateFoam();
    static bool IsSupported();

private:
    struct FResources;
    TUniquePtr<FResources> Resources;
};
