#pragma once

#include "CoreMinimal.h"

class ASCVehicle;
class USceneComponent;

namespace SCFogVolumeImporter
{
void Build(const TArray<FString>& Records, ASCVehicle& Vehicle, USceneComponent& Parent,
           bool bHelperFrame, TArray<FString>& Warnings);
}
