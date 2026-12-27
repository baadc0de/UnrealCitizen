// FSCWeaponMotion (SCWeaponMotion.h). The rules follow the game client (StarCitizen.exe 4.10.201.48085): composition
// sub_144053990, sway sub_144051e70 / sub_144051360, bob sub_14404f2b0, pose sub_144052c00, which set-up counts
// sub_145a0df30, the eye at the sights sub_145b9bd00. Left out: the push after a turn has ended (only the sniper rifle and the rifle's sights have one), the
// lean, and the raise before a wall or a friend. The breath: cycle sub_145cb7ed0 / sub_145cb8120, offset sub_145cc8fd0, the
// turn about the shoulder sub_145b9c6c0. Left out: exertion, held breath, and what the breath does to the body and the view.
#include "SCWeaponMotion.h"
#include "SCClipCatalog.h"
#include "Dom/JsonObject.h"

namespace
{
// The client's own constants: how fast every part follows its target (1/s) and from which frame time on it jumps there.
constexpr double FollowRate = 20, FollowJump = 0.1;
// Turning slower than this moves nothing; at DeadTurn + FullTurn the sway is complete (rad/s).
constexpr float DeadTurn = 0.2f, FullTurn = 2.8f, TiltShare = 0.4f;
// weapon_bob_override.maxSpeed: below it the bob follows the steps of the walk (m/s).
constexpr float StepSpeed = 3.5f;
// The breath: seconds from its size at the hip to the one at the eye, and by how much each one is deeper or shallower.
constexpr float BreathToEye = 0.5f, BreathChance = 0.1f;
// Ours: how long the weapon's place takes to fade once there is none (the weapon was put away), seconds.
constexpr float PutAway = 0.2f;

using FObj = TSharedPtr<FJsonObject>;
float Num(const FObj& O, const TCHAR* Key, float Default = 0)
{
    double V;
    return O && O->TryGetNumberField(Key, V) && FMath::IsFinite(V) ? float(V) : Default;
}
FObj Obj(const FObj& O, const TCHAR* Key)
{
    const FObj* Out;
    return O && O->TryGetObjectField(Key, Out) ? *Out : nullptr;
}
bool Bool(const FObj& O, const TCHAR* Key)
{
    bool B = false;
    if (O) O->TryGetBoolField(Key, B);
    return B;
}
FVector3f Vec(const FObj& O, const TCHAR* Key)
{
    const FObj V = Obj(O, Key);
    return FVector3f(Num(V, TEXT("x")), Num(V, TEXT("y")), Num(V, TEXT("z")));
}
void ParsePoints(const FObj& Curve, FSCWeaponMotionSet::FCurve& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Points;
    if (Curve && Curve->TryGetArrayField(TEXT("points"), Points))
        for (const auto& P : *Points)
            if (P->Type == EJson::Object) Out.Points.Add(FVector2f(Num(P->AsObject(), TEXT("x")), Num(P->AsObject(), TEXT("y"))));
}
void ParseCurves(const FObj& Entry, FSCWeaponMotionSet::FCurve (&Out)[3])
{
    const TCHAR* const Names[] = {TEXT("xCurve"), TEXT("yCurve"), TEXT("zCurve")};
    const TCHAR* const Maxima[] = {TEXT("xMaxValue"), TEXT("yMaxValue"), TEXT("zMaxValue")};
    for (int32 I = 0; I < 3; ++I)
    {
        Out[I].Max = Num(Entry, Maxima[I]);
        ParsePoints(Obj(Obj(Entry, TEXT("curves")), Names[I]), Out[I]);
    }
}
FSCWeaponMotionSet::FPose ParsePose(const FObj& C)
{
    FSCWeaponMotionSet::FPose Out;
    Out.Position = Vec(C, TEXT("position"));
    Out.Rotation = Vec(C, TEXT("rotation"));
    Out.bToSight = Bool(C, TEXT("useAimHelperOffset"));
    Out.TimeFactor = Num(C, TEXT("zoomTransitionTimeMultiplier"), 1);
    Out.BlendTime = Num(C, TEXT("blendTime"));
    const FObj Curves = Obj(C, TEXT("interpolationCurves"));
    ParseCurves(Obj(Curves, TEXT("positonCurves")), Out.PositionCurves); // the game's spelling
    ParseCurves(Obj(Curves, TEXT("rotationCurves")), Out.RotationCurves);
    return Out;
}
FSCWeaponMotionSet::FSway ParseSway(const FObj& C)
{
    FSCWeaponMotionSet::FSway Out;
    Out.EaseIn = Num(C, TEXT("easeFactorInc"));
    Out.EaseOut = Num(C, TEXT("easeFactorDec"));
    Out.Gain = Num(C, TEXT("velocityInterpolationMultiplier"));
    Out.LowPass = Num(C, TEXT("velocityLowPassFilter"));
    Out.Exponent = Num(C, TEXT("accelerationSmoothing"), 1);
    Out.Front = Num(C, TEXT("accelerationFrontAugmentation"), 1);
    Out.FallScale = Num(C, TEXT("verticalVelocityScale"));
    Out.bHoldSide = Bool(C, TEXT("lockStrafeRot"));
    const FVector3f Look = Vec(C, TEXT("lookOffset"));
    Out.LookOffset = FVector2f(Look.X, Look.Y);
    Out.TurnRotation = Vec(C, TEXT("horizLookRot"));
    Out.TiltRotation = Vec(C, TEXT("vertLookRot"));
    Out.KickOffset = Vec(C, TEXT("strafeOffset"));
    Out.SideRotation = Vec(C, TEXT("sideStrafeRot"));
    Out.FrontRotation = Vec(C, TEXT("frontStrafeRot"));
    return Out;
}
FSCWeaponMotionSet::FBob ParseBob(const FObj& C)
{
    FSCWeaponMotionSet::FBob Out;
    Out.Rise = Num(C, TEXT("amplitude"));
    Out.RiseNoise = Num(C, TEXT("amplitudeNoiseFactor"));
    Out.Side = Num(C, TEXT("maxDistance"));
    Out.SideNoise = Num(C, TEXT("maxDistanceNoiseFactor"));
    Out.Frequency = Num(C, TEXT("frequency"));
    Out.FrequencyNoise = Num(C, TEXT("frequencyNoiseFactor"));
    Out.Phase = Num(C, TEXT("phase"));
    Out.MinTime = Num(C, TEXT("minTimeModifier"));
    Out.MinSpeed = Num(C, TEXT("minSpeed"));
    Out.MaxSpeed = Num(C, TEXT("maxSpeed"));
    Out.SideRotation = Vec(C, TEXT("rotation"));
    Out.SideRotationNoise = Num(C, TEXT("rotationNoise"));
    Out.RiseRotation = Vec(C, TEXT("vDisplacementRotation"));
    Out.RiseRotationNoise = Num(C, TEXT("vDisplacementRotationNoise"));
    return Out;
}
/** Critically damped: Value follows Target, both by component. */
template <typename T> void Damped(T& Value, T& Velocity, const T& Target, double Seconds)
{
    if (Seconds >= FollowJump)
    {
        Value = Target;
        Velocity = Target * 0.0;
        return;
    }
    const double X = FollowRate * Seconds, E = 1 / (1 + X + 0.48 * X * X + 0.235 * X * X * X);
    const T D = Value - Target, K = (Velocity + D * FollowRate) * Seconds;
    Velocity = (Velocity - K * FollowRate) * E;
    Value = Target + (D + K) * E;
}
float Ease(float From, float To, float In, float Out, float Seconds)
{
    return From + (To - From) * FMath::Clamp(Seconds * (FMath::Abs(From) < FMath::Abs(To) ? In : Out), 0.f, 1.f);
}
} // namespace

