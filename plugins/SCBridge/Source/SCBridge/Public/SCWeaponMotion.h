// WP-P2: how a held weapon moves before its holder: its place at the hip and at the eye, the sway behind a turn, the kick of
// a first step, the bob of the walk. The numbers are the weapon's own procedural animation record (`weapons[].motion`);
// FSCPlayerAnimator applies the result to the joint that carries the weapon, before both arms are solved to it. Then the
// player's breath moves it (`motion.breathing`), the same for every weapon. Plain C++.
#pragma once
#include "CoreMinimal.h"
#include "Math/RandomStream.h"

class FJsonObject;

/** The record of one weapon, as authored: the game's axes (X right, Y forward, Z up), degrees; lengths as each clip has them. */
struct SCBRIDGE_API FSCWeaponMotionSet
{
    /** A curve from 0 to 1 through keys with handles (the points: handle before, key, handle after, for each key). */
    struct SCBRIDGE_API FCurve
    {
        float Max = 0;
        TArray<FVector2f> Points;
        float At(float X) const;
        bool operator==(const FCurve&) const = default;
    };
    struct FPose
    {
        FVector3f Position = FVector3f::ZeroVector, Rotation = FVector3f::ZeroVector; // metres, degrees
        /** The weapon's sight comes onto the view axis: its place across the axis is taken off Position. */
        bool bToSight = false;
        /** The change to this pose takes TimeFactor times the weapon's aiming time, or BlendTime for a weapon without one. */
        float TimeFactor = 1, BlendTime = 0;
        FCurve PositionCurves[3], RotationCurves[3];
        bool operator==(const FPose&) const = default;
    };
    struct FSway
    {
        float EaseIn = 0, EaseOut = 0;                              // 1/s, of the look
        float Gain = 0, LowPass = 0, Exponent = 1, Front = 1;       // of the kick
        float FallScale = 0;
        bool bHoldSide = false;
        FVector2f LookOffset = FVector2f::ZeroVector;               // cm
        FVector3f TurnRotation = FVector3f::ZeroVector, TiltRotation = FVector3f::ZeroVector;
        FVector3f KickOffset = FVector3f::ZeroVector;               // cm
        FVector3f SideRotation = FVector3f::ZeroVector, FrontRotation = FVector3f::ZeroVector;
        bool operator==(const FSway&) const = default;
    };
    struct FBob
    {
        float Rise = 0, RiseNoise = 0, Side = 0, SideNoise = 0;     // cm
        float Frequency = 0, FrequencyNoise = 0, Phase = 0, MinTime = 0;
        float MinSpeed = 0, MaxSpeed = 0;                           // m/s
        FVector3f SideRotation = FVector3f::ZeroVector, RiseRotation = FVector3f::ZeroVector;
        float SideRotationNoise = 0, RiseRotationNoise = 0;
        bool operator==(const FBob&) const = default;
    };
    /** What holds while the holder's state has every value of Filters (kind of state -> value). */
    struct FSetup
    {
        TMap<FString, FString> Filters;
        TArray<FPose> Pose; // each one or none
        TArray<FSway> Sway;
        TArray<FBob> Bob;
    };
    /** Seconds from the hip to the sights; 0: the weapon has no aiming action of its own. */
    float AimSeconds = 0;
    /** Added to the way of the eye to the sights (metres): it goes ahead by the sight's place on the weapon, which the weapon's
     *  own motion does not change, and by this. */
    FVector3f EyeOffset = FVector3f::ZeroVector;
    TArray<FSetup> Setups;

    static FSCWeaponMotionSet Parse(const TSharedPtr<FJsonObject>& Motion);
    /** For each kind the first set-up that fits State and has one (null: none). */
    void Find(const TMap<FString, FString>& State, const FPose*& Pose, const FSway*& Sway, const FBob*& Bob) const;
};

/** How the breath of a rested player moves the weapon (there is no stamina yet that would make them breathe harder). */
struct SCBRIDGE_API FSCBreathingSet
{
    /** A share of a full breath, in metres or radians, times a curve for each axis over the breath (0..1: in, then out). */
    struct FPart
    {
        float Hip = 0, Eye = 0;
        FSCWeaponMotionSet::FCurve Curves[3];
        FVector At(float Phase, float Aimed) const;
        bool operator==(const FPart&) const = default;
    };
    /** Seconds to breathe in, and as long to breathe out; 0: the kit has no breathing. */
    float HalfSeconds = 0;
    /** How deep the breaths are, of a full one. */
    float Depth = 0;
    FPart Place, Turn;
    /** The joint about which Turn turns the weapon (empty: the weapon's own). */
    FString Pivot;
    bool operator==(const FSCBreathingSet&) const = default;
    static FSCBreathingSet Parse(const TSharedPtr<FJsonObject>& Breathing);
};

