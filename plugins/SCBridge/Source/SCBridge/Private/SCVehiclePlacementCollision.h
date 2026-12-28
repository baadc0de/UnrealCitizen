#pragma once
#include "CoreMinimal.h"

class ASCVehicle;
class USCViewerSubsystem;

namespace SCVehiclePlacementCollision
{
/** Staging keeps a partially assembled vehicle and its colliders away from the destination. */
FTransform Stage(const FTransform& Requested);

/** Pose on the requested floor if supplied, then move only if the solid parts fit. Returns a refusal, or empty on success. */
FString PlaceAt(ASCVehicle& Vehicle, const USCViewerSubsystem& Viewer, const FTransform& Requested, bool bRest);
}
