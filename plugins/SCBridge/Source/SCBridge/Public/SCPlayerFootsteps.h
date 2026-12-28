// Footstep records and contact detection from the animated body's foot bones.
#pragma once

#include "CoreMinimal.h"

struct SCBRIDGE_API FSCFootstepTriggers
{
    FString Down, Up;
};
SCBRIDGE_API FArchive& operator<<(FArchive& Ar, FSCFootstepTriggers& Triggers);

struct SCBRIDGE_API FSCJumpViewSounds
{
    struct FSound { FString Trigger; FName Bone; };
    FSound FirstPerson, ThirdPerson;
};
SCBRIDGE_API FArchive& operator<<(FArchive& Ar, FSCJumpViewSounds& Sounds);

struct SCBRIDGE_API FSCJumpLandingSound
{
    float MinSpeed = 0.f;
    FSCJumpViewSounds Sounds;
};
SCBRIDGE_API FArchive& operator<<(FArchive& Ar, FSCJumpLandingSound& Landing);

struct SCBRIDGE_API FSCFootstepDefinition
{
    FString Name, SpeedParameter, ViewRotationParameter;
    TArray<FName> Bones;
    FName DefaultSurface;
    double MovementCm = 0, RotationRadians = 0, RelativeSpeed = 0, HeightCm = 0;
    float SpeedMin = 0, SpeedMax = 0;
    FSCFootstepTriggers Footwear;
    TMap<FName, FSCFootstepTriggers> Surfaces;
    TMap<FString, float> Parameters;
    FSCJumpViewSounds JumpTakeoff;
    TArray<FSCJumpLandingSound> JumpLandings;

    FName ResolveSurface(FName Surface) const { return Surfaces.Contains(Surface) ? Surface : DefaultSurface; }
    void SetPoseParameters(TMap<FString, float>& Post, bool bLocalPlayer, bool bFirstPerson, bool bCrouched, float YawRate) const;
    static bool Parse(const TSharedPtr<class FJsonObject>& Object, FSCFootstepDefinition& Out);
};

enum class ESCFootContact : uint8 { None, Lift, Plant };

struct SCBRIDGE_API FSCFootContact
{
    static bool CanTrack(bool bActionPose, bool bOnGround) { return !bActionPose && bOnGround; }
    ESCFootContact Advance(const FSCFootstepDefinition& Definition, const FTransform& Foot, const FVector& TravelDirection, bool bWalking);
    TOptional<FName> Surface; // the raw surface of the current plant, reused on lift

private:
    FTransform Low = FTransform::Identity;
    FVector Front = FVector::ZeroVector;
    double PeakHeight = 0;
    bool bSampled = false, bSwing = false;
};

SCBRIDGE_API FArchive& operator<<(FArchive& Ar, FSCFootstepDefinition& Definition);
