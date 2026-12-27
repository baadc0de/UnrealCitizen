// The authored uses of a placed usable (a sofa's places, a bed): what the player can do there, and with which clips.
#pragma once

#include "CoreMinimal.h"
#include "SCSeatRecords.h"
#include "SCUsableRecords.generated.h"

/** One way of using a place, started by one interaction (Sit, LieDown). Each list holds the options of one fragment. */
USTRUCT()
struct FSCUsableUse
{
    GENERATED_BODY()
    UPROPERTY() FName Interaction;
    UPROPERTY() FName Stance; // the game's (Seated, ProneBack)
    UPROPERTY() TArray<FSCSeatAction> Enter;
    UPROPERTY() TArray<FSCSeatAction> Idle;
    UPROPERTY() TArray<FSCSeatAction> Exit;
};

/** One place of a usable (an alignment slot of the game). Saved with a prepared level. */
USTRUCT()
struct SCBRIDGE_API FSCUsableSlot
{
    GENERATED_BODY()
    UPROPERTY() FString Helper;
    /** Where a body in use is, in the item's frame: X where it looks (lying: towards its feet), Z up. Set by the import from
     *  the mesh's helper node; without that node (bLocated false) the place cannot be used. */
    UPROPERTY() FTransform Anchor;
    UPROPERTY() bool bLocated = false;
    UPROPERTY() TArray<int32> Points; // of the usable's interaction points, those of this place
    UPROPERTY() TOptional<double> MinYaw;
    UPROPERTY() TOptional<double> MaxYaw;
    UPROPERTY() TOptional<double> MinPitch;
    UPROPERTY() TOptional<double> MaxPitch;
    UPROPERTY() FName ExitInteraction;
    UPROPERTY() FString ExitLabel;
    UPROPERTY() bool bExitOnMovement = false;
    UPROPERTY() TArray<FSCUsableUse> Uses;

    const FSCUsableUse* FindUse(int32 Point, FName Interaction) const;
    void ClipNames(TArray<FString>& Out) const;
};
