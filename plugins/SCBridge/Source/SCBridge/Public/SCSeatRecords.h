// Authored cockpit seat, access and player-fragment records from a scene package.
#pragma once

#include "CoreMinimal.h"
#include "SCSeatRecords.generated.h"

UENUM()
enum class ESCSeatRole : uint8
{
    Unknown,
    Driver,
    Crew,
};

USTRUCT()
struct FSCSeatAction
{
    GENERATED_BODY()
    UPROPERTY() FName State;
    UPROPERTY() FName Animation;
    UPROPERTY() TArray<FName> QueryTags;
    UPROPERTY() float Speed = 1.f;
    UPROPERTY() float BlendIn = 0.f;
    UPROPERTY() float PositionAdjust = 0.f;
    UPROPERTY() bool bLoop = false;
    /** An authored fragment without a clip (the Gladius's Select). */
    bool PlaysNothing() const { return Animation.IsNone(); }
};

/** Saved with a prepared level (the manifest's children keep it: a seat's routes are made from it). */
USTRUCT()
struct FSCSeatDefinition
{
    GENERATED_BODY()
    UPROPERTY() ESCSeatRole Role = ESCSeatRole::Unknown;
    UPROPERTY() FName Attachment;
    UPROPERTY() FName AttachmentType; // Host or Seat. Older packages used the seat item.
    UPROPERTY() FString ClassTag;
    UPROPERTY() FString TransitionTemplate;
    UPROPERTY() FString ControlTemplate;
    UPROPERTY() FString DashboardPort;
    UPROPERTY() TOptional<double> MinYaw;
    UPROPERTY() TOptional<double> MaxYaw;
    UPROPERTY() TOptional<double> MinPitch;
    UPROPERTY() TOptional<double> MaxPitch;
    UPROPERTY() TOptional<bool> ValidateExit;
    UPROPERTY() bool bAnimationBasedTransition = false;
    /** The idle fragment drives only the look layer. The seated body holds the end of Select. */
    UPROPERTY() bool bLookOnlyIdle = false;
    UPROPERTY() TArray<FSCSeatAction> Actions;
};

/** A character limb driven by a joint or helper on this instance. */
USTRUCT()
struct FSCSeatActorIK
{
    GENERATED_BODY()
    UPROPERTY() FName Limb;
    UPROPERTY() FName Bone;
    UPROPERTY() float BlendTime = 0.f;
    UPROPERTY() bool bAlignEndEffector = true;
    /** The player skeleton identifies this limb as an ankle or heel chain. */
    UPROPERTY() bool bFoot = false;
};

/** One local joint axis driven by a player's control variable, in native game axes and units. */
USTRUCT()
struct FSCSeatJointControl
{
    GENERATED_BODY()
    UPROPERTY() FName Joint;
    UPROPERTY() FName Variable;
    UPROPERTY() int32 Axis = 0;
    UPROPERTY() bool bRotation = false;
    UPROPERTY() float FromStart = 0.f;
    UPROPERTY() float FromEnd = 0.f;
    UPROPERTY() float ToStart = 0.f;
    UPROPERTY() float ToEnd = 0.f;
    UPROPERTY() float Minimum = 0.f;
    UPROPERTY() float Maximum = 0.f;
    UPROPERTY() float Default = 0.f;
    UPROPERTY() float Time = 0.f;
    UPROPERTY() FName Interpolation;
};

USTRUCT()
struct FSCSeatTransition
{
    GENERATED_BODY()
    UPROPERTY() FName Interaction;
    UPROPERTY() FName SkipState;
    UPROPERTY() FName Attachment;
    UPROPERTY() FName AttachmentType;
    UPROPERTY() FString FragmentTags;
    UPROPERTY() bool bInterior = false;
};

USTRUCT()
struct FSCSeatGateway
{
    GENERATED_BODY()
    UPROPERTY() FName Fragment;
    UPROPERTY() FName OpenTag;
    UPROPERTY() FName CloseTag;
    UPROPERTY() TMap<FName, FName> Conditions;
    UPROPERTY() float OpenEnter = 0;
    UPROPERTY() float OpenExit = 0;
    UPROPERTY() float CloseEnter = 0;
    UPROPERTY() float CloseExit = 0;
    UPROPERTY() bool bKeepOpenOnEnter = false;
    UPROPERTY() bool bKeepOpenOnExit = false;
};

/** Port path is relative to the root entity, including nested loadout owners. */
USTRUCT()
struct FSCSeatEntrance
{
    GENERATED_BODY()
    UPROPERTY() FString Name;
    UPROPERTY() TArray<FString> SeatPortPath;
    UPROPERTY() FString DashboardPort;
    UPROPERTY() FSCSeatTransition Enter;
    UPROPERTY() FSCSeatTransition Exit;
    UPROPERTY() TMap<FName, FName> Conditions;
    UPROPERTY() TArray<FSCSeatGateway> Gateways;
    UPROPERTY() bool bUnsupportedSequence = false;
};
