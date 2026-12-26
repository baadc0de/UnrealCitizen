// WP-F9 §4.1, §7.1: the production row builder — the one function registration calls — from a prepared actor and its
// vehicle's content. Seat rows: each Seat pose of the vehicle (content kind 6), its index in the complete pose array; the
// pilot flag from the prepared seat role (a seat runtime route whose role is the driver's), joined on the full pose id
// `<instance id>/<attachment bone>` exactly as the pack writer forms it (compared without case: the bone reaches Unreal
// as an FName). A Seat pose no route matches gets pilot 0 and is reported; a route that matches no Seat pose, or two
// routes of one pose with different roles, fail the build by name. Door rows: one per door of the actor, its ordinal;
// lift rows: one per lift, its ordinal (stable for the actor's, and so the incarnation's, lifetime).
#pragma once
#include "CoreMinimal.h"
#include "Sim/UCSimSession.h"

class ASCVehicle;

struct UNREALCITIZEN_API FUCShipRowsReport
{
    int32 Seats = 0, Pilots = 0, Doors = 0, Lifts = 0;
    TArray<FString> UnmatchedPoses, Errors;
    int32 Total() const { return Seats + Doors + Lifts; }
    FString Summary() const;
};

namespace UCShipRows
{
/** The Seat poses of vehicle Ordinal in the session's content: (local pose index, full pose id), in content order. */
UNREALCITIZEN_API bool ContentSeats(const FUCSimSession& Session, uint32 Ordinal, TArray<TPair<uint32, FString>>& Out);
/** Build the rows; OutSeatLocal maps each seat row's pose id (lower case) to its index. False with Report.Errors. */
UNREALCITIZEN_API bool Build(const ASCVehicle& Vehicle, TConstArrayView<TPair<uint32, FString>> Seats, TArray<UcShipResource>& OutRows,
                             TMap<FString, uint32>& OutSeatLocal, FUCShipRowsReport& Report);
} // namespace UCShipRows
