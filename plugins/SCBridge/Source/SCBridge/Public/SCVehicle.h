// Imported vehicle ownership and sparse clip/fragment playback API.
#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SCSceneManifest.h"
#include "SCClipCatalog.h"
#include "SCLightState.h"
#include "SCLightAreas.h"
#include "UObject/ObjectKey.h"
#include "SCExploration.h"
#include "SCLift.h"
#include "SCLoadingPlatform.h"
#include "SCGrants.h"
#include "SCFloorPanel.h"
#include "SCShipLinkSubsystem.h"
#include "SCVehicle.generated.h"
class UTexture2D;
class UMaterialInstanceDynamic;
class UTextureRenderTarget2D;

class USCRigComponent;
class USCPlayerKitData;
class USkeletalMesh;
class ULightComponent;
class UPrimitiveComponent;
class UMeshComponent;
class UMaterialInterface;
/** Named helper frames of one placed instance, in its anchor's space (cm, UE axes). "" is the item's source frame. */
USTRUCT()
struct SCBRIDGE_API FSCInstanceHelpers
{
    GENERATED_BODY()
    UPROPERTY() TMap<FString, FTransform> Frames;
};
/** One mesh material slot driven by controls.engine_glow (Thruster: index in ASCVehicle::Thrusters, or INDEX_NONE).
 *  Recorded at import, kept through instancing/bake, and saved with a prepared level. */
USTRUCT()
struct SCBRIDGE_API FSCEngineGlowSlot
{
    GENERATED_BODY()
    UPROPERTY() TWeakObjectPtr<UMeshComponent> Component;
    UPROPERTY() int32 Slot = INDEX_NONE;
    UPROPERTY() int32 Thruster = INDEX_NONE;
};
/** WP-I1 I1-3: a screen face (one material slot of one component) showing an operating panel's image, and the exporter's
 *  renders of the panel owner's other states (`ui_bindings[].state_images[]`), one material instance each. The face swaps
 *  instances; any other material (a viewer-drawn render target, later) can be put on it with SetScreenFaceMaterial. */
USTRUCT()
struct FSCScreenFace
{
    GENERATED_BODY()
    UPROPERTY() TWeakObjectPtr<UMeshComponent> Component;
    UPROPERTY() int32 Slot = INDEX_NONE;
    UPROPERTY() TWeakObjectPtr<USceneComponent> Panel; // the panel instance's anchor (the DoorControls key)
    /** The renders as materials (saved: a prepared face's instances are constants the cook made). */
    UPROPERTY() TObjectPtr<UMaterialInterface> Default;  // the default render (a door pad: closed, unlocked, powered)
    UPROPERTY() TMap<FString, TObjectPtr<UMaterialInterface>> States; // FSCUiStateImage::Key() -> instance
    UPROPERTY() FString Image;  // the default image (package path), for listings
    UPROPERTY() FString Shown;  // the state key shown ("" = the default)
    UPROPERTY() FString Pinned; // sc.Screens.States: a state held whatever the door does ("" = follow the door)
    UPROPERTY() TObjectPtr<UMaterialInterface> Custom; // SetScreenFaceMaterial: other content, kept until cleared
    /** WP-I1-4: the renders with the cursor on a button, by FSCUiHoverImage::FaceKey (node | state key), and the button
     *  node under the crosshair now ("" none: the face shows its state at rest). */
    UPROPERTY() TMap<FString, TObjectPtr<UMaterialInterface>> Hovers;
    UPROPERTY(Transient) FString Hovered;
};
/** WP-I1-4: one interaction point of a placed usable: where its helper is (anchor space, when the mesh names it), how
 *  near the player must be to it or to the place looked at (its `radius`) and what it offers a standing player there (its interactions that start a use). */
USTRUCT()
struct FSCUsablePoint
{
    GENERATED_BODY()
    UPROPERTY() int32 Index = INDEX_NONE; // in the entity's own list, as its places name it (FSCUsableSlot::Points)
    UPROPERTY() FString Helper;
    UPROPERTY() FVector Local = FVector::ZeroVector;
    UPROPERTY() bool bLocated = false;
    UPROPERTY() float RadiusCm = 0; // 0: not authored (no limit)
    UPROPERTY() float ViewAngleLimit = 0; // degrees: the point is used only within half this of the view; 0 (or >= 180): any
    UPROPERTY() TArray<FSCPointInteraction> Options;
};
/** WP-I1-4: a placed usable (a bed, a sofa, a chair: `usable_interactions[]`) and its points. */
USTRUCT()
struct FSCUsableTarget
{
    GENERATED_BODY()
    UPROPERTY() int32 Interior = INDEX_NONE;
    UPROPERTY() FString EntityId;
    UPROPERTY() FString Label;
    UPROPERTY() TArray<FSCUsablePoint> Points;
    /** WP-P6-4: its places with their clips; empty for a package of before cache format 56. */
    UPROPERTY() TArray<FSCUsableSlot> Slots;
    /** The place that Interaction uses when it is started at Point (FSCUsablePoint::Index); null: there is no such use. */
    const FSCUsableSlot* FindSlot(int32 Point, FName Interaction) const
    {
        return Slots.FindByPredicate([&](const FSCUsableSlot& Slot) { return Slot.FindUse(Point, Interaction) != nullptr; });
    }
};
/** WP-I1-4: an operating panel's face whose render has clickable nodes and that is not drawn as a FloorPanel (a door pad;
 *  a lift call panel or a kiosk with hover renders): where its buttons are on the face, for the press of a pad's light
 *  button and the game's hover look under the crosshair. */
USTRUCT()
struct SCBRIDGE_API FSCPanelAim
{
    GENERATED_BODY()
    UPROPERTY() TWeakObjectPtr<UMeshComponent> Component;
    UPROPERTY() int32 Face = INDEX_NONE;            // the ScreenFaces entry that shows the hover renders
    UPROPERTY() FSCScreenFaceGeometry Geometry;     // in the component's frame, its scale applied (FSCScreenFaceGeometry::Scaled)
    UPROPERTY() FVector2D UVBase = FVector2D::ZeroVector; // the integer UV cell the face samples the render in
    UPROPERTY() TArray<FSCUiButton> Buttons;        // RectPx normalized to the render (0..1)
    UPROPERTY() TArray<FSCUiStateImage> States;     // the state renders with buttons of their own, normalized likewise
    /** The buttons of the render the face shows (FSCScreenFace::Shown). */
    const TArray<FSCUiButton>& ButtonsOf(const FString& Shown) const;
    /** The node E acts on when the crosshair is on the face but off every button ("" none): a door pad's door button. */
    UPROPERTY() FString Fallback;
    /** How far it is operated from (cm): its UI's interaction distance (ASCVehicle::PanelReach); 0 without one. */
    UPROPERTY() double Reach = 0;
    /** The face's bounding sphere in the component's frame: a face out of reach is skipped before its triangles. */
    UPROPERTY() FVector Centre = FVector::ZeroVector;
    UPROPERTY() double Radius = 0;
    FTransform Frame() const;
    /** A door pad's door button: the first whose interaction sets none of the pad's own states (`state_types[]`
     *  transitions): its open / close acts on the door, whose state comes back by link, while the lock and light buttons
     *  set the pad's own lock and light states. "" when every button sets one. */
    static FString DoorButtonOf(const TArray<FSCUiButton>& Buttons, const TArray<FSCUiStateType>& StateTypes);
};
/** Where a fragment's clips start (ASCVehicle::PlayFragmentAt). */
/** WP-F9 §3.5 (review r4 #4, #5): an actor presenting an identity-ledger placement takes no new claim, write or use while its
 *  incarnation is not registered yet (Registering: its keys would go to the immediate arbiter) or is being torn down
 *  (Leaving: they would outlive it). SCGrants::ForNew answers them with the denying arbiter; releases go on as before. */
enum class ESCGrantGate : uint8
{
    Open,
    Registering,
    Leaving,
};

enum class ESCFragmentStart : uint8
{
    Begin,       // at the clip's start in its direction of play (frame 0 forward, the last frame backward)
    CurrentPose, // at the frame whose pose is nearest the rig's current pose (a door turned around mid-stroke)
    HoldFirst,   // held at the start of play (frame 0 forward, the last frame for a clip played backwards)
    HoldLast,    // held at the end of play (the last frame forward, frame 0 backwards)
};
/** A door's data (`door`, `item_port_links`) by its rig, collected at import (ASCVehicle::DoorRecords); saved. */
USTRUCT()
struct FSCDoorRecord
{
    GENERATED_BODY()
    UPROPERTY() FSCDoorTiming Door;
    UPROPERTY() TArray<FSCItemPortLink> PortLinks;
};
/** An entity whose class has sound effects, as placed (FSCAudioEntity): saved, so a prepared vehicle's cooked audio
 *  scene plays its entities' effects (the lift carriage, its buttons, the doors). */
USTRUCT()
struct FSCSavedAudioEntity
{
    GENERATED_BODY()
    UPROPERTY() FString Key; // "<interior>/<entity id>"
    UPROPERTY() FString ClassGuid;
    UPROPERTY() TWeakObjectPtr<USceneComponent> Anchor;
    UPROPERTY() TWeakObjectPtr<USCRigComponent> Rig;
    UPROPERTY() int32 Interior = INDEX_NONE;
    /** Helper frames of its door sounds that are mesh nodes (WP-A1; bones are resolved on the rig). */
    UPROPERTY() TMap<FString, TObjectPtr<USceneComponent>> Helpers;
};
/** A panel that sends interaction links to a lift or a hull door. Saved with the vehicle. */
USTRUCT()
struct FSCLiftPanel
{
    GENERATED_BODY()
    UPROPERTY() int32 Interior = INDEX_NONE;
    UPROPERTY() FString EntityId;
    UPROPERTY() FString Label;
    UPROPERTY() bool bPortSwitch = false;
    UPROPERTY() TArray<FSCPointInteraction> Choices; // the interaction point's interactions that send a link, in authored order
};
/** A place to call a lift from, looked at from as far as its radius: a call button without a mesh (the C2, the Reclaimer and
 *  the 600i are called from the ground by one under the hull), or one outside on the hull, which is one of LiftPanels too. Saved. */
USTRUCT()
struct FSCLiftPoint
{
    GENERATED_BODY()
    UPROPERTY() FSCLiftPanel Panel;
    UPROPERTY() FVector Local = FVector::ZeroVector; // vehicle cm
    UPROPERTY() float RadiusCm = 0;
    UPROPERTY() float ViewAngleLimit = 0; // degrees: used only within half this of the view; 0 (or >= 180): any
};
/** The last tag played for a fragment on a rig instance (null: the untargeted orbit-UI toggle): a door's state
 *  (ASCVehicle::IsDoorOpen), saved with a prepared level. */
USTRUCT()
struct FSCFragmentKey
{
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<USCRigComponent> Rig;
    UPROPERTY() FName Fragment;
    FSCFragmentKey() = default;
    FSCFragmentKey(const USCRigComponent* InRig, FName InFragment) : Rig(const_cast<USCRigComponent*>(InRig)), Fragment(InFragment) {}
    bool operator==(const FSCFragmentKey& Other) const { return Rig == Other.Rig && Fragment == Other.Fragment; }
    friend uint32 GetTypeHash(const FSCFragmentKey& Key) { return HashCombine(GetTypeHash(Key.Rig.Get()), GetTypeHash(Key.Fragment)); }
};
/** A ship door's movement sample (ASCVehicle::FShipDoor). */
USTRUCT()
struct FSCShipDoorSample
{
    GENERATED_BODY()
    UPROPERTY() FTransform Pose; // relative to the ship
    UPROPERTY() double TravelCm = 0; // maximum point travel before the next sample
};
/** A collider a ship door moves, and its sweep (ASCVehicle::FShipDoor). */
USTRUCT()
struct FSCShipDoorCollider
{
    GENERATED_BODY()
    using FSample = FSCShipDoorSample;
    UPROPERTY() TWeakObjectPtr<UPrimitiveComponent> Component;
    UPROPERTY() FName Socket;
    UPROPERTY() FTransform ClosedPose; // relative to the ship
    UPROPERTY() TArray<FSCShipDoorSample> Sweep;
    UPROPERTY() FTransform GroundPose = FTransform::Identity;
};
/** A gangway's ground probes on one bone (ASCVehicle::FShipDoor). */
USTRUCT()
struct FSCShipDoorGroundProbes
{
    GENERATED_BODY()
    UPROPERTY() int32 Bone = INDEX_NONE;
    UPROPERTY() TArray<FVector> Points; // actual rigid collision surface points in the socket bone's frame
};
/** A ship door (Ship Link, cargo access): built from the door interactions and saved with a prepared level (its sweep
 *  measured once, at import or prep). */
