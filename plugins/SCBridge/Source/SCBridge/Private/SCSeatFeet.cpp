#include "SCSeatFeet.h"
#include "SCPoseLayers.h"
#include "SCRigComponent.h"
#include "SCSceneManifest.h"
#include "SCVehicle.h"
#include "SCWeaponMotion.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCSeatFeet, Log, All);
static TAutoConsoleVariable<int32> CVarSeatFootIK(TEXT("sc.Seat.FootIK"), 1,
    TEXT("Apply seated foot IK. Use 0 to inspect the authored animation; sc.Seat.Feet still reports target distance."));

bool FSCSeatLeg::Solve(const TArray<int32>& Parents, const FTransform& Goal, bool bAlign, float Weight,
    const FVector& Forward, TArray<FTransform>& Pose) const
{
    if (Weight <= 0.f) return true;
    auto At = [&](int32 Joint) { return FSCPoseLayers::ComponentSpace(Parents, Pose, Joint); };
    const FVector H = At(Hip).GetLocation(), K = At(Knee).GetLocation();
    const FTransform A = At(Ankle), C = At(Contact);
    const FQuat AnkleRotation = bAlign ? (Goal.GetRotation() * C.GetRotation().Inverse() * A.GetRotation()).GetNormalized()
        : A.GetRotation();
    // The contact can be the ankle itself or a heel at a fixed offset on the shoe.
    const FVector Offset = A.GetRotation().UnrotateVector(C.GetLocation() - A.GetLocation());
    const FVector Wanted = Goal.GetLocation() - AnkleRotation.RotateVector(Offset);
    const FVector To = Wanted - H;
    const double Distance = To.Size(), Upper = FVector::Dist(H, K), Lower = FVector::Dist(K, A.GetLocation());
    if (Distance <= UE_SMALL_NUMBER || Upper <= UE_SMALL_NUMBER || Lower <= UE_SMALL_NUMBER ||
        Distance > Upper + Lower || Distance < FMath::Abs(Upper - Lower))
        return false;

    const FVector Direction = To / Distance;
    const FVector AnimatedAxis = (A.GetLocation() - H).GetSafeNormal();
    const FVector AnimatedPole = FVector::VectorPlaneProject(K - H, AnimatedAxis).GetSafeNormal();
    FVector Pole = AnimatedAxis.IsNearlyZero() ? FVector::ZeroVector :
        FQuat::FindBetweenNormals(AnimatedAxis, Direction).RotateVector(AnimatedPole);
    if (Pole.IsNearlyZero()) Pole = FVector::VectorPlaneProject(Forward, Direction).GetSafeNormal();
    if (Pole.IsNearlyZero()) return false;

    const double Along = (Upper * Upper - Lower * Lower + Distance * Distance) / (2 * Distance);
    const FVector Bent = H + Direction * Along + Pole * FMath::Sqrt(FMath::Max(0., Upper * Upper - Along * Along));
    const FQuat HipBefore = Pose[Hip].GetRotation(), KneeBefore = Pose[Knee].GetRotation(), AnkleBefore = Pose[Ankle].GetRotation();
    FSCPoseLayers::Turn(Parents, {Hip}, FQuat::FindBetweenVectors(K - H, Bent - H), Pose);
    FSCPoseLayers::Turn(Parents, {Knee}, FQuat::FindBetweenVectors(At(Ankle).GetLocation() - Bent, Wanted - Bent), Pose);
    Pose[Ankle].SetRotation((At(Knee).GetRotation().Inverse() * AnkleRotation).GetNormalized());

    const TPair<int32, FQuat> Animated[] = {{Hip, HipBefore}, {Knee, KneeBefore}, {Ankle, AnkleBefore}};
    for (const auto& [Joint, Before] : Animated)
        Pose[Joint].SetRotation(FQuat::Slerp(Before, Pose[Joint].GetRotation(), Weight).GetNormalized());
    return true;
}

