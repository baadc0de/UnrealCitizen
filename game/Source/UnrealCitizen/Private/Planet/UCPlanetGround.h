// WP-W9 §5.5 (J2c): runtime planet ground material selection via UUCPlanetOrbitKey identity digest.
// Compares the prepared orbit textures' stored BLAKE3 key against the open body's key from ucsim; never reads maps or pixels.
#pragma once
#include "CoreMinimal.h"

class UMaterialInterface;

namespace UCPlanetGround
{
/** Default prepared planet ground folder (SCPreparePlanetGroundCommandlet output). */
inline const TCHAR* DefaultContentRoot = TEXT("/Game/SC/Planet");

/** Verify that Material carries UUCPlanetGroundVersion == UCPlanetGroundFormat::CurrentVersion. */
bool HasCurrentPrepVersion(UMaterialInterface* Material, FString& OutDetail);

/** Verify that BodyMaterial's BodyNormal and BodyAlbedo both carry UUCPlanetOrbitKey equal to ExpectedKeyHex. */
bool OrbitMapsMatchKey(UMaterialInterface* BodyMaterial, const FString& ExpectedKeyHex, FString& OutDetail);

/** Plain rock fallback material used when the prepared /Game/SC/Planet folder is absent. */
UMaterialInterface* CreateFallbackMaterial(UObject* Outer);

/** Select from already-loaded near/body materials, enforcing CurrentVersion and orbit-key match. */
UMaterialInterface* ResolveLoadedMaterials(UObject* Outer, UMaterialInterface* NearMat, UMaterialInterface* BodyMat,
                                           const FString& ContentRoot, const FString& ExpectedKeyHex,
                                           FString& OutKind, bool& OutOrbitMatched, FString& OutDetail);

/** Select MI_SC_PlanetGroundBody (if prepared at CurrentVersion and both orbit textures match ExpectedKeyHex),
 *  MI_SC_PlanetGround (if prepared at CurrentVersion without matching orbit maps), or the plain rock fallback.
 *  Sets OutKind to "planet_ground_body", "planet_ground", or "fallback". */
UMaterialInterface* ResolveMaterial(UObject* Outer, const FString& ContentRoot, const FString& ExpectedKeyHex,
                                    FString& OutKind, bool& OutOrbitMatched, FString& OutDetail);
} // namespace UCPlanetGround
