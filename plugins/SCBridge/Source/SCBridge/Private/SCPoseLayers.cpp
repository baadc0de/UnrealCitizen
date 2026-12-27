// FSCPoseLayers (SCPoseLayers.h). The rules follow the game client (StarCitizen.exe 4.10.201.48085): aim poses
// sub_146ab2230 / sub_146b2ed80, targets sub_146ae9600 / sub_146b62f00, the arm solver sub_146b55e70.
#include "SCPoseLayers.h"
#include "SCClipCatalog.h"
#include "SCPlayerAnimator.h"

namespace
{
// The aim poses take a direction at most this far above or below the horizon, and off the pose's own forward.
constexpr double MaxElevation = 80, MaxCone = 85;
// The game's axes as directions of a joint's own space (the sidecars' axes are x, -z, y).
const FVector& RightAxis()
{
    static const FVector Axis = FSCClipSampling::SidecarPosition(FVector(1, 0, 0)).GetSafeNormal();
    return Axis;
}
const FVector& ForwardAxis()
{
    static const FVector Axis = FSCClipSampling::SidecarPosition(FVector(0, 0, 1)).GetSafeNormal();
    return Axis;
}
const FVector& UpAxis()
{
    static const FVector Axis = FSCClipSampling::SidecarPosition(FVector(0, -1, 0)).GetSafeNormal();
    return Axis;
}
/** (yaw, pitch) of a direction in a joint's own space, radians, left and up positive. */
FVector2f Angles(const FVector& Local)
{
    const double X = Local | RightAxis(), Y = Local | ForwardAxis(), Z = Local | UpAxis();
    return FVector2f(float(FMath::Atan2(-X, Y)), float(FMath::Atan2(Z, FMath::Sqrt(X * X + Y * Y))));
}
} // namespace

void FSCPoseLayers::Mix(FTransform& Into, const FTransform& With, float Alpha)
{
    Into.SetRotation(FQuat::Slerp(Into.GetRotation(), With.GetRotation(), Alpha).GetNormalized());
    Into.SetTranslation(FMath::Lerp(Into.GetTranslation(), With.GetTranslation(), double(Alpha)));
}

