#pragma once

// Stands in for the engine's header of the same name while NaniteBuilder is compiled into a game target
// (SCMeshBuilder.Build.cs). The builder reads the source image of a displacement map through it. A game has no source
// images, and we never pass a displacement map: every question is answered with "there is none".

#include "CoreMinimal.h"
#include "ImageCore.h"

struct FTextureBuildData
{
    struct FNoSource
    {
        bool IsValid() const { return false; }
        bool GetMipImage(FImage&, int32) const { return false; }
    };

    FNoSource Source;
    static constexpr int32 PartialOffset = 0; // read by UObject's GetPartial; the result is never dereferenced
};