float FSCWeaponMotionSet::FCurve::At(float X) const
{
    const int32 Keys = Points.Num() / 3;
    auto Key = [&](int32 I) { return Points[3 * I + 1]; };
    if (Keys == 0) return 0;
    if (X <= Key(0).X) return Key(0).Y;
    if (X >= Key(Keys - 1).X) return Key(Keys - 1).Y;
    int32 I = 0;
    while (I + 2 < Keys && X > Key(I + 1).X) ++I;
    const FVector2f P[] = {Key(I), Points[3 * I + 2], Points[3 * I + 3], Key(I + 1)};
    auto Bezier = [](float A, float B, float C, float D, float T) {
        const float S = 1 - T;
        return S * S * S * A + 3 * S * S * T * B + 3 * S * T * T * C + T * T * T * D;
    };
    float Low = 0, High = 1;
    for (int32 Step = 0; Step < 20; ++Step)
    {
        const float T = (Low + High) / 2;
        (Bezier(P[0].X, P[1].X, P[2].X, P[3].X, T) < X ? Low : High) = T;
    }
    return Bezier(P[0].Y, P[1].Y, P[2].Y, P[3].Y, (Low + High) / 2);
}
FSCWeaponMotionSet FSCWeaponMotionSet::Parse(const FObj& Motion)
{
    FSCWeaponMotionSet Out;
    Out.AimSeconds = Num(Motion, TEXT("aim_seconds"));
    Out.EyeOffset = Vec(Motion, TEXT("eye_offset"));
    const TArray<TSharedPtr<FJsonValue>>*Setups, *Clips;
    if (!Motion || !Motion->TryGetArrayField(TEXT("setups"), Setups)) return Out;
    for (const auto& V : *Setups)
    {
        const FObj S = V->Type == EJson::Object ? V->AsObject() : FObj();
        FSetup Setup;
        if (const FObj Filters = Obj(S, TEXT("filters")))
            for (const auto& F : Filters->Values) Setup.Filters.Add(FString(*F.Key), F.Value->AsString());
        if (S && S->TryGetArrayField(TEXT("clips"), Clips))
            for (const auto& CV : *Clips)
            {
                const FObj C = CV->Type == EJson::Object ? CV->AsObject() : FObj();
                FString Type, Hand;
                if (!C || !C->TryGetStringField(TEXT("__type"), Type)) continue;
                C->TryGetStringField(TEXT("poseType"), Hand);
                if (Type == TEXT("WeaponProceduralClipPose") && Hand == TEXT("RightHand") && Setup.Pose.IsEmpty()) Setup.Pose.Add(ParsePose(C));
                else if (Type == TEXT("WeaponProceduralClipSway") && Setup.Sway.IsEmpty()) Setup.Sway.Add(ParseSway(C));
                else if (Type == TEXT("WeaponProceduralClipHandsOverlay") && Setup.Bob.IsEmpty()) Setup.Bob.Add(ParseBob(C));
            }
        if (!Setup.Pose.IsEmpty() || !Setup.Sway.IsEmpty() || !Setup.Bob.IsEmpty()) Out.Setups.Add(MoveTemp(Setup));
    }
    return Out;
}
void FSCWeaponMotionSet::Find(const TMap<FString, FString>& State, const FPose*& Pose, const FSway*& Sway, const FBob*& Bob) const
{
    Pose = nullptr;
    Sway = nullptr;
    Bob = nullptr;
    for (const FSetup& S : Setups)
    {
        bool bFits = true;
        for (const auto& [Kind, Wanted] : S.Filters)
        {
            const FString* Is = State.Find(Kind);
            bFits &= Is && Is->Equals(Wanted, ESearchCase::IgnoreCase);
        }
        if (!bFits) continue;
        if (!Pose && !S.Pose.IsEmpty()) Pose = &S.Pose[0];
        if (!Sway && !S.Sway.IsEmpty()) Sway = &S.Sway[0];
        if (!Bob && !S.Bob.IsEmpty()) Bob = &S.Bob[0];
    }
}

