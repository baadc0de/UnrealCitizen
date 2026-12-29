#pragma once
// WP-P5-3: the loading platforms of a hangar (its ship elevator, its freight pad). A manager entity of the data names the
// platform, its gates and its light group (`interiors[].loading_platforms[]`); an order on any of the doors is one for all of
// them: ASCVehicle::PlayDoor moves them one after another (SCLoadingPlatforms.cpp).
//
// The order is the client's (StarCitizen.exe 4.10.201.48085, the manager's requests sub_1451629b0 / sub_145162440 and its
// transitions sub_1451616d0): to open, the loading gate over the shaft opens, the platform rises, the front gate opens; to
// close, the front gate closes, the platform goes down, the loading gate closes. An order on the way turns them round.
#include "CoreMinimal.h"
#include "SCLoadingPlatform.generated.h"

class USCRigComponent;

/** `loading_platforms[]` of the package. */
struct FSCLoadingPlatformRecord
{
    /** An entity of another interior: the interior's ordinal in the package (FSCInterior::SourceIndex) and the entity's id. */
    struct FTarget
    {
        int32 Interior = INDEX_NONE;
        FString EntityId;
        bool IsSet() const { return Interior != INDEX_NONE && !EntityId.IsEmpty(); }
    };
    FString EntityId, EntityClass; // the manager's
    FTarget Platform, LoadingGate, FrontGate, LightGroup;
    FString IdleClosedLight, InTransitLight, IdleOpenLight; // light states of the group
    TArray<FString> Unresolved; // "<reference>: <reason> (<value>)": the export could not find them
};

enum class ESCPlatformPart : uint8 { LoadingGate, Platform, FrontGate };
/** Where a part is: at rest at an end, on its way to one, stopped between them; Absent: the platform has no such gate. */
enum class ESCPlatformPartState : uint8 { Absent, Open, Closed, Opening, Closing, Between };
/** What comes next on the way to raised (open) or lowered. */
struct FSCPlatformStep
{
    enum class EKind : uint8 { Done, Wait, Move };
    EKind Kind = EKind::Done;
    ESCPlatformPart Part = ESCPlatformPart::Platform; // Move: the part that moves, and where to
    bool bOpen = false;
    bool operator==(const FSCPlatformStep&) const = default;

    /** From the parts' states alone. The platform moves only with the front gate closed and the loading gate open, from
     *  whatever state the parts are in. */
    SCBRIDGE_API static FSCPlatformStep Next(bool bOpen, ESCPlatformPartState LoadingGate, ESCPlatformPartState Platform, ESCPlatformPartState FrontGate);
};

USTRUCT()
struct FSCLoadingPlatform
{
    GENERATED_BODY()
    UPROPERTY() FString EntityId; // the manager's
    UPROPERTY() TObjectPtr<USCRigComponent> Platform;
    UPROPERTY() TObjectPtr<USCRigComponent> LoadingGate; // null: it has none
    UPROPERTY() TObjectPtr<USCRigComponent> FrontGate;   // null: it has none
    UPROPERTY() int32 LightGroup = INDEX_NONE; // ASCVehicle::LightGroups
    UPROPERTY() FString IdleClosedLight;
    UPROPERTY() FString InTransitLight;
    UPROPERTY() FString IdleOpenLight;

    // An order on its way (not saved).
    bool bMoving = false;
    bool bOpen = false;
    float Speed = 0.f;
    uint8 Played = 0; // the moves it made, one bit per part and direction: none is made twice
    uint64 Serial = 0; // the grant session's state it was ordered in (ASCVehicle::Grants), and ends with; 0: no session
};
