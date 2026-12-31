// WP-W9 §5.4, §5.8, §5.9 (J1): UCPlanet::Up, UCPlanet::PoseAt (poles, date line, determinism, ground height),
// and proof that SCPlanetLattice matches ucsim's tile centres, posts and face-edge neighbours on all six faces.
//   UnrealCitizen.Planet.Pose.Up                 UCPlanet::Up normalises body-frame positions
//   UnrealCitizen.Planet.Pose.PoleAndDateLine    PoseAt over north/south poles and across +-180 deg without jumps
//   UnrealCitizen.Planet.Pose.LatticeMatchesUcSim SCPlanetLattice matches ucsim tiles on all 6 faces and face edges
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Planet/SCPlanetLattice.h"
#include "Planet/UCPlanet.h"
#include <cmath>

namespace
{
constexpr EAutomationTestFlags PoseTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

double AngleBetweenDeg(const FVector& A, const FVector& B)
{
    return FMath::RadiansToDegrees(std::acos(FMath::Clamp(A.GetSafeNormal() | B.GetSafeNormal(), -1.0, 1.0)));
}

bool SameBits(const FUCPlanetPose& A, const FUCPlanetPose& B)
{
    return FMemory::Memcmp(&A.Rotation, &B.Rotation, sizeof(FQuat)) == 0
        && FMemory::Memcmp(&A.PositionM, &B.PositionM, sizeof(FVector)) == 0
        && FMemory::Memcmp(&A.Up, &B.Up, sizeof(FVector)) == 0
        && FMemory::Memcmp(&A.Heading, &B.Heading, sizeof(FVector)) == 0
        && FMemory::Memcmp(&A.GroundHeightM, &B.GroundHeightM, sizeof(double)) == 0
        && FMemory::Memcmp(&A.AltitudeM, &B.AltitudeM, sizeof(double)) == 0;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetUpTest, "UnrealCitizen.Planet.Pose.Up", PoseTestFlags)
bool FUCPlanetUpTest::RunTest(const FString&)
{
    const FVector Cases[] = {
        FVector(1000000.0, 0.0, 0.0),
        FVector(0.0, -1000000.0, 0.0),
        FVector(0.0, 0.0, -1000000.0),
        FVector(300000.0, -400000.0, 500000.0),
        FVector(-123456.789, 987654.321, -246810.5),
    };
    for (const FVector& P : Cases)
    {
        const FVector U = UCPlanet::Up(P);
        TestTrue(TEXT("unit length"), FMath::IsNearlyEqual(U.Size(), 1.0, 1e-12));
        TestTrue(TEXT("parallel to P"), U.Equals(P / P.Size(), 1e-12));
    }
    TestTrue(TEXT("origin falls back to +Z"), UCPlanet::Up(FVector::ZeroVector).Equals(FVector::UpVector, 1e-12));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetPosePoleDateLineTest, "UnrealCitizen.Planet.Pose.PoleAndDateLine", PoseTestFlags)
bool FUCPlanetPosePoleDateLineTest::RunTest(const FString&)
{
    constexpr double R = 1000000.0;
    constexpr double Dt = 1.0 / 60.0;
    // Smooth relief (max slope ~0.04) so ground height varies cleanly over poles and date line.
    auto Ground = [](const FVector& Dir) {
        return 1200.0 * std::sin(4.0 * Dir.X) * std::cos(4.0 * Dir.Y) + 800.0 * std::cos(6.0 * Dir.Z);
    };

    auto CheckSmoothLeg = [&](const TCHAR* What, const FUCPlanetLeg& Leg, double MaxPlaceStepM, double MaxUpStepDeg, double MaxHeadStepDeg,
                              TFunctionRef<void(double, const FUCPlanetPose&)> Extra) {
        const double TStart = Leg.Keys[0].TimeS;
        const double TEnd = Leg.Keys.Last().TimeS;
        const int32 Samples = FMath::CeilToInt((TEnd - TStart) / Dt);

        FUCPlanetPose Prev = UCPlanet::PoseAt(Leg, TStart, Ground);
        // Bit-for-bit determinism check at start, middle and end.
        for (const double TCheck : {TStart, 0.5 * (TStart + TEnd), TEnd})
        {
            const FUCPlanetPose P1 = UCPlanet::PoseAt(Leg, TCheck, Ground);
            const FUCPlanetPose P2 = UCPlanet::PoseAt(Leg, TCheck, Ground);
            TestTrue(FString::Printf(TEXT("%s: bit-exact at t=%.3f"), What, TCheck), SameBits(P1, P2));
        }

        double WorstPlace = 0.0, WorstUp = 0.0, WorstHead = 0.0;
        for (int32 K = 1; K <= Samples; ++K)
        {
            const double T = FMath::Min(TEnd, TStart + double(K) * Dt);
            const FUCPlanetPose Cur = UCPlanet::PoseAt(Leg, T, Ground);

            const double PlaceStep = (Cur.PositionM - Prev.PositionM).Size();
            const double UpStep = AngleBetweenDeg(Prev.Up, Cur.Up);
            const double HeadStep = AngleBetweenDeg(Prev.Heading, Cur.Heading);
            WorstPlace = FMath::Max(WorstPlace, PlaceStep);
            WorstUp = FMath::Max(WorstUp, UpStep);
            WorstHead = FMath::Max(WorstHead, HeadStep);

            // Check pose invariants at every frame.
            if (!FMath::IsNearlyEqual(Cur.Up.Size(), 1.0, 1e-11) || !FMath::IsNearlyEqual(Cur.Heading.Size(), 1.0, 1e-11))
            {
                AddError(FString::Printf(TEXT("%s: non-unit basis at t=%.4f"), What, T));
                return;
            }
            if (FMath::Abs(Cur.Up | Cur.Heading) > 1e-10)
            {
                AddError(FString::Printf(TEXT("%s: heading not tangent to sphere at t=%.4f"), What, T));
                return;
            }
            const double ExpectedR = Leg.BodyRadiusM + Ground(Cur.Up) + Cur.AltitudeM;
            if (FMath::Abs(Cur.PositionM.Size() - ExpectedR) > 1e-5)
            {
                AddError(FString::Printf(TEXT("%s: altitude error %.6f m at t=%.4f"), What, Cur.PositionM.Size() - ExpectedR, T));
                return;
            }
            if (!UCPlanet::Up(Cur.PositionM).Equals(Cur.Up, 1e-11))
            {
                AddError(FString::Printf(TEXT("%s: Up != UCPlanet::Up(PositionM) at t=%.4f"), What, T));
                return;
            }
            Extra(T, Cur);
            Prev = Cur;
        }

        TestTrue(FString::Printf(TEXT("%s: worst place step %.3f m <= %.3f m"), What, WorstPlace, MaxPlaceStepM), WorstPlace <= MaxPlaceStepM);
        TestTrue(FString::Printf(TEXT("%s: worst up step %.5f deg <= %.5f deg"), What, WorstUp, MaxUpStepDeg), WorstUp <= MaxUpStepDeg);
        TestTrue(FString::Printf(TEXT("%s: worst heading step %.5f deg <= %.5f deg"), What, WorstHead, MaxHeadStepDeg), WorstHead <= MaxHeadStepDeg);
    };

    // 1. Flight straight over the North Pole: +80 N lon 0 heading North -> +80 N lon 180 heading South (20 deg arc in 60 s).
    // Peak smoothstep angular rate = 1.5 * 20 deg / 60 s = 0.5 deg/s -> 0.00833 deg/frame (~145.4 m/frame + tiny relief slope).
    {
        FUCPlanetLeg NorthPole;
        NorthPole.BodyRadiusM = R;
        NorthPole.Keys = {
            {80.0, 0.0,   500.0, 0.0,   -10.0, 0.0, 0.0},
            {80.0, 180.0, 800.0, 180.0, -5.0,  5.0, 60.0},
        };
        bool bCrossedPole = false;
        CheckSmoothLeg(TEXT("NorthPole"), NorthPole, 165.0, 0.009, 0.009, [&](double T, const FUCPlanetPose& P) {
            if (FMath::Abs(T - 30.0) < 0.02 && P.Up.Z > 0.999999) bCrossedPole = true;
        });
        TestTrue(TEXT("NorthPole leg passes directly over +Z"), bCrossedPole);
        // At t = 30 s (exact North Pole), heading points straight along -X (continuing from +X across +Z to -X).
        const FUCPlanetPose AtPole = UCPlanet::PoseAt(NorthPole, 30.0, Ground);
        TestTrue(TEXT("At North Pole, Up is +Z"), AtPole.Up.Equals(FVector(0.0, 0.0, 1.0), 1e-11));
        TestTrue(TEXT("At North Pole, Heading continues along -X"), AtPole.Heading.Equals(FVector(-1.0, 0.0, 0.0), 1e-11));
    }

    // 2. Flight over the South Pole with an explicit 45 deg heading turn: -80 S lon 45 -> -80 S lon -135 (20 deg arc in 40 s).
    // Peak up rate = 1.5 * 20 / 40 = 0.75 deg/s (0.0125 deg/frame); heading adds 1.5 * 45 / 40 = 1.6875 deg/s (0.0281 deg/frame).
    {
        FUCPlanetLeg SouthPole;
        SouthPole.BodyRadiusM = R;
        SouthPole.Keys = {
            {-80.0, 45.0,   300.0, 180.0, 0.0,  0.0,  0.0},
            {-80.0, -135.0, 300.0, 45.0,  -8.0, 10.0, 40.0},
        };
        bool bCrossedSouth = false;
        CheckSmoothLeg(TEXT("SouthPole"), SouthPole, 250.0, 0.013, 0.032, [&](double T, const FUCPlanetPose& P) {
            if (FMath::Abs(T - 20.0) < 0.02 && P.Up.Z < -0.999999) bCrossedSouth = true;
        });
        TestTrue(TEXT("SouthPole leg passes directly over -Z"), bCrossedSouth);
    }

    // 3. Flight eastward across the +-180 deg date line: lat 15, lon +170 -> lon -170 (short 20 deg arc in 30 s, NOT 340 deg!).
    // Peak angular rate <= 1.5 * 20 / 30 = 1.0 deg/s (0.0167 deg/frame, ~291 m/frame).
    {
        FUCPlanetLeg DateLine;
        DateLine.BodyRadiusM = R;
        DateLine.Keys = {
            {15.0,  170.0, 1000.0, 90.0, 0.0, 0.0, 0.0},
            {15.0, -170.0, 1000.0, 90.0, 0.0, 0.0, 30.0},
        };
        bool bCrossed180 = false;
        bool bStayedBackSide = true;
        CheckSmoothLeg(TEXT("DateLineEast"), DateLine, 320.0, 0.017, 0.018, [&](double, const FUCPlanetPose& P) {
            if (P.Up.X > 0.0) bStayedBackSide = false;
            if (FMath::Abs(P.Up.Y) < 0.005 && P.Up.X < -0.9) bCrossed180 = true;
        });
        TestTrue(TEXT("DateLine leg took the short 20 deg arc across +-180"), bStayedBackSide && bCrossed180);
    }

    // 4. Key placed directly on the North Pole (lat = +90) and clamping outside [t0, t_last].
    {
        FUCPlanetLeg FromPole;
        FromPole.BodyRadiusM = R;
        FromPole.Keys = {
            {90.0, 30.0, 200.0, 0.0, 0.0, 0.0, 10.0},
            {85.0, 30.0, 200.0, 180.0, 0.0, 0.0, 20.0},
        };
        const FUCPlanetPose Before = UCPlanet::PoseAt(FromPole, 0.0, Ground);
        const FUCPlanetPose AtStart = UCPlanet::PoseAt(FromPole, 10.0, Ground);
        const FUCPlanetPose After = UCPlanet::PoseAt(FromPole, 99.0, Ground);
        const FUCPlanetPose AtEnd = UCPlanet::PoseAt(FromPole, 20.0, Ground);
        TestTrue(TEXT("clamped before first key"), SameBits(Before, AtStart));
        TestTrue(TEXT("clamped after last key"), SameBits(After, AtEnd));
        TestFalse(TEXT("pole key has no NaN"), AtStart.PositionM.ContainsNaN() || AtStart.Rotation.ContainsNaN());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCPlanetLatticeMatchesUcSimTest, "UnrealCitizen.Planet.Pose.LatticeMatchesUcSim", PoseTestFlags)
bool FUCPlanetLatticeMatchesUcSimTest::RunTest(const FString&)
{
    if (!TestTrue(TEXT("the library has a planet"), UCSim::HasPlanet())) return false;

    UcPlanetConfig Config = UCSim::Record<UcPlanetConfig>();
    UcPlanetBody Body{};
    Body.id = 0;
    Body.radius_m = 10'000;
    Body.sea_mm = 0;
    Body.relief_q16 = 65'536;
    Config.seed = uint64(0x7C3A91E500000001);
    Config.bodies = &Body;
    Config.body_count = 1;
    Config.threads = 4;
    Config.corpus = 1;

    uint32 Code = 0;
    TUniquePtr<FUCPlanet> Planet = FUCPlanet::Open(Config, Code);
    if (!TestNotNull(TEXT("open corpus body"), Planet.Get())) return false;

    // Tiles answer as soon as the body's maps are baked; cancel the orbit-map phase so the test finishes under 1 s.
    UcPlanetBodyInfo Info = UCSim::Record<UcPlanetBodyInfo>();
    const double Until = FPlatformTime::Seconds() + 60.0;
    do
    {
        Code = Planet->Body(0, Info);
        if (Code != UC_NO_DATA) break;
        FPlatformProcess::YieldThread();
    } while (FPlatformTime::Seconds() < Until);
    if (!TestEqual(TEXT("corpus body maps ready"), Code, uint32(UC_OK))) return false;
    Planet->Cancel();

    // Helper: reconstruct a tile's corner body-frame position in mm from UcPlanetTile + UcPlanetPost.
    auto CornerPosMm = [](const UcPlanetTile& T, const TArray<UcPlanetPost>& Posts, int32 CornerIdx) -> FVector {
        constexpr int32 LocalIJ[4][2] = {{1, 1}, {65, 1}, {65, 65}, {1, 65}};
        const int32 K = LocalIJ[CornerIdx][1] * int32(UC_PLANET_TILE_SIDE) + LocalIJ[CornerIdx][0];
        const UcPlanetPost& P = Posts[K];
        const FVector Center(T.center_mm[0], T.center_mm[1], T.center_mm[2]);
        const FVector Ax(T.axes[0][0], T.axes[0][1], T.axes[0][2]);
        const FVector Ay(T.axes[1][0], T.axes[1][1], T.axes[1][2]);
        const FVector Az(T.axes[2][0], T.axes[2][1], T.axes[2][2]);
        return Center + Ax * double(P.position_mm[0]) + Ay * double(P.position_mm[1]) + Az * double(P.position_mm[2]);
    };

    double WorstCenterErr = 0.0;
    double WorstCornerErr = 0.0;
    UcPlanetTile Tile;
    TArray<UcPlanetPost> Posts;

    // Check all six faces across level 0 (whole face), level 2 (edge/corner) and level 8 (leaf edge).
    for (uint8 Face = 0; Face < 6; ++Face)
    {
        const FSCPlanetNode Samples[] = {
            {Face, 0, 0, 0},
            {Face, 2, (Face & 1) ? 3u : 0u, (Face & 2) ? 3u : 0u},
            {Face, 8, (Face & 1) ? 0u : 255u, (Face & 2) ? 255u : 0u},
        };
        for (const FSCPlanetNode& N : Samples)
        {
            if (!TestEqual(TEXT("ucsim Tile"), Planet->Tile(0, N.Face, N.Level, N.I, N.J, Tile, Posts), uint32(UC_OK))) return false;
            const FVector WantCenter = SCPlanetLattice::NodeCenterDirection(N);
            const FVector GotAxisZ(Tile.axes[2][0], Tile.axes[2][1], Tile.axes[2][2]);
            const FVector GotCenterDir = FVector(Tile.center_mm[0], Tile.center_mm[1], Tile.center_mm[2]).GetSafeNormal();
            WorstCenterErr = FMath::Max(WorstCenterErr, (WantCenter - GotAxisZ).Size());
            WorstCenterErr = FMath::Max(WorstCenterErr, (WantCenter - GotCenterDir).Size());

            FVector WantCorners[4];
            SCPlanetLattice::NodeCornerDirections(N, WantCorners);
            for (int32 C = 0; C < 4; ++C)
            {
                const FVector GotCornerDir = CornerPosMm(Tile, Posts, C).GetSafeNormal();
                WorstCornerErr = FMath::Max(WorstCornerErr, (WantCorners[C] - GotCornerDir).Size());
            }
        }
    }

    TestTrue(FString::Printf(TEXT("all 6 faces centre directions match ucsim (worst %.3e <= 1e-12)"), WorstCenterErr), WorstCenterErr <= 1e-12);
    // Corner post positions are stored as f32 mm relative to center_mm, so direction error is bounded by ~1e-6.
    TestTrue(FString::Printf(TEXT("all 6 faces corner post directions match ucsim (worst %.3e <= 1e-5)"), WorstCornerErr), WorstCornerErr <= 1e-5);

    // Prove StepNode across face edges matches ucsim's shared edge corner posts across all 6 faces and all 4 step directions.
    constexpr int32 EdgeCases[6][4] = {
        {0, 1, -1, 0}, // face 0: -u edge
        {3, 2,  1, 0}, // face 1: +u edge
        {2, 0,  0, -1}, // face 2: -v edge
        {1, 3,  0,  1}, // face 3: +v edge
        {3, 1,  1, 0}, // face 4: +u edge
        {2, 3,  0,  1}, // face 5: +v edge
    };
    UcPlanetTile NbrTile;
    TArray<UcPlanetPost> NbrPosts;
    for (uint8 Face = 0; Face < 6; ++Face)
    {
        const auto& E = EdgeCases[Face];
        const FSCPlanetNode A{Face, 2, uint32(E[0]), uint32(E[1])};
        const FSCPlanetNode B = SCPlanetLattice::StepNode(A, E[2], E[3]);
        TestTrue(TEXT("step crossed onto another face"), B.Face != A.Face && B.Level == A.Level);
        if (!TestEqual(TEXT("tile A"), Planet->Tile(0, A.Face, A.Level, A.I, A.J, Tile, Posts), uint32(UC_OK))) return false;
        if (!TestEqual(TEXT("tile B"), Planet->Tile(0, B.Face, B.Level, B.I, B.J, NbrTile, NbrPosts), uint32(UC_OK))) return false;
        int32 SharedCorners = 0;
        for (int32 Ca = 0; Ca < 4; ++Ca)
        {
            const FVector Pa = CornerPosMm(Tile, Posts, Ca);
            for (int32 Cb = 0; Cb < 4; ++Cb)
            {
                if ((Pa - CornerPosMm(NbrTile, NbrPosts, Cb)).Size() < 10.0) ++SharedCorners;
            }
        }
        TestEqual(FString::Printf(TEXT("face %u edge (%d,%d) shares 2 ucsim corners with stepped neighbour"), Face, E[2], E[3]), SharedCorners, 2);
    }
    return true;
}
#endif