FVector FSCBreathingSet::FPart::At(float Phase, float Aimed) const
{
    return FVector(Curves[0].At(Phase), Curves[1].At(Phase), Curves[2].At(Phase)) * FMath::Lerp(Hip, Eye, Aimed);
}
FSCBreathingSet FSCBreathingSet::Parse(const FObj& Breathing)
{
    FSCBreathingSet Out;
    const FObj Style = Obj(Breathing, TEXT("style"));
    const TArray<TSharedPtr<FJsonValue>>* Exertions;
    if (!Style || !Breathing->TryGetArrayField(TEXT("exertions"), Exertions)) return Out;
    // The last degree of exertion that a rested player's stamina still falls under, as the client goes through them.
    const float Stamina = Num(Style, TEXT("maxInputValue"), 1);
    FObj Rested;
    for (const auto& V : *Exertions)
    {
        const FObj E = V->Type == EJson::Object ? V->AsObject() : FObj();
        if (Num(E, TEXT("max_stamina")) < Stamina) break;
        Rested = E;
    }
    const FObj Weapon = Obj(Rested, TEXT("weapon"));
    if (!Weapon) return Out;
    auto Curve = [&](const TCHAR* Name, float X) {
        FSCWeaponMotionSet::FCurve C;
        ParsePoints(Obj(Style, Name), C);
        return C.At(X);
    };
    const float Effort = Curve(TEXT("VO2FromInput"), Stamina);
    Out.HalfSeconds = FMath::Clamp(Curve(TEXT("durationFromVO2"), Effort), Num(Style, TEXT("minDuration")), Num(Style, TEXT("maxDuration")));
    Out.Depth = FMath::Min(FMath::Clamp(Curve(TEXT("volumeFromVO2"), Effort), Num(Style, TEXT("minVolume")), Num(Style, TEXT("maxVolume"))),
                           Num(Rested, TEXT("max_fullness"), 1));
    const float Scale = Num(Weapon, TEXT("additionalScale"), 1);
    auto Part = [&](const TCHAR* Name, FPart& To) {
        const FObj P = Obj(Weapon, Name);
        To.Hip = Num(P, TEXT("magnitude")) * Scale;
        To.Eye = Num(P, TEXT("magnitudeADS")) * Scale;
        const TCHAR* const Names[] = {TEXT("curveX"), TEXT("curveY"), TEXT("curveZ")};
        for (int32 I = 0; I < 3; ++I) ParsePoints(Obj(P, Names[I]), To.Curves[I]);
    };
    Part(TEXT("translation"), Out.Place);
    Part(TEXT("rotation"), Out.Turn);
    if (Bool(Weapon, TEXT("relativeToShoulder"))) Breathing->TryGetStringField(TEXT("shoulder_joint"), Out.Pivot);
    return Out;
}
void FSCWeaponBreath::Advance(const FSCBreathingSet& Set, bool bAimed, float DeltaSeconds)
{
    if (Set.HalfSeconds <= 0 || DeltaSeconds <= 0) return;
    Aimed = FMath::FInterpConstantTo(Aimed, bAimed ? 1.f : 0.f, DeltaSeconds, 1 / BreathToEye);
    Way += DeltaSeconds / Set.HalfSeconds;
    if (Way < 1) return;
    Way = FMath::Frac(Way);
    bOut = !bOut;
    From = To;
    if (bOut) To = Set.Depth * Noise.FRandRange(1 - BreathChance, 1 + BreathChance);
}
FTransform FSCWeaponBreath::Native(const FSCBreathingSet& Set, const FVector& Pivot) const
{
    const float Phase = (bOut ? 0.5f : 0.f) + Way / 2, Deep = FMath::Lerp(From, To, Way);
    const FQuat Turned = FSCWeaponMotion::Turn(FMath::RadiansToDegrees(Set.Turn.At(Phase, Aimed) * Deep));
    return FTransform(Turned, Set.Place.At(Phase, Aimed) * Deep + Pivot - Turned.RotateVector(Pivot));
}