void FSCSeatFootMount::Bind(const FSCSceneInstance& Item, USceneComponent* InAnchor, USCRigComponent* InRig,
    const FSCInstanceHelpers* Helpers)
{
    Anchor = InAnchor;
    Rig = InRig;
    for (const FSCSeatActorIK& IK : Item.SeatActorIKs)
    {
        const int32 Joint = InRig ? InRig->GetBoneIndex(IK.Bone) : INDEX_NONE;
        if (Joint != INDEX_NONE) Targets.Add({IK, Joint});
        else if (InAnchor && Helpers)
            for (const auto& [Name, Frame] : Helpers->Frames)
                if (IK.Bone == FName(*Name))
                {
                    Targets.Add({IK, INDEX_NONE, Frame});
                    break;
                }
    }
    if (!Targets.IsEmpty()) Controls = Item.SeatJointControls;
}

void FSCSeatFeet::Begin(FString InRoute, const FSCSeatFootMount& Seat, const FSCSeatFootMount& Dash)
{
    Clear();
    Route = MoveTemp(InRoute);
    // When both contexts drive one limb, the dashboard is the last context, after the seat.
    if (!Dash.Targets.IsEmpty()) Mounts.Add(Dash);
    if (!Seat.Targets.IsEmpty()) Mounts.Add(Seat);
}

void FSCSeatFeet::Clear()
{
    UpdateControls(FVector::ZeroVector, 0.f, true);
    Mounts.Reset();
    Feet.Reset();
    Parents.Reset();
    Controls.Reset();
    Route.Reset();
    bBound = false;
}

float FSCSeatFeet::PlantWeight() const
{
    float Weight = 0.f;
    for (const FFoot& Foot : Feet)
        if (Foot.bSolved) Weight = FMath::Max(Weight, Foot.Weight);
    return Weight;
}

float FSCSeatFeet::AdvanceWeight(float Weight, bool bPlant, float DeltaSeconds, float Duration)
{
    const float Target = bPlant ? 1.f : 0.f;
    return Duration > 0.f ? FMath::FInterpConstantTo(Weight, Target, DeltaSeconds, 1.f / Duration) : Target;
}

void FSCSeatFeet::BindBody(const USCRigComponent& Body, const FSCPoseRig& Definition)
{
    bBound = true;
    const auto& Ref = Body.GetSkeletalMeshAsset()->GetRefSkeleton();
    Parents.SetNumUninitialized(Ref.GetNum());
    for (int32 I = 0; I < Parents.Num(); ++I) Parents[I] = Ref.GetParentIndex(I);
    for (int32 I = 0; I < Mounts.Num(); ++I)
    {
        const FSCSeatFootMount& Mount = Mounts[I];
        for (const FSCSeatFootMount::FTarget& Target : Mount.Targets)
        {
            const auto* Limb = Definition.Limbs.FindByPredicate([&](const auto& L) { return L.Handle == Target.Authored.Limb; });
            if (!Limb || (Limb->Solver != TEXT("2BIK") && Limb->Solver != TEXT("3BIK"))) continue;
            const int32 Contact = Ref.FindBoneIndex(Limb->EndEffector);
            const int32 Hip = Ref.FindBoneIndex(Limb->Root);
            if (Contact == INDEX_NONE || Hip == INDEX_NONE) continue;
            const int32 Ankle = Limb->Solver == TEXT("3BIK") ? Parents[Contact] : Contact;
            if (Ankle == INDEX_NONE) continue;
            const int32 Knee = Parents[Ankle];
            if (Knee == INDEX_NONE || Parents[Knee] != Hip) continue;
            // The heel solver extends the skeleton's two-bone leg by one joint. Arms also use 3BIK.
            if (Ankle != Contact && !Definition.Limbs.ContainsByPredicate([&](const auto& L) {
                    return L.Solver == TEXT("2BIK") && L.Root == Limb->Root && L.EndEffector == Ref.GetBoneName(Ankle);
                })) continue;
            if (!Feet.ContainsByPredicate([Hip](const FFoot& F) { return F.Leg.Hip == Hip; }))
                Feet.Add({{Hip, Knee, Ankle, Contact}, Target, I});
        }

        const USCRigComponent* Rig = Mount.Rig.Get();
        if (!Rig) continue;
        const auto& RigRef = Rig->GetSkeletalMeshAsset()->GetRefSkeleton();
        for (const FSCSeatJointControl& Curve : Mount.Controls)
        {
            const int32 Joint = Rig->GetBoneIndex(Curve.Joint);
            if (Joint == INDEX_NONE || !Feet.ContainsByPredicate([&](const FFoot& Foot) {
                    if (Foot.Mount != I) return false;
                    for (int32 J = Foot.Target.Joint; J != INDEX_NONE; J = RigRef.GetParentIndex(J))
                        if (J == Joint) return true;
                    return false;
                })) continue;
            FControl* Control = Controls.FindByPredicate([&](const FControl& C) { return C.Mount == I && C.Joint == Joint; });
            if (!Control) Control = &Controls.Add_GetRef({I, Joint});
            Control->Curves.Add({Curve, FMath::Clamp(Curve.Default, Curve.Minimum, Curve.Maximum)});
        }
    }
}

