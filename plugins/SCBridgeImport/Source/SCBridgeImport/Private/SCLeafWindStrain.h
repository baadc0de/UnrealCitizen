#pragma once

#include "CoreMinimal.h"
#include "MeshTypes.h"

struct FSCDerivedMesh;
struct FSCMaterialSet;

namespace SCLeafWind
{
struct FStrain
{
    int32 Triangles = 0;
    int32 Torn = 0;
    int32 MixedSkin = 0;
    double MaxRelativeChange = 0.;
};

FStrain MeasureStrain(const FSCDerivedMesh& Mesh, const FSCMaterialSet* Materials, FVector Wind, double LookGain);
}
