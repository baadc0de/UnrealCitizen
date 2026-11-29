// WP-N1b test: a character that records when it ticks, so the PIE test can see the latch run before and the sample after
// a mover's movement in the same frame (SCSimTickHooks.h binds it like every pawn).
#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "UCSimOrderProbe.generated.h"

UCLASS(NotPlaceable, Transient)
class AUCSimOrderProbe : public ACharacter
{
    GENERATED_BODY()
public:
    AUCSimOrderProbe() { PrimaryActorTick.bCanEverTick = true; }
    virtual void Tick(float DeltaSeconds) override;
    /** The probe's place in the frame's sequence (UCSimPIETests.cpp's counter) and the frame it was taken in. */
    uint64 Seq = 0, Frame = 0;
};
