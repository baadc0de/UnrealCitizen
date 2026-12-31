#pragma once

#include "Engine/AssetUserData.h"
#include "SCCloudCoverageData.generated.h"

/** Coverage, base and top for queries on the CPU, in the same grid as the texture. */
UCLASS(MinimalAPI)
class USCCloudCoverageData final : public UAssetUserData
{
    GENERATED_BODY()

public:
    static constexpr int32 ShadowAngleCount = 16;

    UPROPERTY()
    TArray<FColor> Cells;

    // At sin(elevation) = (index + 1) / ShadowAngleCount. Channels are the means at 1, 9/16, 1/4 and 1/16 optical depth.
    UPROPERTY()
    TArray<FLinearColor> ShadowTransmittance;

    FLinearColor ShadowFill(float SunUp) const
    {
        if (ShadowTransmittance.Num() != ShadowAngleCount) return FLinearColor(0, 0, 0, 0);
        const float Position = FMath::Clamp(SunUp * ShadowAngleCount - 1.f, 0.f, float(ShadowAngleCount - 1));
        const int32 Lo = FMath::FloorToInt(Position);
        const FLinearColor Mean = FMath::Lerp(ShadowTransmittance[Lo], ShadowTransmittance[FMath::Min(Lo + 1, ShadowAngleCount - 1)], Position - Lo);
        const float Full = FMath::Max(Mean.R, UE_SMALL_NUMBER);
        // Adding this optical depth keeps the average transmittance stable as the local shadow fades.
        return FLinearColor(-FMath::Loge(Full), FMath::Loge(FMath::Max(Mean.A, Full) / Full),
            FMath::Loge(FMath::Max(Mean.B, Full) / Full), FMath::Loge(FMath::Max(Mean.G, Full) / Full));
    }
};
