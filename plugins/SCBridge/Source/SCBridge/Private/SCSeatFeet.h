// Foot targets on the occupied seat and dashboard, evaluated after the vehicle's pose.
#pragma once

#include "SCSeatRecords.h"

class USceneComponent;
class USCRigComponent;
struct FSCInstanceHelpers;
struct FSCSceneInstance;
struct FSCPoseRig;

struct FSCSeatLeg
{
    int32 Hip, Knee, Ankle, Contact;
    bool Solve(const TArray<int32>& Parents, const FTransform& Goal, bool bAlign, float Weight,
        const FVector& Forward, TArray<FTransform>& Pose) const;
};

struct FSCSeatFootMount
{
    TWeakObjectPtr<USceneComponent> Anchor;
    TWeakObjectPtr<USCRigComponent> Rig;
    struct FTarget
    {
        FSCSeatActorIK Authored;
        int32 Joint = INDEX_NONE;
        FTransform Helper = FTransform::Identity;
    };
    TArray<FTarget> Targets;
    TArray<FSCSeatJointControl> Controls;

    void Bind(const FSCSceneInstance& Item, USceneComponent* InAnchor, USCRigComponent* InRig,
        const FSCInstanceHelpers* Helpers);
};

class FSCSeatFeet
{
public:
    void Begin(FString InRoute, const FSCSeatFootMount& Seat, const FSCSeatFootMount& Dash);
    void Clear();
    bool IsEmpty() const { return Mounts.IsEmpty(); }
    bool HasControls() const { return !Controls.IsEmpty(); }
    float PlantWeight() const;
    void Apply(USCRigComponent& Body, const FSCPoseRig& Definition, const FVector& Forward, const FVector& Input,
        bool bPlant, float Blend, float DeltaSeconds);
    FString Describe() const;
    static float AdvanceWeight(float Weight, bool bPlant, float DeltaSeconds, float Duration);

private:
    struct FFoot
    {
        FSCSeatLeg Leg;
        FSCSeatFootMount::FTarget Target;
        int32 Mount;
        float Weight = 0.f;
        float Error = -1.f;
        bool bReported = false, bSolved = false;
        FVector Goal = FVector::ZeroVector;
    };
    struct FCurve
    {
        FSCSeatJointControl Authored;
        float Value;
    };
    struct FControl
    {
        int32 Mount, Joint;
        TArray<FCurve> Curves;
        FTransform Base = FTransform::Identity, Applied = FTransform::Identity;
        bool bApplied = false;
    };
    void BindBody(const USCRigComponent& Body, const FSCPoseRig& Definition);
    void UpdateControls(const FVector& Input, float DeltaSeconds, bool bRestore = false);
    FString Route;
    TArray<FSCSeatFootMount, TInlineAllocator<2>> Mounts;
    TArray<FFoot, TInlineAllocator<2>> Feet;
    TArray<FControl> Controls;
    TArray<int32> Parents;
    bool bBound = false;
};
