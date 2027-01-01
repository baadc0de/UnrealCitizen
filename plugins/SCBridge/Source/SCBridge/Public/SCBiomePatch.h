#pragma once
#include "CoreMinimal.h"

/** An outdoors place being prepared over the plain ground. Owning the job also owns its actor. */
class ISCBiomePatch
{
public:
    virtual ~ISCBiomePatch() = default;
    virtual bool Tick() = 0;
    virtual void Cancel() = 0;
    virtual AActor* GetActor() const = 0;
    virtual float GetProgress() const = 0;
    virtual FString GetPhase() const = 0;
};
