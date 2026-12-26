// WP-F9 §4.1: the production row builder (UCShipRows.h).
#include "Sim/UCShipRows.h"
#include "SCGrants.h"
#include "SCVehicle.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCShipRows, Log, All);

FString FUCShipRowsReport::Summary() const
{
    return FString::Printf(TEXT("rows=%d seats=%d pilots=%d doors=%d lifts=%d unmatched_poses=%d errors=%d"), Total(), Seats, Pilots, Doors, Lifts,
                           UnmatchedPoses.Num(), Errors.Num());
}

namespace UCShipRows
{
bool ContentSeats(const FUCSimSession& Session, uint32 Ordinal, TArray<TPair<uint32, FString>>& Out)
{
    Out.Reset();
    uint32 N = 0;
    if (Session.ContentCount(UC_CONTENT_SEAT, N) != UC_OK) return false;
    for (uint32 I = 0; I < N; ++I)
    {
        UcContentItem It;
        FString Id;
        if (Session.ContentItem(UC_CONTENT_SEAT, I, It) != UC_OK || Session.ContentId(UC_CONTENT_SEAT, I, Id) != UC_OK) return false;
        if (It.owner == Ordinal) Out.Add({It.local, Id});
    }
    return true;
}

bool Build(const ASCVehicle& Vehicle, TConstArrayView<TPair<uint32, FString>> Seats, TArray<UcShipResource>& OutRows, TMap<FString, uint32>& OutSeatLocal,
           FUCShipRowsReport& Report)
{
    OutRows.Reset();
    OutSeatLocal.Reset();
    Report = FUCShipRowsReport();
    const TArray<SCGrants::FSCSeatRouteRole> Routes = SCGrants::SeatRouteRoles(Vehicle);
    TSet<FString> Matched;
    for (const TPair<uint32, FString>& Seat : Seats)
    {
        const FString Key = Seat.Value.ToLower();
        int32 Drivers = 0, Others = 0;
        for (const SCGrants::FSCSeatRouteRole& R : Routes)
            if (R.PoseId.ToLower() == Key)
            {
                (R.bDriver ? Drivers : Others) += 1;
                Matched.Add(Key);
            }
        if (Drivers && Others)
        {
            Report.Errors.Add(FString::Printf(TEXT("seat pose %s: routes with different roles"), *Seat.Value));
            continue;
        }
        if (!Drivers && !Others) Report.UnmatchedPoses.Add(Seat.Value);
        UcShipResource Row = UCSim::Record<UcShipResource>();
        Row.kind = UC_SHIP_SEAT;
        Row.index = Seat.Key;
        Row.pilot = Drivers ? 1 : 0;
        OutRows.Add(Row);
        OutSeatLocal.Add(Key, Seat.Key);
        ++Report.Seats;
        Report.Pilots += Row.pilot;
    }
    for (const SCGrants::FSCSeatRouteRole& R : Routes)
        if (!Matched.Contains(R.PoseId.ToLower()))
            Report.Errors.Add(FString::Printf(TEXT("seat route %s (pose %s) matches no Seat pose"), *R.Route, *R.PoseId));
    for (int32 D = 0; D < Vehicle.Doors.Num(); ++D)
    {
        UcShipResource Row = UCSim::Record<UcShipResource>();
        Row.kind = UC_SHIP_DOOR;
        Row.index = uint32(D);
        OutRows.Add(Row);
        ++Report.Doors;
    }
    for (int32 L = 0; L < Vehicle.Lifts.Num(); ++L)
    {
        UcShipResource Row = UCSim::Record<UcShipResource>();
        Row.kind = UC_SHIP_LIFT;
        Row.index = uint32(L);
        OutRows.Add(Row);
        ++Report.Lifts;
    }
    for (const FString& P : Report.UnmatchedPoses)
        UE_LOG(LogUCShipRows, Display, TEXT("UCSHIP_ROWS seat pose %s: no seat route matches it; registered with pilot 0"), *P);
    UE_LOG(LogUCShipRows, Display, TEXT("UCSHIP_ROWS vehicle=%s %s"), *Vehicle.GetName(), *Report.Summary());
    for (const FString& E : Report.Errors) UE_LOG(LogUCShipRows, Warning, TEXT("UCSHIP_ROWS refused: %s"), *E);
    return Report.Errors.IsEmpty();
}
} // namespace UCShipRows