namespace
{
float ControlInput(const FSCSeatJointControl& Curve, const FVector& Input)
{
    const FName Name = Curve.Variable;
    float Value = 0.f;
    if (Name == TEXT("VehiclePower") || Name == TEXT("power")) Value = float(Input.X);
    else if (Name == TEXT("Throttle")) Value = FMath::Max(0.f, float(Input.X));
    else if (Name == TEXT("Brake")) Value = FMath::Max(0.f, -float(Input.X));
    else if (Name == TEXT("StrafeLeftRight") || Name == TEXT("roll") || Name == TEXT("VehicleYaw") || Name == TEXT("yaw"))
        Value = float(Input.Y);
    else if (Name == TEXT("StrafeUpDown") || Name == TEXT("pitch")) Value = float(Input.Z);
    return Value == 0.f ? Curve.Default : Value;
}

float CurveValue(const FSCSeatJointControl& Curve, float Value)
{
    if (Curve.FromEnd == Curve.FromStart) return Curve.ToStart;
    const float Fraction = FMath::Clamp((Value - Curve.FromStart) / (Curve.FromEnd - Curve.FromStart), 0.f, 1.f);
    return FMath::Lerp(Curve.ToStart, Curve.ToEnd, Fraction);
}

// Animation joint curves give absolute offsets from the reference joint, including their value at rest.
struct FSeatJointOffset
{
    FQuat Rotation = FQuat::Identity;
    FVector Translation = FVector::ZeroVector;
    bool bRotation = false, bTranslation = false;

    void Add(const FSCSeatJointControl& Curve, float Input)
    {
        const float Value = CurveValue(Curve, Input);
        if (Curve.bRotation)
        {
            FVector Axis = FVector::ZeroVector;
            Axis[Curve.Axis] = 1.;
            Rotation = Rotation * FQuat(Axis, FMath::DegreesToRadians(Value));
            bRotation = true;
        }
        else
        {
            Translation[Curve.Axis] = Value;
            bTranslation = true;
        }
    }

    FTransform At(const FTransform& Reference) const
    {
        return FSCWeaponMotion::ToJoint(FTransform(Rotation, Translation)) * Reference;
    }
};
}