USTRUCT()
struct FSCShipDoor
{
    GENERATED_BODY()
    using FMovementCollider = FSCShipDoorCollider;
    using FGroundProbeSet = FSCShipDoorGroundProbes;
    UPROPERTY() ESCShipDoorGroup Group = ESCShipDoorGroup::Other;
    UPROPERTY() FName GroupSource;
    UPROPERTY() FString Label;
    UPROPERTY() FBox Aperture = FBox(ForceInit); // vehicle-local, at the authored closed pose when available
    UPROPERTY() FBox MovementBounds = FBox(ForceInit);
    UPROPERTY() TArray<FSCShipDoorCollider> MovementColliders;
    UPROPERTY() bool bLocked = false;
    // Review r9 #6 (S2): a pending secure lock and a cargo relock are a grant session's: ASCVehicle::FArbiterSession, never
    // saved (a vehicle loaded later issues nothing through whatever session it then has). No local door needs one saved: a
    // prepared level is written before any session exists.
    UPROPERTY() bool bActorOpenedWithoutAccess = false; // checked by the RPC state journal
    UPROPERTY() bool bRamp = false;
    UPROPERTY() TArray<FSCShipDoorGroundProbes> GroundProbes;
    UPROPERTY() int32 GroundLastSample = INDEX_NONE; // only for an exact, reversible single-clip cargo sweep
};
/** A light group of an interior (`interiors[].entities[]`, kind `light_group`): what it receives and the lights it holds
 *  (FSCImportedLightState::GroupEntityId). */
USTRUCT()
struct FSCLightGroup
{
    GENERATED_BODY()
    UPROPERTY() int32 Interior = INDEX_NONE;
    UPROPERTY() FString EntityId;
    UPROPERTY() FString Name;
    UPROPERTY() TArray<FString> Links;
    UPROPERTY() TArray<FSCLightGroupInteraction> Interactions;
    UPROPERTY() FString LightState; // the light state the group was last set to ("" = as imported)
};
UENUM(BlueprintType)
enum class ESCClipLoop : uint8 { Once, Loop, PingPong };

/** A clip layer on the vehicle's rigs. A USTRUCT so the held layers (the poses clips left, e.g. landing gear deployed)
 *  are saved with a prepared level (WP-O1-4b): a clip played after a load composes with them as it would live. */
USTRUCT()
struct FSCClipPlayback
{
    GENERATED_BODY()
    UPROPERTY() TWeakObjectPtr<USCRigComponent> TargetRig;
    UPROPERTY() int32 Clip = INDEX_NONE;
    UPROPERTY() double Frame = 0;
    UPROPERTY() float Speed = 1;
    UPROPERTY() bool bPlaying = true;
    UPROPERTY() uint64 Order = 0;
    UPROPERTY() TArray<FName> Scopes;
    UPROPERTY() TArray<FName> Contexts; // of an untargeted entry: the characters it poses (FSCClipFragment::Contexts); empty = all
    UPROPERTY() bool bAudioFresh = true; // WP-A1: the first advance plays the start-of-play events (they sit at t = 0.0001 / 0.9999)
    UPROPERTY() bool bTargeted = false;  // started for one rig (TargetRig): once that rig is gone the entry poses nothing
    UPROPERTY() int32 OpeningGangway = INDEX_NONE;
    UPROPERTY() ESCClipLoop Loop = ESCClipLoop::Once;
    UPROPERTY() bool bReturnLeg = false; // Ping-pong has reversed the layer's start direction.
    UPROPERTY() bool bPaused = false;
    UPROPERTY() bool bScrubbed = false;
    UPROPERTY() bool bPreview = false; // preview composition takes the whole bone
    UPROPERTY() bool bTransportEdited = false;
    UPROPERTY() TArray<FString> ReceiverOwners; // empty: all supported receivers
    UPROPERTY() TArray<FString> ReceiverPorts;
};
/** WP-A1: a sound of a fragment that was started on a vehicle: waiting for its time, or posted and to be stopped at its end
 *  or when another fragment takes its scopes. */
struct FSCFragmentSoundPlay
{
    FSCFragmentSound Sound;
    FString Option; // of the fragment option (OptionId, or its Json)
    FString Owner; // for an option without a clip
    TArray<int32> Clips; // that the option plays: with the contexts they say which rigs the sound belongs to
    TArray<FName> Scopes, Contexts;
    TWeakObjectPtr<USCRigComponent> TargetRig;
    bool bTargeted = false;
    double Wait = 0; // seconds left; what is posted has none
    double Left = -1; // seconds until it is stopped, from its start on; negative: it plays out
    bool bPosted = false;
    TWeakObjectPtr<USCRigComponent> Rig; // where it was posted
    int32 Post = INDEX_NONE;             // of the audio subsystem; none when it has nothing for the trigger
};
UCLASS(BlueprintType)
class SCBRIDGE_API ASCVehicle : public AActor
{
    GENERATED_BODY()
public:
    ASCVehicle();
    UPROPERTY(BlueprintReadOnly, Category = "SC|Exploration") TArray<FSCSpawnPoint> SpawnPoints;
    UPROPERTY(BlueprintReadOnly, Category = "SC|Exploration") TArray<FSCDoorInteraction> Doors;
    UPROPERTY() TArray<FSCLadderAnchor> LadderAnchors; // saved (WP-O1-4b-1b-3)
    using FShipDoor = FSCShipDoor;
    UPROPERTY() TArray<FSCShipDoor> ShipDoors; // saved (WP-O1-4b): a prepared ship's doors are not measured again

