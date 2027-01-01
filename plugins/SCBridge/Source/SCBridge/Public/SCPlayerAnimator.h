// WP-P2b: plain, unit-testable player animator (no UObjects). Samples body clip sidecars, 2-D Mannequin blend
// spaces with phase-synchronised examples, cross-fades fragments with their exported blend times, layers additive
// and one-shot (select/deselect) fragments, pins the root-motion joint and lays the poses of a held weapon over it
// (SCPoseLayers.h). Output: a local pose for the body skeleton (USCRigComponent::LocalPose).
#pragma once
#include "CoreMinimal.h"
#include "SCPlayerKit.h"
#include "SCPoseLayers.h"

struct FReferenceSkeleton;

/** One body clip, keys converted to UE local space: absolute locals, or deltas for additive clips. A prepared player body
 *  saves it field by field (SCPlayerKitData.cpp): a field added here is added there too. */
struct SCBRIDGE_API FSCPlayerClip
{
    struct FTrack
    {
        int32 Bone = INDEX_NONE;
        TArray<float> RotTimes, PosTimes; // frames
        TArray<FQuat4f> Rot;
        TArray<FVector3f> Pos;
        /** The channel at a frame, held before the first key and after the last; the channel must have a key. */
        FQuat RotationAt(float Frame) const;
        FVector PositionAt(float Frame) const;
    };
    FName Name;
    float Fps = 30, Frames = 0, Duration = 0;
    bool bAdditive = false, bCyclic = false;
    /** A set of poses by direction, one per frame (the sidecar's `directional`), and not a motion. */
    enum class EDirectional : uint8 { None, Aim, Look };
    EDirectional Directional = EDirectional::None;
    TArray<FTrack> Tracks;

    /** BoneIndex maps a sidecar joint name to the body skeleton (INDEX_NONE: not routed). */
    static bool Parse(const FString& Json, TFunctionRef<int32(const FString&)> BoneIndex, FSCPlayerClip& Out, FString& Error);
    /** Absolute clip: overwrite the tracked channels at Seconds (clamped to the clip). */
    void Sample(float Seconds, TArray<FTransform>& Pose) const;
    FTransform SampleBone(int32 Bone, float Seconds, const FTransform& Base) const;
    /** Override the tracked channels with weight Alpha (sparse layer). */
    void Overlay(float Seconds, float Alpha, TArray<FTransform>& Pose) const;
    /** Additive clip: local = delta (parent space) composed with the base; translation adds. */
    void ApplyAdditive(float Seconds, float Alpha, TArray<FTransform>& Pose) const;
};
using FSCPlayerClipMap = TMap<FName, TSharedPtr<const FSCPlayerClip>>;

class FSCPackageSource;
/** Worker-safe: parse the player block of ScenePath and every clip its playable layers reference, routed to the
 *  body skeleton by joint name (Bones: leader rig bone name -> index). Unreadable clips are counted in Failed and
 *  left out (the animator skips layers without a clip). */
SCBRIDGE_API bool SCLoadPlayerKit(const FSCPackageSource& Source, const FString& ScenePath, const TMap<FString, int32>& Bones,
                                  TSharedPtr<FSCPlayerKit>& Kit, TSharedPtr<FSCPlayerClipMap>& Clips, int32& Failed, FString& Error);

/** Blend-space weights: closest point of the authored faces in dimension-normalised parameter space. */
struct SCBRIDGE_API FSCBlendSampler
{
    /** Params indexed like Space.Dimensions. Weights are non-negative and sum to 1 (empty if no usable face). */
    static void Weights(const FSCBlendSpace& Space, TConstArrayView<float> Params, TArray<TPair<int32, float>>& Out);
    /** Input vector for a 2-D locomotion space: MoveSpeed (m/s) and TravelAngle (rad, left positive); other dims 0. */
    static TArray<float> LocomotionParams(const FSCBlendSpace& Space, float Speed, float TravelAngle);
    /** Highest forward (TravelAngle ~ 0) example speed inside the authored MoveSpeed grid; 0 if none. */
    static float NominalForwardSpeed(const FSCBlendSpace& Space);
    /** Whether TravelAngle lies within the angles the space's examples cover. */
    static bool CoversAngle(const FSCBlendSpace& Space, float TravelAngle);
    /** TravelAngle with the +-pi seam made sticky: within Band of pi, an angle on the other side of the seam from
     *  last frame's is continued past pi (the sampler clamps it to that side's edge). Some LIVE spaces author
     *  different foot-lead clips at +pi and -pi; straight backward travel would otherwise alternate between them. */
    static float StickySeamAngle(float Angle, float Previous, float Band = 0.35f);
};