void USCRigComponent::SetSeatControlDefaults(TConstArrayView<FSCSeatActorIK> Targets, TConstArrayView<FSCSeatJointControl> Curves)
{
    SeatControlDefaults.Reset();
    SeatControlInputs.Reset();
    if (Targets.IsEmpty() || Curves.IsEmpty() || !GetSkeletalMeshAsset()) return;
    const FReferenceSkeleton& Ref = GetSkeletalMeshAsset()->GetRefSkeleton();
    TSet<int32> TargetChain;
    for (const FSCSeatActorIK& Target : Targets)
    {
        if (!Target.bFoot) continue;
        for (int32 Joint = Ref.FindBoneIndex(Target.Bone); Joint != INDEX_NONE; Joint = Ref.GetParentIndex(Joint))
            TargetChain.Add(Joint);
    }
    TMap<int32, FSeatJointOffset> Offsets;
    for (const FSCSeatJointControl& Curve : Curves)
        if (const int32 Joint = Ref.FindBoneIndex(Curve.Joint); TargetChain.Contains(Joint))
            Offsets.FindOrAdd(Joint).Add(Curve, FMath::Clamp(Curve.Default, Curve.Minimum, Curve.Maximum));
    for (const auto& [Joint, Offset] : Offsets)
    {
        FSCSeatControlPose& Rest = SeatControlDefaults.Add(Joint);
        Rest.Local = Offset.At(Ref.GetRefBonePose()[Joint]);
        Rest.bRotation = Offset.bRotation;
        Rest.bTranslation = Offset.bTranslation;
    }
}

void FSCSeatFeet::UpdateControls(const FVector& Input, float DeltaSeconds, bool bRestore)
{
    TArray<USCRigComponent*, TInlineAllocator<2>> Dirty;
    for (FControl& Control : Controls)
    {
        USCRigComponent* Rig = Mounts[Control.Mount].Rig.Get();
        if (!Rig || !Rig->GetSkeletalMeshAsset()) continue;
        if (bRestore)
        {
            if (Rig->SetSeatControlPose(Control.Joint, nullptr)) Dirty.AddUnique(Rig);
            continue;
        }
        FSeatJointOffset Offset;
        for (FCurve& C : Control.Curves)
        {
            const FSCSeatJointControl& Curve = C.Authored;
            const float Desired = FMath::Clamp(ControlInput(Curve, Input), Curve.Minimum, Curve.Maximum);
            C.Value = Curve.Time > 0.f && Curve.Interpolation == TEXT("Linear")
                ? FMath::FInterpConstantTo(C.Value, Desired, DeltaSeconds, (Curve.Maximum - Curve.Minimum) / Curve.Time) : Desired;
            Offset.Add(Curve, C.Value);
        }
        const auto& RefPose = Rig->GetSkeletalMeshAsset()->GetRefSkeleton().GetRefBonePose();
        if (!RefPose.IsValidIndex(Control.Joint)) continue;
        const FTransform Next = Offset.At(RefPose[Control.Joint]);
        if (Rig->SetSeatControlPose(Control.Joint, &Next)) Dirty.AddUnique(Rig);
    }
    for (USCRigComponent* Rig : Dirty) Rig->RefreshBoneTransforms();
}

void FSCSeatFeet::Apply(USCRigComponent& Body, const FSCPoseRig& Definition, const FVector& Forward, const FVector& Input,
    bool bPlant, float Blend, float DeltaSeconds)
{
    if (IsEmpty()) return;
    if (!bBound) BindBody(Body, Definition);
    UpdateControls(Input, DeltaSeconds);
    const bool bApply = CVarSeatFootIK.GetValueOnGameThread() != 0;
    for (FFoot& Foot : Feet)
    {
        Foot.bSolved = false;
        if (!bPlant && Foot.Weight <= 0.f) continue;
        Foot.Weight = AdvanceWeight(Foot.Weight, bPlant, DeltaSeconds,
            Foot.Target.Authored.BlendTime > 0.f ? Foot.Target.Authored.BlendTime : Blend);
        const FSCSeatFootMount& Mount = Mounts[Foot.Mount];
        FTransform Target;
        if (USCRigComponent* Rig = Mount.Rig.Get(); Rig && Foot.Target.Joint != INDEX_NONE)
            Target = Rig->GetSocketTransform(Foot.Target.Authored.Bone);
        else if (Mount.Anchor.IsValid() && Foot.Target.Joint == INDEX_NONE)
            Target = Foot.Target.Helper * Mount.Anchor->GetComponentTransform();
        else continue;
        const FTransform Goal = Target.GetRelativeTransform(Body.GetComponentTransform());
        Foot.Goal = Target.GetLocation();
        const bool bAttempt = bApply && Foot.Weight > 0.f;
        Foot.bSolved = bAttempt && Foot.Leg.Solve(Parents, Goal, Foot.Target.Authored.bAlignEndEffector, Foot.Weight, Forward, Body.LocalPose);
        if (bPlant && bAttempt && !Foot.bSolved && !Foot.bReported)
        {
            Foot.bReported = true;
            UE_LOG(LogSCSeatFeet, Warning, TEXT("SEAT_FOOT_UNREACHABLE route=%s limb=%s target=%s"),
                *Route, *Foot.Target.Authored.Limb.ToString(), *Foot.Target.Authored.Bone.ToString());
        }
        const FVector Contact = FSCPoseLayers::ComponentSpace(Parents, Body.LocalPose, Foot.Leg.Contact).GetLocation();
        Foot.Error = FVector::Dist(Body.GetComponentTransform().TransformPosition(Contact), Foot.Goal);
    }
}

