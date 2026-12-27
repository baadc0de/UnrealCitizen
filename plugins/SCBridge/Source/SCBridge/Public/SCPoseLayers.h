// WP-P2: the poses of a held weapon, layered over the body as the game's action controller and skeleton parameters say:
// the additive that turns one hold into another, the hold of the upper body, the aim pose by direction, the weapon's own
// grip for the other hand, the hands; and last both arms drawn to their targets. Plain functions on a local pose (no
// UObjects); FSCPlayerAnimator plays the body below and the one-shots between. Every joint and clip comes from the kit.
#pragma once
#include "CoreMinimal.h"
#include "SCPlayerKit.h"

struct FSCPlayerClip;
using FSCPlayerClipMap = TMap<FName, TSharedPtr<const FSCPlayerClip>>;

class SCBRIDGE_API FSCPoseLayers
{
public:
    void Init(const FSCPlayerKit& Kit, const FSCPlayerClipMap& Clips, const TMap<FString, int32>& Bones, const TArray<int32>& Parents,
              const TArray<FTransform>& RefPose);
    /** How far the weapon is on its way to the eye when the frame ends, and how long the whole way takes. */
    struct FAiming
    {
        bool bAimed = false;
        float Seconds = 0, Progress = 0;
    };
    /** Chooses what every scope plays while the state's Fragment runs, and moves their clocks and blends. */
    void Advance(const FSCMotionState* State, FName Fragment, const FAiming& Aiming, float DeltaSeconds);
    /** Applies the scopes that start on a skeleton layer from First to Last. Direction: where the player looks, a unit
     *  vector in component space. */
    void Apply(int32 First, int32 Last, const FVector& Direction, TArray<FTransform>& Pose);
    int32 AimLayer() const { return Rig.AimLayer; }
    /** How much of the direction the aim poses take care of (0: this state has none, 1: all). */
    float AimWeight() const;
    /** Turns the head, its joints in equal shares, until the direction joint looks along Direction. */
    void TurnHead(const FVector& Direction, float Weight, TArray<FTransform>& Pose) const;
    /** The joint that carries the weapon and the hands' targets (INDEX_NONE: the rig names none). */
    int32 Carrier() const { return CarrierBone; }
    /** Where Place, on the weapon in the hand of WeaponJoint, is from the carrier once that arm is at its target. */
    FTransform OnCarrier(FTransform Place, int32 WeaponJoint, const TArray<FTransform>& Pose) const;
    /** Draws every limb of the rig's list to its target, in the list's order. */
    void DrawLimbs(TArray<FTransform>& Pose);
    /** How far the hands were from their targets after DrawLimbs, the farthest one, cm (-1: none was drawn). */
    float LimbError() const { return Error; }
    FString Describe() const;

    /** The poses around a direction and how much each counts, the sum is 1. Directions: (yaw, pitch) of the poses, radians,
     *  yaw left positive, in three rows from up to down, each from right to left. */
    static void Around(TConstArrayView<FVector2f> Directions, float Yaw, float Pitch, TArray<TPair<int32, float>, TInlineAllocator<4>>& Out);
    /** The game's arm solution ("3BAS"): bends the elbow, turns the upper arm, then the clavicle, until the hand is at Goal
     *  (component space); the hand takes the goal's rotation. Hand's three ancestors are forearm, upper arm and clavicle.
     *  The elbow keeps to an inside angle of 41 to 139 degrees unless the pose is beyond that already. */
    static void SolveArm(const TArray<int32>& Parents, int32 Hand, const FTransform& Goal, TArray<FTransform>& Pose);
    /** Turns the joints of Chain by Step each, a rotation in component space (they add up from the chain's top). */
    static void Turn(const TArray<int32>& Parents, TConstArrayView<int32> Chain, const FQuat& Step, TArray<FTransform>& Pose);
    static FTransform ComponentSpace(const TArray<int32>& Parents, const TArray<FTransform>& Pose, int32 Bone);
    /** Rotation and place of Into, Alpha of the way to With's. */
    static void Mix(FTransform& Into, const FTransform& With, float Alpha);
    /** The first coordinate, in metres, of a joint's own place in the game's axes: how the clips say a weight. */
    static float AuthoredWeight(const FTransform& Local);

private:
    struct FSource
    {
        int32 Overlay = INDEX_NONE;
        float Clock = 0, Weight = 0;
        bool bLeaving = false;
        float FadeSeconds = -1; // below 0: the clip's own
    };
    struct FScope
    {
        FName Name;
        int32 FirstLayer = 0;
        TArray<FSource> Sources; // oldest first
    };
    struct FRule
    {
        FSCPoseRig::ERule Rotation = FSCPoseRig::ERule::Excluded, Position = FSCPoseRig::ERule::Excluded;
        bool bInLook = false;
    };
    struct FLimb
    {
        int32 End = INDEX_NONE, Target = INDEX_NONE, Weight = INDEX_NONE;
    };
    const FSCPlayerClip* Clip(FName Name) const;
    bool IsPlayable(const FSCMotionOverlay& Overlay) const;
    /** What is seen of source I once the newer ones cover it. */
    static float Seen(const FScope& Scope, int32 I);
    /** Out: Base with the poses of an aim clip for Direction. */
    void Aim(const FSCPlayerClip& Clip, const FVector& Direction, const TArray<FTransform>& Base, TArray<FTransform>& Out) const;

    const FSCPlayerKit* Kit = nullptr;
    FSCPoseRig Rig;
    FSCPlayerClipMap Clips;
    TArray<int32> Parents, HeadChain; // the direction joint first, then upwards
    TArray<FRule> Rules;              // by bone
    TArray<FLimb> Limbs;
    TArray<FScope> Scopes;            // in the order of their layers
    TMap<FName, TArray<FVector2f>> Directions;
    TArray<int32> WeightBones;        // by overlay: its WeightJoint's bone
    TArray<FTransform> Base, Aimed;
    int32 DirectionBone = INDEX_NONE, CarrierBone = INDEX_NONE;
    float Error = -1;
    bool bStarted = false;
};
