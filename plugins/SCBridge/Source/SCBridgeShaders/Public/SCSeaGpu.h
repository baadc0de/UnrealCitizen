#pragma once

#include "CoreMinimal.h"

class UTextureRenderTarget2DArray;
namespace SCSeaSpectrum { struct FSeaState; }

struct FSCSeaFrame
{
    UTextureRenderTarget2DArray* Displacement = nullptr;
    UTextureRenderTarget2DArray* PreviousDisplacement = nullptr;
    UTextureRenderTarget2DArray* Surface = nullptr;
    UTextureRenderTarget2DArray* Breaking = nullptr;
    int32 FoamSlot = 0;
    float FoamTime = 0.f;
};

class SCBRIDGESHADERS_API FSCSeaGpu
{
public:
    FSCSeaGpu();
    ~FSCSeaGpu();

    // Called on the game thread before the view is submitted. The render command owns the graph.
    FSCSeaFrame Update(UObject& Owner, uint64 Seed, uint64 Tick, const SCSeaSpectrum::FSeaState& State);
    void InvalidateHistory();
    static bool IsSupported();

private:
    struct FResources;
    TUniquePtr<FResources> Resources;
};
