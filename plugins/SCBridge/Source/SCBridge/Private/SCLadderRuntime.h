// First-person ownership of a single authored ladder traversal.
#pragma once

#include "Engine/EngineTypes.h"
#include "SCInteractionPrompt.h"
#include "SCLadderRecords.h"
#include "SCTraversalClips.h"

class ASCFirstPersonCharacter;
class ASCVehicle;

class FSCLadderRuntime
{
public:
    void Tick(ASCFirstPersonCharacter& Character, float Delta);
    bool Interact(ASCFirstPersonCharacter& Character);
    /** What E does on the ladder, including why it can't release in a tight space. */
    FSCPromptOption ActivePrompt(const ASCFirstPersonCharacter& Character) const;
    FString ControlsHint() const;
    /** Whether E would mount a ladder now (the approach Interact takes, without its side effects): WP-I1-4's prompt. */
    bool CanMount(const ASCFirstPersonCharacter& Character, FString* Refusal = nullptr) const;
    bool ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels);
    void SetView(ASCFirstPersonCharacter& Character, const FRotator& WorldView);
    void Jump(ASCFirstPersonCharacter& Character);
    bool OwnsMovement() const;
    void Stop(ASCFirstPersonCharacter& Character);
    FString State() const;

private:
    friend struct FSCLadderTestFixture;
    enum class EPhase : uint8 { Walk, Mount, Climb, Look, SlideEnter, Slide, SlideStop, Dismount };
    enum class EEntry : uint8 { Bottom, Top, Jump, Fall, Middle };
    struct FApproach
    {
        int32 Index = INDEX_NONE;
        ASCVehicle* Vehicle = nullptr;
        EEntry Entry = EEntry::Bottom;
        float FacingSign = 1.f;
        float Height = 0.f;
        int32 MidEntry = INDEX_NONE;
        double Distance = 0.;
        double HeightError = 0.;
    };
    using FApproaches = TArray<FApproach, TInlineAllocator<8>>;
    /** A middle deck beside the climber: the contact its get-off clip starts from and the place it ends at. */
    struct FStepOff
    {
        bool bRight = false;
        float Height = 0.f;
        FName Action;
        FTransform Landing = FTransform::Identity; // in the ladder's frame
    };
    struct FMount
    {
        FName Action;
        float Height = 0.f;
        float FacingSign = 1.f;
        float ClipRise = 0.f;
        float Cycle = 0.f;
        float TopOffset = 0.f;
    };

    FApproach FindApproach(const ASCFirstPersonCharacter& Character, bool bAutomatic,
        FMount* Plan = nullptr, FString* Refusal = nullptr) const;
    TOptional<FMount> CheckMount(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
        const FApproach& Approach, const FTransform& BodyOffset, const TCHAR*& Reason) const;
    bool TryMount(ASCFirstPersonCharacter& Character, bool bAutomatic);
    bool HaveClips(ASCFirstPersonCharacter& Character, const FSCLadderDefinition& Data);
    bool FindTopContact(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, const FTransform& BodyOffset,
        FMount& Mount, const TCHAR*& Reason) const;
    bool TopApproachBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, const FVector& Contact) const;
    bool TopPathBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
        float At, float Sign, const FTransform& BodyOffset, float TopOffset) const;
    /** Middle entries in reach and in view. Input must also lead to them when it is nonzero. Vectors are in the ladder's frame. */
    void AddMiddleApproaches(FApproaches& Candidates, FApproach Approach, const FSCLadderAnchor& Ladder,
        const FVector& Feet, const FVector& Forward, const FVector& Input) const;
    /** The contact and the clip of a middle entry; false when the way of that clip is not free. */
    bool FindMiddleContact(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
        const FSCLadderMidEntry& Entry, const FTransform& BodyOffset, FMount& Mount) const;
    /** The middle deck within the climber's reach that a clip can put him on: on the side he looks to, else on the other. */
    TOptional<FStepOff> FindStepOff(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder) const;
    TOptional<FStepOff> FindLanding(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, bool bRight, float At) const;
    /** The centre of a free, upright capsule on a walkable floor near the clip's end. */
    TOptional<FVector> StandingPlace(const ASCFirstPersonCharacter& Character, const FVector& Centre, double ExtraDrop = 0.) const;
    /** Where a climb up ends when the record ends it at the highest middle deck. */
    TOptional<float> HighestDeck(const FSCLadderAnchor& Ladder) const;
    bool ActionBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, const FSCLadderAction& Motion,
        const FTransform& From, const FTransform& To, const FTransform& BodyOffset, const FPlane& Deck, bool bMount) const;
    const FSCPlayerClip* LoadedClip(const ASCFirstPersonCharacter& Character, const FSCLadderDefinition& Data, FName State) const;
    FTransform OnLadder(const FSCLadderAnchor& Ladder, float Height) const;
    FTransform RootMotion(const ASCFirstPersonCharacter& Character, const FSCPlayerClip& Clip, float Seconds) const;
    float ClimbSample(const FSCPlayerClip& Clip, float Shift = 0.f) const;
    FName TopExitAction(const ASCFirstPersonCharacter& Character, const FSCLadderDefinition& Data, int32 Direction) const;
    void RefreshClimbPose(ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder);
    bool TryDismount(ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, bool bTop, bool bSlide = false);
    /** The deck plane clips the part of the capsule that passes below the edge during a transfer. */
    bool PathBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
        FVector From, FVector To, bool bOnLadder, TOptional<FPlane> Deck = {}) const;
    void StopSlide(const FSCLadderAnchor& Ladder);
    void UpdateAirbornePose(ASCFirstPersonCharacter& Character, float Delta);
    void SetRelativeView(ASCFirstPersonCharacter& Character, FRotator View);
    void StartAction(const FSCLadderAnchor& Ladder, FName State, EPhase NewPhase);
    void Restore(ASCFirstPersonCharacter& Character, bool bFalling = false);
    TOptional<FVector> AirReleasePlace(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder) const;
    void Recover(ASCFirstPersonCharacter& Character, bool bVoluntary = false);

    EPhase Phase = EPhase::Walk;
    FName Action;
    FSCLadderAction Airborne, FallLoop;
    FSCTraversalClips Request;
    FSCPlayerClipMap Clips;
    TArray<float> ClimbHeights;
    TWeakObjectPtr<ASCVehicle> Host, Kit;
    int32 Active = INDEX_NONE;
    bool bLoading = false, bClipLoadFailed = false, bManualPending = false;
    bool bSavedControllerYaw = false, bNeedFreshInput = false, bSlideHeld = false, bTopDismount = false;
    bool bBlendClimb = false;
    ECollisionEnabled::Type SavedCollision = ECollisionEnabled::QueryAndPhysics;
    float FacingSign = 1.f, Height = 0.f, Velocity = 0.f, ActionClock = 0.f, Cycle = 0.f;
    float RungTopOffset = 0.f;
    float ClimbPhase = 0.f; // half a cycle swaps which foot leads without moving the capsule
    float RemountDelay = 0.f;
    FVector AnchorVelocity = FVector::ZeroVector;
    FVector AirApproachInAnchor = FVector::ZeroVector;
    FRotator RelativeView = FRotator::ZeroRotator;
    FTransform BodyInActor = FTransform::Identity;
    FTransform Start = FTransform::Identity, End = FTransform::Identity;
    TOptional<FTransform> ReturnToApproach;
    TOptional<FStepOff> StepOff; // the climb to that contact is under way
    FTransform LastHostFrame = FTransform::Identity;
    FTransform PreviousAnchor = FTransform::Identity, AnchorInHost = FTransform::Identity;
};