class SCBRIDGE_API FSCWeaponBreath
{
public:
    void Advance(const FSCBreathingSet& Set, bool bAimed, float DeltaSeconds);
    /** The offset of the weapon's joint in its own axes, the game's (metres). Pivot: the place of that joint from it. */
    FTransform Native(const FSCBreathingSet& Set, const FVector& Pivot) const;

private:
    bool bOut = false;
    float Way = 0;              // of the half breath, 0..1
    float From = 0, To = 0;     // depth at its start and its end: every breath is a little different
    float Aimed = 0;            // 0 hip, 1 eye
    FRandomStream Noise{0xB4};
};

class SCBRIDGE_API FSCWeaponMotion
{
public:
    struct FInput
    {
        float DeltaSeconds = 0;
        float PitchRate = 0, YawRate = 0;            // of the player's look, rad/s, up and left positive
        FVector2f Move = FVector2f::ZeroVector;      // where the player wants to go: right, forward, up to 1
        FVector Velocity = FVector::ZeroVector;      // m/s, Z up
        float Cycle = -1;                            // 0..1 of the walk that plays; below 0: none
        FVector Sight = FVector::ZeroVector;         // the sight from the joint that carries the weapon, metres
        TMap<FString, FString> State;
    };
    void Reset() { *this = FSCWeaponMotion(); }
    /** Moves everything on by a frame; Set null: a weapon without a record, the motion fades out. */
    void Advance(const FSCWeaponMotionSet* Set, const FInput& Input);
    /** The offset of the weapon's joint in its parent's axes, the game's (metres). */
    FTransform Native() const;
    /** The same for a joint of an imported skeleton (centimetres). */
    FTransform Local() const { return ToJoint(Native()); }
    static FTransform ToJoint(const FTransform& Native);
    /** A place in such a joint's space, in the game's axes and metres. */
    static FVector ToGame(const FVector& InJoint);
    /** How far the eye has gone ahead of the player's head towards the sights, Progress of the way there (0..1): in the
     *  view's axes, X ahead, Y right, Z up, centimetres. Sight: as in FInput. */
    static FVector EyeShift(const FSCWeaponMotionSet& Set, const FVector& Sight, float Progress);
    FString Describe() const;

    /** Angles about X, then Y, then Z, in degrees, right-handed. */
    static FQuat Turn(const FVector& Degrees);

private:
    /** Follows a target without overshooting (critically damped), as the game smooths every part. */
    struct FSmooth
    {
        FVector Place = FVector::ZeroVector, PlaceVelocity = FVector::ZeroVector;
        FVector4 Rotation = FVector4(0, 0, 0, 1), RotationVelocity = FVector4(0, 0, 0, 0);
        void FollowPlace(const FVector& Target, double DeltaSeconds);
        void FollowRotation(FQuat Target, double DeltaSeconds);
        FTransform Get() const { return FTransform(FQuat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W).GetNormalized(), Place); }
    };
    void AdvancePose(const FSCWeaponMotionSet::FPose* Pose, float AimSeconds, const FInput& Input);
    void AdvanceSway(const FSCWeaponMotionSet::FSway& Sway, const FInput& Input);
    void AdvanceBob(const FSCWeaponMotionSet::FBob& Bob, const FInput& Input);

    // The pose
    TOptional<FSCWeaponMotionSet::FPose> To;
    FVector FromPlace = FVector::ZeroVector, FromAngles = FVector::ZeroVector, Place = FVector::ZeroVector, Angles = FVector::ZeroVector;
    float PoseTime = 0, PoseDuration = 0;
    // The sway
    float Turned = 0, Tilted = 0, Front = 0, Side = 0;
    FVector2f Filtered = FVector2f::ZeroVector;
    FSmooth Look, Kick, Bobbing;
    // The bob
    float Run = 0, Swing = 1;
    float Chance[5] = {}; // 0..1, drawn anew for every sweep
    FRandomStream Noise{0x5C};
};
