// Data-driven initial cockpit seat sequence. The character is the only consumer and owns the session.
#pragma once

#include "SCTraversalClips.h"
#include "SCInteractionRecords.h"
#include "SCPlayerAnimator.h"
#include "SCSeatRecords.h"
#include "SCSeatFeet.h"
#include "SCGrants.h"
#include "Engine/EngineTypes.h"

class ASCFirstPersonCharacter;
class ASCVehicle;
class USCRigComponent;
class USceneComponent;
struct FSCInteractionPrompt;

class FSCSeatRuntime
{
public:
    void Setup(ASCVehicle& Vehicle);
    bool Interact(ASCFirstPersonCharacter& Character);
    void Tick(ASCFirstPersonCharacter& Character, float DeltaSeconds);
    /** Stand up. WP-N5b: a seat held under a shared arbiter while the vehicle and the character live is released first, and
     *  the character stands up once that release is confirmed or the registrar shows it walking (phase Leave). */
    void Stop(ASCFirstPersonCharacter& Character);
    /** Stand up now (the character or its vehicle going, the session closed); the cleanup handle releases the seat. */
    void Teardown(ASCFirstPersonCharacter& Character);
    FString Prompt() const;
    bool BuildAccessPrompt(const ASCFirstPersonCharacter& Character, FSCInteractionPrompt& Out) const;
    ESCSeatRole OccupiedRole() const;
    bool OwnsMovement() const;
    bool HasFootControls() const { return Phase == EPhase::Seated && Feet.HasControls(); }
    void ApplyFeet(const ASCFirstPersonCharacter& Character, USCRigComponent& Body, const FSCPoseRig& Definition,
        const FVector& Forward, float DeltaSeconds);
    FString DescribeFeet() const { return Feet.Describe(); }
    float FootPlantWeight() const { return Feet.PlantWeight(); }
    bool IsActive() const { return Phase != EPhase::Walk; }
    /** WP-F9 review r2: a seat on Ship is in use, wanted (clips, holster, a claim in flight) or being released. */
    bool Involves(const ASCVehicle* Ship) const
    {
        return Ship && Phase != EPhase::Walk && (Host.Get() == Ship || LeaveHost.Get() == Ship || SeatShip.Get() == Ship);
    }
    bool ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels);
    void SetSeatedView(ASCFirstPersonCharacter& Character, FRotator WorldView);
    /** WP-N5b: the seat grant held, the pose epoch and flight-control fence it carried, and the last denial. */
    using FGrantInfo = FSCSeatGrantState;
    const FGrantInfo& Grant() const { return GrantInfo; }
    /** The persistent seat ids of the vehicle's routes (SCGrants::SeatId), in route order. */
    TArray<uint64> SeatIds() const;
    /** The persistent id of the seat the character is focused on (0: none). */
    uint64 FocusedSeat(const ASCFirstPersonCharacter& Character) const;
    /** The actions used by this entrance, by state. Select and Deselect may play nothing and end on the next tick.
     *  Deploy and Retract are only required for routes that use them. A look-only Idle holds the Select body pose. */
    static bool RouteActions(const FSCSeatDefinition& Seat, const FSCSeatEntrance& Entrance, TMap<FName, FSCSeatAction>& Out);
    /** Whether an entrance (or a gateway of it) can be used with the ship as it is. A ship at rest under gravity is landed:
     *  none hovers and none docks yet (WP-F7 brings the landing state). A condition that is not known here does not hold. */
    static bool ConditionsHold(const TMap<FName, FName>& Conditions, bool bIdle, bool bSpace);
    /** Where a capsule stands that an exit's motion leaves at Centre: there, when nothing is in its way, or on a walkable
     *  floor up to one step above. A ship stands on its gear a little higher or lower than the animation's ground. (The
     *  rules find an exit's floor in the same span: crates/uc-rules/src/walk/start.rs, `support_at`.) */
    static TOptional<FVector> StandingPlace(const UWorld& World, const FCollisionShape& Capsule, const FCollisionQueryParams& Params, FVector Centre, float Step,
        float WalkableZ);
    static TOptional<FVector> ExitStandingPlace(const UWorld& World, const FCollisionShape& Capsule, const FCollisionQueryParams& Params,
        const AActor& Ship, FVector Centre, FVector Approach, float Step, float WalkableZ, bool bInteriorGateway = false);
    static bool StandingClear(const ASCFirstPersonCharacter& Character, FVector Centre);

