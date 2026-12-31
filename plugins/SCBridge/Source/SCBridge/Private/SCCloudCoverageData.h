#pragma once

#include "Engine/AssetUserData.h"
#include "SCCloudCoverageData.generated.h"

/** Coverage, base and top for queries on the CPU, in the same grid as the texture. */
UCLASS(MinimalAPI)
class USCCloudCoverageData final : public UAssetUserData
{
    GENERATED_BODY()

public:
    UPROPERTY()
    TArray<FColor> Cells;
};