void FSCWeaponMotion::FSmooth::FollowPlace(const FVector& Target, double DeltaSeconds)
{
    Damped(Place, PlaceVelocity, Target, DeltaSeconds);
}
void FSCWeaponMotion::FSmooth::FollowRotation(FQuat Target, double DeltaSeconds)
{
    FVector4 T(Target.X, Target.Y, Target.Z, Target.W);
    if (Dot4(T, Rotation) < 0) T = T * -1.0;
    Damped(Rotation, RotationVelocity, T, DeltaSeconds);
}
FQuat FSCWeaponMotion::Turn(const FVector& Degrees)
{
    const FVector R = FVector(FMath::DegreesToRadians(Degrees.X), FMath::DegreesToRadians(Degrees.Y), FMath::DegreesToRadians(Degrees.Z));
    return FQuat(FVector::ZAxisVector, R.Z) * FQuat(FVector::YAxisVector, R.Y) * FQuat(FVector::XAxisVector, R.X);
}
void FSCWeaponMotion::Advance(const FSCWeaponMotionSet* Set, const FInput& Input)
{
    const FSCWeaponMotionSet::FPose* Pose = nullptr;
    const FSCWeaponMotionSet::FSway* Sway = nullptr;
    const FSCWeaponMotionSet::FBob* Bob = nullptr;
    if (Set) Set->Find(Input.State, Pose, Sway, Bob);
    AdvancePose(Pose, Set ? Set->AimSeconds : 0.f, Input);
    if (Input.DeltaSeconds <= 0) return;
    static const FSCWeaponMotionSet::FSway NoSway;
    static const FSCWeaponMotionSet::FBob NoBob;
    if (!Sway)
    {
        // Nothing sways (no weapon in the hand): it starts from what the player does then, not from an old turn.
        Turned = Tilted = Front = Side = 0;
        Filtered = Input.Move;
    }
    AdvanceSway(Sway ? *Sway : NoSway, Input);
    AdvanceBob(Bob ? *Bob : NoBob, Input);
}
void FSCWeaponMotion::AdvancePose(const FSCWeaponMotionSet::FPose* Pose, float AimSeconds, const FInput& Input)
{
    static const FSCWeaponMotionSet::FPose None = [] { FSCWeaponMotionSet::FPose P; P.BlendTime = PutAway; return P; }();
    const FSCWeaponMotionSet::FPose& Wanted = Pose ? *Pose : None;
    if (!To || !(*To == Wanted))
    {
        FromPlace = Place;
        FromAngles = Angles;
        PoseTime = 0;
        PoseDuration = !To ? 0.f : Pose && AimSeconds > 0 ? Wanted.TimeFactor * AimSeconds : Wanted.BlendTime;
        To = Wanted;
    }
    PoseTime = FMath::Min(PoseTime + FMath::Max(Input.DeltaSeconds, 0.f), PoseDuration);
    const float U = PoseDuration > 0 ? PoseTime / PoseDuration : 1.f;
    auto Curved = [U](const FSCWeaponMotionSet::FCurve (&Curves)[3]) {
        return U < 1 ? FVector(Curves[0].Max * Curves[0].At(U), Curves[1].Max * Curves[1].At(U), Curves[2].Max * Curves[2].At(U)) : FVector::ZeroVector;
    };
    const FVector Target = FVector(To->Position) - (To->bToSight ? FVector(Input.Sight.X, 0, Input.Sight.Z) : FVector::ZeroVector);
    Place = FMath::Lerp(FromPlace, Target, double(U)) + Curved(To->PositionCurves);
    Angles = FMath::Lerp(FromAngles, FVector(To->Rotation), double(U)) + Curved(To->RotationCurves);
}
void FSCWeaponMotion::AdvanceSway(const FSCWeaponMotionSet::FSway& S, const FInput& Input)
{
    const float Dt = Input.DeltaSeconds;
    // The look: a turn above the dead rate, and looking up and down or falling.
    const float Rate = FMath::Abs(Input.YawRate);
    const float Turn1 = Rate > DeadTurn ? FMath::Sign(Input.YawRate) * FMath::Square(FMath::Min(1.f, (Rate - DeadTurn) / FullTurn)) : 0.f;
    const float Tilt1 = FMath::Clamp(TiltShare * FMath::Clamp(float(Input.Velocity.Z) * S.FallScale, -1.f, 1.f) + TiltShare * Input.PitchRate, -1.f, 1.f);
    Turned = Ease(Turned, Turn1, S.EaseIn, S.EaseOut, Dt);
    Tilted = Ease(Tilted, Tilt1, S.EaseIn, S.EaseOut, Dt);
    Look.FollowPlace(FVector(Turned * S.LookOffset.X, 0, -Tilted * S.LookOffset.Y) * 0.01, Dt);
    Look.FollowRotation(Turn(FVector(S.TurnRotation) * Turned) * Turn(FVector(S.TiltRotation) * Tilted), Dt);
    // The kick: the change of where the player wants to go; to the side it can be held.
    const float G = FMath::Min(1.f, Dt * S.LowPass);
    const FVector2f Before = Filtered;
    Filtered += (Input.Move - Filtered) * G;
    const FVector2f Share(S.Front != 0 ? 1 / S.Front : 1.f, S.Front), Now = Filtered * Share, Change = (Filtered - Before) * Share;
    auto Shaped = [&](float D) {
        const float V = FMath::Clamp(D / Dt * S.Gain, -1.f, 1.f);
        return V == 0 ? 0.f : FMath::Sign(V) * FMath::Pow(FMath::Abs(V), S.Exponent);
    };
    Front += G * (Shaped(Change.Y) - Front);
    Side += G * (Shaped(S.bHoldSide ? Now.X : Change.X) - Side);
    Kick.FollowPlace(FVector(-S.KickOffset.X * Side, -S.KickOffset.Y * Front, -S.KickOffset.Z * FMath::Max(FMath::Abs(Side), FMath::Abs(Front))) * 0.01, Dt);
    Kick.FollowRotation(Turn(FVector(S.SideRotation) * Side) * Turn(FVector(S.FrontRotation) * Front), Dt);
}
void FSCWeaponMotion::AdvanceBob(const FSCWeaponMotionSet::FBob& B, const FInput& Input)
{
    const float Dt = Input.DeltaSeconds, Speed = float(Input.Velocity.Size());
    const float K = B.MaxSpeed > B.MinSpeed ? FMath::Clamp((Speed - B.MinSpeed) / (B.MaxSpeed - B.MinSpeed), 0.f, 1.f) : 0.f;
    const bool bSteps = Speed < StepSpeed;
    float Across = 0, Up = 0; // -1..1, 0..1
    float NewSwing = Swing;
    if (bSteps)
    {
        Across = Input.Cycle >= 0 ? FMath::Sin(UE_TWO_PI * Input.Cycle) : 0.f;
        Up = FMath::Abs(Across);
        NewSwing = Across < 0 ? -1.f : 1.f;
    }
    else
    {
        Run += Swing * Dt * (B.Frequency + Chance[2] * B.FrequencyNoise) * (B.MinTime + (1 - B.MinTime) * K);
        if (FMath::Abs(Run) >= 1)
        {
            NewSwing = Run > 0 ? -1.f : 1.f;
            Run = FMath::Clamp(Run, -1.f, 1.f);
        }
        Across = -Run;
        Up = FMath::Abs(FMath::Sin((Run / 2 + 0.5f) * UE_PI + B.Phase));
    }
    if (NewSwing != Swing && (bSteps || NewSwing > 0)) // every sweep is a little different
        for (float& C : Chance) C = Noise.FRand();
    Swing = NewSwing;
    const float RiseNow = B.Rise + Chance[0] * B.RiseNoise, SideNow = B.Side + Chance[1] * B.SideNoise;
    const float SideTurn = 1 + Chance[3] * B.SideRotationNoise, RiseTurn = 1 + Chance[4] * B.RiseRotationNoise;
    Bobbing.FollowPlace(FVector(Across * K * SideNow, 0, Up * K * RiseNow) * 0.01, Dt);
    // The angles go with metres over centimetres: the authored numbers count as hundredths (so it is in the client).
    const float Shape = FMath::Abs(FMath::Cos(B.Phase));
    const double A = SideNow != 0 ? Swing * Bobbing.Place.X / SideNow : 0, V = K > 0 && RiseNow * Shape > 0 ? Swing * Up * 0.01 / Shape : 0;
    Bobbing.FollowRotation(Turn(FVector(B.SideRotation) * SideTurn * A + FVector(B.RiseRotation) * RiseTurn * V), Dt);
}
FTransform FSCWeaponMotion::Native() const
{
    // The pose outermost, then the look, the kick and the bob.
    return Bobbing.Get() * Kick.Get() * Look.Get() * FTransform(Turn(Angles), Place);
}
FTransform FSCWeaponMotion::ToJoint(const FTransform& N)
{
    // The sidecars' axes are x, -z, y of the game's.
    const FVector P = N.GetTranslation();
    const FQuat Q = N.GetRotation();
    return FTransform(FSCClipSampling::SidecarRotation(FQuat(Q.X, -Q.Z, Q.Y, Q.W)), FSCClipSampling::SidecarPosition(FVector(P.X, -P.Z, P.Y)));
}
FVector FSCWeaponMotion::ToGame(const FVector& P)
{
    return FVector(P.Y, P.Z, -P.X) / 100;
}
FVector FSCWeaponMotion::EyeShift(const FSCWeaponMotionSet& Set, const FVector& Sight, float Progress)
{
    // Along the view by the sight's place on the weapon and the offset, across it by the offset alone: the pose puts the sight there.
    return FVector(Sight.Y + Set.EyeOffset.Y, Set.EyeOffset.X, Set.EyeOffset.Z) * 100 * Progress;
}
FString FSCWeaponMotion::Describe() const
{
    const FTransform N = Native();
    return FString::Printf(TEXT("cm=(%.2f,%.2f,%.2f) turned=%.2f tilted=%.2f front=%.2f side=%.2f"), N.GetTranslation().X * 100, N.GetTranslation().Y * 100,
                           N.GetTranslation().Z * 100, Turned, Tilted, Front, Side);
}