enum class ESCWeaponState : uint8
{
    Unarmed,
    Selecting,
    Armed,
    Deselecting
};
enum class ESCWeaponAction : uint8
{
    None,
    Select,
    Deselect
};
/** Unarmed -> Selecting -> Armed -> Deselecting -> Unarmed. Requests are ignored mid-transition. */
class SCBRIDGE_API FSCWeaponStateMachine
{
public:
    /** What a request for weapon Index (INDEX_NONE: holster) does now. Armed + another index: deselect first,
     *  the other weapon is selected when the deselect ends (Queued). Never changes state. */
    ESCWeaponAction Request(int32 Index) const;
    /** AlreadyElapsed: time of this frame left over after the previous transition ended (queued swap). */
    void BeginSelect(int32 Index, float Seconds, float AlreadyElapsed = 0);
    /** Time past the end of the transition that just ended (valid right after Tick returned its event). */
    float GetOvershoot() const { return FMath::Max(0.f, Elapsed - Duration); }
    void BeginDeselect(float Seconds, int32 Then = INDEX_NONE);
    enum class EEvent : uint8 { None, Selected, Holstered };
    EEvent Tick(float DeltaSeconds);
    ESCWeaponState GetState() const { return State; }
    int32 GetActive() const { return Active; }
    int32 GetQueued() const { return Queued; }
    float GetElapsed() const { return Elapsed; }
    float GetDuration() const { return Duration; }
    static const TCHAR* Name(ESCWeaponState State);
private:
    ESCWeaponState State = ESCWeaponState::Unarmed;
    int32 Active = INDEX_NONE, Queued = INDEX_NONE;
    float Elapsed = 0, Duration = 0;
};

struct SCBRIDGE_API FSCAnimatorInput
{
    FString WeaponChildId; // weapon in hand (selecting/armed/deselecting); empty: unarmed
    bool bFirstPerson = true, bCrouched = false, bFast = false;
    float Speed = 0;       // ground speed, m/s
    float TravelAngle = 0; // rad relative to facing, left positive (Mannequin TravelAngle)
    /** Intended travel direction (movement input), for the run decision; NaN: use TravelAngle. */
    float IntentAngle = std::numeric_limits<float>::quiet_NaN();
    float PitchDegrees = 0; // view pitch, up positive
    float DeltaSeconds = 0;
    /** Where the other hand holds the weapon, relative to the weapon's joint, and the target joints it is written to
     *  (none: the clips' own targets stand). */
    FTransform Grip = FTransform::Identity;
    TArray<int32, TInlineAllocator<2>> GripTargets;
    /** The weapon at the eye, or on its way there. */
    FSCPoseLayers::FAiming Aiming;
    /** The held weapon's own motion (null: it has none), its joint, and its sight from there. */
    const FSCWeaponMotionSet* Motion = nullptr;
    int32 WeaponJoint = INDEX_NONE;
    FTransform Sight = FTransform::Identity;
    float PitchRate = 0, YawRate = 0;       // of the player's look, rad/s, up and left positive
    FVector2f Move = FVector2f::ZeroVector; // where the player wants to go: right, forward, up to 1
    FVector Velocity = FVector::ZeroVector; // m/s, Z up
    bool bAirborne = false;
};

class SCBRIDGE_API FSCPlayerAnimator
{
public:
    /** Stance tags the two capsule states request (Mannequin PlayerTags vocabulary). */
    /** (One declarator per declaration: MSVC rejects comma lists of statics in an exported class, C2487.) */
    static const FString StandTag;
    static const FString CrouchTag;
    /** Fragment ids the animator requests (Mannequin PlayerActions vocabulary). */
    static const FName IdleFragment;
    static const FName MoveFragment;
    static const FName SelectFragment;
    static const FName DeselectFragment;
    /** Below this ground speed (m/s) the idle fragment plays (viewer threshold, not game data). */
    static constexpr float MoveThreshold = 0.05f;

