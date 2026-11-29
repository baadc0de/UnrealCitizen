// WP-N1b: what the game keeps of each latched publication for display (the toy's two bodies), and the display-time
// interpolation between the two publications that bracket a display time (no extrapolation past the newest).
#pragma once
#include "CoreMinimal.h"

struct FUCSimSample
{
    uint64 Tick = 0;
    /** Session clock (ns) at which the scheduler published it. */
    uint64 PublishedNs = 0;
    int64 XMm[2] = {0, 0};
    int64 VxMmS[2] = {0, 0};
    uint64 SeatOwner[2] = {0, 0};
};

namespace UCSimInterp
{
/** Positions (mm, fractional) at AtNs from samples ordered by PublishedNs: linear between the bracketing pair, the
 *  oldest before it, the newest after it. False without samples. OutTick: the fractional tick shown. */
inline bool At(TConstArrayView<FUCSimSample> History, uint64 AtNs, double OutXMm[2], double& OutTick)
{
    if (History.IsEmpty()) return false;
    int32 B = 0;
    while (B < History.Num() && History[B].PublishedNs < AtNs) ++B;
    if (B == 0 || B == History.Num())
    {
        const FUCSimSample& S = History[B == 0 ? 0 : History.Num() - 1];
        OutXMm[0] = double(S.XMm[0]);
        OutXMm[1] = double(S.XMm[1]);
        OutTick = double(S.Tick);
        return true;
    }
    const FUCSimSample& P = History[B - 1];
    const FUCSimSample& N = History[B];
    const double Span = double(N.PublishedNs - P.PublishedNs);
    const double A = Span > 0 ? FMath::Clamp(double(AtNs - P.PublishedNs) / Span, 0.0, 1.0) : 1.0;
    for (int32 I = 0; I < 2; ++I) OutXMm[I] = FMath::Lerp(double(P.XMm[I]), double(N.XMm[I]), A);
    OutTick = FMath::Lerp(double(P.Tick), double(N.Tick), A);
    return true;
}
} // namespace UCSimInterp
