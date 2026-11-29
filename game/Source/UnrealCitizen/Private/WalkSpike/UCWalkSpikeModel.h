// WP-N4 (spike): the parts of "walking aboard a moving ship" that are plain logic, apart from the fixture actor
// (UCWalkSpike.h) so automation tests can check them: the scripted ship motion, the frame-local pose sample in ruleset
// units (integer millimetres, a quantized yaw) with its frame id and pose epoch, the simulated channel that delays and
// reorders samples, the recorded observer that places the walker from them, the frame tracker of the scripted frame
// switch, and the synthetic terrain's height. Everything here is a TEST FIXTURE of the spike, never game content: no
// value in this file comes from the game's data. Brief: docs/work-packages/WP-N4-walking-aboard-spike.md.
#pragma once
#include "CoreMinimal.h"
#include "Math/RandomStream.h"
#include "Algo/BinarySearch.h"

namespace UCWalkSpike
{
/** Frames of the spike: the walker's ship and the synthetic station (a spike-local frame id; WP-N5 owns the real ones). */
enum class EFrame : uint8 { None = 0, Ship = 1, Station = 2 };
inline const TCHAR* FrameName(EFrame F) { return F == EFrame::Ship ? TEXT("ship") : F == EFrame::Station ? TEXT("station") : TEXT("none"); }

/** Scripted ship motion along the ship's forward axis: constant acceleration to a top speed, then cruise, with a constant
 *  roll about the forward axis from RollDelayS on. Pose relative to where the motion starts; centimetres and seconds. */
struct FShipMotion
{
    double AccelCmS2 = 5000;     // 50 m/s²
    double MaxSpeedCmS = 50000;  // 500 m/s (the brief's top speed)
    double RollDegS = 5;         // the brief's roll rate
    double RollDelayS = 5;       // clear of the station deck before the roll starts
    bool bMoving = true;         // false: the matched stationary control (the pose stays at the start)

    double Speed(double T) const
    {
        if (!bMoving || T <= 0) return 0;
        return FMath::Min(MaxSpeedCmS, AccelCmS2 * T);
    }
    double Distance(double T) const
    {
        if (!bMoving || T <= 0) return 0;
        const double Tv = MaxSpeedCmS / AccelCmS2;
        return T <= Tv ? 0.5 * AccelCmS2 * T * T : 0.5 * AccelCmS2 * Tv * Tv + MaxSpeedCmS * (T - Tv);
    }
    double RollDeg(double T) const { return bMoving ? RollDegS * FMath::Max(0.0, T - RollDelayS) : 0; }
    /** The ship's pose at T in the frame of its start pose (UE order: apply this, then the start pose). */
    FTransform Local(double T) const
    {
        const FQuat Roll(FVector::ForwardVector, FMath::DegreesToRadians(FMath::Fmod(RollDeg(T), 360.0)));
        return FTransform(Roll, FVector(Distance(T), 0, 0));
    }
};

/** The universe root's world transform on the walker's client: the ship stays at ShipWorld, so a universe point x is at
 *  ShipWorld(ShipInUniverse⁻¹(x)). */
inline FTransform UniverseRootWorld(const FTransform& ShipInUniverse, const FTransform& ShipWorld)
{
    return ShipInUniverse.Inverse() * ShipWorld;
}

/** A pose sample as sent: frame, pose epoch, tick, sample time, frame-local position in integer millimetres, velocity in
 *  integer mm/s (the 1 mm and 1 mm/s lattices of docs/04-persistent-universe.md §4), the yaw in 1/65536 of a turn, and a
 *  discontinuity generation that increments when the pose jumps (a teleport): the observer never interpolates across one. */
struct FPoseSample
{
    EFrame Frame = EFrame::None;
    uint32 Epoch = 0;
    uint32 Gen = 0;
    int64 Tick = 0;
    double T = 0;
    int64 Mm[3] = {0, 0, 0};
    int64 MmS[3] = {0, 0, 0};
    uint16 Yaw = 0;
    double ArriveT = 0; // the simulated channel's delivery time

