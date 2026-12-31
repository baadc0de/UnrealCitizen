// WP-W9 §5.9 (J2): /planet/* RPC routes (/planet/load, /planet/status, /planet/pose, /planet/sun, /planet/unload).
// Registered at module startup alongside the valley routes; refuses unless uc.Planet.Enable is 1 (or -UCPlanet).
#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class UWorld;

namespace UCPlanetRpc
{
void Register();
void Unregister();
/** Direct route dispatch helper for automation tests (synchronous routes; /planet/pose with wait=true runs synchronously without waiting). */
TSharedRef<FJsonObject> Dispatch(UWorld* World, const FString& Path, const TSharedPtr<FJsonObject>& Body);
} // namespace UCPlanetRpc