float FSCPoseLayers::AuthoredWeight(const FTransform& Local)
{
    return float((Local.GetTranslation() | RightAxis()) / 100.0);
}
FTransform FSCPoseLayers::ComponentSpace(const TArray<int32>& Parents, const TArray<FTransform>& Pose, int32 Bone)
{
    FTransform T = FTransform::Identity;
    for (; Pose.IsValidIndex(Bone); Bone = Parents[Bone]) T = T * Pose[Bone];
    return T;
}
void FSCPoseLayers::Turn(const TArray<int32>& Parents, TConstArrayView<int32> Chain, const FQuat& Step, TArray<FTransform>& Pose)
{
    // L' = Rp^-1 * Step * Rp * L with the parent's rotation Rp from before: the steps of the joints above come down by themselves.
    TArray<FQuat, TInlineAllocator<8>> Frames;
    for (int32 B : Chain) Frames.Add(ComponentSpace(Parents, Pose, Parents[B]).GetRotation());
    for (int32 I = 0; I < Chain.Num(); ++I)
        Pose[Chain[I]].SetRotation((Frames[I].Inverse() * Step * Frames[I] * Pose[Chain[I]].GetRotation()).GetNormalized());
}
void FSCPoseLayers::Init(const FSCPlayerKit& InKit, const FSCPlayerClipMap& InClips, const TMap<FString, int32>& Bones, const TArray<int32>& InParents,
                         const TArray<FTransform>& RefPose)
{
    *this = FSCPoseLayers();
    Kit = &InKit;
    Rig = InKit.PoseRig;
    Clips = InClips;
    Parents = InParents;
    auto Bone = [&](const FString& Name) {
        const int32* Found = Bones.Find(Name);
        return Found ? *Found : INDEX_NONE;
    };
    DirectionBone = Bone(Rig.DirectionJoint);
    CarrierBone = Bone(Rig.CarrierJoint);
    for (int32 B = DirectionBone; B != INDEX_NONE && HeadChain.Num() < Rig.HeadJoints; B = Parents[B]) HeadChain.Add(B);
    Rules.SetNum(Parents.Num());
    for (const FSCPoseRig::FAimJoint& J : Rig.AimJoints)
        if (const int32 B = Bone(J.Joint); B != INDEX_NONE) Rules[B] = {J.Rotation, J.Position, J.bPrimary && !J.bSkipInLook};
    for (const FSCPoseRig::FTarget& T : Rig.Targets)
    {
        // The list's other solvers (legs on the ground, a limb on something in the world) have no user here yet.
        const FLimb Limb{Bone(T.EndEffector), Bone(T.Target), Bone(T.Weight)};
        if (T.Solver != TEXT("3BAS") || Limb.End == INDEX_NONE || Limb.Target == INDEX_NONE || Limb.Weight == INDEX_NONE) continue;
        int32 Root = Limb.End;
        for (int32 I = 0; I < 3 && Root != INDEX_NONE; ++I) Root = Parents[Root];
        if (Root != INDEX_NONE && Root == Bone(T.Root)) Limbs.Add(Limb);
    }
    for (const FSCMotionOverlay& O : InKit.Overlays)
    {
        WeightBones.Add(Bone(O.WeightJoint));
        if (!Scopes.ContainsByPredicate([&](const FScope& S) { return S.Name == O.Scope; })) Scopes.Add({O.Scope, O.FirstLayer, {}});
    }
    Scopes.StableSort([](const FScope& A, const FScope& B) { return A.FirstLayer < B.FirstLayer; });
    // Which way each pose of an aim clip looks, measured from the pose itself: its direction joint against the middle pose's.
    for (const auto& Pair : Clips)
    {
        const FSCPlayerClip* C = Pair.Value.Get();
        const int32 Count = C ? FMath::RoundToInt(C->Frames) + 1 : 0;
        if (!C || C->Directional == FSCPlayerClip::EDirectional::None || DirectionBone == INDEX_NONE || Count < 9 || Count % 3) continue;
        TArray<FQuat> Looks;
        for (int32 Frame = 0; Frame < Count; ++Frame)
        {
            Base = RefPose;
            C->Sample(Frame / C->Fps, Base);
            Looks.Add(ComponentSpace(Parents, Base, DirectionBone).GetRotation());
        }
        TArray<FVector2f>& Out = Directions.Add(Pair.Key);
        for (const FQuat& Look : Looks) Out.Add(Angles(Looks[Count / 2].UnrotateVector(Look.RotateVector(ForwardAxis()))));
    }
}
const FSCPlayerClip* FSCPoseLayers::Clip(FName Name) const
{
    const TSharedPtr<const FSCPlayerClip>* Found = Clips.Find(Name);
    return Found ? Found->Get() : nullptr;
}
bool FSCPoseLayers::IsPlayable(const FSCMotionOverlay& Overlay) const
{
    if (Overlay.Layers.IsEmpty()) return false;
    for (const FSCMotionLayer& L : Overlay.Layers)
    {
        const FSCPlayerClip* C = L.bMissing ? nullptr : Clip(L.Clip);
        if (!C || (C->Directional != FSCPlayerClip::EDirectional::None && !Directions.Contains(L.Clip))) return false;
    }
    return true;
}
void FSCPoseLayers::Advance(const FSCMotionState* State, FName Fragment, const FAiming& Aiming, float DeltaSeconds)
{
    if (!Kit) return;
    const TArray<int32> None, &Chosen = !State ? None : Aiming.bAimed && !State->OverlaysAimed.IsEmpty() ? State->OverlaysAimed : State->Overlays;
    for (FScope& Scope : Scopes)
    {
        int32 Wanted = INDEX_NONE;
        for (int32 I : Chosen)
            if (Kit->Overlays[I].Scope == Scope.Name && Kit->Overlays[I].Fragment == Fragment && IsPlayable(Kit->Overlays[I])) Wanted = I;
        if (Wanted == INDEX_NONE)
            for (FSource& S : Scope.Sources) S.bLeaving = true;
        else if (!Scope.Sources.IsEmpty() && Kit->Overlays[Scope.Sources.Last().Overlay].PlaysAs(Kit->Overlays[Wanted]))
        {
            Scope.Sources.Last().Overlay = Wanted;
            Scope.Sources.Last().bLeaving = false;
        }
        else
        {
            // To and from the sights the head goes in the weapon's own time, the part of the way that was left before this frame.
            const bool bSights = !Scope.Sources.IsEmpty() && Kit->Overlays[Scope.Sources.Last().Overlay].bAimBlend != Kit->Overlays[Wanted].bAimBlend;
            const float Way = FMath::Min(Aiming.Seconds, Aiming.Seconds * (Aiming.bAimed ? 1 - Aiming.Progress : Aiming.Progress) + DeltaSeconds);
            Scope.Sources.Add({Wanted, 0, bStarted ? 0.f : 1.f, false, bSights ? Way : -1.f});
        }
        for (int32 I = 0; I < Scope.Sources.Num(); ++I)
        {
            FSource& S = Scope.Sources[I];
            const FSCMotionLayer& L = Kit->Overlays[S.Overlay].Layers[0];
            S.Clock += DeltaSeconds;
            const float Seconds = S.bLeaving && L.BlendOut > 0 ? L.BlendOut : S.FadeSeconds >= 0 ? S.FadeSeconds : L.BlendIn;
            const float Step = Seconds > 0 ? DeltaSeconds / Seconds : 1.f;
            if (S.bLeaving) S.Weight = FMath::Max(0.f, S.Weight - Step);
            else if (I + 1 == Scope.Sources.Num()) S.Weight = FMath::Min(1.f, S.Weight + Step);
        }
        for (int32 I = Scope.Sources.Num() - 1; I >= 0; --I)
            if (Seen(Scope, I) <= 0 && (I + 1 < Scope.Sources.Num() || Scope.Sources[I].bLeaving)) Scope.Sources.RemoveAt(I);
    }
    bStarted = true;
}
float FSCPoseLayers::Seen(const FScope& Scope, int32 I)
{
    float Weight = Scope.Sources[I].Weight;
    for (int32 Newer = I + 1; Newer < Scope.Sources.Num(); ++Newer) Weight *= 1 - Scope.Sources[Newer].Weight;
    return Weight;
}
void FSCPoseLayers::Apply(int32 First, int32 Last, const FVector& Direction, TArray<FTransform>& Pose)
{
    for (const FScope& Scope : Scopes)
    {
        if (Scope.FirstLayer < First || Scope.FirstLayer > Last || Scope.Sources.IsEmpty()) continue;
        Base = Pose; // each aim clip of a cross-fade is worked out on the pose below the scope, not on the other one's
        for (int32 I = 0; I < Scope.Sources.Num(); ++I)
        {
            const FSource& S = Scope.Sources[I];
            const FSCMotionOverlay& O = Kit->Overlays[S.Overlay];
            for (const FSCMotionLayer& L : O.Layers)
            {
                const FSCPlayerClip& C = *Clip(L.Clip);
                float Weight = L.Weight;
                if (!O.WeightJoint.IsEmpty() && L.Layer == O.WeightLayer)
                {
                    const float Joint = Pose.IsValidIndex(WeightBones[S.Overlay]) ? FMath::Clamp(AuthoredWeight(Pose[WeightBones[S.Overlay]]), 0.f, 1.f) : 0.f;
                    Weight *= O.bInvertWeight ? 1 - Joint : Joint;
                }
                const float Seconds = FSCPlayerAnimator::LayerSeconds(L, C.Duration, S.Clock);
                if (C.Directional != FSCPlayerClip::EDirectional::None)
                {
                    Aim(C, Direction, Base, Aimed);
                    for (int32 B = 0; B < Pose.Num(); ++B) Mix(Pose[B], Aimed[B], Weight * S.Weight);
                }
                else if (L.bAdditive)
                    C.ApplyAdditive(Seconds, Weight * Seen(Scope, I), Pose);
                else
                    C.Overlay(Seconds, Weight * S.Weight, Pose);
            }
        }
    }
}
float FSCPoseLayers::AimWeight() const
{
    float Weight = 0;
    for (const FScope& Scope : Scopes)
        for (int32 I = 0; I < Scope.Sources.Num(); ++I)
            if (Directions.Contains(Kit->Overlays[Scope.Sources[I].Overlay].Layers[0].Clip)) Weight += Seen(Scope, I);
    return FMath::Min(Weight, 1.f);
}
void FSCPoseLayers::Around(TConstArrayView<FVector2f> Directions, float Yaw, float Pitch, TArray<TPair<int32, float>, TInlineAllocator<4>>& Out)
{
    Out.Reset();
    const int32 Columns = Directions.Num() / 3;
    if (Columns < 2) return;
    auto Part = [](float From, float To, float At) { return FMath::Abs(To - From) > UE_KINDA_SMALL_NUMBER ? FMath::Clamp((At - From) / (To - From), 0.f, 1.f) : 0.f; };
    int32 Column = 0;
    while (Column < Columns - 2 && Yaw > Directions[Columns + Column + 1].X) ++Column;
    const float U = Part(Directions[Columns + Column].X, Directions[Columns + Column + 1].X, Yaw);
    auto RowPitch = [&](int32 Row) { return FMath::Lerp(Directions[Row * Columns + Column].Y, Directions[Row * Columns + Column + 1].Y, U); };
    const int32 Row = Pitch >= RowPitch(1) ? 0 : 1;
    const float V = Part(RowPitch(Row), RowPitch(Row + 1), Pitch);
    const float Weights[4] = {(1 - U) * (1 - V), U * (1 - V), (1 - U) * V, U * V};
    for (int32 K = 0; K < 4; ++K)
        if (Weights[K] > 0) Out.Emplace((Row + K / 2) * Columns + Column + K % 2, Weights[K]);
}
void FSCPoseLayers::Aim(const FSCPlayerClip& C, const FVector& Direction, const TArray<FTransform>& In, TArray<FTransform>& Out) const
{
    Out = In;
    const bool bLook = C.Directional == FSCPlayerClip::EDirectional::Look;
    const float Middle = float((FMath::RoundToInt(C.Frames) + 1) / 2);
    auto Moves = [&](int32 B) { return !bLook || Rules[B].bInLook; };
    // The frame the direction is measured in: the pose below, with the middle pose's joints where the clip replaces them.
    FQuat Frame = FQuat::Identity;
    for (int32 B = DirectionBone; B != INDEX_NONE; B = Parents[B])
        Frame = (Rules[B].Rotation == FSCPoseRig::ERule::Override && Moves(B) ? C.SampleBone(B, Middle / C.Fps, In[B]) : In[B]).GetRotation() * Frame;
    const double Elevation = FMath::DegreesToRadians(MaxElevation), Up = FMath::Clamp(FMath::Asin(FMath::Clamp(Direction.Z, -1.0, 1.0)), -Elevation, Elevation);
    const FVector Level = FVector(Direction.X, Direction.Y, 0).GetSafeNormal();
    FVector Local = Frame.UnrotateVector(Level * FMath::Cos(Up) + FVector::UpVector * FMath::Sin(Up));
    const double Off = FMath::Acos(FMath::Clamp(Local | ForwardAxis(), -1.0, 1.0)), Cone = FMath::DegreesToRadians(MaxCone);
    if (Off > Cone) Local = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(ForwardAxis(), Local), Cone / Off).RotateVector(ForwardAxis());
    const FVector2f Look = Angles(Local);
    TArray<TPair<int32, float>, TInlineAllocator<4>> Poses;
    Around(Directions.FindChecked(C.Name), Look.X, Look.Y, Poses);
    for (const FSCPlayerClip::FTrack& T : C.Tracks)
    {
        if (!Out.IsValidIndex(T.Bone) || !Moves(T.Bone)) continue;
        const FRule& Rule = Rules[T.Bone];
        if (!T.Rot.IsEmpty() && Rule.Rotation != FSCPoseRig::ERule::Excluded)
        {
            const FQuat Mid = T.RotationAt(Middle);
            FQuat Sum(0, 0, 0, 0);
            for (const auto& P : Poses)
            {
                FQuat Q = T.RotationAt(float(P.Key));
                if ((Q | Mid) < 0) Q = Q * -1.0;
                Sum += Q * double(P.Value);
            }
            Sum.Normalize();
            Out[T.Bone].SetRotation(Rule.Rotation == FSCPoseRig::ERule::Override ? Sum : (In[T.Bone].GetRotation() * Mid.Inverse() * Sum).GetNormalized());
        }
        if (!T.Pos.IsEmpty() && Rule.Position != FSCPoseRig::ERule::Excluded)
        {
            FVector Sum = FVector::ZeroVector;
            for (const auto& P : Poses) Sum += T.PositionAt(float(P.Key)) * P.Value;
            Out[T.Bone].SetTranslation(Rule.Position == FSCPoseRig::ERule::Override ? Sum : In[T.Bone].GetTranslation() + Sum - T.PositionAt(Middle));
        }
    }
}
void FSCPoseLayers::TurnHead(const FVector& Direction, float Weight, TArray<FTransform>& Pose) const
{
    if (HeadChain.IsEmpty() || Weight <= 0) return;
    const FVector Now = ComponentSpace(Parents, Pose, DirectionBone).GetRotation().RotateVector(ForwardAxis());
    const FQuat Rest = FQuat::FindBetweenNormals(Now, Direction);
    Turn(Parents, HeadChain, FQuat(Rest.GetRotationAxis(), FMath::UnwindRadians(Rest.GetAngle()) * Weight / HeadChain.Num()), Pose);
}
FTransform FSCPoseLayers::OnCarrier(FTransform Place, int32 WeaponJoint, const TArray<FTransform>& Pose) const
{
    /** Takes Place from the space of joint From to that of its ancestor To; false when To is none. */
    auto Up = [&](int32 From, int32 To) {
        for (; From != To && Pose.IsValidIndex(From); From = Parents[From]) Place = Place * Pose[From];
        return From == To;
    };
    const FTransform OnWeapon = Place;
    for (const FLimb& Limb : Limbs)
    {
        Place = OnWeapon;
        if (Up(WeaponJoint, Limb.End) && Up(Limb.Target, CarrierBone)) return Place;
    }
    return OnWeapon;
}
void FSCPoseLayers::DrawLimbs(TArray<FTransform>& Pose)
{
    Error = -1;
    for (const FLimb& Limb : Limbs)
    {
        const float Weight = FMath::Min(1.f, AuthoredWeight(Pose[Limb.Weight]));
        if (Weight <= 0.001f) continue;
        // The target from the pose as it is now: an earlier limb may have moved it.
        FTransform Goal = ComponentSpace(Parents, Pose, Limb.End);
        Mix(Goal, ComponentSpace(Parents, Pose, Limb.Target), Weight);
        SolveArm(Parents, Limb.End, Goal, Pose);
        Error = FMath::Max(Error, float(FVector::Dist(ComponentSpace(Parents, Pose, Limb.End).GetLocation(), Goal.GetLocation())));
    }
}
void FSCPoseLayers::SolveArm(const TArray<int32>& Parents, int32 Hand, const FTransform& Goal, TArray<FTransform>& Pose)
{
    const int32 Lower = Parents[Hand], Upper = Parents[Lower], Clavicle = Parents[Upper];
    const FVector G = Goal.GetLocation();
    auto At = [&](int32 B) { return ComponentSpace(Parents, Pose, B).GetLocation(); };
    /** Turns the corner at joint At so that its two ends are Distance apart, in the plane they lie in; MaxCos limits the
     *  cosine of the angle between them. False: the corner has no plane. */
    auto SetCorner = [&](const FVector& Near, int32 Joint, double Distance, double MaxCos) {
        const FVector J = At(Joint), A = Near - J, B = At(Hand) - J;
        const double La = A.Size(), Lb = B.Size();
        if (La < 1 || Lb < 1) return false;
        const FVector Normal = A ^ B;
        if (Normal.SizeSquared() < 1e3) return false; // the client's limit, 1e-5 m^4
        const double Now = FMath::Clamp((A | B) / (La * Lb), -1.0, 1.0), Limit = FMath::Max(MaxCos, FMath::Abs(Now));
        const double Wanted = FMath::Clamp((La * La + Lb * Lb - Distance * Distance) / (2 * La * Lb), -FMath::Min(Limit, 1.0), FMath::Min(Limit, 1.0));
        Turn(Parents, {Joint}, FQuat(Normal.GetSafeNormal(), FMath::Acos(Wanted) - FMath::Acos(Now)), Pose);
        return true;
    };
    const FVector U = At(Upper), C = At(Clavicle);
    if (FVector::DistSquared(At(Hand), G) > 1e-6 && SetCorner(U, Lower, FVector::Dist(U, G), 0.75))
    {
        if (FVector::DistSquared(At(Hand), G) > 1e-2) SetCorner(C, Upper, FVector::Dist(C, G), 1);
        const FVector H = At(Hand) - C, To = G - C;
        if (H.Size() > 1 && To.Size() > 1) Turn(Parents, {Clavicle}, FQuat::FindBetweenVectors(H, To), Pose);
    }
    Pose[Hand].SetRotation((ComponentSpace(Parents, Pose, Lower).GetRotation().Inverse() * Goal.GetRotation()).GetNormalized());
}
FString FSCPoseLayers::Describe() const
{
    FString Out;
    for (const FScope& Scope : Scopes)
        for (int32 I = 0; I < Scope.Sources.Num(); ++I)
            Out += FString::Printf(TEXT("%s%s:%s*%.2f"), Out.IsEmpty() ? TEXT("") : TEXT(","), *Scope.Name.ToString(),
                                   *Kit->Overlays[Scope.Sources[I].Overlay].Layers[0].Clip.ToString(), Seen(Scope, I));
    return Out.IsEmpty() ? TEXT("-") : Out;
}
