// WP-W9 §5.5 (J2b): runtime planet ground material selection and orbit-map body identity check.
// Works identically in editor and cooked/staged targets by reading mip data from UTexture2DArray::GetPlatformData()
// (supporting PF_BC7 via standard pixel-(0,0) block decoding and PF_B8G8R8A8 for tests).
#pragma once
#include "CoreMinimal.h"

class FUCPlanet;
class UMaterialInterface;
class UTexture2DArray;

namespace UCPlanetGround
{
/** Default prepared planet ground folder (SCPreparePlanetGroundCommandlet output). */
inline const TCHAR* DefaultContentRoot = TEXT("/Game/SC/Planet");

/** Decode top-left pixel (0, 0) of a 128-bit BC7 block into BGRA/RGBA (R, G, B, A). Returns false on reserved mode 0x00. */
bool DecodeBC7Pixel0(const uint8 (&Block)[16], FColor& OutColor);

/** Verify that NormalTex (6-slice UTexture2DArray of world normals) matches Planet's baked orbit normals on all 6 faces. */
bool OrbitNormalTextureMatchesBody(UTexture2DArray& NormalTex, FUCPlanet& Planet, uint32 BodyIndex, uint32 BodyK,
                                   FString& OutDetail);

/** Verify that BodyMaterial's BodyNormal (and valid BodyAlbedo) match the loaded body's orbit maps. */
bool OrbitMapsMatchBody(UMaterialInterface* BodyMaterial, FUCPlanet& Planet, uint32 BodyIndex, uint32 BodyK,
                        int32 SeaMm, FString& OutDetail);

/** Plain rock fallback material used when the prepared /Game/SC/Planet folder is absent. */
UMaterialInterface* CreateFallbackMaterial(UObject* Outer);

/** Select MI_SC_PlanetGroundBody (if prepared and orbit maps match this body), MI_SC_PlanetGround (if prepared but orbit
 *  maps are absent or belong to another body), or the plain rock fallback. Sets OutKind to "planet_ground_body",
 *  "planet_ground", or "fallback". */
UMaterialInterface* ResolveMaterial(UObject* Outer, const FString& ContentRoot, FUCPlanet& Planet, uint32 BodyIndex,
                                    uint32 BodyK, int32 SeaMm, FString& OutKind, bool& OutOrbitMatched, FString& OutDetail);
} // namespace UCPlanetGround