    static FPoseSample Make(EFrame Frame, uint32 Epoch, int64 Tick, double T, const FVector& LocalCm, double YawDeg,
                            const FVector& VelocityCmS = FVector::ZeroVector, uint32 Gen = 0)
    {
        FPoseSample S;
        S.Frame = Frame;
        S.Epoch = Epoch;
        S.Gen = Gen;
        S.Tick = Tick;
        S.T = T;
        for (int32 A = 0; A < 3; ++A)
        {
            S.Mm[A] = FMath::RoundToInt64(LocalCm[A] * 10.0);
            S.MmS[A] = FMath::RoundToInt64(VelocityCmS[A] * 10.0);
        }
        const double Turn = FMath::Fmod(YawDeg / 360.0 + 2.0, 1.0);
        S.Yaw = uint16(int32(FMath::RoundToInt64(Turn * 65536.0)) & 0xFFFF);
        return S;
    }
    FVector LocalCm() const { return FVector(double(Mm[0]) / 10.0, double(Mm[1]) / 10.0, double(Mm[2]) / 10.0); }
    FVector VelocityCmS() const { return FVector(double(MmS[0]) / 10.0, double(MmS[1]) / 10.0, double(MmS[2]) / 10.0); }
    double YawDeg() const { return double(Yaw) * 360.0 / 65536.0; }
};

/** A channel that delivers each sample after a seeded random delay in [MinS, MaxS]: with a spread wider than the send
 *  interval it reorders, with a delay beyond the observer's buffer some samples arrive late. */
struct FDelayChannel
{
    double MinS = 0.06, MaxS = 0.14;
    FRandomStream Rng{1};
    TArray<FPoseSample> InFlight;
    int64 Sent = 0, Delivered = 0;

    void Send(FPoseSample S, double Now)
    {
        S.ArriveT = Now + FMath::Lerp(MinS, MaxS, double(Rng.GetFraction()));
        InFlight.Add(S);
        ++Sent;
    }
    /** Hands every sample due by Now to Deliver, in arrival order. */
    template <typename F> void Deliver(double Now, F&& Fn)
    {
        InFlight.StableSort([](const FPoseSample& A, const FPoseSample& B) { return A.ArriveT < B.ArriveT; });
        int32 N = 0;
        while (N < InFlight.Num() && InFlight[N].ArriveT <= Now) { Fn(InFlight[N]); ++N; ++Delivered; }
        InFlight.RemoveAt(0, N, EAllowShrinking::No);
    }
};

/** The recorded observer: buffers received samples and places the walker at a display time BufferS behind its clock, by
 *  interpolating the two samples around it. Across a frame switch the later sample is first carried into the earlier
 *  one's frame (Convert: the frames' poses the observer knows, as a publication's frame ancestry would give them); the
 *  placement stays in the earlier sample's frame and epoch until the display time reaches the switch. A sample older than
 *  an epoch already applied is stale: counted, never applied. A sample that arrives after the display time passed it is
 *  late: counted, dropped. Two samples of different discontinuity generations are never interpolated (the earlier one is
 *  held until the display time reaches the later). bHermite: cubic Hermite between the two samples with their velocities
 *  (a step in speed between samples, e.g. a ladder's exit clip, bends the path instead of cutting the corner); else
 *  linear. */
struct FObserver
{
    double BufferS = 0.2;
    bool bHermite = false;
    /** A frame-local position at time T in another frame (From -> To); unset: no interpolation across a switch. */
    TFunction<FVector(EFrame From, EFrame To, double T, const FVector& LocalCm)> Convert;
    TArray<FPoseSample> Buffer; // by sample time
    uint32 AppliedEpoch = 0;
    bool bApplied = false;
    int64 Received = 0, StaleReceived = 0, LateReceived = 0, StaleApplied = 0, Applications = 0, Transitions = 0;
    double LastDisplayT = -1e30;

