#pragma once

#include "CoreMinimal.h"

class FJsonObject;

/** Audio presentation input. Normalized thrust is 0 at idle and 1 at full thrust. */
struct FSCEngineAudioInput
{
    FName Group;
    float Thrust = 0.f;
    bool bBoost = false;
};

struct FSCEngineAudioParameter
{
    FString Name, Source, Behavior;
    TOptional<float> Default;
    float Attack = 0.f, Release = 0.f, ClampBelow = 0.f, Lerp = 0.f;
    bool bPlayerOnly = false;
};

/** A ship-wide, thruster-port or container-local audio object, with its authored events and bindings. */
struct FSCEngineAudioEmitter
{
    FName Group, Bone;
    FString Port, Point, Room;
    FString TimeSinceBoostOn, TimeSinceBoostOff;
    int32 Interior = INDEX_NONE;
    FVector Position = FVector::ZeroVector, Offset = FVector::ZeroVector;
    float SpoolSeconds = 0.f;
    bool bInactive = false;
    TMap<FString, FString> Events;
    TMap<uint32, uint32> Switches;
    TArray<FSCEngineAudioParameter> Parameters;

    static void Parse(const TSharedPtr<FJsonObject>& Root, TArray<FSCEngineAudioEmitter>& Emitters);
};

/** Game-thread RTPC values shared by the posts of one audio object. */
struct FSCEngineAudioControls
{
    TMap<FString, float> Values;
    uint32 Revision = 0;
};

struct FSCEngineAudioPlayback
{
    TSharedPtr<FSCEngineAudioControls> Controls;
    FSCEngineAudioInput Input;
    int32 Loop = INDEX_NONE, Start = INDEX_NONE, Spool = INDEX_NONE, Boost = INDEX_NONE, BoostLoop = INDEX_NONE;
    int32 Stop = INDEX_NONE, Shutdown = INDEX_NONE, BoostEnd = INDEX_NONE, BoostStop = INDEX_NONE;
    float SpoolElapsed = 0.f;
    double LastBoostOn = -1.0, LastBoostOff = -1.0;
    bool bDirty = true;
};