FString FSCSeatFeet::Describe() const
{
    FString Out;
    for (const FFoot& Foot : Feet)
        if (Foot.Error >= 0.f)
            Out += FString::Printf(TEXT("SEAT_FOOT route=%s limb=%s target=%s weight=%.3f contact_err_cm=%.3f world=%s\n"),
                *Route, *Foot.Target.Authored.Limb.ToString(), *Foot.Target.Authored.Bone.ToString(), Foot.Weight, Foot.Error,
                *Foot.Goal.ToCompactString());
    for (const FControl& Control : Controls)
    {
        const USCRigComponent* Rig = Mounts[Control.Mount].Rig.Get();
        if (!Rig || !Rig->GetSkeletalMeshAsset() || !Rig->LocalPose.IsValidIndex(Control.Joint)) continue;
        const FCurve* Rotation = Control.Curves.FindByPredicate([](const FCurve& C) { return C.Authored.bRotation; });
        if (!Rotation) continue;
        const int32 Axis = Rotation->Authored.Axis;
        if (Control.Curves.ContainsByPredicate([Axis](const FCurve& C) { return C.Authored.bRotation && C.Authored.Axis != Axis; }))
            continue;
        const FReferenceSkeleton& Ref = Rig->GetSkeletalMeshAsset()->GetRefSkeleton();
        const FTransform& Reference = Ref.GetRefBonePose()[Control.Joint];
        FSeatJointOffset Rest;
        for (const FCurve& C : Control.Curves)
            Rest.Add(C.Authored, FMath::Clamp(C.Authored.Default, C.Authored.Minimum, C.Authored.Maximum));
        FVector NativeAxis = FVector::ZeroVector;
        NativeAxis[Axis] = 1.;
        const FVector JointAxis = FSCWeaponMotion::ToJoint(FTransform(FQuat(NativeAxis, 1.))).GetRotation().GetRotationAxis();
        const FQuat Current = Rig->LocalPose[Control.Joint].GetRotation();
        const FQuat RestRotation = Rest.At(Reference).GetRotation();
        const FQuat InverseReference = Reference.GetRotation().Inverse();
        auto Angle = [&](const FQuat& Q) {
            return FMath::UnwindDegrees(FMath::RadiansToDegrees((InverseReference * Q).GetNormalized().GetTwistAngle(JointAxis)));
        };
        Out += FString::Printf(TEXT("SEAT_PEDAL route=%s owner=%s joint=%s axis=%d angle_deg=%.3f rest_angle_deg=%.3f rest_err_deg=%.3f\n"),
            *Route, *Rig->OwnerEntity, *Ref.GetBoneName(Control.Joint).ToString(), Axis,
            Angle(Current), Angle(RestRotation), FMath::RadiansToDegrees(Current.AngularDistance(RestRotation)));
    }
    return Out;
}
