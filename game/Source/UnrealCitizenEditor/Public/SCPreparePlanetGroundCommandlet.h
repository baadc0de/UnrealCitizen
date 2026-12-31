#pragma once

#include "Commandlets/Commandlet.h"
#include "SCPreparePlanetGroundCommandlet.generated.h"

/** Turns a planet's ground kit and six orbit faces into cooked-content inputs. */
UCLASS()
class USCPreparePlanetGroundCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    USCPreparePlanetGroundCommandlet();
    virtual int32 Main(const FString& Params) override;
};