    bool Init(const FSCPlayerKit& Kit, const FReferenceSkeleton& Ref, FSCPlayerClipMap Clips, FString& Error);
    bool IsReady() const { return !Pose.IsEmpty(); }
    void Tick(const FSCAnimatorInput& Input);
    /** Replace locomotion with a body action at a pinned root. The optional direction turns the head chain. */
    void SampleAction(const FSCPlayerClip& Clip, float Seconds, float Blend, float PitchDegrees, TOptional<FVector> HeadDirection = {});
    void BeginActionBlend() { ActionBlendPose = Pose; }
    /** World-joint motion in leader component space, with the action's first sample as the origin. */
    FTransform ActionRootDelta(const FSCPlayerClip& Clip, float Seconds) const;
    /** Difference in height between the kit's two foot joints, with the action root pinned. */
    TOptional<double> ActionFootLead(const FSCPlayerClip& Clip, float Seconds) const;
    /** Where the head looks in an action's pose, in leader component space (the camera joint, against its rest). */
    FVector ActionLook(const FSCPlayerClip& Clip, float Seconds, float RootRotationReference = -1.f) const;
    const TArray<FTransform>& GetPose() const { return Pose; }
    /** Component-space transform of Bone in the current pose. */
    FTransform ComponentSpace(int32 Bone) const;
    /** Start a one-shot fragment (select/deselect) of the state Input resolves to; returns its length in seconds
     *  (0: the state has no playable fragment). */
    float PlayOneShot(FName Fragment, const FSCAnimatorInput& Input, float StartTime = 0);
    /** Seconds into a layer's clip after Clock seconds on its own clock: start time + clock x speed, looped or held. */
    static float LayerSeconds(const FSCMotionLayer& Layer, float ClipDuration, float Clock);
    /** Every clip the fragment's playable layers reference (blend-space examples included) is loaded. */
    bool FragmentReady(const FSCMotionFragment& Fragment) const;
    /** Whether the fast (run) speed tag may be used for this input: it exists and its movement space covers the
     *  intended travel direction. Drives both the animation tag and the capsule's run speed. */
    bool CanRun(const FSCAnimatorInput& Input) const;
    float OneShotProgress() const;
    float OneShotDuration() const { return Running() ? OneShots.Last().Duration : 0.f; }
    /** Walk/run speeds (m/s) for a weapon: nominal forward speeds of the slowest / fastest speed tag. */
    void LocomotionSpeeds(const FString& WeaponChildId, bool bFirstPerson, float& Slow, float& Fast) const;
    /** Character facing in component space (the root-motion joint's native +Y). */
    FVector Forward() const { return ForwardCS; }
    /** Blended travel direction of the locomotion examples, in pose component space. */
    FVector FootTravelDirection() const { return FootTravel.GetSafeNormal2D(); }
    int32 Bone(const FString& Name) const;
    const TArray<int32>& PitchChain() const { return SpineChain; }
    FString Describe() const { return Debug; }
    const FSCPoseLayers& GetLayers() const { return Layers; }
    /** How far the eye is from the camera joint while a weapon is aimed: cm, X along the view, Y right, Z up. */
    const FVector& GetEyeShift() const { return EyeShift; }

private:
    struct FSource
    {
        const FSCMotionFragment* Fragment = nullptr;
        FName Key;          // clip or blend space of the base layer
        float Time = 0;     // clip seconds, or blend-space phase 0..1
        float Clock = 0;    // seconds since the source started (additive layers)
        float Weight = 0, FadeRate = 0;
        bool bFadingIn = false;
    };
    struct FOneShot
    {
        const FSCMotionFragment* Fragment = nullptr;
        float Time = 0, Duration = 0;
        /** How far a layer has come in, and how much of it is left: at its end it holds its last frame and fades out. */
        float In(const FSCMotionLayer& L) const { return L.BlendIn > 0 ? FMath::Clamp(FMath::Min(Time, Duration) / L.BlendIn, 0.f, 1.f) : 1.f; }
        float Left(const FSCMotionLayer& L) const { return Time < Duration ? 1.f : L.BlendOut > 0 ? FMath::Max(0.f, 1 - (Time - Duration) / L.BlendOut) : 0.f; }
        float Covers() const { return In(Fragment->Layers[0]); }
    };
    const FSCMotionState* ResolveState(const FSCAnimatorInput& Input, bool* bFastOut = nullptr) const;
    void SpeedTags(const FString& Weapon, const FString& Stance, bool bFirstPerson, FString& Slow, FString& Fast) const;
    const FSCMotionLayer* BaseLayer(const FSCMotionFragment& F) const;
    void EvaluateSource(FSource& S, const FSCAnimatorInput& Input, TArray<FTransform>& Out, bool bAdvance);
    void ApplyPitch(float Degrees);
    void AdvanceOneShots(float DeltaSeconds);
    void PlayOneShotLayers();
    bool Running() const { return !OneShots.IsEmpty() && OneShots.Last().Time < OneShots.Last().Duration; }
    /** Writes where the weapon wants the other hand; the hold passes from one weapon to the next as the draw comes in. */
    void PlaceGrip(const FSCAnimatorInput& Input);
    /** Moves the joint that carries the weapon as the weapon's own motion says. */
    void MoveWeapon(const FSCAnimatorInput& Input, const FSCMotionState* State);
    float Length(const FSCMotionFragment& F) const;
    const FSCPlayerClip* Clip(FName Name) const;

    const FSCPlayerKit* Kit = nullptr;
    FSCPlayerClipMap Clips;
    TArray<FTransform> RefPose, Pose, Scratch, Scratch2, ActionBlendPose;
    TArray<int32> Parents, SpineChain;
    TMap<FString, int32> BoneIndex;
    int32 RootMotion = INDEX_NONE;
    FVector ForwardCS = FVector::ForwardVector;
    FVector FootTravel = FVector::ZeroVector;
    TArray<FSource> Sources;
    TArray<FOneShot> OneShots; // the last one runs or fades out, the ones before it are being covered by it
    FTransform Grip = FTransform::Identity; // the last weapon's, kept while its poses fade
    TArray<int32, TInlineAllocator<2>> GripTargets;
    FString GripWeapon;
    TArray<int32> GripBones; // every joint a grip may be written to
    TArray<FTransform> GripFrom, GripNow; // by GripBones: at the change of weapon, in the last frame
    FSCPoseLayers Layers;
    FSCWeaponMotion Motion;
    FSCWeaponBreath Breath;
    int32 BreathPivot = INDEX_NONE;
    FVector EyeShift = FVector::ZeroVector;
    FString Debug;
};
