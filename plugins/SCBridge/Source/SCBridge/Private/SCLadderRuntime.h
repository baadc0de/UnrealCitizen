// First-person ownership of a single authored ladder traversal.
#pragma once

#include "Engine/EngineTypes.h"
#include "SCLadderRecords.h"
#include "SCTraversalClips.h"

class ASCFirstPersonCharacter;
class ASCVehicle;

class FSCLadderRuntime
{
public:
    void Tick(ASCFirstPersonCharacter& Character, float Delta);
    bool Interact(ASCFirstPersonCharacter& Character);
    /** Whether E would mount a ladder now (the approach Interact takes, without its side effects): WP-I1-4's prompt. */
    bool CanMount(const ASCFirstPersonCharacter& Character) const { return FindApproach(Character, false).Index != INDEX_NONE; }
    bool ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels);
    void SetView(ASCFirstPersonCharacter& Character, const FRotator& WorldView);
    void Jump(ASCFirstPersonCharacter& Character);
    bool OwnsMovement() const;
    bool HasStandingApproach() const { return ReturnToApproach.IsSet(); }
    void Stop(ASCFirstPersonCharacter& Character);
    FString State() const;

private:
    friend struct FSCLadderTestFixture;
    enum class EPhase : uint8 { Walk, Mount, Climb, Look, SlideEnter, Slide, SlideStop, Dismount };
    enum class EEntry : uint8 { Bottom, Top, Front, Left, Right, Jump, Fall };
    struct FApproach
    {
        int32 Index = INDEX_NONE;
        ASCVehicle* Vehicle = nullptr;
        EEntry Entry = EEntry::Bottom;
        float FacingSign = 1.f;
        float Height = 0.f;
    };

    FApproach FindApproach(const ASCFirstPersonCharacter& Character, bool bAutomatic) const;
    bool TryMount(ASCFirstPersonCharacter& Character, const FApproach& Approach);
    bool HaveClips(ASCFirstPersonCharacter& Character, const FSCLadderDefinition& Data);
    bool FindTopContact(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, float& At, float& Sign) const;
    bool TopPathBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
        float At, float Sign, const FTransform& BodyOffset) const;
    FTransform OnLadder(const FSCLadderAnchor& Ladder, float Height) const;
    FTransform RootMotion(const ASCFirstPersonCharacter& Character, const FSCPlayerClip& Clip, float Seconds) const;
    float ClimbSample(const FSCPlayerClip& Clip) const;
    bool TryDismount(ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder, bool bTop, bool bSlide = false);
    bool PathBlocked(const ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder,
        FVector From, FVector To, bool bOnLadder) const;
    void StopSlide(const FSCLadderAnchor& Ladder);
    void UpdateAirbornePose(ASCFirstPersonCharacter& Character, float Delta);
    void SetRelativeView(ASCFirstPersonCharacter& Character, FRotator View);
    void StartAction(const FSCLadderAnchor& Ladder, FName State, EPhase NewPhase);
    void Restore(ASCFirstPersonCharacter& Character, bool bFalling = false);
    bool ReleaseAirCatch(ASCFirstPersonCharacter& Character, const FSCLadderAnchor& Ladder);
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
    ECollisionEnabled::Type SavedCollision = ECollisionEnabled::QueryAndPhysics;
    float FacingSign = 1.f, Height = 0.f, Velocity = 0.f, ActionClock = 0.f, Cycle = 0.f;
    float RemountDelay = 0.f;
    FVector AnchorVelocity = FVector::ZeroVector;
    FVector AirApproachInAnchor = FVector::ZeroVector;
    FRotator RelativeView = FRotator::ZeroRotator;
    FTransform BodyInActor = FTransform::Identity;
    FTransform Start = FTransform::Identity, End = FTransform::Identity;
    TOptional<FTransform> ReturnToApproach;
    FTransform LastHostFrame = FTransform::Identity;
    FTransform PreviousAnchor = FTransform::Identity, AnchorInHost = FTransform::Identity;
};