    void BuildShipDoors();
    void BuildGangwayProbes(int32 Index);
    void GangwayStops(float Seconds, TMap<int32, double>& OutFractions) const;
    void RememberGangwayStop(int32 Index);
    FString ShipDoorLabel(int32 Index) const;
    bool IsDoorLocked(int32 Index) const;
    bool SetDoorLocked(int32 Index, bool bLocked);
    bool DoorwayOccupied(int32 Index) const;
    /** Things in a doorway the doors wait for: actors with this tag and a box root (UnrealCitizen: cargo boxes). */
    static const FName DoorwayBlockerTag;
    /** Why something holds door Index as it is ("" = nothing): an application's systems register one (UnrealCitizen:
     *  a cargo job using an access door), and a lift on its way through one does. Closing is refused with the reason, and a
     *  cargo relock waits for it. */
    using FDoorUseQuery = TFunction<FString(const ASCVehicle& Ship, int32 Door)>;
    static void AddDoorUseQuery(FName Name, FDoorUseQuery Query);
    static void RemoveDoorUseQuery(FName Name);
    FString DoorInUse(int32 Index) const;
    FName ShipLinkPlayer() const;
    FString DoorOrderRefusal(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse = {}) const;
    /** WP-N5b: an order passes DoorOrderRefusal, then it is resolved against the registrar's value of the door (read with
     *  its epoch and presented first): already satisfied there, it succeeds without a write; otherwise its target (both
     *  bits from that value) is written through the world's arbiter (SCGrants.h), conditional on that epoch, before the
     *  door moves, and the refusal is checked again when the grant arrives. With the immediate arbiter that happens inside
     *  the call and the result is the order's; with a shared one the call answers "" (pending) and OnOutcome gets the
     *  result one round trip later. A write that lost to another actor's is resolved again against the newest value: ""
     *  when that satisfies the order, else "Door in use". Orders for one door are decided in order: one for the action
     *  last queued joins it, another waits behind it. Without OnOutcome nobody acts on a later result: a press or a link
     *  (the door shows what came of it), a sensor's close, and what is asked again from the state (a lift's, a relock, a
     *  transfer's way into a hold). */
    FString OrderShipDoor(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse = {},
                          TFunction<void(const FString& Result)> OnOutcome = {});
    /** OrderShipDoor without its refusal (bCheck false: a secure-ship lock, a cargo relock) or with it. */
    FString RequestDoorGrant(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse,
                             TFunction<void(const FString&)> OnOutcome, bool bCheck, TOptional<uint64> FenceEpoch = {},
                             TFunction<void(uint64 TerminalEpoch)> OnGrantedEpoch = {}, bool bOnlyAfterOwnWrite = false);
    /** WP-F9 §5 (toggles), review r2 finding 4: a toggle press on door Index (open/close, or lock/unlock with bLockControl).
     *  Strict: decided and fenced on one registrar snapshot (a competing write since fails the order's fence) and refused
     *  when that snapshot is unavailable, never decided from the rendered rig. Otherwise the rendered open; a shared lock is
     *  the registrar's there too.
     *  Returns OrderShipDoor's result ("" when pending or done). */
    FString ToggleShipDoor(int32 Index, bool bLockControl, FName Actor, const TOptional<FVector>& LocalUse = {});
    /** WP-F9 §5: the vehicle's doors are written strictly (a bundle world's shared door: a registered ship's, an
     *  environment's): every write's value and trigger come from an input, an accepted order or the registrar's state. */
    bool IsStrictDoor(int32 Index) const;
    /** A door order of this vehicle is waiting for its grant (in the current grant session). */
    bool IsDoorGrantPending(int32 Index) const;
    /** Review r9 (S2): the session-bound door state, read through these (the state journals, the tests). */
    bool IsSecurePending(int32 Door) const;
    bool HasCargoRelock(int32 Door) const;
    bool IsDoorOpenedBySensor(int32 Door) const;
    void SetSecurePendingForTests(int32 Door, bool bOn);
    void SetCargoRelockForTests(int32 Door, bool bOn);
    /** Tests (review r9 #7): the door counts as opened by a sensor the player left at Now 0, with that exit delay. */
    void MarkOpenedBySensorForTests(int32 Door, float ExitDelay);
    /** Review r9 #19, r10 #12: the door's lock bit as orders resolve it (a shared door: the registrar snapshot's, with its epoch
     *  in OutFence; a local door: its own); false: the snapshot is unavailable. */
    bool RegistrarDoorLock(int32 Door, bool& bOutLocked, TOptional<uint64>* OutFence = nullptr) const;
    /** Corrective door writes (a granted write the door did not take as written) and those denied because a later write won. */
    int32 DoorCorrections = 0, DoorCorrectionsDenied = 0;
    /** WP-F9 §5: strict doors whose presentation did not take a granted target (reported, never written back). */
    int32 DoorPresentationFailures = 0;
    /** Tests: receives each corrective door write instead of it being submitted at once (Submit sends it). */
    static TFunction<void(TFunction<void()> Submit)> DoorCorrectionTestHook;
    /** Tests (WP-F9 §5's negative controls): true makes PlayDoor refuse that door (a presentation that cannot take its
     *  granted target). */
    static TFunction<bool(const ASCVehicle&, int32 Door)> PlayDoorRefuseTestHook;
    /** Tests (WP-F9 §5 controls): called when a strict close's grant arrives, before its lock is requested at the close's
     *  terminal epoch (a second client's write can land there). */
    static TFunction<void(const ASCVehicle&, int32 Door, uint64 TerminalEpoch)> BeforeTerminalLockTestHook;
    /** Tests (WP-F9 review r2): the next N registrar snapshot reads of a door fail (unavailable, as when a step holds the
     *  session). */
    static int32 FailDoorSnapshotReadsForTests;
    /** Tests (WP-F9 §5's presentation-derived value): true makes a door order's write carry the door's rendered state
     *  instead of its target, at the production write site. */
    static TFunction<bool(const ASCVehicle&, int32 Door)> PresentedWriteTestHook;
    /** Present one door's state another actor was granted (no refusal, no grant; bAtRest: a loading platform nobody ordered
     *  yet): play it open or closed, lock or unlock. Not while its own order waits. A loading platform's door is its platform. */
    bool ApplyGrantedDoorState(int32 Index, bool bOpen, bool bLocked, bool bAtRest = false);
    /** Present the registrar's value of every written door that shows anything else (no refusal, no grant): play it open or
     *  closed, lock or unlock. Not a door whose own order waits: its outcome does that. Returns the doors that changed. */
    int32 PresentGrantedDoors(uint64 ShipId = 0);
    /** WP-N5b: PlayDoor under the door's fence (a cargo access open or close, a door an interaction delivers): queued with the
     *  door's orders, played when its target is granted. With the immediate arbiter it plays inside the call (the result is
     *  PlayDoor's); with a shared one true means pending. */
    bool FencedDoorPlay(int32 Index, bool bOpen, FName Actor = NAME_None, bool bCargoAccess = false, float Speed = 0.f,
                        TFunction<void(const FString& Result)> OnOutcome = {}, TOptional<uint64> FenceEpoch = {});
    /** Incremented by ResetPose: every door is back at its authored rest and the granted states are presented again. */
    int32 PoseGeneration = 0;
    /** WP-N5b: the persistent ship id, assigned once at placement (SCGrants::ShipId) and kept for the actor's lifetime. */
    uint64 GrantShipId = 0;
    /** WP-N5b: no persistent identity (spawned ad hoc): its resources use the immediate arbiter (SCGrants::IsLocal). */
    bool bGrantLocal = false;
    /** Review r4 #4, #5: whether new claims, writes and uses of its resources are taken (ESCGrantGate). */
    ESCGrantGate GrantGate = ESCGrantGate::Open;
    /** WP-F9 §3.1, §4.1, review r10 #5: the canonical incarnation stamped by the identity ledger after its matched APPLIED and
     *  its registration, the registrar handle its seats, doors and lifts are keyed under (ids (handle << 24) | index), and
     *  each registered seat row's pose id (lower case) to its pose index. Stamped with the arbiter session that registered
     *  it and read only through these: a session that ended takes the registration with it (0, nothing). */
    void StampGrantRegistration(uint64 Handle, uint64 Generation, TMap<FString, uint32> SeatLocal);
    void ClearGrantRegistration();
    uint64 RegisteredHandle() const;
    uint64 RegisteredGeneration() const;
    const uint32* RegisteredSeatLocal(const FString& PoseIdLower) const;
    TArray<FSCShipDoorResult> SecureShip(FName Actor);
    void FinishSecureOrders();
    void RestoreCargoDoorLocks();
    /** The door pads with a button beside the door's: the lock control's hit regions (Layout), and the pad's links and
     *  states for its light buttons. Saved (WP-O1-4b-1c). */
    UPROPERTY() TArray<FSCFloorPanel> DoorPanelLocks;
    UPROPERTY() TMap<TObjectPtr<USCRigComponent>, FString> DoorPanelLabels;
    void RememberDoorPanelLabel(const USCRigComponent* Rig, const FSCUiBinding& Binding);
    bool AimDoorPanelLock(const USceneComponent* Panel, const FVector& Eye, const FVector& Direction, double Reach, bool bLocked) const;
    /** E on a door pad's light button (FSCInteractionPick::PadButton): as PressButtonPanel; the door stays as it is. */
    int32 PressDoorPadButton(int32 Pad, FName Interaction);
    /** What that button is called, and why it does nothing ("" when it switches lights). */
    FString DoorPadButtonLabel(int32 Pad, FName Interaction, FString& OutWhy) const;
    // ------------------------------------------------------------------------- WP-I1-4 panel hover (SCPanelScreens.cpp)
    /** Operating-panel faces with clickable nodes that are not FloorPanels (BuildButtonPanels). */
    UPROPERTY() TArray<FSCPanelAim> PanelAims; // saved
    /** The PanelAims face under the view ray within Reach (its front; nothing that collides in front of it) and the button
     *  node under the crosshair there, else the face's Fallback; OutInteraction the button's (None off every button).
     *  False without a face under the ray. */
    bool AimPanelButton(FVector Eye, FVector Direction, float Reach, const AActor* Ignore, int32& OutAim, FString& OutNode,
                        FName* OutInteraction = nullptr) const;
    /** Show Node hovered on aim Aim's face and nothing hovered on the others (INDEX_NONE: none anywhere). Returns the faces
     *  swapped (RefreshPanelScreens). */
    int32 SetPanelHover(int32 Aim, const FString& Node);
    /** The world point at the centre of button Node on aim Aim's face (the interaction popout's anchor). */
    bool PanelButtonWorldPoint(int32 Aim, const FString& Node, FVector& Out) const;
    // ------------------------------------------------------------------------- WP-I1-4 usables
    UPROPERTY() TMap<TObjectPtr<USceneComponent>, FSCUsableTarget> UsableTargets; // saved
    /** The usable whose geometry the view ray meets first within Reach (by its anchor) and the point the player uses
     *  there (OutPoint): of its located points within their radius of the eye, the one nearest where the ray hits; a
     *  usable whose mesh names none of its helpers offers its first point. Null when no point is in reach. */
    const FSCUsableTarget* FindUsableTarget(FVector Eye, FVector Direction, float Reach, const AActor* Ignore, int32* OutPoint = nullptr,
                                            FVector* OutWorld = nullptr) const;
    /** Hangar waypoints (environments only; SCHangarWaypoints.h): kind Hangar, actor-relative standing hints. Built by
     *  BuildWaypoints from WaypointSources in the presented pose; saved with a cooked environment. */
    UPROPERTY(BlueprintReadOnly, Category = "SC|Exploration") TArray<FSCSpawnPoint> Waypoints;
    int32 WaypointRevision = 0;
    /** Authored vehicle-retrieval interfaces on hangar operating panels, and their reach in cm. */
    UPROPERTY() TMap<TObjectPtr<USceneComponent>, float> GarageKiosks;
    bool AimGarageKiosk(const FVector& Eye, const FVector& Direction, float Reach, const AActor* Ignore) const;
    /** A drawn operating panel that is a vehicle kiosk: a console use and the vehicle list / retrieval states (WP-M2). */
    static bool IsGarageKiosk(const FSCUiBinding& Binding);
    /** The records the import chose as waypoints (SCHangarWaypoints::Select) with their anchors; saved with a prepared
     *  level (its anchors are the actor's components). */
    UPROPERTY() TArray<FSCWaypointSource> WaypointSources;
    /** Waypoints from WaypointSources and the ship pad in the current pose; an environment without sources (cooked before
     *  they were saved) keeps the waypoints it was saved with, its ship-pad entry following the bay. Returns the
     *  waypoints. */
    int32 BuildWaypoints();
    UPROPERTY(BlueprintReadOnly, Category = "SC|Exploration") bool bCollisionReady = false;
    /** The import built collision (FSCImportOptions::bBuildCollision): without it nothing blocks the player, so a cook that
     *  completes the rigs' bodies never makes the vehicle ready. */
    UPROPERTY() bool bCollisionBuilt = false;
    /** Incremented whenever SpawnPoints changes (UI lists rebuild on change). */
    int32 SpawnRevision = 0;
    void AddSpawnPoint(FName Kind, const FString& Label, const FTransform& WorldTransform);
    /** Replace the single user-selected spawn ("spawn where I look"); returns its index. */
    int32 SetSelectedSpawn(const FTransform& WorldTransform);
    void AddItemSpawn(const FSCSceneInstance& Instance, USceneComponent* Anchor);
    /** A spawn point where the game marks an entrance of a ship on the ground; one that is only offered in flight is none. */
    void AddEntrance(const struct FSCEntrance& Entrance, USceneComponent* Joint);
    void BuildExploration();
    /** An environment's doors (a hangar's gates): door interactions, their authored rest poses and door state, as
     *  BuildExploration builds them for an explored vehicle, without its spawn points. */
    void BuildDoorInteractions();
    /** The door interactions from the clips' door fragments and the rigs' door records (Doors); bSpawnPoints: also a
     *  spawn point per door (an explored vehicle). */
    void CollectDoors(bool bSpawnPoints);
    FBox ExplorationBounds() const;
    UFUNCTION(BlueprintCallable, Category = "SC|Exploration") int32 NearestDoor(FVector Position, float Reach = 300) const;
    /** Interaction under the view ray within Reach (rig hit -> its nearest driven joint), else NearestDoor. A door panel
     *  (DoorControls) the ray meets first is reached from as far as its own UI is operated (PanelReach) when that is
     *  farther than Reach. Pick (optional) says how the interaction was found. */
    int32 FindInteraction(FVector Eye, FVector Direction, float Reach = 300, const AActor* Ignore = nullptr, FSCInteractionPick* Pick = nullptr) const;
    UFUNCTION(BlueprintCallable, Category = "SC|Exploration") bool ToggleDoor(int32 Index);
    /** What the door was last ordered to be; a loading platform's door: what its platform was. */
    UFUNCTION(BlueprintPure, Category = "SC|Exploration") bool IsDoorOpen(int32 Index) const;
    /** A clip is moving this door, or it waits for its turn in its loading platform's order. Restrict to one-shots when
     *  waiting for a transition to finish. */
    bool IsDoorPlaying(int32 Index, bool bOnceOnly = false, bool bIncludePaused = false) const;
    /** Door control panels (the game's pads): a panel's anchor -> the rig of the door it operates (scene `links`, or
     *  the door whose loadout attached it). FindInteraction resolves a panel under the crosshair to its door. */
    UPROPERTY() TMap<TObjectPtr<USceneComponent>, TObjectPtr<USCRigComponent>> DoorControls;
    /** How far (cm) the player operates a door panel from: its UI's `interaction_distance` (the game's render-to-texture
     *  interactionDistance; the C2's ramp and hatch pads 15 m, high on the closed door). Panels without one are not here. */
    UPROPERTY() TMap<TObjectPtr<USceneComponent>, float> PanelReach;
    UPROPERTY() float MaxPanelReach = 0;
    /** The rig of the door panel Panel operates (DoorControls), else null. */
    USCRigComponent* DoorForPanel(const USceneComponent* Panel) const;
    /** Panel's operating distance in cm (PanelReach), else 0. */
    float PanelReachOf(const USceneComponent* Panel) const;
    /** Record a panel's operating distance (metres, from its operating bindings; <= 0: none). */
    void SetPanelReach(const USceneComponent* Panel, float Metres);
    UPROPERTY() TArray<FSCDoorSensor> DoorSensors;
    /** WP-I1 I1-3: operating-panel screen faces with state images (FSCScreenFace). */
    UPROPERTY() TArray<FSCScreenFace> ScreenFaces; // saved
    /** Put each face's state image on it: a door pad follows its door (DoorControls) — moving, opened or closed — unless
     *  a state is pinned; a face without a state image for the state shows its default. Returns the faces swapped. */
    int32 RefreshPanelScreens();
    /** Put Material on face Face (null: back to what its state shows). The general hook for screen content. */
    bool SetScreenFaceMaterial(int32 Face, UMaterialInterface* Material);
    /** The game's DoorOpenState (FSCUiStateImage::Key) a pad shows for its door: DoorOpening / DoorClosing while it moves
     *  towards open / closed, else DoorOpened / DoorClosed. */
    static FString DoorOpenStateKey(bool bOpen, bool bMoving);
    /** Paints the vehicle can wear (Manifest.Paints) and the mesh slots they touch; SetPaint swaps those slots.
     *  INDEX_NONE = the vehicle's own (default) paint. SetPaint is false for an index it lacks, and on a vehicle with
     *  paints but no slots (a prepared one: its paint was baked in). */
    TArray<FSCPaintSlot> PaintSlots;
    UFUNCTION(BlueprintCallable, Category = "SC|Paint") bool SetPaint(int32 Index);
    UFUNCTION(BlueprintPure, Category = "SC|Paint") int32 GetPaint() const { return ActivePaint; }
    /** The paint on the vehicle (Manifest.Paints index, INDEX_NONE: its own). Saved with a prepared level: the paint the prep
     *  step baked in, which SetPaint cannot change there. */
    UPROPERTY() int32 ActivePaint = INDEX_NONE;
    /** Custom paint colours (SCPaintColors.cpp): the active paint's palette channels a user overrides, by channel name
     *  (primary, secondary, tertiary, glass, decal_red, decal_green, decal_blue; linear RGB, as palettes.json). The paint's
     *  own channels come from PaintColors; SetPaintColors applies overrides on top of the active paint (an empty map
     *  restores it), live: each slot whose material the edited palette changes gets its own instance of the paint's
     *  material with the changed parameters. SetPaint clears the overrides. */
    TMap<FString, FLinearColor> PaintColors(int32 Paint) const;
    bool SetPaintColors(const TMap<FString, FLinearColor>& Overrides);
    const TMap<FString, FLinearColor>& GetPaintColorOverrides() const { return PaintColorOverrides; }
    /** The palette of a paint (INDEX_NONE: the vehicle's own); null when it has none. */
    const FSCPalette* PaintPalette(int32 Paint) const;
    /** The palette channel names a custom colour edit can set, in display order. */
    static const TArray<FString>& PaintChannels();
    TMap<FString, FLinearColor> PaintColorOverrides;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> CustomPaintMaterials;
    /** First-person tick: opens doors whose sensors hold the player, closes the ones a sensor opened after their delay. */
    void UpdateDoorSensors(const FVector& PlayerWorld, double Now);
    /** The door interaction driven by a rig (the first one; INDEX_NONE without). */
    int32 DoorForRig(const USCRigComponent* Rig) const;
    /** Whether the last tag played for Fragment on Rig (nullptr: the untargeted orbit-UI toggle) is Open. */
    bool IsFragmentOpen(FName Fragment, const USCRigComponent* Rig = nullptr) const;
    /** SpeedScale multiplies the fragment's own clip speed (a door's DoorAnimationSpeed; negative plays it backwards). */
    bool PlayFragmentAt(FName Fragment, FName Tag, USCRigComponent* Target, float SpeedScale = 1.f, ESCFragmentStart Start = ESCFragmentStart::Begin);
    /** The frame of Clip (bound to Binding) whose pose is nearest Local (rotation angle in radians plus translation in
     *  metres, summed over the clip's tracks); searched from the start of play (frame 0 forward, the last frame backward),
     *  so a tie keeps the start. */
    static double NearestClipFrame(const FSCImportedClip& Clip, const FSCClipBinding& Binding, const TArray<FTransform>& Local, bool bBackward);
    /** How far Local is from Clip's pose at Frame sampled in that direction (rotation radians plus translation metres, summed
     *  over the binding's tracks). */
    static double ClipPoseCost(const FSCImportedClip& Clip, const FSCClipBinding& Binding, const TArray<FTransform>& Local, double Frame, bool bBackward);
    /** Whether playback entry P poses Rig (its own rig when targeted, none once that rig is gone; every rig of its contexts
     *  when untargeted). */
    static bool AppliesTo(const FSCClipPlayback& P, const USCRigComponent* Rig);
    /** Whether this rig has a sound-only option for the order. */
    bool HasSoundOnlyFragmentAt(FName Fragment, FName Tag, const USCRigComponent* Rig) const;
    /** Whether Contexts (FSCClipFragment::Contexts) has the character that Rig is. */
    static bool PlaysOn(const TArray<FName>& Contexts, const USCRigComponent* Rig);
    // ------------------------------------------------------------------------------------- doors (data state, C2 fixes)
    /** Door data by rig (`door`, `item_port_links` of the instance that carries the rig), filled at import. */
    UPROPERTY() TMap<TObjectPtr<USCRigComponent>, FSCDoorRecord> DoorRecords; // saved
    /** Rigs of loadout items by port path (SCCargoRecords::PortKey): where `item_port_links` deliver. */
    UPROPERTY() TMap<FString, TWeakObjectPtr<USCRigComponent>> PortRigs;
    /** Open (true) or close door Index through its own fragments, from the rig's current pose (never a snap): an open/close
     *  door plays its open or close tag; a single-procedural door plays its transition forwards to open and backwards to
     *  close. SpeedScale <= 0: the door's DoorAnimationSpeed. Then the door's `item_port_links` for that verb are delivered
     *  (Depth bounds a link cycle). Records the door's state for IsDoorOpen and its pads. */
    bool PlayDoor(int32 Index, bool bOpen, float SpeedScale = 0.f, int32 Depth = 0, FName AsActor = NAME_None,
        const TOptional<FVector>& LocalUse = {}, bool bCargoAccess = false);
    /** Every door at its authored spawn state (`is_opened`, closed without data): a single-procedural door holds its
     *  transition at the start (closed) or the end (open); an open/close door opened in the data holds its open fragment's
     *  end; a closed one keeps the bind pose (the start of its open fragment). Also after ResetPose. Returns the doors posed. */
    int32 ApplyDoorRestPoses();
    // ------------------------------------------------------------------- loading platforms (WP-P5-3, SCLoadingPlatform.h)
    UPROPERTY() TArray<FSCLoadingPlatform> LoadingPlatforms; // saved
    /** The loading platform that Door is the platform or a gate of (INDEX_NONE: none). An order on it (PlayDoor) is one for
     *  all of them, moved one after another. */
    int32 LoadingPlatformOf(int32 Door) const;
    /** The door that stands for Door in orders, locks and at the registrar: a loading platform's platform for its gates, else
     *  Door. Its FShipDoor has the lock, the pending secure and the cargo relock of them all. */
    int32 OrderedDoor(int32 Door) const;
    /** Door and those that move with it (the platform and its gates): what refuses an order for one refuses it for all. */
    TArray<int32, TInlineAllocator<4>> DoorsTogether(int32 Door) const;
    /** A lift drives Door or one that moves with it. */
    bool IsLiftControlled(int32 Door) const;
    /** Something stands in the doorway of Door or of one that moves with it. */
    bool IsAnyDoorwayOccupied(int32 Door) const;
    /** An order of Door to bOpen has nothing to do: it is there or on its way, and so are the doors that move with it. */
    bool IsDoorOrderMet(int32 Door, bool bOpen) const;
    // -------------------------------------------------------------------------------------- light groups (C2 fixes)
    UPROPERTY() TArray<FSCLightGroup> LightGroups; // saved
    /** The light groups an entity of Interior with these EntityLinks drives: a group it links, or one that links an entity
     *  it links too (the chipset both a panel and its group name). */
    TArray<int32> LightGroupsLinkedBy(int32 Interior, const TArray<FString>& Links) const;
    /** Deliver a linking tag to a group: the interaction it receives with that tag, and its light state on every light of
     *  the group (FSCLights::ApplyState). Returns the lights changed; OutState the group's light state ("" when the
     *  group receives no such tag). */
    int32 DeliverLightGroupTag(int32 Group, const FString& LinkingTag, FString* OutState = nullptr);

