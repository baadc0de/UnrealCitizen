// WP-N4 (spike): the fixture's plain logic (UCWalkSpikeModel.h): the scripted motion stays within the brief's limits,
// the universe root keeps the ship where it is, pose samples round-trip in ruleset units, the observer never applies a
// stale epoch under reordering and late delivery, the frame tracker switches once per crossing, the terrain is
// deterministic per tile.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "UCWalkSpikeModel.h"

using namespace UCWalkSpike;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCWalkSpikeMotionTest, "SCBridge.WalkSpike.Motion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCWalkSpikeMotionTest::RunTest(const FString&)
{
    const FShipMotion M;
    TestEqual(TEXT("at rest at the start"), M.Speed(0), 0.0);
    TestEqual(TEXT("top speed 500 m/s"), M.Speed(600), 50000.0);
    TestTrue(TEXT("never above the top speed"), M.Speed(9.99) <= 50000.0 && M.Speed(1e6) <= 50000.0);
    // Distance is the integral of speed: compare with a fine numerical integral over the acceleration and the cruise.
    double S = 0;
    for (double T = 0; T < 30; T += 0.001) S += M.Speed(T + 0.0005) * 0.001;
    TestNearlyEqual(TEXT("distance integrates speed"), M.Distance(30), S, 1.0);
    TestNearlyEqual(TEXT("roll 5 deg/s after the delay"), M.RollDeg(M.RollDelayS + 10) - M.RollDeg(M.RollDelayS), 50.0, 1e-9);
    FShipMotion Still;
    Still.bMoving = false;
    TestTrue(TEXT("the control does not move"), Still.Local(300).Equals(FTransform::Identity, 1e-9));
    // The root keeps the ship at its Unreal transform: the ship's universe pose through the root lands on ShipWorld.
    const FTransform ShipWorld(FRotator(0, 30, 0), FVector(100, -200, 1500));
    const FTransform Start(FVector(-2500, 0, 24000));
    for (const double T : {0.0, 3.0, 17.5, 599.0})
    {
        const FTransform P = M.Local(T) * Start;
        const FTransform Through = P * UniverseRootWorld(P, ShipWorld);
        TestTrue(FString::Printf(TEXT("ship held at t=%.1f"), T), Through.Equals(ShipWorld, 1e-6));
        // A universe point 300 km away keeps its place relative to the ship to well under a millimetre (doubles).
        const FVector Far = P.TransformPosition(FVector(30000000, 500, -20000));
        const FVector InShip = ShipWorld.InverseTransformPosition(UniverseRootWorld(P, ShipWorld).TransformPosition(Far));
        TestTrue(FString::Printf(TEXT("far point at t=%.1f"), T), InShip.Equals(FVector(30000000, 500, -20000), 0.01));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCWalkSpikeSampleTest, "SCBridge.WalkSpike.PoseSample", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCWalkSpikeSampleTest::RunTest(const FString&)
{
    FRandomStream R(7);
    double WorstMm = 0, WorstYaw = 0;
    for (int32 I = 0; I < 10000; ++I)
    {
        const FVector P(R.FRandRange(-5000, 5000), R.FRandRange(-5000, 5000), R.FRandRange(-2000, 500));
        const double Yaw = R.FRandRange(-180, 180);
        const FPoseSample S = FPoseSample::Make(EFrame::Ship, 1, I, I / 60.0, P, Yaw);
        WorstMm = FMath::Max(WorstMm, (S.LocalCm() - P).GetAbsMax() * 10);
        WorstYaw = FMath::Max(WorstYaw, double(FMath::Abs(FRotator::NormalizeAxis(float(S.YawDeg() - Yaw)))));
    }
    TestTrue(TEXT("positions within half a millimetre per axis"), WorstMm <= 0.5 + 1e-6);
    TestTrue(TEXT("yaw within half a quantum"), WorstYaw <= 180.0 / 65536.0 + 1e-4);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCWalkSpikeObserverTest, "SCBridge.WalkSpike.ObserverEpochs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCWalkSpikeObserverTest::RunTest(const FString&)
{
    // A walker at 4 m/s along X switches frame (epoch 1 -> 2, its local origin jumps by 10 m) at t = 5 s; a channel that
    // reorders and delivers some samples late. The observer must apply no stale epoch and change epoch exactly once.
    for (const bool bStress : {false, true})
    {
        FDelayChannel Ch;
        Ch.MinS = bStress ? 0.02 : 0.06;
        Ch.MaxS = bStress ? 0.4 : 0.14;
        Ch.Rng.Initialize(3);
        FObserver O;
        O.BufferS = bStress ? 0.15 : 0.2;
        // The station frame's origin is 10 m ahead of the ship's along X.
        O.Convert = [](EFrame From, EFrame To, double, const FVector& L) {
            return From == To ? L : From == EFrame::Ship ? L - FVector(1000, 0, 0) : L + FVector(1000, 0, 0);
        };
        double WorstMm = 0;
        auto Truth = [](double T) { return T < 5 ? FVector(400 * T, 0, 0) : FVector(400 * T - 1000, 0, 0); };
        for (int32 Tick = 0; Tick < 600; ++Tick)
        {
            const double T = Tick / 60.0;
            if (Tick % 3 == 0) Ch.Send(FPoseSample::Make(T < 5 ? EFrame::Ship : EFrame::Station, T < 5 ? 1 : 2, Tick, T, Truth(T), 0), T);
            Ch.Deliver(T, [&](const FPoseSample& S) { O.Receive(S); });
            EFrame F;
            uint32 E;
            FVector L;
            double Y;
            const double D = T - O.BufferS;
            // Truth in the frame the observer shows (the ship's until the display time reaches the switch).
            if (D > 0.3 && O.Place(D, F, E, L, Y) && !bStress)
                WorstMm = FMath::Max(WorstMm, (L - (F == EFrame::Ship ? FVector(400 * D, 0, 0) : FVector(400 * D - 1000, 0, 0))).Size() * 10);
        }
        const TCHAR* Name = bStress ? TEXT("stress") : TEXT("ordered");
        TestEqual(FString::Printf(TEXT("%s: no stale application"), Name), O.StaleApplied, int64(0));
        TestEqual(FString::Printf(TEXT("%s: one transition"), Name), O.Transitions, int64(1));
        if (!bStress) TestTrue(FString::Printf(TEXT("ordered: placement within 1 mm on a straight line, across the switch too (%.3f)"), WorstMm), WorstMm < 1.0);
        if (bStress) TestTrue(TEXT("stress: the channel did deliver late samples"), O.LateReceived + O.StaleReceived > 0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCWalkSpikeHermiteTest, "SCBridge.WalkSpike.ObserverSpeedStep", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCWalkSpikeHermiteTest::RunTest(const FString&)
{
    // The C2 ladder's exit clip in WP-N4's traversal run: 0.43 m/s up the ladder, then 4.8 m/s from tick 3894 (between two
    // 20 Hz samples), then a stop. Linear interpolation cuts the corners (the run measured 52-53 mm); with the samples'
    // velocities the Hermite observer follows the bend. A teleport (a new discontinuity generation) is never interpolated
    // across: after it the observer shows the new place exactly at the samples.
    auto Truth = [](int64 Tick) {
        if (Tick < 3893) return FVector(0, 0, 0.72 * (Tick - 3800));
        if (Tick < 3913) return FVector(0, 0, 0.72 * 93 + 7.93 * (Tick - 3893));
        if (Tick < 3960) return FVector(0, 0, 0.72 * 93 + 7.93 * 20);
        return FVector(5000, 0, 0); // teleported
    };
    double Worst[2] = {0, 0}, AfterTeleport = 0;
    for (const bool bHermite : {false, true})
    {
        FDelayChannel Ch;
        Ch.Rng.Initialize(5);
        FObserver O;
        O.bHermite = bHermite;
        for (int64 Tick = 3800; Tick < 4020; ++Tick)
        {
            const double T = Tick / 60.0;
            const uint32 Gen = Tick >= 3960 ? 1 : 0;
            const FVector V = Tick == 3960 ? FVector::ZeroVector : (Truth(Tick) - Truth(Tick - 1)) * 60.0;
            if (Tick % 3 == 0) Ch.Send(FPoseSample::Make(EFrame::Ship, 1, Tick, T, Truth(Tick), 0, V, Gen), T);
            Ch.Deliver(T, [&](const FPoseSample& S) { O.Receive(S); });
            EFrame F;
            uint32 E;
            FVector L;
            double Y;
            const int64 D = Tick - 12; // 200 ms buffer at 60 Hz
            if (D < 3810 || !O.Place(D / 60.0, F, E, L, Y)) continue;
            const double Err = (L - Truth(D)).Size() * 10;
            if (D < 3955) Worst[bHermite] = FMath::Max(Worst[bHermite], Err);
            if (bHermite && D >= 3963 && D % 3 == 0) AfterTeleport = FMath::Max(AfterTeleport, Err);
        }
    }
    TestTrue(FString::Printf(TEXT("linear cuts the speed step's corner (%.1f mm)"), Worst[0]), Worst[0] > 40);
    TestTrue(FString::Printf(TEXT("Hermite follows it within 25 mm (%.1f mm)"), Worst[1]), Worst[1] < 25);
    TestTrue(FString::Printf(TEXT("after a teleport, exact at the samples (%.2f mm)"), AfterTeleport), AfterTeleport < 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCWalkSpikeFrameTrackerTest, "SCBridge.WalkSpike.FrameTracker", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCWalkSpikeFrameTrackerTest::RunTest(const FString&)
{
    FFrameTracker F;
    // Flicker at the boundary (alternating floors, airborne ticks) switches nothing; a steady new floor switches once.
    for (int32 I = 0; I < 40; ++I) F.Update(I % 2 ? EFrame::Station : EFrame::Ship, true);
    for (int32 I = 0; I < 40; ++I) F.Update(EFrame::Station, I % 4 != 0 ? true : false);
    TestEqual(TEXT("no switch on flicker"), F.Switches, int64(0));
    for (int32 I = 0; I < 100; ++I) F.Update(EFrame::Station, true);
    TestEqual(TEXT("one switch"), F.Switches, int64(1));
    TestEqual(TEXT("epoch 2"), F.Epoch, uint32(2));
    TestTrue(TEXT("on the station"), F.Current == EFrame::Station);
    for (int32 I = 0; I < 100; ++I) F.Update(EFrame::Ship, true);
    TestEqual(TEXT("back: two switches"), F.Switches, int64(2));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCWalkSpikeTerrainTest, "SCBridge.WalkSpike.Terrain", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCWalkSpikeTerrainTest::RunTest(const FString&)
{
    bool bInRange = true;
    for (int64 I = -3000; I < 3000; I += 7)
        for (int64 J = -24; J < 24; ++J) bInRange &= TerrainTopCm(I, J) >= 0 && TerrainTopCm(I, J) <= TerrainMaxTopCm;
    TestTrue(TEXT("tops within 0..TerrainMaxTopCm"), bInRange);
    TestEqual(TEXT("deterministic per tile"), TerrainTopCm(1234, -5), TerrainTopCm(1234, -5));
    return true;
}
#endif
