// WP-P2b null-RHI tests: blend-space weights over the whole parameter grid, additive composition at the last
// frame, the weapon state machine, the aim pose and depth-of-field math, and (with -SCPlayerPackage=<kit tar>) the imported rig, its player joints and
// weapon re-parenting between stow and hand ports.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "SCMeshes.h"
#include "SCClipCatalog.h"
#include "HAL/IConsoleManager.h"
#include "SCPlayerAnimator.h"
#include "SCPlayerBody.h"
#include "SCPlayerKit.h"
#include "SCFirstPersonCharacter.h"
#include "SCImportJob.h"
#include "SCPackageSource.h"
#include "SCTestPackages.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/CollisionProfile.h"
#include "Camera/CameraComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SCSkeletonBuilder.h"
#include "SCWeaponMotion.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// Visibly synthetic grid: speeds 0/2/4, angles -pi/0/pi, four quads.
FSCBlendSpace SyntheticSpace()
{
    FSCBlendSpace S;
    S.Id = TEXT("synthetic");
    S.Dimensions = {{TEXT("MoveSpeed"), 0, 4, 0, 4}, {TEXT("TravelAngle"), -UE_PI, UE_PI, -UE_PI, UE_PI}};
    for (int32 I = 0; I < 3; ++I)
        for (int32 J = 0; J < 3; ++J)
        {
            FSCBlendExample E;
            E.Clip = FName(*FString::Printf(TEXT("c%d%d"), I, J));
            E.Params = {2.f * I, UE_PI * (J - 1)};
            S.Examples.Add(E);
        }
    for (int32 I = 0; I < 2; ++I)
        for (int32 J = 0; J < 2; ++J)
            S.Faces.Add({I * 3 + J, (I + 1) * 3 + J, (I + 1) * 3 + J + 1, I * 3 + J + 1});
    return S;
}
bool CheckGrid(FAutomationTestBase& Test, const FSCBlendSpace& Space, int32 Steps, int32& Samples)
{
    if (Space.Dimensions.Num() != 2) return true;
    bool OK = true;
    TArray<TPair<int32, float>> W;
    const auto &A = Space.Dimensions[0], &B = Space.Dimensions[1];
    // The whole grid, one cell beyond the bounds on every side (clamped to the nearest face).
    for (int32 I = -1; I <= Steps + 1; ++I)
        for (int32 J = -1; J <= Steps + 1; ++J)
        {
            const float X = A.Min + (A.Max - A.Min) * I / Steps, Y = B.Min + (B.Max - B.Min) * J / Steps;
            FSCBlendSampler::Weights(Space, {X, Y}, W);
            float Sum = 0;
            bool Negative = false;
            for (const auto& P : W) { Sum += P.Value; Negative |= P.Value < 0; }
            ++Samples;
            if (W.IsEmpty() || Negative || !FMath::IsNearlyEqual(Sum, 1.f, 1e-4f))
            {
                Test.AddError(FString::Printf(TEXT("%s at (%g, %g): %d weights, sum %g, negative %d"), *Space.Id.ToString(), X, Y, W.Num(), Sum, Negative));
                OK = false;
            }
        }
    return OK;
}
/** -SCPlayerPackage=<kit tar>, else the default kit exported from the archive (SCTestPackages). */
TSharedPtr<FSCTarPackageSource> LoadPackage(FString* Error = nullptr)
{
    FString Path;
    if (!FParse::Value(FCommandLine::Get(), TEXT("SCPlayerPackage="), Path))
    {
        FString Detail;
        TSharedPtr<FSCTarPackageSource> Kit = SCTestPackages::PlayerKit(Detail);
        if (Error) *Error = Detail;
        return Kit;
    }
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *Path)) return nullptr;
    return MakeShared<FSCTarPackageSource>(MoveTemp(Bytes));
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerBlendWeights, "SCBridge.Player.BlendWeights", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerBlendWeights::RunTest(const FString&)
{
    const FSCBlendSpace Space = SyntheticSpace();
    int32 Samples = 0;
    CheckGrid(*this, Space, 40, Samples);
    TArray<TPair<int32, float>> W;
    for (int32 E = 0; E < Space.Examples.Num(); ++E)
    {
        FSCBlendSampler::Weights(Space, Space.Examples[E].Params, W);
        const auto* Own = W.FindByPredicate([&](const TPair<int32, float>& P) { return P.Key == E; });
        TestTrue(FString::Printf(TEXT("example %d reproduces itself"), E), Own && Own->Value > 0.999f);
    }
    // Midway between two examples on an edge: half each.
    FSCBlendSampler::Weights(Space, {1.f, 0.f}, W);
    float A = 0, B = 0;
    for (const auto& P : W) { if (P.Key == 1) A = P.Value; if (P.Key == 4) B = P.Value; }
    TestTrue(TEXT("edge midpoint interpolates linearly"), FMath::IsNearlyEqual(A, 0.5f, 1e-4f) && FMath::IsNearlyEqual(B, 0.5f, 1e-4f));
    TestEqual(TEXT("locomotion input maps by dimension name"), FSCBlendSampler::LocomotionParams(Space, 3, -1), TArray<float>({3.f, -1.f}));
    TestEqual(TEXT("nominal forward speed = fastest forward example in the grid"), FSCBlendSampler::NominalForwardSpeed(Space), 4.f);
    // Degenerate faces (review #11): collinear A(0,0) B(1,0) C(2,0) sampled at C returns C; coincident A=B with C.
    {
        FSCBlendSpace Line;
        Line.Id = TEXT("collinear");
        Line.Dimensions = {{TEXT("MoveSpeed"), 0, 2, 0, 2}, {TEXT("TravelAngle"), -1, 1, -1, 1}};
        for (float X : {0.f, 1.f, 2.f}) { FSCBlendExample E; E.Params = {X, 0.f}; Line.Examples.Add(E); }
        Line.Faces.Add({0, 1, 2});
        FSCBlendSampler::Weights(Line, {2.f, 0.f}, W);
        TestTrue(TEXT("collinear face sampled at C reproduces C"), W.Num() == 1 && W[0].Key == 2 && FMath::IsNearlyEqual(W[0].Value, 1.f));
        FSCBlendSampler::Weights(Line, {1.5f, 0.f}, W);
        float WB = 0, WC = 0;
        for (const auto& P : W) { if (P.Key == 1) WB = P.Value; if (P.Key == 2) WC = P.Value; }
        TestTrue(TEXT("collinear face between B and C interpolates B/C"), FMath::IsNearlyEqual(WB, 0.5f, 1e-4f) && FMath::IsNearlyEqual(WC, 0.5f, 1e-4f));
        Line.Examples[1].Params = {0.f, 0.f}; // A == B
        FSCBlendSampler::Weights(Line, {2.f, 0.f}, W);
        TestTrue(TEXT("coincident A=B: C still reachable"), W.Num() == 1 && W[0].Key == 2);
    }
    // Combined space (review #8): two components covering the same point; the choosing selector decides.
    {
        FSCBlendSpace Comb;
        Comb.Id = TEXT("comb");
        Comb.Dimensions = {{TEXT("TurnAngle"), -3, 3, -3, 3}};
        Comb.Components = {TEXT("narrow"), TEXT("wide")};
        auto Add = [&](float X, int32 C) { FSCBlendExample E; E.Params = {X}; E.Component = C; Comb.Examples.Add(E); };
        Add(-1, 0); Add(1, 0); Add(-3, 1); Add(3, 1);
        Comb.Faces = {{0, 1}, {2, 3}};
        FSCBlendSelector Sel; Sel.Name = TEXT("TurnAngle"); Sel.Dimension = 0; Sel.bChooseBlendSpace = true;
        Comb.Selectors.Add(Sel);
        FSCBlendSampler::Weights(Comb, {0.5f}, W);
        TestTrue(TEXT("selector: 0.5 inside the first component -> only its examples"), W.Num() > 0 && W.ContainsByPredicate([](const TPair<int32, float>& P) { return P.Key == 1; })
            && !W.ContainsByPredicate([](const TPair<int32, float>& P) { return P.Key >= 2; }));
        FSCBlendSampler::Weights(Comb, {2.f}, W);
        TestTrue(TEXT("selector: 2 only in the second component"), W.Num() > 0 && !W.ContainsByPredicate([](const TPair<int32, float>& P) { return P.Key < 2; }));
        TestEqual(TEXT("select component"), Comb.SelectComponent({2.f}), 1);
    }
    // TravelAngle seam (review #13): sticky on the side used last frame, unchanged away from it.
    TestTrue(TEXT("seam: -pi side kept"), FSCBlendSampler::StickySeamAngle(UE_PI - 0.01f, -UE_PI + 0.01f) < -UE_PI);
    TestTrue(TEXT("seam: +pi side kept"), FSCBlendSampler::StickySeamAngle(-UE_PI + 0.01f, UE_PI - 0.02f) > UE_PI);
    TestEqual(TEXT("seam: same side unchanged"), FSCBlendSampler::StickySeamAngle(UE_PI - 0.01f, UE_PI - 0.2f), UE_PI - 0.01f);
    TestEqual(TEXT("seam: far from pi unchanged"), FSCBlendSampler::StickySeamAngle(1.f, -UE_PI + 0.01f), 1.f);
    // Real spaces from a kit, when one is given.
    if (TSharedPtr<FSCTarPackageSource> Package = LoadPackage())
    {
        TSharedPtr<FSCPlayerKit> Kit;
        TSharedPtr<FSCPlayerClipMap> Clips;
        int32 Failed = 0;
        FString Error;
        const FString Scene = FSCPlayerKit::FindRootScene(*Package);
        TArray<uint8> Bytes;
        FSCPlayerKit Parsed;
        TestTrue(TEXT("kit scene parses"), Package->ReadBytes(Scene, Bytes, Error) &&
            FSCPlayerKit::Parse(FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num())), FPaths::GetPath(Scene), Parsed, Error));
        int32 Spaces = 0, Seams = 0, SeamBreaks = 0, Combined = 0;
        for (const auto& Pair : Parsed.BlendSpaces)
        {
            if (Pair.Value.Dimensions.Num() == 2 && CheckGrid(*this, Pair.Value, 24, Samples)) ++Spaces;
            Combined += !Pair.Value.Components.IsEmpty();
            TestTrue(Pair.Key.ToString() + TEXT(": selectors evaluable"), Pair.Value.Unsupported.IsEmpty());
            // TravelAngle seam (review #13): the clips and weights at +pi-eps and -pi+eps (nominal forward speed).
            const int32 AngleDim = Pair.Value.Dimension(TEXT("TravelAngle"));
            if (AngleDim == INDEX_NONE || Pair.Value.Dimensions.Num() != 2 || !FSCBlendSampler::CoversAngle(Pair.Value, UE_PI - 1e-3f) || !FSCBlendSampler::CoversAngle(Pair.Value, -UE_PI + 1e-3f)) continue;
            ++Seams;
            const float Speed = FSCBlendSampler::NominalForwardSpeed(Pair.Value);
            TMap<FName, float> Side[2];
            for (int32 K = 0; K < 2; ++K)
            {
                FSCBlendSampler::Weights(Pair.Value, FSCBlendSampler::LocomotionParams(Pair.Value, Speed, K ? -UE_PI + 1e-3f : UE_PI - 1e-3f), W);
                for (const auto& P : W) Side[K].FindOrAdd(Pair.Value.Examples[P.Key].Clip) += P.Value;
            }
            float Diff = 0;
            for (const auto& P : Side[0]) Diff += FMath::Abs(P.Value - Side[1].FindRef(P.Key));
            for (const auto& P : Side[1]) if (!Side[0].Contains(P.Key)) Diff += P.Value;
            if (Diff > 0.01f) { ++SeamBreaks; AddInfo(FString::Printf(TEXT("seam %s: clip weights differ by %.3f across +-pi"), *Pair.Key.ToString(), Diff)); }
        }
        AddInfo(FString::Printf(TEXT("kit seams checked=%d discontinuous=%d combined spaces=%d"), Seams, SeamBreaks, Combined));
        TestTrue(TEXT("kit combined spaces parsed with components"), Combined > 0);
        for (const FString& D : Parsed.Diagnostics) AddInfo(TEXT("kit diagnostic: ") + D);
        AddInfo(FString::Printf(TEXT("kit blend spaces checked=%d of %d"), Spaces, Parsed.BlendSpaces.Num()));
        TestTrue(TEXT("kit has 2-D blend spaces"), Spaces > 0);
    }
    AddInfo(FString::Printf(TEXT("samples=%d"), Samples));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerAdditive, "SCBridge.Player.AdditiveLastFrame", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerAdditive::RunTest(const FString&)
{
    // Synthetic sidecar: bone "b" rotates 30 degrees about X and moves 1 m at frame 0, identity at the last frame.
    const double S = FMath::Sin(FMath::DegreesToRadians(15.0)), C = FMath::Cos(FMath::DegreesToRadians(15.0));
    const FString Json = FString::Printf(TEXT("{\"name\":\"synthetic_add\",\"fps\":30,\"frame_count\":10,\"duration\":0.3333333,\"additive\":true,")
        TEXT("\"bones\":{\"0x1\":{\"source_node_name\":\"b\",\"has_rotation\":true,\"has_position\":true,")
        TEXT("\"rotation\":[[%f,%f,0,0],[1,0,0,0]],\"rotation_time\":[0,10],\"position\":[[1,0,0],[0,0,0]],\"position_time\":[0,10]}}}"), C, S);
    FSCPlayerClip Clip;
    FString Error;
    TestTrue(TEXT("parse"), FSCPlayerClip::Parse(Json, [](const FString& N) { return N == TEXT("b") ? 1 : INDEX_NONE; }, Clip, Error));
    TestTrue(TEXT("additive flag read from the asset"), Clip.bAdditive);
    TArray<FTransform> Base = {FTransform::Identity, FTransform(FRotator(10, 20, 30), FVector(5, 6, 7))};
    TArray<FTransform> Pose = Base;
    Clip.ApplyAdditive(Clip.Duration, 1, Pose);
    TestTrue(TEXT("last frame leaves the base pose unchanged"),
             Pose[1].GetRotation().Equals(Base[1].GetRotation(), 1e-5) && Pose[1].GetTranslation().Equals(Base[1].GetTranslation(), 1e-4));
    Pose = Base;
    Clip.ApplyAdditive(0, 1, Pose);
    TestTrue(TEXT("first frame changes the base"), !Pose[1].GetRotation().Equals(Base[1].GetRotation(), 1e-3));
    TestTrue(TEXT("translation adds"), FVector::Dist(Pose[1].GetTranslation(), Base[1].GetTranslation()) > 50);
    TestTrue(TEXT("delta composes in the parent's frame (delta * base)"),
             Pose[1].GetRotation().Equals((FQuat(FSCClipSampling::SidecarRotation(FQuat(S, 0, 0, C))) * Base[1].GetRotation()).GetNormalized(), 1e-4));
    Pose = Base;
    Clip.ApplyAdditive(0, 0, Pose);
    TestTrue(TEXT("zero weight is a no-op"), Pose[1].Equals(Base[1], 1e-6));
    // Non-identity terminal key (review #12): 20 degrees about the sidecar X axis at the last frame; expected
    // pose computed independently as axis-angle in UE space applied before the base rotation.
    {
        const double S2 = FMath::Sin(FMath::DegreesToRadians(10.0)), C2 = FMath::Cos(FMath::DegreesToRadians(10.0));
        const FString Json2 = FString::Printf(TEXT("{\"name\":\"terminal_add\",\"fps\":30,\"frame_count\":10,\"duration\":0.3333333,\"additive\":true,")
            TEXT("\"bones\":{\"0x1\":{\"source_node_name\":\"b\",\"has_rotation\":true,\"has_position\":false,")
            TEXT("\"rotation\":[[1,0,0,0],[%f,%f,0,0]],\"rotation_time\":[0,10]}}}"), C2, S2);
        FSCPlayerClip Terminal;
        TestTrue(TEXT("parse terminal"), FSCPlayerClip::Parse(Json2, [](const FString& N) { return N == TEXT("b") ? 1 : INDEX_NONE; }, Terminal, Error));
        Pose = Base;
        Terminal.ApplyAdditive(Terminal.Duration, 1, Pose);
        const FQuat Delta = FSCClipSampling::SidecarRotation(FQuat(S2, 0, 0, C2));
        const FVector Axis = Delta.GetRotationAxis();
        TestTrue(TEXT("terminal delta is 20 degrees"), FMath::IsNearlyEqual(FMath::RadiansToDegrees(Delta.GetAngle()), 20.0, 1e-3));
        const FQuat Expected = (FQuat(Axis, FMath::DegreesToRadians(20.0)) * Base[1].GetRotation()).GetNormalized();
        TestTrue(TEXT("terminal key applied at the last frame"), Pose[1].GetRotation().Equals(Expected, 1e-4));
        TestTrue(TEXT("half weight = half angle"), [&] { TArray<FTransform> P = Base; Terminal.ApplyAdditive(Terminal.Duration, 0.5f, P);
            return P[1].GetRotation().Equals((FQuat(Axis, FMath::DegreesToRadians(10.0)) * Base[1].GetRotation()).GetNormalized(), 1e-4); }());
    }
    // Layer clocks (review #7): a 2 s additive over a 0.5 s base keeps its own time, looped or held.
    {
        FSCMotionLayer L;
        L.Speed = 1; L.bLoop = true;
        TestTrue(TEXT("additive runs its own 2 s, not the base's phase"), FMath::IsNearlyEqual(FSCPlayerAnimator::LayerSeconds(L, 2.f, 1.25f), 1.25f));
        TestTrue(TEXT("looped past the end"), FMath::IsNearlyEqual(FSCPlayerAnimator::LayerSeconds(L, 2.f, 2.5f), 0.5f));
        L.Speed = 0.5f; L.StartTime = 0.2f;
        TestTrue(TEXT("speed and start time"), FMath::IsNearlyEqual(FSCPlayerAnimator::LayerSeconds(L, 2.f, 1.f), 0.7f));
        L.bLoop = false;
        TestTrue(TEXT("not looped: held at the end"), FMath::IsNearlyEqual(FSCPlayerAnimator::LayerSeconds(L, 2.f, 10.f), 2.f));
        L.Speed = 0;
        TestTrue(TEXT("zero speed holds the start time"), FMath::IsNearlyEqual(FSCPlayerAnimator::LayerSeconds(L, 2.f, 10.f), 0.2f));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerArmSolution, "SCBridge.Player.ArmSolution", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerArmSolution::RunTest(const FString&)
{
    // Spine > clavicle > upper arm > forearm > hand, a slightly bent arm forward, joints turned at random.
    const TArray<int32> Parents = {INDEX_NONE, 0, 1, 2, 3};
    FRandomStream Random(7);
    auto Any = [&](double Degrees) { return FQuat(Random.GetUnitVector(), FMath::DegreesToRadians(Random.FRandRange(0.f, float(Degrees)))); };
    int32 Far = 0;
    for (int32 Case = 0; Case < 200; ++Case)
    {
        TArray<FTransform> Bind = {FTransform(FQuat::Identity, FVector(0, 0, 140)), FTransform(Any(180), FVector(0, 5, 5)), FTransform(Any(180), FVector(0, 14, 0)),
                                   FTransform(Any(180), FVector(0, 0, 28)), FTransform(Any(180), FVector(0, 0, 26))};
        const FTransform Shoulder = FSCPoseLayers::ComponentSpace(Parents, Bind, 2);
        const FVector Goal = Shoulder.GetLocation() + Random.GetUnitVector() * Random.FRandRange(25.f, 48.f);
        TArray<FTransform> Pose = Bind;
        const FTransform Wanted(Any(180), Goal);
        FSCPoseLayers::SolveArm(Parents, 4, Wanted, Pose);
        const FTransform Hand = FSCPoseLayers::ComponentSpace(Parents, Pose, 4);
        TestTrue(FString::Printf(TEXT("case %d: the hand has the goal's rotation"), Case), Hand.GetRotation().Equals(Wanted.GetRotation(), 1e-4) || Hand.GetRotation().Equals(Wanted.GetRotation() * -1.0, 1e-4));
        for (int32 B = 1; B < 5; ++B)
            TestTrue(FString::Printf(TEXT("case %d: bone %d keeps its length"), Case, B), Pose[B].GetTranslation().Equals(Bind[B].GetTranslation(), 1e-6) && !Pose[B].ContainsNaN());
        // Within the elbow's limits and off the clavicle's near end the goal is reached.
        Far += FVector::Dist(Hand.GetLocation(), Goal) > 0.1;
    }
    AddInfo(FString::Printf(TEXT("goals not reached: %d of 200"), Far));
    TestTrue(TEXT("nearly every goal within the arm's reach is reached"), Far <= 20);
    // A goal out of reach: the hand ends towards it and nothing breaks.
    TArray<FTransform> Pose = {FTransform::Identity, FTransform(FVector(0, 5, 0)), FTransform(FVector(0, 14, 0)), FTransform(FVector(0, 0, 28)), FTransform(FVector(0, 20, 16))};
    const FVector Away(0, 300, 0);
    FSCPoseLayers::SolveArm(Parents, 4, FTransform(Away), Pose);
    const FVector End = FSCPoseLayers::ComponentSpace(Parents, Pose, 4).GetLocation();
    TestTrue(TEXT("out of reach: along the line to the goal"), !End.ContainsNaN() && End.Y > 40 && FMath::Abs(End.X) < 1 && FMath::Abs(End.Z) < 1);
    // A goal where the hand already is changes nothing but the rotation.
    Pose = {FTransform::Identity, FTransform(FVector(0, 5, 0)), FTransform(FVector(0, 14, 0)), FTransform(FVector(0, 0, 28)), FTransform(FVector(0, 20, 16))};
    const TArray<FTransform> Before = Pose;
    FSCPoseLayers::SolveArm(Parents, 4, FSCPoseLayers::ComponentSpace(Parents, Pose, 4), Pose);
    for (int32 B = 0; B < 5; ++B) TestTrue(TEXT("already there: the pose stands"), Pose[B].Equals(Before[B], 1e-4));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerPoseLayers, "SCBridge.Player.PoseLayers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerPoseLayers::RunTest(const FString&)
{
    // The poses around a direction: three rows (up, level, down) of columns from right to left.
    {
        TArray<FVector2f> Grid;
        for (float Pitch : {80.f, 0.f, -80.f})
            for (float Yaw : {-90.f, 0.f, 90.f}) Grid.Emplace(FMath::DegreesToRadians(Yaw), FMath::DegreesToRadians(Pitch));
        TArray<TPair<int32, float>, TInlineAllocator<4>> W;
        auto Weight = [&](float Yaw, float Pitch, int32 Index) {
            FSCPoseLayers::Around(Grid, FMath::DegreesToRadians(Yaw), FMath::DegreesToRadians(Pitch), W);
            float Sum = 0, Found = 0;
            for (const auto& P : W) { Sum += P.Value; Found += P.Key == Index ? P.Value : 0; }
            TestTrue(TEXT("the weights add up to 1"), FMath::IsNearlyEqual(Sum, 1.f, 1e-4f));
            return Found;
        };
        TestTrue(TEXT("straight ahead: the middle pose alone"), FMath::IsNearlyEqual(Weight(0, 0, 4), 1.f, 1e-4f));
        TestTrue(TEXT("half way up"), FMath::IsNearlyEqual(Weight(0, 40, 1), 0.5f, 1e-3f));
        TestTrue(TEXT("down and left"), FMath::IsNearlyEqual(Weight(45, -80, 8), 0.5f, 1e-3f));
        TestTrue(TEXT("beyond the set: its edge"), FMath::IsNearlyEqual(Weight(170, 89, 2), 1.f, 1e-3f));
    }
    // A body with an eye on a spine and a weight joint. The eye looks along its own forward axis; the aim clip turns the spine
    // (added to the pose below) and replaces the weight joint's place.
    const FVector ForwardAxis = FSCClipSampling::SidecarPosition(FVector(0, 0, 1)).GetSafeNormal(), RightAxis = FSCClipSampling::SidecarPosition(FVector(1, 0, 0)).GetSafeNormal();
    const FVector UpAxis = FSCClipSampling::SidecarPosition(FVector(0, -1, 0)).GetSafeNormal();
    const FQuat Upright = FRotationMatrix::MakeFromXZ(ForwardAxis, UpAxis).ToQuat().Inverse(); // component X forward, Z up
    const TMap<FString, int32> Bones = {{TEXT("Root"), 0}, {TEXT("Spine"), 1}, {TEXT("Eye"), 2}, {TEXT("Blend"), 3}};
    const TArray<int32> Parents = {INDEX_NONE, 0, 1, 1};
    const TArray<FTransform> Rest = {FTransform(Upright), FTransform(FVector(0, 0, 100)), FTransform(FVector(0, 0, 50)), FTransform::Identity};
    const FQuat Pitch80(RightAxis, FMath::DegreesToRadians(80.0));
    const bool bUp = (Pitch80.RotateVector(ForwardAxis) | UpAxis) > 0;
    TSharedRef<FSCPlayerClip> Aim = MakeShared<FSCPlayerClip>(), Hands = MakeShared<FSCPlayerClip>();
    Aim->Name = TEXT("aim");
    Aim->Directional = FSCPlayerClip::EDirectional::Aim;
    Aim->Frames = 8;
    Aim->Duration = 8.f / 30;
    FSCPlayerClip::FTrack Spine, Blend;
    Spine.Bone = 1;
    Blend.Bone = 3;
    for (int32 Frame = 0; Frame < 9; ++Frame)
    {
        const FQuat Row = Frame < 3 ? (bUp ? Pitch80 : Pitch80.Inverse()) : Frame < 6 ? FQuat::Identity : (bUp ? Pitch80.Inverse() : Pitch80);
        const FQuat Column(UpAxis, FMath::DegreesToRadians((Frame % 3 - 1) * 90.0));
        const bool bLeft = (FQuat(UpAxis, 0.1).RotateVector(ForwardAxis) | RightAxis) < 0;
        Spine.RotTimes.Add(float(Frame));
        Spine.Rot.Add(FQuat4f((bLeft ? Column : Column.Inverse()) * Row));
    }
    Blend.PosTimes = {0};
    Blend.Pos = {FVector3f(RightAxis * 100)};
    Aim->Tracks = {Spine, Blend};
    TSharedRef<FSCPlayerClip> Sights = MakeShared<FSCPlayerClip>(*Aim);
    Sights->Name = TEXT("sights");
    Sights->Tracks[1].Pos = {FVector3f(RightAxis * 200)};
    Hands->Name = TEXT("hands");
    Hands->bAdditive = true;
    FSCPlayerClip::FTrack Move;
    Move.Bone = 0;
    Move.PosTimes = {0};
    Move.Pos = {FVector3f(10, 0, 0)};
    Hands->Tracks = {Move};
    FSCPlayerKit Kit;
    Kit.PoseRig.DirectionJoint = TEXT("Eye");
    Kit.PoseRig.HeadJoints = 1;
    Kit.PoseRig.AimLayer = 10;
    Kit.PoseRig.AimJoints = {{TEXT("Spine"), FSCPoseRig::ERule::Additive, FSCPoseRig::ERule::Excluded, true, false},
                             {TEXT("Blend"), FSCPoseRig::ERule::Override, FSCPoseRig::ERule::Override, false, true}};
    auto Overlay = [&](const TCHAR* Fragment, const TCHAR* Scope, int32 First, const TCHAR* Clip, bool bAdditive) {
        FSCMotionOverlay& O = Kit.Overlays.AddDefaulted_GetRef();
        O.Fragment = Fragment;
        O.Scope = Scope;
        O.FirstLayer = First;
        FSCMotionLayer& L = O.Layers.AddDefaulted_GetRef();
        L.Clip = Clip;
        L.bAdditive = bAdditive;
        L.BlendIn = 0.2f;
    };
    Overlay(TEXT("Idle"), TEXT("Hands"), 14, TEXT("hands"), true);
    Kit.Overlays[0].WeightJoint = TEXT("Blend");
    Overlay(TEXT("Idle"), TEXT("Aim"), 10, TEXT("aim"), false);
    Overlay(TEXT("Move"), TEXT("Aim"), 10, TEXT("aim"), false);
    Overlay(TEXT("Idle"), TEXT("Aim"), 10, TEXT("sights"), false);
    Kit.Overlays[3].bAimBlend = true;
    FSCMotionState State;
    State.Overlays = {1, 0, 2};
    State.OverlaysAimed = {3, 0};
    FSCPoseLayers Layers;
    Layers.Init(Kit, {{TEXT("aim"), Aim}, {TEXT("hands"), Hands}, {TEXT("sights"), Sights}}, Bones, Parents, Rest);
    auto Look = [&](const TArray<FTransform>& Pose) { return FSCPoseLayers::ComponentSpace(Parents, Pose, 2).GetRotation().RotateVector(ForwardAxis); };
    Layers.Advance(&State, TEXT("Idle"), {}, 0);
    TestEqual(TEXT("the first state plays at once"), Layers.AimWeight(), 1.f);
    for (const FRotator& Wanted : {FRotator(0, 0, 0), FRotator(40, 0, 0), FRotator(-60, 0, 0), FRotator(0, 45, 0)})
    {
        // The body below leans: the aim pose is measured from it, and the head takes the rest.
        TArray<FTransform> Pose = Rest;
        Pose[1].SetRotation(FQuat(RightAxis, 0.2));
        Layers.Apply(1, 13, Wanted.Vector(), Pose);
        const double Off = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Look(Pose) | Wanted.Vector(), -1.0, 1.0)));
        TestTrue(FString::Printf(TEXT("aim %s: %.2f deg off"), *Wanted.ToCompactString(), Off), Off < 8);
        TestTrue(TEXT("a replaced joint has the clip's place"), FMath::IsNearlyEqual(FSCPoseLayers::AuthoredWeight(Pose[3]), 1.f, 1e-3f));
        Layers.TurnHead(Wanted.Vector(), 1, Pose);
        TestTrue(TEXT("the head looks there exactly"), Look(Pose).Equals(Wanted.Vector(), 1e-3));
        Layers.Apply(14, MAX_int32, Wanted.Vector(), Pose);
        TestTrue(TEXT("the hands count by their weight joint"), FMath::IsNearlyEqual(Pose[0].GetTranslation().X, 10.0, 1e-3));
    }
    TArray<FTransform> Pose = Rest;
    Layers.Apply(14, MAX_int32, FVector::ForwardVector, Pose);
    TestTrue(TEXT("weight joint at rest: no hands"), Pose[0].GetTranslation().IsNearlyZero());
    Layers.Advance(&State, TEXT("Move"), {}, 0.1f);
    TestEqual(TEXT("the same clip in another fragment goes on"), Layers.AimWeight(), 1.f);
    Layers.Advance(nullptr, NAME_None, {}, 0.1f);
    TestTrue(TEXT("nothing to play: it fades over its blend"), FMath::IsNearlyEqual(Layers.AimWeight(), 0.5f, 1e-3f));
    Layers.Advance(nullptr, NAME_None, {}, 0.2f);
    TestEqual(TEXT("... and is gone"), Layers.AimWeight(), 0.f);
    Layers.Advance(&State, TEXT("Idle"), {}, 0.05f);
    TestTrue(TEXT("back: it blends in"), FMath::IsNearlyEqual(Layers.AimWeight(), 0.25f, 1e-3f));
    Layers.Advance(&State, TEXT("Idle"), {}, 1);
    // To the sights and back in the weapon's own time; what is left of the way when it turns round. The progress is the one
    // after the frame, as the body has it.
    auto Beside = [&] {
        TArray<FTransform> Now = Rest;
        Layers.Apply(10, 10, FVector::ForwardVector, Now);
        return Now[3].GetTranslation() | RightAxis;
    };
    Layers.Advance(&State, TEXT("Idle"), {true, 0.4f, 0.25f}, 0.1f);
    TestTrue(FString::Printf(TEXT("a quarter of the way to the sights (%.2f)"), Beside()), FMath::IsNearlyEqual(Beside(), 125.0, 0.1));
    Layers.Advance(&State, TEXT("Idle"), {true, 0.4f, 1}, 0.3f);
    TestTrue(FString::Printf(TEXT("at the sights (%.2f)"), Beside()), FMath::IsNearlyEqual(Beside(), 200.0, 0.1));
    Layers.Advance(&State, TEXT("Idle"), {false, 0.4f, 0.25f}, 0.1f);
    TestTrue(FString::Printf(TEXT("half of the way back (%.2f)"), Beside()), FMath::IsNearlyEqual(Beside(), 150.0, 0.1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatActionRootMotion, "SCBridge.Seat.ActionRootMotion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatActionRootMotion::RunTest(const FString&)
{
    FSCDerivedMesh Data;
    FSCRigNode Wrapper, World, Head;
    Wrapper.SourceName = TEXT("Wrapper");
    Wrapper.Local = FTransform(FRotator(0, 90, 0));
    World.SourceName = TEXT("World");
    World.Parent = 0;
    Head.SourceName = TEXT("HeadCam");
    Head.Parent = 1;
    Data.RigNodes = {Wrapper, World, Head};
    USkeleton* Skeleton = nullptr;
    USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, GetTransientPackage(), Skeleton);
    FSCPlayerKit Kit;
    Kit.RootMotionBone = World.SourceName;
    Kit.CameraBone = Head.SourceName;
    FSCPlayerAnimator Animator;
    FString Error;
    if (!TestTrue(TEXT("Animator initializes on a wrapped skeleton"), Animator.Init(Kit, Mesh->GetRefSkeleton(), {}, Error))) return false;
    const int32 RootBone = Animator.Bone(World.SourceName);
    const int32 HeadBone = Animator.Bone(Head.SourceName);
    FSCPlayerClip Clip;
    Clip.Fps = 1.f;
    Clip.Duration = Clip.Frames = 1.f;
    FSCPlayerClip::FTrack& RootTrack = Clip.Tracks.AddDefaulted_GetRef();
    RootTrack.Bone = RootBone;
    RootTrack.PosTimes = {0.f, 1.f};
    RootTrack.Pos = {FVector3f(10, 0, 0), FVector3f(110, 0, 0)};
    FSCPlayerClip::FTrack& HeadTrack = Clip.Tracks.AddDefaulted_GetRef();
    HeadTrack.Bone = HeadBone;
    HeadTrack.PosTimes = {0.f, 1.f};
    HeadTrack.Pos = {FVector3f::ZeroVector, FVector3f(0, 0, 60)};
    TestTrue(TEXT("First sample is the motion origin"), Animator.ActionRootDelta(Clip, 0.f).Equals(FTransform::Identity));
    TestTrue(TEXT("Root motion follows the leader's wrapped axes"),
        Animator.ActionRootDelta(Clip, 1.f).GetLocation().Equals(FVector(0, 100, 0), .01));
    Animator.BeginActionBlend();
    Animator.SampleAction(Clip, 1.f, .5f, 0.f);
    TestTrue(TEXT("Body pose keeps World pinned while the actor moves"), Animator.GetPose()[RootBone].Equals(FTransform::Identity));
    TestTrue(TEXT("Seat action blends from the previous body pose"), Animator.GetPose()[HeadBone].GetLocation().Equals(FVector(0, 0, 30)));
    // The direction of the head, on a skeleton whose forward axis is not the vertical (as the exported one's).
    Data.RigNodes[0].Local = FTransform(FRotator(90, 0, 0));
    Mesh = FSCSkeletonBuilder::Build(Data, GetTransientPackage(), Skeleton);
    if (!TestTrue(TEXT("Animator initializes on a lying skeleton"), Animator.Init(Kit, Mesh->GetRefSkeleton(), {}, Error))) return false;
    TestTrue(TEXT("It faces somewhere"), Animator.Forward().IsNormalized());
    TestTrue(TEXT("A head at rest looks forward"), Animator.ActionLook(Clip, 1.f).Equals(Animator.Forward(), .001));
    const FQuat Turn = FQuat::FindBetweenNormals(Animator.Forward(), FVector::UpVector);
    const FQuat RootAt = Animator.ComponentSpace(RootBone).GetRotation();
    Clip.Tracks[1].RotTimes = {0.f, 1.f};
    Clip.Tracks[1].Rot = {FQuat4f::Identity, FQuat4f(RootAt.Inverse() * Turn * RootAt)};
    TestTrue(TEXT("A head thrown back looks up"), Animator.ActionLook(Clip, 1.f).Equals(FVector::UpVector, .001));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerWeaponStates, "SCBridge.Player.WeaponStateMachine", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerWeaponStates::RunTest(const FString&)
{
    using E = FSCWeaponStateMachine::EEvent;
    FSCWeaponStateMachine M;
    TestEqual(TEXT("holster while unarmed does nothing"), M.Request(INDEX_NONE), ESCWeaponAction::None);
    TestEqual(TEXT("unarmed selects"), M.Request(0), ESCWeaponAction::Select);
    M.BeginSelect(0, 0.5f);
    TestEqual(TEXT("mid-select: other weapon ignored"), M.Request(1), ESCWeaponAction::None);
    TestEqual(TEXT("mid-select: holster ignored"), M.Request(INDEX_NONE), ESCWeaponAction::None);
    TestTrue(TEXT("still selecting"), M.Tick(0.25f) == E::None && M.GetState() == ESCWeaponState::Selecting);
    TestTrue(TEXT("select ends armed"), M.Tick(0.3f) == E::Selected && M.GetState() == ESCWeaponState::Armed && M.GetActive() == 0);
    TestEqual(TEXT("own key holsters"), M.Request(0), ESCWeaponAction::Deselect);
    TestEqual(TEXT("other key swaps through a deselect"), M.Request(1), ESCWeaponAction::Deselect);
    M.BeginDeselect(0.4f, 1);
    TestEqual(TEXT("mid-deselect: input ignored"), M.Request(0), ESCWeaponAction::None);
    TestTrue(TEXT("deselect ends unarmed with the swap queued"),
             M.Tick(0.5f) == E::Holstered && M.GetState() == ESCWeaponState::Unarmed && M.GetActive() == INDEX_NONE && M.GetQueued() == 1);
    M.BeginSelect(1, 0);
    TestTrue(TEXT("zero-length select arms on the next tick"), M.Tick(0) == E::Selected && M.GetActive() == 1);
    // Queued swap across a long frame (review #10): the holster ends 0.1 s into a 0.5 s frame; the select starts
    // with that 0.1 s on its clock.
    M.Request(0);
    M.BeginDeselect(0.4f, 0);
    TestTrue(TEXT("holster ends inside the frame"), M.Tick(0.5f) == E::Holstered && FMath::IsNearlyEqual(M.GetOvershoot(), 0.1f, 1e-5f));
    M.BeginSelect(0, 0.3f, M.GetOvershoot());
    TestTrue(TEXT("select clock starts with the overshoot"), FMath::IsNearlyEqual(M.GetElapsed(), 0.1f, 1e-5f));
    TestTrue(TEXT("select ends after its remaining 0.2 s"), M.Tick(0.19f) == E::None && M.Tick(0.02f) == E::Selected);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerFirstPersonScale, "SCBridge.Player.FirstPersonScale", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerFirstPersonScale::RunTest(const FString&)
{
    using B = USCPlayerBodyComponent;
    TestEqual(TEXT("no hit: world scale"), B::FirstPersonScaleFor({70.f, 30.f}, {-1.f, -1.f}, 1.5f, 0.04f), 1.f);
    TestEqual(TEXT("hit beyond every probe: world scale"), B::FirstPersonScaleFor({70.f}, {80.f}, 1.5f, 0.04f), 1.f);
    // Muzzle 70 cm out, wall at 21.5 cm on its ray: 70 s <= 20.
    TestTrue(TEXT("muzzle in the wall: scaled to the wall minus margin"), FMath::IsNearlyEqual(B::FirstPersonScaleFor({70.f, 30.f}, {21.5f, -1.f}, 1.5f, 0.04f), 20.f / 70.f, 1e-5f));
    // The most constraining probe wins.
    TestTrue(TEXT("tightest probe"), FMath::IsNearlyEqual(B::FirstPersonScaleFor({70.f, 30.f}, {41.5f, 7.5f}, 1.5f, 0.04f), 6.f / 30.f, 1e-5f));
    TestEqual(TEXT("clamped to the minimum (eye at the wall)"), B::FirstPersonScaleFor({70.f}, {0.5f}, 1.5f, 0.04f), 0.04f);
    TestEqual(TEXT("zero-distance probe ignored"), B::FirstPersonScaleFor({0.f}, {0.f}, 1.5f, 0.04f), 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerWeaponMotion, "SCBridge.Player.WeaponMotion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerWeaponMotion::RunTest(const FString&)
{
    // The numbers are the test's own, of the size a pistol has; what they must give was worked out from the rules by hand
    // and by a separate simulation.
    const FString Sway = TEXT(R"({"__type":"WeaponProceduralClipSway","easeFactorInc":4,"easeFactorDec":10,"velocityInterpolationMultiplier":1.2,
        "velocityLowPassFilter":25,"accelerationSmoothing":0.6,"accelerationFrontAugmentation":9,"lockStrafeRot":true,"verticalVelocityScale":-0.2,
        "lookOffset":{"x":5,"y":3},"horizLookRot":{"x":0,"y":-15,"z":3},"vertLookRot":{"x":4,"y":0,"z":0},"strafeOffset":{"x":0.4,"y":0.4,"z":0.6},
        "sideStrafeRot":{"x":0,"y":4,"z":0},"frontStrafeRot":{"x":3,"y":0,"z":0}})");
    const FString Bob = TEXT(R"({"__type":"WeaponProceduralClipHandsOverlay","amplitude":0.88,"maxDistance":1,"frequency":5,"minSpeed":0.2,"maxSpeed":3.4,
        "minTimeModifier":0.4,"rotation":{"x":145,"y":0,"z":0},"vDisplacementRotation":{"x":0,"y":90,"z":-135}})");
    auto Pose = [](const TCHAR* Position, bool bSight, const TCHAR* Hand = TEXT("RightHand")) {
        return FString::Printf(TEXT(R"({"__type":"WeaponProceduralClipPose","poseType":"%s","position":%s,"rotation":{"x":0,"y":0,"z":0},"useAimHelperOffset":%s,
            "zoomTransitionTimeMultiplier":1.5,"blendTime":1,"interpolationCurves":{"positonCurves":{"xMaxValue":0,"yMaxValue":-0.03,"zMaxValue":0,"curves":{
            "yCurve":{"points":[{"x":0,"y":0},{"x":0,"y":0},{"x":0.2,"y":0},{"x":0.3,"y":1},{"x":0.5,"y":1},{"x":0.7,"y":1},{"x":0.8,"y":0},{"x":1,"y":0},{"x":1,"y":0}]}}}}})"),
            Hand, Position, bSight ? TEXT("true") : TEXT("false"));
    };
    const FString Text = FString::Printf(TEXT(R"({"aim_seconds":0.2,"eye_offset":{"x":0,"y":-0.12,"z":0},"setups":[
        {"filters":{"AimStanceState":"ADS","MotionSpeed":"Idle"},"clips":[{"__type":"WeaponProceduralClipSway","easeFactorInc":1}]},
        {"filters":{"AimStanceState":"ADS"},"clips":[%s,%s]},
        {"filters":{"State":"Fall"},"clips":[{"__type":"WeaponProceduralClipRaise"}]},
        {"filters":{},"clips":[%s,%s,%s]}]})"), *Pose(TEXT(R"({"x":0,"y":-0.08,"z":0.1})"), true, TEXT("LeftHand")), *Pose(TEXT(R"({"x":0,"y":-0.08,"z":0.1})"), true),
        *Pose(TEXT(R"({"x":0,"y":0,"z":0})"), false), *Sway, *Bob);
    TSharedPtr<FJsonObject> Json;
    if (!TestTrue(TEXT("test record parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) && Json)) return false;
    const FSCWeaponMotionSet Set = FSCWeaponMotionSet::Parse(Json);
    if (!TestEqual(TEXT("set-ups with something we play"), Set.Setups.Num(), 3)) return false;
    // Which set-up counts: for each kind the first that fits and has one.
    const FSCWeaponMotionSet::FPose* P;
    const FSCWeaponMotionSet::FSway* S;
    const FSCWeaponMotionSet::FBob* B;
    const TMap<FString, FString> Hip = {{TEXT("MotionSpeed"), TEXT("Movement")}}, Eye = {{TEXT("MotionSpeed"), TEXT("Idle")}, {TEXT("AimStanceState"), TEXT("ADS")}};
    Set.Find(Hip, P, S, B);
    TestTrue(TEXT("hip: everything from the last"), P == &Set.Setups[2].Pose[0] && S == &Set.Setups[2].Sway[0] && B == &Set.Setups[2].Bob[0]);
    Set.Find(Eye, P, S, B);
    TestTrue(TEXT("eye: the sway of the first, the pose of the second, the bob of the last"),
             P == &Set.Setups[1].Pose[0] && S == &Set.Setups[0].Sway[0] && B == &Set.Setups[2].Bob[0]);
    // The eye at the sights: behind them by the weapon's offset, from the head it looks out of at the hip.
    TestTrue(TEXT("at the hip the eye is at home"), FSCWeaponMotion::EyeShift(Set, FVector(0.01, 0.05, 0.06), 0).IsNearlyZero());
    TestTrue(TEXT("at the sights it is behind them"), FSCWeaponMotion::EyeShift(Set, FVector(0.01, 0.05, 0.06), 1).Equals(FVector(-7, 0, 0), 1e-4));
    // The curve: its keys, level at its top.
    const FSCWeaponMotionSet::FCurve& Curve = Set.Setups[2].Pose[0].PositionCurves[1];
    TestTrue(TEXT("curve"), FMath::IsNearlyZero(Curve.At(0)) && FMath::IsNearlyEqual(Curve.At(0.5f), 1.f, 1e-4f) && FMath::IsNearlyZero(Curve.At(1)) &&
                                FMath::IsNearlyEqual(Curve.At(0.25f), 0.5f, 1e-3f));
    // Axes: in the game's a positive turn about X lifts the muzzle; the joint of the imported skeleton moves the same way.
    TestTrue(TEXT("+X lifts the muzzle"), FSCWeaponMotion::Turn(FVector(5, 0, 0)).RotateVector(FVector(0, 1, 0)).Z > 0.08);
    const FTransform Offset(FSCWeaponMotion::Turn(FVector(10, -20, 30)), FVector(0.1, 0.2, -0.3));
    const FVector Muzzle(0.02, 0.4, 0.05), InJoint = FSCWeaponMotion::ToJoint(FTransform(Muzzle)).GetTranslation();
    TestTrue(TEXT("a place there and back"), FSCWeaponMotion::ToGame(InJoint).Equals(Muzzle, 1e-6));
    TestTrue(TEXT("a joint is turned and moved as the game's"),
             FSCWeaponMotion::ToGame(FSCWeaponMotion::ToJoint(Offset).TransformPosition(InJoint)).Equals(Offset.TransformPosition(Muzzle), 1e-6));
    auto Cm = [](const FSCWeaponMotion& M) { return M.Native().GetTranslation() * 100; };
    auto Ahead = [](const FSCWeaponMotion& M) { return M.Native().GetRotation().RotateVector(FVector(0, 1, 0)); };
    constexpr float Dt = 1.f / 60;
    FSCWeaponMotion::FInput In;
    In.DeltaSeconds = Dt;
    In.State = Hip;
    // The kick of a first step ahead: back and down, the muzzle up; gone while the walk goes on.
    {
        FSCWeaponMotion M;
        M.Advance(&Set, In);
        In.Move = FVector2f(0, 1);
        double Lowest = 0;
        for (int32 Frame = 1; Frame <= 60; ++Frame)
        {
            M.Advance(&Set, In);
            Lowest = FMath::Min(Lowest, Cm(M).Z);
            if (Frame != 12) continue;
            TestTrue(FString::Printf(TEXT("0.2 s after the first step (%.2f, %.2f, %.2f)"), Cm(M).X, Cm(M).Y, Cm(M).Z), Cm(M).Equals(FVector(0, -0.34, -0.51), 0.03));
            TestTrue(TEXT("... muzzle up"), FMath::IsNearlyEqual(FMath::RadiansToDegrees(FMath::Asin(Ahead(M).Z)), 2.54, 0.15));
        }
        TestTrue(TEXT("the kick has passed"), Cm(M).Size() < 0.02 && Lowest > -0.6);
        In.Move = FVector2f(1, 0);
        for (int32 Frame = 0; Frame < 60; ++Frame) M.Advance(&Set, In);
        TestTrue(FString::Printf(TEXT("to the side it is held (%s)"), *Cm(M).ToCompactString()), Cm(M).Equals(FVector(-0.4, 0, -0.6), 0.03));
        In.Move = FVector2f::ZeroVector;
    }
    // Turning: nothing below the dead rate, everything at 3 rad/s; the weapon stays behind the view.
    for (const TPair<float, float>& Rate : {TPair<float, float>(0.15f, 0.f), {3.f, 1.f}, {-3.f, -1.f}})
    {
        FSCWeaponMotion M;
        In.YawRate = Rate.Key;
        for (int32 Frame = 0; Frame < 120; ++Frame) M.Advance(&Set, In);
        TestTrue(FString::Printf(TEXT("turning at %.2f rad/s (%s)"), Rate.Key, *M.Describe()), Cm(M).Equals(FVector(5 * Rate.Value, 0, 0), 0.05));
        TestTrue(TEXT("... with its angles"), M.Native().GetRotation().AngularDistance(FSCWeaponMotion::Turn(FVector(0, -15, 3) * Rate.Value)) < 0.01);
        In.YawRate = 0;
        for (int32 Frame = 0; Frame < 60; ++Frame) M.Advance(&Set, In);
        TestTrue(TEXT("... and back"), M.Native().Equals(FTransform::Identity, 1e-3));
    }
    // Put away in the middle of a turn and drawn again by a player who walks straight on: it moves as one that is drawn for
    // the first time, with nothing left of the turn, and the walk is not a first step.
    {
        FSCWeaponMotion M, First;
        In.YawRate = 3;
        In.Move = FVector2f(1, 0);
        for (int32 Frame = 0; Frame < 60; ++Frame) M.Advance(&Set, In);
        TestTrue(TEXT("in the turn"), Cm(M).Size() > 4);
        In.YawRate = 0;
        In.Move = FVector2f(0, 1);
        for (int32 Frame = 0; Frame < 60; ++Frame)
            for (FSCWeaponMotion* Each : {&M, &First}) Each->Advance(nullptr, In);
        double Apart = 0, Turned = 0;
        for (int32 Frame = 0; Frame < 60; ++Frame)
        {
            for (FSCWeaponMotion* Each : {&M, &First}) Each->Advance(&Set, In);
            Apart = FMath::Max(Apart, FVector::Dist(Cm(M), Cm(First)));
            Turned = FMath::Max(Turned, double(M.Native().GetRotation().GetAngle()));
        }
        TestTrue(FString::Printf(TEXT("drawn again: as if for the first time (%.4f cm apart, %.4f rad)"), Apart, Turned), Apart < 1e-3 && Turned < 1e-3);
        In.Move = FVector2f::ZeroVector;
    }
    // The bob goes with the walk: once from side to side and twice up in a cycle, and none without steps.
    {
        FSCWeaponMotion M;
        In.Velocity = FVector(0, 2, 0);
        FVector Low(1e3), High(-1e3), Quarter = FVector::ZeroVector;
        for (int32 Frame = 0; Frame < 180; ++Frame)
        {
            In.Cycle = float(Frame % 60) / 60;
            M.Advance(&Set, In);
            if (Frame < 120) continue;
            Low = Low.ComponentMin(Cm(M));
            High = High.ComponentMax(Cm(M));
            if (Frame == 135) Quarter = Cm(M);
        }
        TestTrue(FString::Printf(TEXT("bob from %s to %s"), *Low.ToCompactString(), *High.ToCompactString()),
                 Low.Equals(FVector(-0.51, 0, 0.15), 0.04) && High.Equals(FVector(0.51, 0, 0.45), 0.04));
        TestTrue(FString::Printf(TEXT("a quarter into the cycle (%s)"), *Quarter.ToCompactString()), Quarter.Equals(FVector(0.43, 0, 0.39), 0.05));
        In.Velocity = FVector::ZeroVector;
        In.Cycle = -1;
        for (int32 Frame = 0; Frame < 60; ++Frame) M.Advance(&Set, In);
        TestTrue(TEXT("standing: none"), Cm(M).Size() < 0.01);
    }
    // To the eye: in 1.5 times the aiming time, the sight on the view's axis, over the curve's dip; turned round on the way
    // it goes back from where it is; put away, it goes.
    {
        FSCWeaponMotion M;
        In.Sight = FVector(0.01, 0.2, 0.06);
        M.Advance(&Set, In);
        TestTrue(TEXT("a weapon starts at the hip"), Cm(M).IsNearlyZero(1e-6));
        In.State = Eye;
        for (int32 Frame = 0; Frame < 9; ++Frame) M.Advance(&Set, In);
        TestTrue(FString::Printf(TEXT("half of the way (%s)"), *Cm(M).ToCompactString()), Cm(M).Equals(FVector(-0.5, -7, 2), 0.01));
        In.State = Hip;
        const FVector Turned = Cm(M);
        M.Advance(&Set, In);
        TestTrue(TEXT("turned round: no jump"), FVector::Dist(Cm(M), Turned) < 4);
        In.State = Eye;
        for (int32 Frame = 0; Frame < 20; ++Frame) M.Advance(&Set, In);
        TestTrue(FString::Printf(TEXT("at the eye (%s)"), *Cm(M).ToCompactString()), Cm(M).Equals(FVector(-1, -8, 4), 1e-3));
        for (int32 Frame = 0; Frame < 6; ++Frame) M.Advance(nullptr, In);
        TestTrue(TEXT("put away: on its way"), Cm(M).Size() > 1 && Cm(M).Size() < 8);
        for (int32 Frame = 0; Frame < 10; ++Frame) M.Advance(nullptr, In);
        TestTrue(TEXT("put away: gone"), Cm(M).IsNearlyZero(1e-3));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerBreathing, "SCBridge.Player.Breathing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerBreathing::RunTest(const FString&)
{
    // The numbers are the test's own. Straight curves: handles on the line between the keys.
    auto Line = [](float X0, float Y0, float X1, float Y1) {
        const float X = (X1 - X0) / 3, Y = (Y1 - Y0) / 3;
        return FString::Printf(TEXT(R"({"points":[{"x":%f,"y":%f},{"x":%f,"y":%f},{"x":%f,"y":%f},{"x":%f,"y":%f},{"x":%f,"y":%f},{"x":%f,"y":%f}]})"), X0 - X, Y0 - Y, X0, Y0,
                               X0 + X, Y0 + Y, X1 - X, Y1 - Y, X1, Y1, X1 + X, Y1 + Y);
    };
    const FString None = TEXT("null"), Ramp = Line(0, -1, 1, 1);
    auto Part = [&](const FString& X, const FString& Z, float Hip, float Eye) {
        return FString::Printf(TEXT(R"({"curveX":%s,"curveY":null,"curveZ":%s,"magnitude":%f,"magnitudeADS":%f})"), *X, *Z, Hip, Eye);
    };
    auto Exertion = [&](float Stamina, float Hip) {
        return FString::Printf(TEXT(R"({"max_stamina":%f,"max_fullness":0.5,"weapon":{"relativeToShoulder":true,"additionalScale":2,"translation":%s,"rotation":%s}})"), Stamina,
                               *Part(None, Ramp, Hip, 0.001f), *Part(Ramp, None, 0.01f, 0));
    };
    const FString Text = FString::Printf(TEXT(R"({"shoulder_joint":"Shoulder","style":{"maxInputValue":1,"VO2FromInput":%s,"durationFromVO2":%s,"volumeFromVO2":%s,
        "minDuration":0.4,"maxDuration":1.5,"minVolume":0.1,"maxVolume":1},"exertions":[%s,%s]})"), *Line(0, 1, 1, 0), *Line(0, 2.5f, 1, 0.4f), *Line(0, 0.2f, 1, 0.7f),
        *Exertion(1, 0.005f), *Exertion(0.7f, 1));
    TSharedPtr<FJsonObject> Json;
    if (!TestTrue(TEXT("test record parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) && Json)) return false;
    const FSCBreathingSet Set = FSCBreathingSet::Parse(Json);
    TestTrue(FString::Printf(TEXT("rested: %.2f s, %.2f of a full breath"), Set.HalfSeconds, Set.Depth), FMath::IsNearlyEqual(Set.HalfSeconds, 1.5f, 1e-3f) && FMath::IsNearlyEqual(Set.Depth, 0.2f, 1e-3f));
    TestTrue(TEXT("the curves of a rested player"), FMath::IsNearlyEqual(Set.Place.Hip, 0.01f, 1e-6f) && FMath::IsNearlyEqual(Set.Turn.Hip, 0.02f, 1e-6f) && Set.Pivot == TEXT("Shoulder"));
    TestTrue(TEXT("a kit without breathing"), FSCBreathingSet::Parse(nullptr) == FSCBreathingSet());
    // In and out in 3 s: the first breath in moves nothing; from then on every breath is as deep as the data say, to a tenth.
    const FVector Shoulder(-0.1, -0.5, 0);
    constexpr float Dt = 1.f / 60;
    FSCWeaponBreath B;
    auto Run = [&](int32 Frames, bool bAimed) { for (int32 I = 0; I < Frames; ++I) B.Advance(Set, bAimed, Dt); };
    auto Now = [&](const FVector& Pivot) { return B.Native(Set, Pivot); };
    Run(89, false);
    TestTrue(TEXT("the first breath in"), Now(Shoulder).Equals(FTransform::Identity, 1e-6));
    Run(90, false); // 2.98 s: breathed out, at the end of the curves
    const FTransform Out = Now(FVector::ZeroVector);
    const double Deep = Out.GetTranslation().Z / 0.01, Angle = 2 * Out.GetRotation().X;
    TestTrue(FString::Printf(TEXT("breathed out: %.4f of a full breath"), Deep), Deep > 0.17 && Deep < 0.225 && Out.GetTranslation().X == 0 && Out.GetTranslation().Y == 0);
    TestTrue(FString::Printf(TEXT("... its angle about X (%.5f)"), Angle), FMath::IsNearlyEqual(Angle, Deep * 0.02, 1e-5));
    const FVector Turned = Now(Shoulder).GetTranslation() - Out.GetTranslation();
    TestTrue(FString::Printf(TEXT("... about the shoulder: the muzzle up lifts the weapon (%s)"), *(Turned * 1000).ToCompactString()), Turned.Equals(FVector(0, 0, 0.5 * Angle), 1e-5));
    TestTrue(TEXT("the shoulder stays"), Now(Shoulder).TransformPosition(Shoulder).Equals(Shoulder + Out.GetTranslation(), 1e-7));
    Run(180, false);
    TestTrue(TEXT("a breath later the same"), FMath::IsNearlyEqual(Now(FVector::ZeroVector).GetTranslation().Z / 0.01, 0.2, 0.025));
    Run(180, true);
    TestTrue(TEXT("at the eye as much less as the data say"), FMath::IsNearlyEqual(Now(FVector::ZeroVector).GetTranslation().Z / 0.002, 0.2, 0.025) && Now(Shoulder).GetRotation().IsIdentity(1e-7));
    B.Advance(Set, false, 100);
    TestTrue(TEXT("a long frame"), !Now(Shoulder).ContainsNaN() && Now(Shoulder).GetTranslation().Size() < 0.01);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerAimPose, "SCBridge.Player.AimPose", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerAimPose::RunTest(const FString&)
{
    using B = USCPlayerBodyComponent;
    // Imported sight helper (the P8-SC's ADS_align under the GLB's Z-up root, metres): X runs along the sight line
    // toward a point straight ahead of it, Z toward a point straight above it.
    {
        const FMatrix CryUp(FPlane(1, 0, 0, 0), FPlane(0, 0, -1, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
        auto Imported = [&](const FVector& P) { return FTransform(FSCMeshes::Transform(FTranslationMatrix(P) * CryUp)); };
        const FTransform Helper = Imported(FVector(0, -0.0118, 0.1765));
        const FTransform Line = B::SightAxes() * Helper;
        const FVector Ahead = Imported(FVector(0, 0.3, 0.1765)).GetLocation(), Above = Imported(FVector(0, -0.0118, 0.3)).GetLocation();
        TestTrue(TEXT("sight helper: X along the line"), Line.GetUnitAxis(EAxis::X).Equals((Ahead - Line.GetLocation()).GetSafeNormal(), 1e-5));
        TestTrue(TEXT("sight helper: Z up"), Line.GetUnitAxis(EAxis::Z).Equals((Above - Line.GetLocation()).GetSafeNormal(), 1e-5));
        TestTrue(TEXT("sight helper: origin kept"), Line.GetLocation().Equals(Helper.GetLocation(), 1e-6));
    }
    // A two-joint arm under a chest in a turned, moved component: the corrected arm root carries the hand and the
    // weapon's sight exactly onto the goal, whatever the parent and component frames.
    const FTransform ComponentToWorld(FRotator(0, 70, 0).Quaternion(), FVector(500, -200, 90));
    const FTransform Chest(FRotator(5, -3, 2).Quaternion(), FVector(0, 0, 140));
    const FTransform Clavicle(FRotator(20, 40, -10).Quaternion(), FVector(4, 12, 6));
    const FTransform Hand(FRotator(-30, 10, 60).Quaternion(), FVector(45, 5, -20));
    const FTransform SightInHand(FRotator(2, -4, 1).Quaternion(), FVector(10, -3, 8));
    auto World = [&](const FTransform& Root) { return SightInHand * Hand * Root * Chest * ComponentToWorld; };
    const FTransform Before = World(Clavicle);
    const FTransform Goal(FRotator(10, -20, 0).Quaternion(), ComponentToWorld.GetLocation() + FVector(3, -1, 161));
    const FTransform After = World(B::ArmRootLocal(Clavicle, Chest, ComponentToWorld, Before, Goal));
    TestTrue(TEXT("arm root correction puts the sight on the goal"), After.Equals(Goal, 1e-3));
    TestTrue(TEXT("identity goal leaves the arm root"), B::ArmRootLocal(Clavicle, Chest, ComponentToWorld, Before, Before).Equals(Clavicle, 1e-4));
    // Depth of field fade and focal depth.
    TestEqual(TEXT("full weight: the f-stop"), B::FadedFStop(2.8f, 1.f), 2.8f);
    TestTrue(TEXT("half weight: half the blur (double f-stop)"), FMath::IsNearlyEqual(B::FadedFStop(2.8f, 0.5f), 5.6f, 1e-5f));
    TestEqual(TEXT("no weight: off"), B::FadedFStop(2.8f, 0.f), 0.f);
    TestEqual(TEXT("f-stop 0: off"), B::FadedFStop(0.f, 1.f), 0.f);
    // Far-field blur (36 mm sensor at 90 degrees: f = 18 mm): f/N such that infinity blurs by 1.2 % of the width at 15 m focus: 18^2 / (N (15000 - 18)) = 0.432 mm.
    const float Far = B::FarBlurFStop(1500.f, 0.012f, 36.f, 90.f);
    TestTrue(FString::Printf(TEXT("far blur: f/%.4f"), Far), FMath::IsNearlyEqual(18.0 * 18.0 / (Far * (15000.0 - 18.0)), 0.012 * 36.0, 1e-6));
    TestTrue(TEXT("far blur: nearer focus, larger f-stop (same blur at infinity)"), B::FarBlurFStop(300.f, 0.012f, 36.f, 90.f) > Far);
    TestEqual(TEXT("far blur: none asked"), B::FarBlurFStop(1500.f, 0.f, 36.f, 90.f), 0.f);
    TestTrue(TEXT("focal depth along the view"), FMath::IsNearlyEqual(B::FocalDepth(FVector::ZeroVector, FVector(2, 0, 0), FVector(250, 40, -30)), 250.f, 1e-4f));
    TestEqual(TEXT("behind the camera: no depth"), B::FocalDepth(FVector::ZeroVector, FVector::ForwardVector, FVector(-10, 0, 0)), 0.f);
    return true;
}

namespace
{
/** Real attachment of a weapon anchor: the hand joint on the leader, or the stow frame (body joint or owner helper). */
bool AttachedTo(const USceneComponent* Anchor, const USCRigComponent* Leader, FName Joint)
{
    return Anchor && Anchor->GetAttachParent() &&
        ((Anchor->GetAttachParent() == Leader && Anchor->GetAttachSocketName() == Joint) ||
         (Anchor->GetAttachParent() != Leader && Anchor->GetAttachSocketName().IsNone()));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlayerKitRig, "SCBridge.Player.KitRigAndWeapons", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlayerKitRig::RunTest(const FString&)
{
    FString PackageError;
    TSharedPtr<FSCTarPackageSource> Package = LoadPackage(&PackageError);
    if (!TestTrue(TEXT("player kit package (-SCPlayerPackage, else exported): ") + PackageError, Package.IsValid() && Package->IsValid())) return false;
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    const FString Scene = FSCPlayerKit::FindRootScene(*Package);
    FSCImportJob Job(*Package, USCPlayerBodyComponent::KitImportOptions(World, Scene), Package);
    while (!Job.Tick(true)) {}
    ASCVehicle* Kit = Job.GetResult().Vehicle.Get();
    if (!TestNotNull(TEXT("kit imported"), Kit)) return false;
    USCRigComponent* Leader = USCPlayerBodyComponent::FindLeader(Kit);
    if (!TestNotNull(TEXT("root rig"), Leader)) return false;
    TSharedPtr<FSCPlayerKit> Data;
    TSharedPtr<FSCPlayerClipMap> Clips;
    int32 Failed = 0;
    FString Error;
    TestTrue(TEXT("player block and clips load"), SCLoadPlayerKit(*Package, Scene, USCPlayerBodyComponent::BoneMap(Leader), Data, Clips, Failed, Error));
    if (!Data) return false;
    TestEqual(TEXT("no unreadable clip"), Failed, 0);
    TestTrue(TEXT("clips routed to the body skeleton"), Clips->Num() > 0);
    // Every joint the player block names exists on the leader rig.
    TArray<FString> Joints = {Data->CameraBone, Data->RootMotionBone};
    for (const auto& P : Data->HandPorts) Joints.Add(P.AttachBone);
    for (const auto& W : Data->Weapons) Joints.Add(W.StowPort.AttachBone);
    const FReferenceSkeleton& Ref = Leader->GetSkeletalMeshAsset()->GetRefSkeleton();
    for (const FString& J : Joints)
        TestTrue(FString::Printf(TEXT("rig has player joint %s"), *J), J.IsEmpty() || Ref.FindBoneIndex(FName(*J)) != INDEX_NONE);
    // Character + body, weapon re-parenting.
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ASCFirstPersonCharacter* C = World->SpawnActor<ASCFirstPersonCharacter>(ASCFirstPersonCharacter::StaticClass(), FTransform(FVector(0, 0, 500)), Params);
    if (!TestNotNull(TEXT("character"), C)) return false;
    C->GetCharacterMovement()->SetMovementMode(MOVE_Walking); // on its feet: a fall has poses of its own
    TestTrue(TEXT("body attaches"), C->Body->Attach(Kit, Data, Clips, Error));
    TestTrue(TEXT("weapon slots"), C->Body->NumSlots() > 0);
    TestTrue(TEXT("head parts hidden in first person"), C->Body->NumHeadParts() > 0);
    TestTrue(TEXT("walk/run from blend-space examples"), C->GetProfile().WalkSpeed > 0 && C->GetProfile().RunSpeed > C->GetProfile().WalkSpeed);
    const FVector Floor = C->GetActorLocation() - FVector(0, 0, C->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    const double EyeHeight = Leader->GetSocketLocation(FName(*Data->CameraBone)).Z - Floor.Z;
    AddInfo(FString::Printf(TEXT("camera joint height above the capsule floor: %.1f cm"), EyeHeight));
    TestTrue(TEXT("camera joint at standing eye height (feet on the capsule floor)"), EyeHeight > 140 && EyeHeight < 200);
    // Both hands on the weapon as the game holds it, wherever the player looks: the right one carries it, the left one is
    // at the weapon's own joint for it, and the eye looks along the view.
    APlayerController* Controller = World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("controller"), Controller)) return false;
    Controller->Possess(C);
    auto CheckHands = [&](int32 Slot) {
        const FSCPlayerWeapon* W = C->Body->SlotWeapon(Slot);
        const FSCPlayerAnimator& Animator = C->Body->GetAnimator();
        const FSCPoseRig::FGrip* Grip = Data->PoseRig.Grips.FindByPredicate([&](const FSCPoseRig::FGrip& G) { return G.WeaponJoint == Data->HandPortFor(*W)->AttachBone; });
        const FSCInstanceHelpers* Helpers = Kit->InstanceHelpers.Find(W->ChildId);
        const FString* Name = Grip && Helpers ? Grip->Helpers.FindByPredicate([&](const FString& H) { return Helpers->Frames.Contains(H); }) : nullptr;
        for (float Pitch : {0.f, 45.f, -45.f, 0.f})
        {
            Controller->SetControlRotation(FRotator(Pitch, C->GetActorRotation().Yaw, 0));
            for (int32 Frame = 0; Frame < 3; ++Frame) C->Body->Step(1.f / 60);
            TestTrue(TEXT("looking up and down"), FMath::IsNearlyEqual(FRotator::NormalizeAxis(C->GetViewRotation().Pitch), double(Pitch), 0.01));
            AddInfo(FString::Printf(TEXT("%s pitch %.0f: hands %.3f cm off their targets"), *W->Entity, C->GetViewRotation().Pitch, Animator.GetLayers().LimbError()));
            TestTrue(TEXT("a held weapon has an aim pose"), Animator.GetLayers().AimWeight() > 0.99f);
            TestTrue(TEXT("hands on their targets"), Animator.GetLayers().LimbError() >= 0 && Animator.GetLayers().LimbError() < 1.5f);
            if (!Name) continue;
            const FTransform Wanted = Helpers->Frames[*Name] * Kit->InstanceAnchors[W->ChildId]->GetRelativeTransform() * Animator.ComponentSpace(Animator.Bone(Grip->WeaponJoint));
            const FTransform Hand = Animator.ComponentSpace(Animator.Bone(TEXT("LeftHand")));
            AddInfo(FString::Printf(TEXT("... left hand %.3f cm and %.2f deg from %s"), FVector::Dist(Hand.GetLocation(), Wanted.GetLocation()),
                                    FMath::RadiansToDegrees(Hand.GetRotation().AngularDistance(Wanted.GetRotation())), **Name));
            TestTrue(TEXT("left hand at the weapon's own joint"), FVector::Dist(Hand.GetLocation(), Wanted.GetLocation()) < 1.5);
        }
    };
    for (int32 Slot = 0; Slot < C->Body->NumSlots(); ++Slot)
    {
        const FSCPlayerWeapon* W = C->Body->SlotWeapon(Slot);
        const FName Stow(*W->StowPort.AttachBone), Hand(*Data->HandPortFor(*W)->AttachBone);
        const USceneComponent* Anchor = Kit->InstanceAnchors.FindRef(W->ChildId);
        TestEqual(TEXT("stowed on the stow joint"), C->Body->WeaponParentBone(Slot), Stow);
        TestTrue(TEXT("anchor really attached to the stow frame"), AttachedTo(Anchor, Leader, Stow));
        TestTrue(TEXT("select accepted"), C->Body->RequestSlot(Slot));
        TestEqual(TEXT("in hand from the start of the select"), C->Body->WeaponParentBone(Slot), Hand);
        TestTrue(TEXT("anchor really attached to the hand joint"), Anchor && Anchor->GetAttachParent() == Leader && Anchor->GetAttachSocketName() == Hand);
        TestFalse(TEXT("holster ignored mid-select"), C->Body->RequestSlot(INDEX_NONE));
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Armed; ++Frame) C->Body->Step(1.f / 60);
        TestEqual(TEXT("armed"), C->Body->GetWeaponState(), ESCWeaponState::Armed);
        for (int32 Frame = 0; Frame < 30; ++Frame) C->Body->Step(1.f / 60);
        AddInfo(FString::Printf(TEXT("%s armed: %s"), *W->Entity, *C->Body->Describe()));
        CheckHands(Slot);
        const double Start = FPlatformTime::Seconds();
        for (int32 Frame = 0; Frame < 100; ++Frame) C->Body->Step(1.f / 60);
        AddInfo(FString::Printf(TEXT("%s: a body step takes %.0f us"), *W->Entity, (FPlatformTime::Seconds() - Start) * 1e4));
        TestTrue(TEXT("holster accepted"), C->Body->RequestSlot(Slot));
        TestEqual(TEXT("in hand during the deselect"), C->Body->WeaponParentBone(Slot), Hand);
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Unarmed; ++Frame) C->Body->Step(1.f / 60);
        TestEqual(TEXT("unarmed"), C->Body->GetWeaponState(), ESCWeaponState::Unarmed);
        TestEqual(TEXT("back on the stow joint after the deselect"), C->Body->WeaponParentBone(Slot), Stow);
        TestTrue(TEXT("anchor really back on the stow frame"), AttachedTo(Anchor, Leader, Stow) && Anchor->GetAttachSocketName() != Hand);
    }
    // From one weapon to the next, and to an empty hand, no hand jumps: what has ended fades, what begins covers it.
    const int32 LastSlot = C->Body->NumSlots() - 1;
    for (const TPair<int32, int32>& Swap : {TPair<int32, int32>(0, 1), {1, 0}, {0, LastSlot}, {LastSlot, 0}, {0, 0}})
    {
        if (LastSlot < 1) break;
        C->Body->RequestSlot(Swap.Key);
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Armed; ++Frame) C->Body->Step(1.f / 60);
        for (int32 Frame = 0; Frame < 30; ++Frame) C->Body->Step(1.f / 60);
        C->Body->RequestSlot(Swap.Value); // its own slot: holster only
        const FSCPlayerAnimator& Animator = C->Body->GetAnimator();
        const int32 Hands[] = {Animator.Bone(TEXT("LeftHand")), Animator.Bone(TEXT("RightHand"))};
        FVector Before[] = {Animator.ComponentSpace(Hands[0]).GetLocation(), Animator.ComponentSpace(Hands[1]).GetLocation()};
        double Farthest = 0;
        for (int32 Frame = 0; Frame < 150; ++Frame)
        {
            C->Body->Step(1.f / 60);
            for (int32 H = 0; H < 2; ++H)
            {
                const FVector Now = Animator.ComponentSpace(Hands[H]).GetLocation();
                Farthest = FMath::Max(Farthest, FVector::Dist(Now, Before[H]));
                Before[H] = Now;
            }
        }
        AddInfo(FString::Printf(TEXT("slot %d to %d: a hand moves at most %.1f cm in a frame"), Swap.Key + 1, Swap.Value + 1, Farthest));
        TestTrue(TEXT("no jump of a hand between two weapons"), Farthest < 40);
        TestEqual(TEXT("the swap has ended"), C->Body->GetWeaponState(), Swap.Key == Swap.Value ? ESCWeaponState::Unarmed : ESCWeaponState::Armed);
        if (C->Body->GetWeaponState() == ESCWeaponState::Armed) C->Body->RequestSlot(C->Body->GetActiveSlot());
        for (int32 Frame = 0; Frame < 150; ++Frame) C->Body->Step(1.f / 60);
    }
    // Queued swap with long frames (review #10): animator one-shot time and state machine clock agree.
    if (C->Body->NumSlots() > 1)
    {
        C->Body->RequestSlot(0);
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Armed; ++Frame) C->Body->Step(1.f / 60);
        C->Body->RequestSlot(1); // deselect 0, then select 1
        bool bChecked = false;
        for (int32 Frame = 0; Frame < 40 && C->Body->GetWeaponState() != ESCWeaponState::Armed; ++Frame)
        {
            C->Body->Step(0.25f);
            if (C->Body->GetWeaponState() == ESCWeaponState::Selecting && C->Body->GetAnimator().OneShotProgress() >= 0)
            {
                const float Animated = C->Body->GetAnimator().OneShotProgress() * C->Body->GetAnimator().OneShotDuration();
                TestTrue(FString::Printf(TEXT("swap: one-shot %.3f s = state clock %.3f s"), Animated, C->Body->GetWeaponElapsed()),
                         FMath::IsNearlyEqual(Animated, C->Body->GetWeaponElapsed(), 1e-3f));
                bChecked = true;
            }
        }
        TestTrue(TEXT("swap reached the select"), bChecked && C->Body->GetActiveSlot() == 1);
        C->Body->RequestSlot(1);
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Unarmed; ++Frame) C->Body->Step(1.f / 60);
    }
    // First person: the camera sits at the camera joint (or swept back from it), head parts hidden, body visible.
    C->Body->SetThirdPerson(false);
    C->Body->Step(1.f / 60);
    TestTrue(TEXT("camera at the camera joint"), FVector::Dist(C->Camera->GetComponentLocation(), C->Body->HeadLocation()) < 5);
    TestEqual(TEXT("no wall in reach: world-space body"), C->Body->GetFirstPersonScale(), 1.f);
    TestFalse(TEXT("no wall in reach: no first-person primitives"), C->Body->AreFirstPersonPrimitivesActive());
    // Aim down sights: once the weapon has come to the eye its sight line lies on the view axis ahead of the eye; one that
    // has no aiming action stays where it is.
    for (int32 Slot = 0; Slot < C->Body->NumSlots(); ++Slot)
    {
        C->Body->RequestSlot(Slot);
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Armed; ++Frame) C->Body->Step(1.f / 60);
        for (int32 Frame = 0; Frame < 30; ++Frame) C->Body->Step(1.f / 60);
        const FSCPlayerWeapon* W = C->Body->SlotWeapon(Slot);
        FTransform Hip, Sight;
        FString Source;
        const bool bSight = C->Body->GetSightFrame(Hip, &Source);
        const FVector HipEye = C->Camera->GetComponentLocation();
        // Standing still, the weapon rises and sinks with the breath: over two breaths, from the camera's joint.
        const FSCPlayerAnimator& A = C->Body->GetAnimator();
        auto Held = [&] {
            return FSCWeaponMotion::ToGame(A.ComponentSpace(A.Bone(TEXT("CustomAim"))).GetRelativeTransform(A.ComponentSpace(A.Bone(TEXT("HeadCam")))).GetTranslation());
        };
        auto Breathe = [&] {
            FBox Reach(ForceInit);
            double Step = 0;
            for (int32 Frame = 0; Frame < 600; ++Frame)
            {
                const FVector From = Held();
                C->Body->Step(1.f / 60);
                Step = FMath::Max(Step, FVector::Dist(From, Held()));
                Reach += Held();
            }
            AddInfo(FString::Printf(TEXT("%s breathes (%s) mm, %.3f mm in a frame"), *W->Entity, *(Reach.GetSize() * 1000).ToCompactString(), Step * 1000));
            return Reach.GetSize().Z * 1000;
        };
        const double AtHip = Breathe();
        IConsoleVariable* Foreground = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DOF.Kernel.MaxForegroundRadius"));
        C->Body->SetAiming(true);
        double Farthest = 0;
        FVector Before = C->Body->GetAnimator().ComponentSpace(C->Body->GetAnimator().Bone(TEXT("RightHand"))).GetLocation();
        for (int32 Frame = 0; Frame < 90; ++Frame)
        {
            C->Body->Step(1.f / 60);
            const FVector Now = C->Body->GetAnimator().ComponentSpace(C->Body->GetAnimator().Bone(TEXT("RightHand"))).GetLocation();
            Farthest = FMath::Max(Farthest, FVector::Dist(Now, Before));
            Before = Now;
        }
        TestEqual(TEXT("at the eye, if it can be aimed"), C->Body->GetAimAlpha(), W->Motion.AimSeconds > 0 ? 1.f : 0.f);
        if (W->Motion.AimSeconds > 0 && bSight && C->Body->GetSightFrame(Sight))
        {
            const FVector Axis = C->GetViewRotation().Vector(), Offset = Sight.GetLocation() - C->Camera->GetComponentLocation();
            const double Ahead = FVector::DotProduct(Offset, Axis), OffAxis = (Offset - Axis * Ahead).Size();
            const double Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Sight.GetUnitAxis(EAxis::X), Axis), -1.0, 1.0)));
            const FSCWeaponMotionSet::FPose* Pose;
            const FSCWeaponMotionSet::FSway* Sway;
            const FSCWeaponMotionSet::FBob* Bob;
            W->Motion.Find({{TEXT("AimStanceState"), TEXT("ADS")}, {TEXT("MotionSpeed"), TEXT("Idle")}}, Pose, Sway, Bob);
            AddInfo(FString::Printf(TEXT("%s, sight %s: hip %.1f cm from the eye; aimed %.3f cm off the view axis, %.1f cm ahead, %.3f deg; hand at most %.1f cm in a frame; %s"),
                                    *W->Entity, *Source, FVector::Dist(Hip.GetLocation(), HipEye), OffAxis, Ahead, Angle, Farthest, *C->Body->Describe()));
            if (Pose && Pose->bToSight)
            {
                TestTrue(TEXT("aimed: sight on the view axis"), OffAxis < 0.1);
                TestTrue(TEXT("aimed: sight line along the view"), Angle < 0.1);
            }
            TestTrue(TEXT("aimed: ahead of the eye, not at the lens"), Ahead > 10);
            // The eye goes by the sight's place on the weapon and by the data's offset: what is left between them is the weapon's place.
            const double Left = (Held().Y - W->Motion.EyeOffset.Y) * 100;
            TestTrue(FString::Printf(TEXT("aimed: the eye is %.2f cm behind the sight, by the data %.2f"), Ahead, Left), FMath::Abs(Ahead - Left) < 0.2);
            TestTrue(TEXT("aimed: no jump of the hand"), Farthest < 12);
            const FVector Shift = C->Camera->GetComponentLocation() - C->Body->HeadLocation();
            TestTrue(TEXT("aimed: the eye leaves the camera joint along the view only"), Shift.Size() < 20 && FVector::CrossProduct(Shift, Axis).Size() < 0.1);
            TestTrue(TEXT("aimed: depth of field on"), C->Body->GetFocusFStop() > 0 && C->Camera->PostProcessSettings.bOverride_DepthOfFieldFocalDistance);
            TestTrue(TEXT("aimed: nothing in front of the focus blurs"), Foreground && Foreground->GetFloat() == 0.f);
            const double AtEye = Breathe();
            TestTrue(FString::Printf(TEXT("the breath: %.2f mm at the hip, %.2f at the eye"), AtHip, AtEye), AtHip > 3 && AtHip < 9 && AtEye > 0.3 && AtEye < 0.9);
        }
        C->Body->SetAiming(false);
        for (int32 Frame = 0; Frame < 90; ++Frame) C->Body->Step(1.f / 60);
        FTransform Back;
        if (bSight && C->Body->GetSightFrame(Back))
        {
            const double Off = FVector::Dist(Back.GetLocation() - C->Camera->GetComponentLocation(), Hip.GetLocation() - HipEye);
            TestTrue(FString::Printf(TEXT("released: at the hip again (%.2f cm)"), Off), Off < 2);
        }
        TestTrue(TEXT("released: foreground blur radius restored"), Foreground && Foreground->GetFloat() > 0.f);
        TestEqual(TEXT("released: no aim"), C->Body->GetAimAlpha(), 0.f);
        TestFalse(TEXT("released: no depth of field override"), C->Camera->PostProcessSettings.bOverride_DepthOfFieldFocalDistance);
        C->Body->RequestSlot(Slot);
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Unarmed; ++Frame) C->Body->Step(1.f / 60);
    }
    // Weapon drawn, a wall 10 cm ahead of the capsule: the body is scaled toward the eye, then released in third person.
    if (C->Body->NumSlots() > 0)
    {
        C->Body->RequestSlot(0);
        for (int32 Frame = 0; Frame < 300 && C->Body->GetWeaponState() != ESCWeaponState::Armed; ++Frame) C->Body->Step(1.f / 60);
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        AStaticMeshActor* Wall = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(),
            FTransform(FRotator::ZeroRotator, C->GetActorLocation() + C->GetActorForwardVector() * (C->GetCapsuleComponent()->GetScaledCapsuleRadius() + 10 + 50), FVector(1, 4, 4)), Params);
        if (TestNotNull(TEXT("wall"), Wall) && Cube)
        {
            Wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
            Wall->GetStaticMeshComponent()->SetStaticMesh(Cube);
            Wall->GetStaticMeshComponent()->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
            C->Body->Step(1.f / 60);
            AddInfo(FString::Printf(TEXT("wall 10 cm ahead: first-person scale %.3f"), C->Body->GetFirstPersonScale()));
            TestTrue(TEXT("wall in reach: scaled toward the eye"), C->Body->GetFirstPersonScale() < 1.f);
            TestTrue(TEXT("wall in reach: first-person primitives"), C->Body->AreFirstPersonPrimitivesActive());
            TestTrue(TEXT("camera scale enabled"), C->Camera->bEnableFirstPersonScale && FMath::IsNearlyEqual(C->Camera->FirstPersonScale, C->Body->GetFirstPersonScale()));
            C->Body->SetThirdPerson(true);
            TestEqual(TEXT("third person: world-space body"), C->Body->GetFirstPersonScale(), 1.f);
            // The third-person depth of field was removed (owner, 2026-11-19): no player override there.
            TestTrue(TEXT("third person: no depth of field"), C->Body->GetFocusFStop() == 0 && !C->Camera->PostProcessSettings.bOverride_DepthOfFieldFocalDistance);
            TestFalse(TEXT("third person: no first-person primitives"), C->Body->AreFirstPersonPrimitivesActive());
            C->Body->SetThirdPerson(false);
            Wall->Destroy();
        }
    }
    bool Finite = true;
    for (const FTransform& T : Leader->LocalPose) Finite &= !T.ContainsNaN();
    TestTrue(TEXT("pose finite"), Finite);
    C->Destroy();
    return true;
}
#endif
