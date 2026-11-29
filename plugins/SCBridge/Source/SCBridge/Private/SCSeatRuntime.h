// Data-driven initial cockpit seat sequence. The character is the only consumer and owns the session.
#pragma once

#include "SCTraversalClips.h"
#include "SCInteractionRecords.h"
#include "SCPlayerAnimator.h"
#include "SCSeatRecords.h"
#include "SCGrants.h"
#include "Engine/EngineTypes.h"

class ASCFirstPersonCharacter;
class ASCVehicle;
class USCRigComponent;
class USceneComponent;

class FSCSeatRuntime
{
public:
    void Setup(ASCVehicle& Vehicle);
    bool Interact(ASCFirstPersonCharacter& Character);
    void Tick(ASCFirstPersonCharacter& Character, float DeltaSeconds);
    void Stop(ASCFirstPersonCharacter& Character);
    FString Prompt(const ASCFirstPersonCharacter& Character) const;
    ESCSeatRole OccupiedRole() const;
    bool OwnsMovement() const;
    bool IsActive() const { return Phase != EPhase::Walk; }
    bool ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels);
    /** WP-N5b: the seat grant held, the pose epoch and flight-control fence it carried, and the last denial. */
    using FGrantInfo = FSCSeatGrantState;
    const FGrantInfo& Grant() const { return GrantInfo; }
    /** The persistent seat ids of the vehicle's routes (SCGrants::SeatId), in route order. */
    TArray<uint64> SeatIds() const;
    /** The persistent id of the seat the character is focused on (0: none). */
    uint64 FocusedSeat(const ASCFirstPersonCharacter& Character) const;

private:
    enum class EPhase : uint8
    {
        Walk, LoadClips, Holster, Claim, OpenForEnter, Enter, CloseOnEnter, Retract, Select, Seated,
        Deselect, Deploy, OpenForExit, Exit, CloseOnExit, Release
    };
    struct FRoute
    {
        TWeakObjectPtr<USceneComponent> Access, SeatAnchor;
        FTransform StaticSocket = FTransform::Identity;
        bool bStaticSocket = false, bAnimateSeat = false, bAnimateDash = false;
        TArray<int32> GatewayDoors;
        TWeakObjectPtr<USCRigComponent> SeatRig, DashRig;
        FSCSeatDefinition Definition;
        FSCSeatEntrance Entrance;
        FSCInteractionPoint Point;
        FSCPointInteraction Press;
        FTransform PointFrame = FTransform::Identity;
        TMap<FName, FSCSeatAction> Actions;
        uint64 SeatId = 0; // persistent (SCGrants::SeatId)
        bool IsValid() const;
        FTransform Socket() const;
    };
    int32 Focus(const ASCFirstPersonCharacter& Character) const;
    bool RequestClips(ASCFirstPersonCharacter& Character);
    void Begin(ASCFirstPersonCharacter& Character);
    void StartAction(EPhase NewPhase, FName State);
    void StartGateways(EPhase NewPhase);
    bool UpdateGateways(ASCFirstPersonCharacter& Character, const FRoute& Route, bool bEnter, bool bOpen);
    void StartExit(ASCFirstPersonCharacter& Character, const FRoute& Route);
    void FinishExit(ASCFirstPersonCharacter& Character, const FRoute& Route);
    bool CanUse(const FRoute& Route, const ASCFirstPersonCharacter& Character) const;
    bool PlayRigs(const FRoute& Route, ASCVehicle& Vehicle, FName Tag, bool bHold = false);
    FTransform Motion(const ASCFirstPersonCharacter& Character, float Seconds) const;
    FTransform SeatedTransform(const FRoute& Route) const;
    bool ReturnToSeat(ASCFirstPersonCharacter& Character, const FRoute& Route);
    static bool StandingClear(const ASCFirstPersonCharacter& Character, FVector Centre);
    void Restore(ASCFirstPersonCharacter& Character);
    TArray<FRoute> Routes;
    TWeakObjectPtr<ASCVehicle> Host, PlayerKit;
    FSCTraversalClips Request;
    FSCPlayerClipMap Clips;
    FTransform BodyInActor = FTransform::Identity;
    FTransform StartInShip = FTransform::Identity, ExitInShip = FTransform::Identity;
    EPhase Phase = EPhase::Walk;
    int32 Active = INDEX_NONE;
    FName ActionState;
    float ActionClock = 0.f;
    TBitArray<> GatewayIssued;
    TSharedPtr<TArray<FString>> GatewayErrors = MakeShared<TArray<FString>>();
    // WP-N5b: the seat claim / release outcome, written by the arbiter's callback (inside the call with the immediate
    // arbiter, at the world's latch with a shared one) and acted on in Tick.
    struct FPendingGrant
    {
        bool bDone = false, bGranted = false, bLost = false;
        FSCGrantOutcome Outcome;
    };
    TSharedPtr<FPendingGrant> SeatGrant;
    // Releases (or abandons) the seat through the arbiter that granted it, independently of the vehicle and character.
    FSCGrantReleaser Cleanup;
    FGrantInfo GrantInfo;
    void RequestSeat(ASCFirstPersonCharacter& Character);
    void ReleaseSeat(bool bWait);
    bool ConsumeClaim(ASCFirstPersonCharacter& Character);
    void CompleteExit(ASCFirstPersonCharacter& Character);
    FRotator RelativeView = FRotator::ZeroRotator;
    ECollisionEnabled::Type SavedCollision = ECollisionEnabled::QueryAndPhysics;
    bool bSavedControllerYaw = false;
};