    void Receive(const FPoseSample& S)
    {
        ++Received;
        if (bApplied && S.Epoch < AppliedEpoch) { ++StaleReceived; return; }
        if (S.T < LastDisplayT && Buffer.Num() && S.T < Buffer[0].T) { ++LateReceived; return; }
        const int32 At = Algo::UpperBoundBy(Buffer, S.T, &FPoseSample::T);
        Buffer.Insert(S, At);
    }
    /** Where the observer shows the walker at DisplayT: false while nothing brackets it yet. */
    bool Place(double DisplayT, EFrame& OutFrame, uint32& OutEpoch, FVector& OutLocalCm, double& OutYawDeg)
    {
        LastDisplayT = DisplayT;
        int32 A = INDEX_NONE;
        for (int32 I = 0; I < Buffer.Num() && Buffer[I].T <= DisplayT; ++I) A = I;
        if (A == INDEX_NONE) return false;
        const FPoseSample& S0 = Buffer[A];
        if (bApplied && S0.Epoch < AppliedEpoch)
        {
            // A sample of an older frame epoch at the display time: it is never applied (the counter is the check).
            ++StaleApplied;
            Buffer.RemoveAt(0, A + 1);
            return false;
        }
        FVector P = S0.LocalCm();
        double Yaw = S0.YawDeg();
        if (Buffer.IsValidIndex(A + 1))
        {
            const FPoseSample& S1 = Buffer[A + 1];
            const bool bSame = S1.Epoch == S0.Epoch && S1.Frame == S0.Frame;
            if (S1.Gen == S0.Gen && (bSame || Convert))
            {
                // Frames here differ by a translation and a yaw at most (the spike's frames stay level); the yaw and the
                // velocity of a sample carried into another frame are kept as they are.
                const FVector P1 = bSame ? S1.LocalCm() : Convert(S1.Frame, S0.Frame, S1.T, S1.LocalCm());
                const double Span = S1.T - S0.T;
                const double Alpha = Span > 0 ? (DisplayT - S0.T) / Span : 0;
                if (bHermite && Span > 0)
                {
                    const double A2 = Alpha * Alpha, A3 = A2 * Alpha;
                    P = (2 * A3 - 3 * A2 + 1) * P + (A3 - 2 * A2 + Alpha) * Span * S0.VelocityCmS() + (-2 * A3 + 3 * A2) * P1 +
                        (A3 - A2) * Span * S1.VelocityCmS();
                }
                else
                    P = FMath::Lerp(P, P1, Alpha);
                Yaw = Yaw + FRotator::NormalizeAxis(float(S1.YawDeg() - Yaw)) * Alpha;
            }
        }
        if (bApplied && S0.Epoch != AppliedEpoch) ++Transitions;
        AppliedEpoch = S0.Epoch;
        bApplied = true;
        ++Applications;
        OutFrame = S0.Frame;
        OutEpoch = S0.Epoch;
        OutLocalCm = P;
        OutYawDeg = Yaw;
        Buffer.RemoveAt(0, A, EAllowShrinking::No); // S0 stays: the next display time may still fall after it
        return true;
    }
};

/** The sender's frame membership on the scripted frame switch: the frame the walker stands on must hold for
 *  HysteresisTicks in a row before the walker changes frame (one switch per crossing); the epoch increments with each. */
struct FFrameTracker
{
    int32 HysteresisTicks = 15;
    EFrame Current = EFrame::Ship;
    uint32 Epoch = 1;
    EFrame Candidate = EFrame::None;
    int32 CandidateTicks = 0;
    int64 Switches = 0;

    /** Standing (OnFloor) on Under this tick; true when the walker changed frame. */
    bool Update(EFrame Under, bool bOnFloor)
    {
        if (!bOnFloor || Under == EFrame::None || Under == Current) { Candidate = EFrame::None; CandidateTicks = 0; return false; }
        if (Under != Candidate) { Candidate = Under; CandidateTicks = 0; }
        if (++CandidateTicks < HysteresisTicks) return false;
        Current = Under;
        ++Epoch;
        ++Switches;
        Candidate = EFrame::None;
        CandidateTicks = 0;
        return true;
    }
};

/** The synthetic terrain (TEST FIXTURE): the top height of the column at tile (I, J), centimetres above the terrain base,
 *  a smooth deterministic function of the tile so a recycled tile shows what belongs there. */
inline double TerrainTopCm(int64 I, int64 J)
{
    const double X = double(I), Y = double(J);
    return 3000.0 + 2000.0 * FMath::Sin(X * 0.31) * FMath::Cos(Y * 0.23) + 1000.0 * FMath::Sin((X + Y) * 0.17);
}
constexpr double TerrainMaxTopCm = 6000.0;

/** Percentile (0..100) of a copy, nearest rank; 0 for none. */
inline double Percentile(TArray<double> V, double P)
{
    if (V.IsEmpty()) return 0;
    V.Sort();
    const int32 Rank = FMath::Clamp(int32(FMath::CeilToDouble(P / 100.0 * V.Num())) - 1, 0, V.Num() - 1);
    return V[Rank];
}
} // namespace UCWalkSpike
