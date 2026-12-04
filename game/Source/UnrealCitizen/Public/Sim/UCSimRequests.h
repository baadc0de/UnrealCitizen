// WP-N1b: the commands a game instance submitted and their two receipts, under one bounded retention policy for every
// submission path (the input driver's frame batches and /sim/submit). At capacity the oldest resolved requests go
// first: a terminal receipt, or no admission. Unresolved requests, and those a waiter holds, are never dropped. A full history of unresolved
// requests refuses the new one, and the caller reports UCSim::HistoryFull.
#pragma once
#include "CoreMinimal.h"
#include "Sim/UCSimSession.h"

/** A command this game submitted and its two receipts (admission now, terminal at its tick), with the Scheduling gate's
 *  timestamps on the session clock. */
struct FUCSimRequest
{
    uint64 Entity = 0, Request = 0, TargetTick = 0;
    uint32 Kind = 0, Admission = 0, Terminal = 0, Terminals = 0;
    uint64 SampleNs = 0, AdmittedNs = 0, TerminalTick = 0, PublishedNs = 0, LatchNs = 0, FrameEndNs = 0;
    bool bDriver = false;
    /** Active /sim/wait callers: a pinned record is not evicted, even resolved. */
    int32 Waiters = 0;
    /** No terminal receipt will come: it has one, or it was not admitted. */
    bool IsResolved() const { return Terminals > 0 || Admission != UC_ACCEPTED; }
};

class FUCSimRequests
{
public:
    using FKey = TPair<uint64, uint64>; // entity, request id
    explicit FUCSimRequests(int32 InCapacity = 8192) : Capacity(FMath::Max(1, InCapacity)) {}

    /** Room for N more (a whole queued batch), evicting the oldest resolved requests if needed; false when the unresolved
     *  ones leave less. */
    bool MakeRoom(int32 N = 1)
    {
        if (Map.Num() + N <= Capacity) return true;
        // Evict oldest-first down to three quarters of capacity, so a burst does not compact on every insertion.
        const int32 Target = FMath::Min(Capacity * 3 / 4, Capacity - N);
        TArray<FKey> Kept;
        Kept.Reserve(Order.Num());
        for (const FKey& K : Order)
        {
            const FUCSimRequest* Q = Map.Find(K);
            if (!Q) continue;
            if (Map.Num() > Target && Q->IsResolved() && Q->Waiters == 0)
            {
                Map.Remove(K);
                continue;
            }
            Kept.Add(K);
        }
        Order = MoveTemp(Kept);
        return Map.Num() + N <= Capacity;
    }
    /** A new request's record, or null when there is no room (MakeRoom false). Replaces a record of the same key. */
    FUCSimRequest* Add(const FKey& Key)
    {
        if (!Map.Contains(Key))
        {
            if (!MakeRoom()) return nullptr;
            Order.Add(Key);
        }
        FUCSimRequest& Q = Map.Add(Key);
        Q = FUCSimRequest();
        Q.Entity = Key.Key;
        Q.Request = Key.Value;
        return &Q;
    }
    FUCSimRequest* Find(const FKey& Key) { return Map.Find(Key); }
    const FUCSimRequest* Find(const FKey& Key) const { return Map.Find(Key); }
    void Reset()
    {
        Map.Reset();
        Order.Reset();
    }
    int32 Num() const { return Map.Num(); }
    int32 GetCapacity() const { return Capacity; }
    void SetCapacity(int32 InCapacity) { Capacity = FMath::Max(1, InCapacity); }
    TMap<FKey, FUCSimRequest>::TRangedForIterator begin() { return Map.begin(); }
    TMap<FKey, FUCSimRequest>::TRangedForIterator end() { return Map.end(); }
    TMap<FKey, FUCSimRequest>::TRangedForConstIterator begin() const { return Map.begin(); }
    TMap<FKey, FUCSimRequest>::TRangedForConstIterator end() const { return Map.end(); }

private:
    int32 Capacity;
    TMap<FKey, FUCSimRequest> Map;
    TArray<FKey> Order; // insertion order
};