    // ------------------------------------------------------------------------------------------ WP-P5 lifts and links
    /** One lift per package `lifts[]` record, ticked by the vehicle. A prepared level saves them as SavedLifts and makes
     *  them again when it loads (RestoreLifts). */
    TArray<TSharedPtr<FSCLift>> Lifts;
    UPROPERTY() TArray<FSCSavedLift> SavedLifts;
    /** The audio scene's entity emitters as the import registered them (FSCAudioScene::Entities); a cooked scene takes
     *  them from here (FSCAudioScene::LoadCooked). */
    UPROPERTY() TArray<FSCSavedAudioEntity> AudioEntities;
    /** SavedLifts from Lifts (a level save: PreSave), when LiftsAtRest; else none, and the load drops the lifts' controls
     *  (bLiftsOmitted). */
    void SaveLifts();
    /** Every lift idle at a stop and no clip playing on the vehicle (a door a lift drives may move by any clip): what a
     *  save keeps consistently, as their doors' clips are not saved. */
    bool LiftsAtRest() const;
    UPROPERTY() bool bLiftsOmitted = false;
    /** Lifts from SavedLifts when there are none (a loaded level: PostLoad), their hooks bound; returns the lifts made. */
    int32 RestoreLifts();
    /** Exported interaction links by interior, and what each entity is (door, carriage, stop). Saved. */
    UPROPERTY() FSCInteractionNetwork Interactions;
    using FLiftPanel = FSCLiftPanel;
    UPROPERTY() TMap<TObjectPtr<USceneComponent>, FSCLiftPanel> LiftPanels;
    UPROPERTY() TArray<FSCLiftPoint> LiftPoints;
    /** Doors a lift opens and closes itself (its gate and landing doors): not toggled by E (FindInteraction / NearestDoor),
     *  as the C2's lift doors offer the player no interaction of their own. sc.FP.Door still drives them. */
    UPROPERTY() TSet<TObjectPtr<USCRigComponent>> LiftDrivenRigs; // saved with the doors (WP-O1-4b-1b-1)
    /** Whether Rig is a lift gate or landing door (LiftDrivenRigs): the lift drives it, never a door order. */
    bool IsLiftDriven(const USCRigComponent* Rig) const { return Rig && LiftDrivenRigs.Contains(const_cast<USCRigComponent*>(Rig)); }
    /** WP-P5 §6: follow SourceEntityId's exported links whose source slot is Interaction and deliver each target slot to its
     *  target (a lift carriage or stop, or a door). Returns the deliveries handled. The first interior holding the id. */
    int32 SendInteraction(const FString& SourceEntityId, FName Interaction);
    int32 SendInteractionIn(int32 Interior, const FString& SourceEntityId, FName Interaction);
    int32 SendInteractionIn(int32 Interior, const FString& SourceEntityId, FName Interaction, const TOptional<FVector>& PlayerUse);
    /** WP-N5b: an input to lift LiftIndex (a press reaching its carriage or a stop, a console order) acts under the lift's
     *  grant: at once while this game instance holds it (with the immediate arbiter: always), else when the claim is granted
     *  (inputs queue meanwhile; a denial drops them: another actor operates the lift). The carriage's doors and its own moves
     *  are consequences under that grant. The holder publishes every change of the lift's state (PublishHeldLifts); the lift
     *  is released once it is idle. Returns Apply's result, or true while pending. */
    bool LiftInput(int32 LiftIndex, TFunction<bool()> Apply, const TCHAR* What, int32 CallStop = INDEX_NONE);
    /** The input mappings of a lift's panels (review r4 #11), shared by the console orders and the controls: a carriage
     *  slot (its floor panel's "From Elevator call <stop>", a node's ascent or descent request) is a call of the stop the
     *  slot names; the door orders (open, close) call no stop. */
    bool LiftRequestInput(int32 LiftIndex, FName CarriageSlot, const TCHAR* What);
    bool LiftDoorsInput(int32 LiftIndex, bool bOpen, const TCHAR* What);
    /** WP-F9 §5 (strict lifts), review r3 #5: an input's call written to the registrar under the held lift's fence (the
     *  lease's value is the holder's calls, never the runtime's state), and the lease renewed by it. CallStop: the stop
     *  the input asks for; INDEX_NONE (an input that asks for no stop: the doors' orders) writes and renews nothing. */
    void WriteLiftCall(int32 LiftIndex, int32 CallStop);
    int32 LiftCalls = 0;
    /** Reconcile lift LiftIndex with another actor's authoritative state (View: the registrar's, at 10 Hz): a new revision's
     *  stops are requested locally and the local ones it does not hold are cancelled; it is acknowledged only once applied
     *  (tried again otherwise). A follower that ended elsewhere than the authoritative final stop (a blocked leg, a missed
     *  revision, a holder lost mid-trip) is sent there again. Not while this instance holds or claims the lift. True: a new
     *  revision applied. */
    bool ReconcileLift(int32 LiftIndex, const FSCGrantView& View);
    /** The holder side: publish each held lift's state when it changed (the vehicle tick, and after inputs). */
    void PublishHeldLifts();
    /** Release the lift grants of idle lifts (the vehicle tick). */
    void ReleaseIdleLifts();
    /** The vehicle's teardown: held lifts released, claims in flight abandoned (their retained handles). */
    void ReleaseLiftsOnTeardown();
    /** Lift LiftIndex's control ended: its consequences still queued as door writes (and one in flight, abandoned before it is
     *  sent) are dropped, answered "Lift control ended". */
    void DropLiftDoorWrites(int32 LiftIndex);
    /** Nesting of SendInteractionIn (a lift's own events are sent while a delivery runs); bounds link cycles in the data. */
    int32 SendDepth = 0;
    bool bLiftGrantedSend = false; // WP-N5b: the replay of a send whose lifts were granted
    struct FLiftGrant
    {
        bool bPending = false, bHeld = false;
        TArray<TFunction<bool()>> Inputs;
        /** The stops the queued inputs ask for (written as calls once granted), and the calls written under this grant. */
        TArray<int32> InputStops;
        uint32 Calls = 0;
        /** Releases the lift (or abandons its claim in flight) through the arbiter that granted it: the vehicle's teardown. */
        FSCGrantReleaser Release;
        /** The lift lease's fence (its grant's terminal epoch). */
        uint64 Fence = 0;
        /** The state last published under this grant (its revision counts every publish). */
        FSCLiftIntent Published;
        bool bPublished = false;
        /** Review r8 #8: this claim's identity: its completion and its loss act only on the grant that still carries it. */
        uint64 ClaimId = 0;
    };
    /** Lift claims' identities (review r8 #8): never reused, across sessions too. */
    uint64 NextLiftClaim = 0;
    /** Review r9 (S2): this vehicle's control of a lift in the current grant session (null: none). */
    const FLiftGrant* LiftGrantOf(int32 LiftIndex) const;
    /** Review r8, r9 (I2, S2): an arbiter session ended (a replacement was adopted): the vehicle's per-session state is swapped
     *  (FArbiterSession), with no outside code run here: the waiters' answers, and the issue of every local order the swap
     *  exposes (#10), go to OutAnswers for the owner's delivery point. Returns how many items were settled. */
    int32 SettleArbiterSession(TArray<TFunction<void()>>& OutAnswers);
    /** A follower's view of a lift another actor operates: the authoritative revision (epoch and value), whether this
     *  instance applied it, and when it may next send a diverged carriage to the final stop. */
    struct FLiftFollow
    {
        uint64 Epoch = 0;
        int64 Value = 0;
        bool bApplied = false;
        double RecoverAt = 0;
    };
    /** Counts for the tests and /state: lift states published as holder, followers sent to the final stop again. */
    int32 LiftPublishes = 0, LiftRecoveries = 0, LiftDoorFollows = 0;
    /** WP-F9 §5 (lift consequences): a blocked leg's door deliveries made again (RedeliverDoorLinks), and door deliveries a
     *  lift emitted (its arrival's interactions): counted, whether they wrote or only presented. */
    int32 LiftDoorRedeliveries = 0, LiftDoorEmissions = 0;
    /** The lift's state as its holder publishes it. */
    FSCLiftIntent LiftIntent(int32 LiftIndex) const;
    /** The holder lost the lift (lease expired, renewal denied, another holder seen) or was denied it: local control ends
     *  (queued inputs dropped) and the lift is reconciled with the registrar's state at the next watch. */
    void EndLiftControl(int32 LiftIndex, const TCHAR* Why);
    /** The lift panel under the view ray (its anchor owns the hit part), or null. */
    const FLiftPanel* FindLiftPanel(FVector Eye, FVector Direction, float Reach, const AActor* Ignore) const;
    /** The closest call place to the middle of the view, with the actions visible from Eye. Item-port switches may also be
     *  offered inside. An unrelated door or pad under the crosshair takes priority. */
    const FSCLiftPoint* FindLiftPoint(FVector Eye, FVector Direction, float Reach, const AActor* Player, const AActor* PlayerBody = nullptr,
                                    TArray<FSCPointInteraction>* OutOffers = nullptr) const;
    /** WP-P5 section 5 step 3: which door stands in lift LiftIndex's leg From -> To (a sweep of the carriage's collision box);
     *  OutDoor: its index in Doors when the leg is not clear. For a press, ignore the doors it opens and treat closing doors as shut. */
    FSCLiftHost::ELeg SweepLiftLeg(int32 LiftIndex, int32 From, int32 To, FString& OutBy, int32* OutDoor = nullptr,
                                  const TSet<int32>* DoorsOpenedByPress = nullptr);
    /** Deliver again the opening door deliveries of a source's interaction (a queued request's gateway); returns the doors started. */
    int32 RedeliverDoorLinks(int32 Interior, const FString& SourceEntityId, FName Interaction, int32 LiftIndex = INDEX_NONE);
    /** WP-N5b: this instance operates lift LiftIndex under its grant (always with the immediate arbiter). A lift it does not
     *  operate only presents another actor's state: its arrivals and gateway doors change nothing shared. */
    bool OperatesLift(int32 LiftIndex) const;
    /** Idle with nothing pending (/wait lift_idle): no request, no motion, no door in motion, no lift grant held or claimed,
     *  and no request of the arbiter on the lift still undecided (a release in flight). */
    bool IsLiftSettled(int32 LiftIndex) const;
    /** Read from the registrar now: this actor holds lift LiftIndex under Fence (0: any of its fences), unexpired. */
    bool LiftAuthorityNow(int32 LiftIndex, uint64 Fence) const;
    /** Review r10 #15 (I4): the same read with its third answer: a read that did not succeed is Unknown, never "not held". */
    enum class ELiftAuthority : uint8 { Holds, Lost, Unknown };
    ELiftAuthority LiftAuthority(int32 LiftIndex, uint64 Fence) const;
    /** The lift whose own consequences (Host.Emit) are being delivered (INDEX_NONE: none). */
    int32 EmittingLift = INDEX_NONE;
    /** Lifts this instance stopped operating while their carriage was moving (tests). */
    int32 LiftLossesWhileMoving = 0;
    /** The lift whose carriage carries component C (C or an ancestor is its anchor), INDEX_NONE otherwise. */
    int32 LiftCarrying(const USceneComponent* C) const;
    /** C2 fixes (rider retention): the lift whose moving carriage carries a capsule whose feet are at Bottom: its movement
     *  base is part of the carriage, or one of the carriage's colliders lies under the feet within FootReach (cm); INDEX_NONE
     *  without. The stand-in for membership of the carriage's own physics grid. */
    int32 LiftRiddenBy(const FVector& Bottom, const UPrimitiveComponent* Base = nullptr, double FootReach = 50.0) const;
    /** What lift Lift's current leg passes through: the colliders that block the player inside the box of the carriage's
     *  colliders swept from where it stands to the leg's stop, other than the carriage and its riders, the lift's own
     *  doors and pawns. Its riders are carried through them (the game carries the members of the
     *  carriage's grid). Computed once per leg. */
    const TArray<TWeakObjectPtr<UPrimitiveComponent>>& LiftPathObstacles(int32 Lift);
    struct FLiftPath
    {
        int32 From = INDEX_NONE, To = INDEX_NONE;
        double Clock = -1;
        TArray<TWeakObjectPtr<UPrimitiveComponent>> Obstacles;
    };
    TMap<int32, FLiftPath> LiftPaths;
    /** Door helpers by rig (the rig's door interaction, BuildExploration). */
    bool PlayDoorRig(USCRigComponent* Rig, bool bOpen, float Speed);
    bool IsRigOpen(const USCRigComponent* Rig) const;
    bool IsRigPlaying(const USCRigComponent* Rig) const;
    // ------------------------------------------------------------------------- WP-P5 floor panel (SCFloorPanel.h)
    /** Lift panels whose options are drawn on their screen face (the viewer's own floor-select UI). */
    UPROPERTY() TArray<FSCFloorPanel> FloorPanels; // saved; drawn again at load
    /** The panels' render targets and screen instances: this actor's own (not in Materials, which an import shares). */
    UPROPERTY() TArray<TObjectPtr<UTextureRenderTarget2D>> FloorPanelTargets;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> FloorPanelMaterials;
    /** At import, after the lifts: a lift panel whose interactions ask one carriage for its stops and that has a blank
     *  screen face gets a drawn floor list there (the face joins ScreenFaces, its material set by SetScreenFaceMaterial).
     *  Texture: a decoded package image by path (the label masks). */
    void BuildFloorPanels(TArray<FSCBlankScreenFace>& Blank, TFunctionRef<UTexture2D*(const FString&)> Texture);
    /** WP-O1-4b-3c: a copy of a prepared vehicle (another instance of its level) shares the level's saved panel render
     *  targets: each panel gets a target of its own (same size and format), and every material of this actor that samples
     *  an old target (its mesh slots, the panel materials, the screen faces' renders) a per-actor instance sampling the new
     *  one. The panels draw again on the next refresh. Before the actor's first draw (the level not yet visible). Returns
     *  the targets replaced. */
    int32 IsolateDrawnPanels();
    /** C2 fixes, the same mechanism for the game's own panel UIs: a face showing an operating panel's render whose binding
     *  has clickable nodes (a light panel) becomes a Buttons panel of FloorPanels: the render of the owner's current state
     *  drawn into a render target on the face, the node under the crosshair framed, E sends its interaction. */
    void BuildButtonPanels(TArray<FSCButtonFace>& Faces, TFunctionRef<UTexture2D*(const FString&)> Texture);
    /** E on a Buttons panel's option: the owner's own state machine takes the interaction (`transitions`), its linking tag
     *  goes to the light groups the panel drives (DeliverLightGroupTag), and the panel's linked state follows the group
     *  (`linked`). Returns the lights changed (or 1 when only the panel's state changed). */
    int32 PressButtonPanel(int32 Panel, int32 Option);
    int32 PressPanelInteraction(FSCFloorPanel& Panel, FName Interaction);
    /** A lift panel's floor options: its interactions whose links ask one carriage for a stop (`From Elevator call <N>`),
     *  labelled with the stop's name, from the highest stop down; empty for a call button or a panel reaching two lifts. */
    TArray<FSCFloorPanelOption> FloorPanelOptions(const FLiftPanel& Panel, int32& OutLift, bool* bOutSeveralLifts = nullptr) const;
    /** The panel's interactions that call a lift: their links reach one of its stops, not the carriage. */
    TArray<FSCPointInteraction> LiftPanelCalls(const FLiftPanel& Panel) const;
    /** What E offers on a lift panel without a drawn row under the crosshair: a call button its primary interaction (its
     *  first when none is marked); a panel that asks for floors (FloorPanelOptions) and has no screen face its call, if it
     *  has one, and its floors, from the highest down (the wheel chooses, as for a usable's actions); one with a face
     *  nothing: a floor is chosen there. */
    TArray<FSCPointInteraction> LiftPanelOffers(const FLiftPanel& Panel) const;
    /** Why a lift will not go where a panel's Interaction sends it: a closed door in the way from where it stands or is now
     *  that the same press does not open ("<door> is closed"). Empty: nothing known against it. */
    FString LiftOfferRefusal(int32 Interior, const FString& EntityId, FName Interaction, const TOptional<FVector>& PlayerUse = {});
    /** The floor panel face under the view ray within Reach (its front, nothing that collides in front of it) and the
     *  option under the crosshair there (INDEX_NONE off every row). False: no panel face under the ray. */
    bool AimFloorPanel(FVector Eye, FVector Direction, float Reach, const AActor* Ignore, int32& OutPanel, int32& OutOption,
                       FVector2D* OutContent = nullptr) const;
    /** Highlight Option on Panel and nothing on the other panels (INDEX_NONE panel: none anywhere). */
    void SetFloorPanelHighlight(int32 Panel, int32 Option);
    /** Draw the panels whose view changed; returns the panels drawn. */
    int32 RefreshFloorPanels();
    /** E on an option: its interaction through the dispatcher. Returns the deliveries handled. */
    int32 PressFloorPanel(int32 Panel, int32 Option, const TOptional<FVector>& PlayerUse = {});
    int32 FloorPanelOf(const FString& EntityId) const;
    /** World point of an option's centre on its face (scripted aim). */
    bool FloorPanelWorldPoint(int32 Panel, int32 Option, FVector& Out) const;