private:
    friend class FSCSeatBlockedExitTest;
    friend class FSCSeatUndecidedTest;
    friend class FSCSeatGatewayFenceTest;
    friend class FSCSeatPointOptionsTest;
    friend class FSCSeatAttachmentTest;

    enum class EPhase : uint8
    {
        Walk, LoadClips, Holster, Claim, OpenForEnter, Enter, CloseOnEnter, Retract, Select, Seated,
        Deselect, Deploy, OpenForExit, Exit, CloseOnExit, Release, Leave
    };
    struct FRoute
    {
        TWeakObjectPtr<USceneComponent> Access, SeatAnchor, SocketAnchor;
        FTransform StaticSocket = FTransform::Identity;
        bool bStaticSocket = false, bAnimateSeat = false, bAnimateDash = false;
        TArray<int32> GatewayDoors;
        TWeakObjectPtr<USCRigComponent> SeatRig, DashRig, SocketRig;
        FSCSeatFootMount SeatFeet, DashFeet;
        FSCSeatDefinition Definition;
        FSCSeatEntrance Entrance;
        FSCInteractionPoint Point;
        FSCPointInteraction Press;
        FTransform PointFrame = FTransform::Identity;
        TMap<FName, FSCSeatAction> Actions;
        uint64 SeatId = 0; // persistent (SCGrants::SeatId)
        FString PoseId;    // WP-F9 §4.1: the seat's full pose id (SCGrants::SeatPoseId)
        bool IsValid() const;
        FTransform Socket() const;
    };
    using FAccessOptions = TArray<int32, TInlineAllocator<4>>;
    FAccessOptions FocusOptions(const ASCFirstPersonCharacter& Character) const;
    void KeepPointOptions(int32 Best, FAccessOptions& Options) const;
    static FString AccessPromptKey(const FAccessOptions& Options);
    int32 Focus(const ASCFirstPersonCharacter& Character) const;
    /** WP-F9 §4.1: the route's seat key: under the ship's registered handle (UC_SHIP_SEAT, (handle << 24) | its pose index)
     *  when the ship is a registered incarnation that has the row, else the legacy seat id. */
    FSCGrantKey KeyOf(const FRoute& Route) const;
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
    void SelectSeat(ASCFirstPersonCharacter& Character, const FRoute& Route, bool bRetract);
    void OpenForExit(ASCFirstPersonCharacter& Character, const FRoute& Route);
    void ReturnToSeat(ASCFirstPersonCharacter& Character, const FRoute& Route);
    void Restore(ASCFirstPersonCharacter& Character);
    TArray<FRoute> Routes;
    FSCSeatFeet Feet;
    TWeakObjectPtr<ASCVehicle> Host, PlayerKit;
    FSCTraversalClips Request;
    FSCPlayerClipMap Clips;
    FTransform BodyInActor = FTransform::Identity;
    FTransform StartInShip = FTransform::Identity, ExitInShip = FTransform::Identity;
    FVector ExitAdjustment = FVector::ZeroVector; // ship-local adjustment spread over the exit motion
    EPhase Phase = EPhase::Walk;
    int32 Active = INDEX_NONE;
    FName ActionState;
    float ActionClock = 0.f;
    TBitArray<> GatewayIssued;
    TSharedPtr<TArray<FString>> GatewayErrors = MakeShared<TArray<FString>>();
    /** The shared gateway doors as this seat's own open left or found them: the epoch of that state and its session. */
    struct FGatewayOpen
    {
        uint64 Session = 0;
        TOptional<uint64> Epoch;
    };
    TSharedPtr<TArray<FGatewayOpen>> GatewayOpens = MakeShared<TArray<FGatewayOpen>>();
    // WP-N5b: the seat claim / release outcome, written by the arbiter's callback (inside the call with the immediate
    // arbiter, at the world's latch with a shared one) and acted on in Tick.
    struct FPendingGrant
    {
        FSCGrantKey Key; // the seat asked for: kept, never derived again (the ship's registration may change meanwhile)
        bool bDone = false, bGranted = false, bLost = false;
        FSCGrantOutcome Outcome;
    };
    TSharedPtr<FPendingGrant> SeatGrant;
    // Releases (or abandons) the seat through the arbiter that granted it, independently of the vehicle and character.
    FSCGrantReleaser Cleanup;
    FGrantInfo GrantInfo;
    void RequestSeat(ASCFirstPersonCharacter& Character);
    /** The held seat's release through the cleanup handle; its outcome lands in SeatGrant. */
    void SubmitRelease();
    /** A release decided: walking (confirmed, or the registrar shows the actor walking), teardown (no decision will come),
     *  or still waiting (in flight, or a denied release while still seated, retried). */
    enum class EReleased : uint8 { Waiting, Walking, Teardown };
    EReleased ResolveRelease();
    /** The registrar read now shows the seat no longer this actor's and the actor walking: taken as the release's end. */
    bool AdoptWalkingBaseline();
    void ReleaseOnTeardown();
    void BeginLeave(ASCFirstPersonCharacter& Character);
    void TickLeave(ASCFirstPersonCharacter& Character);
    void StopNow(ASCFirstPersonCharacter& Character, const FTransform* Place = nullptr);
    // Phase Leave: the ship stood up from and where; when a denied release goes again.
    TWeakObjectPtr<ASCVehicle> LeaveHost;
    FTransform LeaveSpawn = FTransform::Identity;
    FVector LeaveFrom = FVector::ZeroVector;
    double RetryAt = 0;
    // The ship whose arbiter granted the seat (its registrar view reconciles a release that stays undecided).
    TWeakObjectPtr<ASCVehicle> SeatShip;
    double ReleaseSubmittedAt = 0, NextBaselineCheck = 0;
    uint64 ReleaseRequest = 0; // the release in flight (retired when a walking baseline is accepted)
    bool ConsumeClaim(ASCFirstPersonCharacter& Character);
    void CompleteExit(ASCFirstPersonCharacter& Character);
    FRotator RelativeView = FRotator::ZeroRotator;
    ECollisionEnabled::Type SavedCollision = ECollisionEnabled::QueryAndPhysics;
    bool bSavedControllerYaw = false;
};
