// The player's use of a placed usable (WP-P6-4): sits down on a sofa or lies down on a bed, stays, and gets up.
#pragma once

#include "Engine/EngineTypes.h"
#include "SCTraversalClips.h"
#include "SCUsableRecords.h"

class ASCFirstPersonCharacter;
class ASCVehicle;
class USceneComponent;
struct FSCUsableTarget;

class FSCUsableRuntime
{
public:
    /** Start Interaction at the point of the usable under the crosshair, or end the use. False: nothing to do here. */
    bool Interact(ASCFirstPersonCharacter& Character, FName Interaction = NAME_None);
    void Tick(ASCFirstPersonCharacter& Character, float Delta);
    bool ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels);
    /** A movement key while in use: gets up where the data says that it does. */
    void Move(ASCFirstPersonCharacter& Character);
    void Stop(ASCFirstPersonCharacter& Character);
    bool OwnsMovement() const { return Phase > EPhase::Holster; }
    bool IsActive() const { return Phase != EPhase::Walk; }
    /** What E does in the present use (empty: nothing, a clip is playing). */
    FString Prompt() const;
    FString State() const;
    /** Why Interaction cannot be started at that point (empty: it can). */
    static FString Refusal(const ASCFirstPersonCharacter& Character, const FSCUsableTarget& Usable, int32 Point, FName Interaction);
    /** Why the player cannot start a use now (empty: they can). */
    static FString Unready(const ASCFirstPersonCharacter& Character);

    /** The game's choice among the options of a fragment: the clip whose start is nearest to where the player is. It looks at
     *  neither the direction nor the name (StarCitizen.exe 4.10.201.48085 sub_1461ea4c0). INDEX_NONE without a start. */
    static int32 Nearest(TConstArrayView<TOptional<FTransform>> Places, FVector At);
    /** Where the actor starts a clip whose motion (from its first frame to its last) ends at End. */
    static FTransform StartOf(const FTransform& Motion, const FTransform& End) { return Motion.Inverse() * End; }
    /** The view of a body at rest: where the head of its pose looks, inside the limits of the place. */
    static FRotator RestView(FVector Look, const FSCUsableSlot& Slot);

private:
    enum class EPhase : uint8 { Walk, LoadClips, Holster, Enter, Use, Exit };

    void Begin(ASCFirstPersonCharacter& Character);
    void StartExit(ASCFirstPersonCharacter& Character);
    /** Begins the way out among Options that ends nearest to where the player came from and has room; false: none has. */
    bool TakeWayOut(ASCFirstPersonCharacter& Character, const TArray<FSCSeatAction>& Options, bool bBack);
    void Finish(ASCFirstPersonCharacter& Character);
    void StartClip(EPhase NewPhase, const FSCSeatAction& Next);
    void Settle();
    void Release(ASCFirstPersonCharacter& Character);
    /** The pose of the body in use: the first that has its clip. */
    const FSCSeatAction* Rested() const;
    const FSCPlayerClip* Clip(const FSCSeatAction& Of) const;
    FTransform Motion(const ASCFirstPersonCharacter& Character, const FSCSeatAction& Of, float Seconds) const;
    FTransform InUse() const;
    /** Where the actor is Seconds into a way out: along a clip that gets up, or back along one that sits down. */
    FTransform Leaving(const ASCFirstPersonCharacter& Character, const FSCSeatAction& Of, float Seconds, bool bBack) const;
    const FSCUsableTarget* Target() const;

    EPhase Phase = EPhase::Walk;
    TWeakObjectPtr<ASCVehicle> Host, Kit;
    TWeakObjectPtr<USceneComponent> Anchor;
    FSCUsableSlot Slot; // the place and the use, kept: a level's list of usables may change below them
    FSCUsableUse Use;
    FSCSeatAction Action;
    FSCTraversalClips Request;
    FSCPlayerClipMap Clips;
    float Clock = 0.f, Rise = 0.f;
    bool bSavedControllerYaw = false, bBackwards = false;
    ECollisionEnabled::Type SavedCollision = ECollisionEnabled::QueryAndPhysics;
    FTransform BodyInActor = FTransform::Identity, Start = FTransform::Identity;
    FRotator RelativeView = FRotator::ZeroRotator, Rest = FRotator::ZeroRotator;
};
