// WP-W9 §5.5 (J2c): prepared orbit texture identity digest, attached to T_PlanetOrbitColour and T_PlanetOrbitNormal
// by SCPreparePlanetGround and compared against ucsim's UcPlanetBodyInfo.orbit_key at run time (editor and packaged).
#pragma once
#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "UCPlanetOrbitKey.generated.h"

UCLASS()
class UNREALCITIZEN_API UUCPlanetOrbitKey final : public UAssetUserData
{
    GENERATED_BODY()

public:
    /** Lowercase 64-character hex BLAKE3 digest from uc_planet::cache::orbit_key (written by ground_maps to key.txt). */
    UPROPERTY()
    FString DigestHex;

    /** Trim whitespace, verify 64 hexadecimal characters, and output lowercase canonical hex. */
    static bool ParseHex(const FString& Raw, FString& OutCanonicalHex);
};

namespace UCPlanetGroundFormat
{
/** Bumped when SCPreparePlanetGround's material parameter layout changes (v2: packed Texture2DArray layers). */
inline constexpr int32 CurrentVersion = 2;
} // namespace UCPlanetGroundFormat

/** Preparation format version attached to MI_SC_PlanetGround and MI_SC_PlanetGroundBody by SCPreparePlanetGround. */
UCLASS()
class UNREALCITIZEN_API UUCPlanetGroundVersion final : public UAssetUserData
{
    GENERATED_BODY()

public:
    UPROPERTY()
    int32 Version = 0;
};