    /** Tick while clips, lifts, pending door work, or light styles are active. */
    void UpdateTickEnabled();

    /** An import that builds the actor over several frames: it is not drawn and does not tick until EndAssembly. Called
     *  before it has components (nothing is made again for it). */
    void BeginAssembly();
    /** The actor is complete. Its scene proxies are made over the next frames, as many in each as its time allows (all of
     *  a large ship's together stop the picture for a second), and the players see it when the last of them is there; with
     *  bAtOnce in this frame. */
    void EndAssembly(bool bAtOnce);
    bool IsAssembling() const { return bAssembling; }
    /** Not all of it is drawn yet. */
    bool IsAppearing() const { return bAssembling || !Unseen.IsEmpty(); }

    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY(BlueprintReadOnly, Category = "SC") TArray<TObjectPtr<USkeletalMesh>> SkeletalMeshes;
    /** WP-O1-4b: the soft source data each rig mesh was built from (FSCImportOptions::bRetainRigSources; editor hosts):
     *  what gives it an editor source model when it is saved as an asset (SCRigAssets). Not saved. */
    TMap<const USkeletalMesh*, TSharedPtr<const struct FSCDerivedMesh>> RigSources;
    UPROPERTY(BlueprintReadOnly, Category = "SC") TArray<TObjectPtr<USCRigComponent>> Rigs;
    UPROPERTY(BlueprintReadOnly, Category = "SC") TArray<TObjectPtr<ULightComponent>> Lights;
    UPROPERTY() TMap<FString, TObjectPtr<UTexture2D>> GoboTextures;
    /** WP-O1-4b-2: a prepared player body's parsed kit and clips (the prep step sets it; null on every other actor). */
    UPROPERTY() TObjectPtr<USCPlayerKitData> PlayerKit;
    UPROPERTY(BlueprintReadOnly, Category = "SC|Lights") TArray<FSCImportedLightState> LightStates;
    TSet<int32> LoopingLights; // indices into LightStates; only time-varying, enabled presets
    UPROPERTY(BlueprintReadOnly, Category = "SC|Lights") bool bMegaLightsActive = false;
    /** Refresh after changing the project/scalability ray-tracing settings at runtime. */
    UFUNCTION(BlueprintCallable, Category = "SC|Lights") void RefreshLightShadowPolicy();
    // Lowest point of the visible geometry (not the game's invisible colliders): where the model rests, e.g. landing gear.
    double LowestVisibleZ(FString* OutPart = nullptr) const;
    // The ship standing on the ground: every Landing_Gear Mannequin fragment tagged Compress snapped to its last frame
    // (the game drives that clip by suspension load; its end is the gear compressed, feet flat). Returns the clips posed.
    int32 RestOnLandingGear();
    /** Room volumes of the interior containers (WP-U3b §12); empty when the vehicle authors no rooms. */
    TArray<FSCLightArea> LightAreas;
    /** One anchor per interior object container (scene `interiors[]`, in order): the unit of interior streaming. */
    UPROPERTY() TArray<TObjectPtr<USceneComponent>> InteriorAnchors;
    /** WP-A1: per interior anchor, whether it hangs from a helper frame (the container -> anchor mapping of its audio). */
    UPROPERTY() TArray<bool> InteriorHelperFrames;
    /** WP-A1: per interior anchor, its index in the scene's `interiors[]` (an interior without a parent has no anchor). */
    UPROPERTY() TArray<int32> InteriorSceneIndex;
    /** WP-A1: a cooked level's audio (UnrealCitizen's prep step, SCPrepareAudio.h): its folder under the content directory and the package
     *  scene path inside it; BeginPlay loads it. Empty for a live import (its audio comes from the package). */
    UPROPERTY(EditAnywhere, Category = "SC|Audio") FString CookedAudio;
    UPROPERTY(EditAnywhere, Category = "SC|Audio") FString CookedAudioScene;
    /** WP-O1-4c-1: a cooked level's media, SoundWave assets by their audio.json media id (SCPrepareAudio::MakeWaves). */
    UPROPERTY() TMap<uint32, TObjectPtr<class USoundWave>> CookedAudioMedia;
    virtual void BeginPlay() override;
    /** Its audio scene goes with it (a copy whose level unloads ends play before it is collected). */
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    /** Review r9 #9: the actor's ownership ends (also without a BeginPlay): its per-session state settled once. */
    virtual void Destroyed() override;
    virtual void PreSave(FObjectPreSaveContext SaveContext) override;
    virtual void PostLoad() override;
    /** Vertex samples per imported mesh asset (mesh-local cm): the input of the inside/outside vote. */
    TMap<TObjectKey<UObject>, TArray<FVector3f>> MeshSamples;
    /** World point inside any room volume of this vehicle (the game's "not the root clip volume"). */
    UFUNCTION(BlueprintCallable, Category = "SC|Lights") bool IsInsideLightArea(const FVector& World) const;
    /** Room GUID containing the world point; empty outside every room volume. */
    UFUNCTION(BlueprintCallable, Category = "SC|Lights") FString LightRoomAt(const FVector& World) const;
    /** Lighting channel of the world point: 0 outside, else its room's channel (set by FSCLightAreas::Apply). */
    UFUNCTION(BlueprintCallable, Category = "SC|Lights") int32 LightChannelAt(const FVector& World) const;
    /** Room GUID -> lighting channel 1 or 2 (WP-L1), filled by FSCLightAreas::Apply. */
    UPROPERTY() TMap<FString, int32> LightRoomChannels; // saved
    /** WP-P3: the physics grid's volume (DataCore `physicsGrid.physicsProxy`), a triangle soup in actor space (cm).
     *  Inside it the game's actors belong to the vehicle's grid, where the vehicle's own colliders (HullColliders,
     *  the root entity's game collision) do not block them; the interior's and the items' colliders do. */
    UPROPERTY() TArray<FVector> PhysicsGridTriangles;
    UPROPERTY() TArray<int32> PhysicsGridShapeEnds; // per shape, end (exclusive) in PhysicsGridTriangles; empty: one shape
    UPROPERTY() FBox PhysicsGridBounds = FBox(ForceInit);
    UPROPERTY() TArray<FSCGridVolume> GridVolumes; // what its moving parts add to it, in their current pose
    UPROPERTY() TArray<TObjectPtr<UPrimitiveComponent>> HullColliders;
    /** World point inside the physics-grid volume or one of GridVolumes (ray parity); false without a volume. */
    bool IsInPhysicsGrid(const FVector& World) const;
    /** World segment touching one of the volumes: Bottom inside, or the segment crossing its surface. An actor is in the grid
     *  when its upright axis (feet to head) touches it, so a head under a hull overhang already is. */
    bool IsInPhysicsGrid(const FVector& Bottom, const FVector& Top) const;
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") bool PlayClip(FName Clip);
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") bool SnapClip(FName Clip, bool bLast);
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") bool PlayFragment(FName Fragment, FName Tag);
    /** WP-K1: play clip Index of the catalogue on one rig instance (nullptr: every bound rig); Speed < 0 plays it
     *  backwards from its last frame. */
    bool PlayClipAt(int32 Index, USCRigComponent* Target, float Speed);
    /** WP-K1: hold clip Index of the catalogue at its first or last frame on one rig instance (nullptr: every bound rig). */
    bool SnapClipAt(int32 Index, USCRigComponent* Target, bool bLast);
    /** Toggle a caller-selected open/close tag pair; defaults suit the interact key. */
    UFUNCTION(BlueprintCallable, Category = "SC|Animation")
    bool ToggleClip(FName Fragment, FName OpenTag = "Open", FName CloseTag = "Close");
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") void ResetPose();
    /** Preview transport uses catalogue indices. Live layers retain their order, target and playback direction. */
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") bool PlayPreviewClip(int32 Index, ESCClipLoop Loop, float Speed);
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") bool PausePreviewClip(int32 Index, bool bPause);
    /** A live layer keeps its rate. Loop and Speed configure a clip posed from rest. */
    UFUNCTION(BlueprintCallable, Category = "SC|Animation")
    bool SeekPreviewClip(int32 Index, int32 Frame, ESCClipLoop Loop = ESCClipLoop::Once, float Speed = 1.f);
    UFUNCTION(BlueprintCallable, Category = "SC|Animation")
    bool StepPreviewClip(int32 Index, int32 Direction, ESCClipLoop Loop = ESCClipLoop::Once, float Speed = 1.f);
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") bool StopPreviewClip(int32 Index);
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") bool SetPreviewClipRate(int32 Index, ESCClipLoop Loop, float Speed);
    UFUNCTION(BlueprintCallable, Category = "SC|Animation") void ResetPreviewPose();
    const FSCClipPlayback* FindClipPlayback(int32 Index) const; // newest live layer, otherwise newest held pose
    void GetClipConflicts(TSet<int32>& Out) const;
    void EvaluateClips();
    UPROPERTY(Transient) TArray<FSCClipPlayback> Playback; // running and paused entries
    /** WP-A1 door effects: a door's motion and lock events, for listeners (the audio system plays the door's own effects).
     *  Moved: a door starts to open (bOpen) or close (an order, or a raw play of one of its own clips); Arrived: the
     *  playback that move started ended at its end; Cancelled: it stopped otherwise (reset, snap, another clip on its
     *  channels, its rig gone); Locked / Unlocked: its lock changed (bOpen unused). */
    enum class EDoorMotion : uint8 { Moved, Arrived, Cancelled, Locked, Unlocked };
    DECLARE_MULTICAST_DELEGATE_FourParams(FOnDoorMotion, ASCVehicle* /*Vehicle*/, int32 /*Door*/, bool /*bOpen*/, EDoorMotion);
    static FOnDoorMotion OnDoorMotion;
    /** A door in motion: the playback entries (by Order) the move started. */
    struct FDoorMotion
    {
        int32 Door = INDEX_NONE;
        bool bOpen = false;
        TArray<uint64> Orders;
        TWeakObjectPtr<USCRigComponent> Rig; // gone: the move stops (an untargeted clip plays on)
    };
    TArray<FDoorMotion> DoorMotions;
    int32 OrderingDoor = INDEX_NONE; // the door PlayDoor is playing the fragment of (it reports that move itself)
    bool bSteppingPlatform = false;  // PlayDoor moves one door of a loading platform (StepLoadingPlatform)
    FSCPlatformStep NextPlatformStep(const FSCLoadingPlatform& L, bool bOpen) const;
    bool OrderLoadingPlatform(int32 Index, bool bOpen, float Speed);
    /** Start the next moves until one is on its way (true), all rest (true) or one cannot move (false: the order ends). */
    bool StepLoadingPlatform(int32 Index);
    void TickLoadingPlatforms();
    void StopLoadingPlatforms();
    void StopLoadingPlatform(FSCLoadingPlatform& L);
    /** On its way under an order whose grant session still lives (or that had none). */
    bool IsPlatformOrdered(const FSCLoadingPlatform& L) const;
    void SetPlatformLight(const FSCLoadingPlatform& L, const FString& LightState);
    /** Door's motion starts with the playback entries of its rig started after AfterOrder (none: nothing moves).
     *  bWasAtEnd: the door's state was known and was the order's end before the order played (a door at rest there that
     *  nothing moves keeps its rest). */
    void StartDoorMotion(int32 Door, bool bOpen, uint64 AfterOrder, bool bWasAtEnd);
    /** Door's motion (if any) stops without arriving. */
    void CancelDoorMotion(int32 Door);
    /** Motions whose entries ended naturally (Ended) arrive; those stopped by the ground (Grounded) are cancelled keeping
     *  their state; those whose entries vanished otherwise are cancelled and their state is unsettled. */
    void UpdateDoorMotions(const TSet<uint64>& Ended, const TSet<uint64>& Grounded = {});
    /** Door's own recorded state is its open tag (IsDoorOpen: its loading platform's order comes first). */
    bool IsDoorRecordedOpen(int32 Door) const;
    /** Door has a recorded state: its open or its close tag (its last move's end; none after a raw clip took it over, and
     *  not a fragment played without a tag), and the door reached it (not unsettled: stopped short of it). */
    bool IsDoorStateKnown(int32 Door) const
    {
        if (!Doors.IsValidIndex(Door)) return false;
        const FSCFragmentKey Key(Doors[Door].Rig, Doors[Door].Fragment);
        const FName* Tag = FragmentTargets.Find(Key);
        return Tag && !Tag->IsNone() && (*Tag == Doors[Door].OpenTag || *Tag == Doors[Door].CloseTag) && !UnsettledTargets.Contains(Key);
    }
    /** Door stopped short of its recorded target: unsettled until a new target is recorded for it (IsDoorStateKnown). */
    void MarkDoorUnsettled(int32 Door)
    {
        if (Doors.IsValidIndex(Door)) UnsettledTargets.Add(FSCFragmentKey(Doors[Door].Rig, Doors[Door].Fragment));
    }
    /** Door is at its open (or closed) end, posed there by other means than its own move (an environment's presented
     *  state): its recorded state, settled. */
    void RecordDoorState(int32 Door, bool bOpen)
    {
        if (!Doors.IsValidIndex(Door)) return;
        const FSCFragmentKey Key(Doors[Door].Rig, Doors[Door].Fragment);
        FragmentTargets.Add(Key, bOpen ? Doors[Door].OpenTag : Doors[Door].CloseTag);
        UnsettledTargets.Remove(Key);
    }
    /** Does Clip drive a channel (bone, rotation / position) that Door's own moves drive on its rig? */
    bool ClipDrivesDoor(int32 Door, int32 Clip) const;
    /** The clips PlayFragmentAt chooses among for Fragment / Tag on Target (weighted options bound to its mesh, its own
     *  geometry's clips when it has any, else the vehicle's, no aliases). */
    TArray<int32> EligibleFragmentClips(FName Fragment, FName Tag, const USCRigComponent* Target) const;
    /** sc.Doors.Play's batch: a port link (PlayDoor) does not move a door of the batch away from its own target. */
    TMap<int32, bool> DoorOrderBatch;
    /** The batch's doors already ordered in it (by a port link before their own turn): not ordered twice. */
    TSet<int32> DoorOrderDelivered;
    /** WP-O1-4b-3c: a copy streamed from a prepared level registers its level audio (CookedAudio) once it is placed, not at
     *  BeginPlay (it begins play at the level's origin, hidden): StartCookedAudio then. */
    UPROPERTY(Transient) bool bDeferCookedAudio = false;
    void StartCookedAudio();
    UPROPERTY() TArray<FSCClipPlayback> HeldPlayback;      // bounded by catalogue size; no idle evaluation; saved (a prepared level)
    uint64 PoseEvaluations = 0;           // diagnostic: number of rigs refreshed by playback
    /** WP-A1 diagnostics: clip audio events crossed by playback (posted to the audio scene when there is one), and the
     *  last one's trigger. */
    uint64 ClipAudioEvents = 0;
    FString LastClipAudioTrigger;
    /** WP-A1: the sounds of the fragments that hold their scopes now (diagnostics, tests). */
    const TArray<FSCFragmentSoundPlay>& GetFragmentSounds() const { return FragmentSounds; }
    /** sc.Doors.Trace: the door logged every tick while a clip plays on its rig (DOOR_TICK, DOOR_AUDIO_EVENT); INDEX_NONE off. */
    int32 TraceDoor = INDEX_NONE;
private:
    // BeginAssembly / EndAssembly: registered components whose scene proxies are still to be made, lights last.
    bool bAssembling = false;
    TArray<TWeakObjectPtr<UActorComponent>> Unseen;
    int32 UnseenLamps = 0;   // how many of them, at the end, are lights
    int32 AppearCount = 0;   // for the next frame
    double LastAppear = 0;   // FPlatformTime::Seconds()
    void Appear(int32 Count);
    /** Leave the actor out of the local players' views, or not any more. */
    void HideFromPlayers(bool bHide);
    bool StartClip(int32 Index, float Speed, bool bSnap, bool bLast, const TArray<FName>& Scopes = {}, USCRigComponent* Target = nullptr,
                   double StartFrame = -1, const TArray<FName>& Contexts = {}, const FSCClipPlayback* Preview = nullptr);
    bool StartPreviewLayer(int32 Index, ESCClipLoop Loop, float Speed, int32 PausedFrame = INDEX_NONE);
    void SilenceEditedLayer(FSCClipPlayback& Layer);
    void ReconcilePreviewDoorPose(const FSCClipPlayback& Layer, bool bInterruptOpening = false);
    bool IsLayerMovingOnRig(const FSCClipPlayback& Layer, const USCRigComponent* Rig, int32 Door, bool bIncludePaused = false) const;
    bool AdvanceClip(FSCClipPlayback& Layer, double Frames);
    void ResetPoseInternal(bool bDoorRestPoses);
    /** Whether later layers on Rig (Playback or HeldPlayback, targeted at Rig or untargeted) drive every channel Entry drives
     *  there, so Entry shows nothing on Rig (its audio events are not Rig's). */
    bool IsCoveredOnRig(const FSCClipPlayback& Entry, const USCRigComponent* Rig, int32 OnlyDoor = INDEX_NONE) const;
    /** P has frames left in its playback direction (not started at the end it plays to). */
    bool HasTravelLeft(const FSCClipPlayback& P) const;
    /** A clip started outside a door interaction (PlayClip / SnapClip / PlayClipAt / SnapClipAt) on a door's channels: the
     *  door's recorded state becomes what the clip ends in when it is the door's own open or close fragment, else unknown.
     *  The door's move (WP-A1 door effects) stops: the clip takes it over. */
    void ReconcileDoorStates(int32 Index, const USCRigComponent* Target, bool bEndsAtLast,
                             const FSCClipPlayback* Layer = nullptr, bool bSettled = true, bool bInterruptOpening = false);
    /** WP-A1: play the audio events of P's clip bindings crossed between Previous and P.Frame. */
    void FireClipAudio(FSCClipPlayback& P, double Previous);
    /** WP-A1: a fragment option that plays Clips takes its scopes on Target (null: untargeted): the sounds of what held them
     *  stop, its own start, each at its time. SpeedScale: how fast the fragment is played, without sounds when not forward;
     *  Skipped: how many seconds of it are left out at the start (a door turned around in mid-stroke), with the sounds in
     *  them; the ones at its very start are played all the same. */
    void StartFragmentSounds(const FSCClipFragment& Option, TConstArrayView<int32> Clips, USCRigComponent* Target, float SpeedScale = 1, double Skipped = 0);
    /** Whether a fragment option, played for these contexts, addresses Rig: one of its clips poses it; without clips, Rig is
     *  FragmentOwner's or, with no owner, the root's or a part with a scope. */
    bool PlaysFragmentOn(TConstArrayView<int32> Clips, const TArray<FName>& Contexts, const FString& FragmentOwner, const USCRigComponent* Rig) const;
    void TickFragmentSounds(double DeltaSeconds);
    /** The rig that a fragment's sound is heard from. */
    USCRigComponent* FragmentSoundRig(const FSCFragmentSoundPlay& P) const;
    TArray<FSCFragmentSoundPlay> FragmentSounds;
    struct FSoundOnlyOrder
    {
        FSCFragmentKey Target;
        bool bTargeted = false;
        FName Tag;
        FString Owner;
        TArray<FName> Scopes, Contexts;
    };
    TArray<FSoundOnlyOrder> SoundOnlyOrders;
    void MarkDirty(int32 ClipIndex);
    TSet<USkeletalMesh*> DirtyMeshes;
    // Last tag played per (rig instance, fragment); the nullptr rig is the untargeted toggle. Saved: the doors' state.
    UPROPERTY() TMap<FSCFragmentKey, FName> FragmentTargets;
    // WP-A1: targets whose door was stopped short of them (preempted, taken over by another fragment): the door shows
    // neither end. IsDoorOpen still reads the target (the next order goes the other way); IsDoorStateKnown is false. Saved
    // with the targets (the frozen pose is too).
    UPROPERTY() TSet<FSCFragmentKey> UnsettledTargets;
    /** A sensor's timing per door (local: when the player was last inside, the exit delay). Whether the sensor opened the door
     *  is the session's (FArbiterSession::SensorOpened, review r9 #7). */
    struct FSensorDoorState { double LastInside = -1; float ExitDelay = 0; };
    TMap<int32, FSensorDoorState> SensorDoorStates;
    // WP-N5b: door orders waiting for their grant, per door in order (the first is in flight; an order behind it is
    // written once it is decided, from the state it left), and what they wait with.
    struct FDoorGrant
    {
        ESCShipDoorAction Action = ESCShipDoorAction::Open;
        FName Actor;
        TOptional<FVector> LocalUse;
        bool bCheck = true;
        /** A fenced play (cargo access, a door delivered by an interaction): PlayDoor to bPlayOpen, no order refusal. */
        bool bPlay = false, bPlayOpen = false, bCargoAccess = false;
        float Speed = 0.f;
        bool bInFlight = false;
        /** The lift whose own consequence this is (its arrival, its gateway), else INDEX_NONE; and the write's request. */
        int32 Lift = INDEX_NONE;
        uint64 Request = 0;
        /** The lift fence it was issued under (a lift consequence goes only while the lift is held under it). */
        uint64 LiftFence = 0;
        /** A stable id: its outcome and its correction's complete this order only. */
        uint64 OrderId = 0;
        /** Review r7 #12: the arbiter session it was made in (0: none, or an arbiter without sessions): an order of another
         *  session is settled ("Grant session ended"), never written through a later one. */
        uint64 Session = 0;
        /** The owner's cargo open of a locked door: written as open and unlocked. */
        bool bCargoUnlock = false;
        /** WP-F9 §5: the write's fence when the order was made from an observed registrar snapshot (unset: the snapshot
         *  read at issue; zero is a fence, the epoch of a door never written: review r2 finding 3), and a call with its
         *  terminal epoch once granted, or with the epoch of the snapshot that already satisfies it (a secure order's lock
         *  after its close; review r2 finding 5). */
        TOptional<uint64> Fence;
        TFunction<void(uint64)> OnGrantedEpoch;
        /** Review r4 #9: OnGrantedEpoch only after this order's own accepted write, never when a snapshot or another actor's
         *  write satisfies it (the cargo relock's close: a competing write consumes the relock instead). */
        bool bOnlyAfterOwnWrite = false;
        TArray<TFunction<void(const FString&)>> Waiters;
    };
    /** Review r9 (S2; I2's plugin side): everything this vehicle holds for one grant session, in one transient struct stamped
     *  with that session's generation (ISCArbiter::SessionGeneration; 0: the local arbiter's). Never saved (#6). Its fields,
     *  and nothing outside it, are session-bound. Reached only through Grants() (null when the vehicle's arbiter is in
     *  another session now, or when a Serial is given and the struct was swapped since), never held across a call into
     *  outside code: asked again after it. Swapped, every waiter settled once, at adoption (SettleArbiterSession), at the
     *  first new work after a generation change (GrantsForNew), and when the actor goes (EndPlay, Destroyed); a local
     *  order the swap exposes is scheduled (#10). */
    struct FArbiterSession
    {
        uint64 Generation = 0;
        /** This struct's identity: a new one at every swap. */
        uint64 Serial = 0;
        /** Door orders, per door in order (the first in flight), with their waiters. */
        TMap<int32, TArray<FDoorGrant>> DoorGrants;
        /** Pending secure locks: door -> the secure operation's identity (its waiters clear only their own, #5). */
        TMap<int32, uint64> Secure;
        /** Cargo relocks: door -> the relock, with its identity (review r10 #4) and the registrar epoch it is bound to (strict,
         *  review r4 #9; elsewhere for its close; 0 on a local door). */
        struct FRelock
        {
            uint64 Id = 0, Epoch = 0;
        };
        TMap<int32, FRelock> Relocks;
        /** Doors a sensor's accepted open opened (#7), with that write's epoch: closed by the sensor's exit. */
        TMap<int32, uint64> SensorOpened;
        /** Lift claims and held lifts with their queued inputs (#8), and a follower's view of another holder's lift (an empty
         *  one from the end of this instance's own control to the first view). */
        TMap<int32, FLiftGrant> LiftGrants;
        TMap<int32, FLiftFollow> LiftFollows;
    };
    TUniquePtr<FArbiterSession> ArbiterState;
    /** Review r10 #5: the registration (StampGrantRegistration) and the arbiter session it was stamped in. */
    uint64 GrantShipGeneration = 0, GrantHandle = 0, GrantStampGeneration = 0;
    TMap<FString, uint32> GrantSeatLocal;
    uint64 NextArbiterSerial = 0, NextSecureId = 0, NextRelockId = 0;
    /** The vehicle's arbiter's session generation now (0: local). */
    uint64 ArbiterGeneration() const;
    FArbiterSession* Grants(uint64 Serial = 0);
    const FArbiterSession* Grants(uint64 Serial = 0) const;
    /** New work: the serial of the current session's struct, swapped first (the stale one settled, its answers delivered) when
     *  the arbiter's session changed. Reached with Grants(Serial): null when those answers ended it again. */
    uint64 GrantsForNew();
    /** The door's queue in the struct Serial names (null: none, or the struct was swapped). */
    TArray<FDoorGrant>* DoorQueue(int32 Index, uint64 Serial);
    /** Take the order OrderId out of the head of the door's queue (unset: it is not the head any more). */
    TOptional<FDoorGrant> TakeDoorHead(int32 Index, uint64 Serial, uint64 OrderId);
    /** A lift's grant in the struct Serial names. */
    FLiftGrant* LiftGrantIn(int32 LiftIndex, uint64 Serial);
    /** The stops a lift was given in the session before Serial's end with that session. A leg under way arrives. */
    void CancelSettledLiftStops(int32 LiftIndex, uint64 Serial);
    /** Swap the per-session state for one of Generation (bEnd: the actor goes; local orders settled too, nothing carried):
     *  stamped items settled (waiters' answers to Out), local orders carried and their exposed heads scheduled (to Out). */
    int32 SwapArbiterSession(uint64 Generation, TArray<TFunction<void()>>& Out, bool bEnd);
    /** Answers settled outside the owner's adoption: to the owner's delivery point (SCGrants::PostAnswer), inline without one. */
    void DeliverSettled(TArray<TFunction<void()>>& Answers);
    /** The actor's ownership ends (EndPlay, Destroyed): every item of its per-session state settled once (#9). */
    void EndArbiterSession();
    /** A door's two bits (open, locked) and a registrar snapshot of them: the bits and the epoch from one read. bAtRest: a
     *  loading platform nobody ordered up or down yet (SCGrants::DoorRestValue): its doors stay as they loaded. */
    struct FDoorBits
    {
        bool bOpen = false, bLocked = false, bAtRest = false;
        int64 Value() const;
    };
    struct FDoorSnapshot
    {
        FDoorBits Bits;
        uint64 Epoch = 0;
        bool bWritten = false;
    };
    /** One successfully decoded registrar read of the door (Key). False: unavailable, held, or not a door value. Never
     *  written: the authored rest (closed, unlocked) at its epoch, bWritten false. */
    bool ReadDoorSnapshot(int32 Index, const FSCGrantKey& Key, FDoorSnapshot& Out) const;
    bool ResolveLinkedDoorToggle(int32 Door, bool bFenced, bool& bOpen, TOptional<FDoorSnapshot>& Snapshot) const;
    /** PlayDoor's owner cargo open (it unlocks a locked door for the cargo and arms the relock). */
    bool IsOwnerCargoOpen(int32 Index, bool bOpen, bool bCargoAccess, FName Actor) const;
    uint64 NextDoorOrderId = 0;
    /** The order itself once its door's target is granted: SetDoorLocked or PlayDoor (bCheck: the refusal again, with the
     *  lock bLockedNow when given: the granted one). */
    FString ExecuteDoorOrder(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse, bool bCheck,
                             TOptional<bool> bLockedNow = {});
    /** DoorOrderRefusal with the lock given (the registrar's bit for a shared order). */
    FString DoorOrderRefusalAt(int32 Index, ESCShipDoorAction Action, FName Actor, const TOptional<FVector>& LocalUse, bool bLocked) const;
    /** Write the target of the door's first queued order; the result when it was decided inside the call. */
    TOptional<FString> IssueDoorGrant(int32 Index);
    /** Present a granted door state, whatever is queued locally. */
    bool PresentDoorBits(int32 Index, const FDoorBits& Bits);
    /** Present the registrar's value of the door now (presentation only). False: unavailable or never written. */
    bool SyncDoorFromRegistrar(int32 Index, const FSCGrantKey& Key);
    /** Queue a door grant behind the door's pending ones (joining the last when it is the same), or issue it now. */
    TOptional<FString> EnqueueDoorGrant(int32 Index, FDoorGrant&& Grant);
    /** What a queued grant wants of the door from Base (its own bit; the other one Base's), and whether Base is there. */
    static bool IsLockOrder(const FDoorGrant& Grant);
    static FDoorBits DoorGrantTarget(const FDoorGrant& Grant, const FDoorBits& Base);
    static bool DoorGrantSatisfied(const FDoorGrant& Grant, const FDoorBits& Base);
    struct FPendingSpawn
    {
        FName Kind;
        FString Label;
        TWeakObjectPtr<USceneComponent> Anchor;
        FVector Offset = FVector::ZeroVector; // an entrance's, from its joint
    };
    TArray<FPendingSpawn> PendingItemSpawns;
    /** Per-vehicle dynamic instances created lazily for glow slots (never shared with other copies, never saved). */
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> OwnedEngineGlowMaterials;
    /** Emissive strength (nits) set by SetEngineGlow; unset before use or while SetThrusterPreview owns glow. */
    TOptional<float> EngineGlowOverride;
    void ApplyEngineGlowValues(TFunctionRef<float(int32)> EmissiveFor, bool bLog = false, float ControlStrength = 0.f);
    void ApplyThrusterPreviewGlow(ESCThrusterPreviewMode Mode);
    UPROPERTY() uint64 NextOrder = 0; // saved with the held layers it orders
    FRandomStream FragmentRandom{0x5343};

public:
    UPROPERTY(BlueprintReadOnly, Category = "SC") TArray<TObjectPtr<UStaticMesh>> Meshes;
    /** Transient textures (deduplicated by source path + role) and material instances owned by this import. */
    UPROPERTY(BlueprintReadOnly, Category = "SC") TArray<TObjectPtr<UTexture2D>> Textures;
    /** Source identity of imported meshes and textures (package path + variant/role): the editor cook shares assets
     *  across environments by it. */
    UPROPERTY() TMap<TObjectPtr<UObject>, FString> SourcePaths;
    UPROPERTY(BlueprintReadOnly, Category = "SC") TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;
    /** Mesh slots driven by scene controls.engine_glow (recorded at import, saved with a prepared level). */
    UPROPERTY() TArray<FSCEngineGlowSlot> EngineGlowSlots;
    /** Record a mesh material slot as engine-glow driven (Thruster: index in Thrusters, or INDEX_NONE). */
    void RecordEngineGlowSlot(UMeshComponent* Component, int32 Slot, int32 Thruster = INDEX_NONE);
    /** Sets the engine-glow control value (package units, clamped to its range); see EngineGlowToEmissive. */
    UFUNCTION(BlueprintCallable, Category = "SC") void SetEngineGlow(float Strength);
    /** Re-applies the active engine-glow or thruster-preview strength after paint swaps (SetPaint / SetPaintColors). */
    void ReapplyEngineGlow();
    UPROPERTY() TArray<FSCThrusterBinding> Thrusters;
    UPROPERTY(Transient) ESCThrusterPreviewMode ThrusterPreview = ESCThrusterPreviewMode::Minimum;
    UPROPERTY(Transient) bool bThrusterPreviewActive = false;
    /** WP-F8 §8 (findings r11-11, r12-3): the placement binding — the prepared record's placement id the game's scenario
     *  set on this ship when it loaded it for that placement (INDEX_NONE: none). Read back by the contact gate, never taken
     *  from a command line. */
    UPROPERTY(Transient) int32 ScenarioPlacement = INDEX_NONE;
    bool SetThrusterPreview(ESCThrusterPreviewMode Mode);
    UPROPERTY(BlueprintReadOnly, Category = "SC") TObjectPtr<USCClipCatalog> ClipCatalog;
    /** The environment state its rigs were last posed in (FSCEnvironment::SetState: open, closed, bind); saved, so a
     *  prepared level loaded for another state is posed again. */
    UPROPERTY() FString PresentedState;
    UPROPERTY(BlueprintReadOnly, Category = "SC") FSCSceneManifest Manifest;
    /** Anchors of instances that carry an id (player-kit items), by id. */
    UPROPERTY() TMap<FString, TObjectPtr<USceneComponent>> InstanceAnchors;
    UPROPERTY() TObjectPtr<USceneComponent> RootItemAnchor;
    /** Helper frames of those instances, by id: port alignment re-parents items at run time (stow <-> hand). */
    UPROPERTY() TMap<FString, FSCInstanceHelpers> InstanceHelpers;
    /** Helper frames of nested-assembly entries (a personal weapon's attachments: optics, magazines), which carry no
     *  id, by their anchor (anchor space, as InstanceHelpers): an optic's sight helper replaces the weapon's own. */
    UPROPERTY() TMap<TObjectPtr<USceneComponent>, FSCInstanceHelpers> AttachmentHelpers;
    /** WP-K1: anchors of placed loadout items by port path (SCCargoRecords::PortKey of `children[].port_path`). */
    UPROPERTY() TMap<FString, TObjectPtr<USceneComponent>> PortAnchors;
    /** WP-K1: per Manifest.InventoryContainers entry (null when unresolved), the container entity's frame: axes X = SC y,
     *  Y = SC x, Z = SC z, cm (the frame placed items use). On its parent item's helper/bone, so it follows the rig. */
    UPROPERTY() TArray<TObjectPtr<USceneComponent>> InventoryAnchors;
    /** WP-K1: the rig of the item owning each inventory container (its parent item; an interior grid: a linked entity's),
     *  whose Mannequin fragments open/close it. Null when the owner has none. */
    UPROPERTY() TArray<TObjectPtr<USCRigComponent>> InventoryOwnerRigs;
    /** Anchor-relative transform that puts Helper (instance Id) on a joint frame plus Offset (native SC, row form). */
    bool PortRelative(const FString& Id, const FString& Helper, const FMatrix& Offset, FTransform& Out) const;
    UPROPERTY(BlueprintReadOnly, Category = "SC") FString SessionPath;
};
