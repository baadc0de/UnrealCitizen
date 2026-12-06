//! Review r10 #1 (I1): the editor tests' access to what the shipped headers keep from outside code: a lifecycle entry (the
//! tests' own top level is an allowed caller), and the ledger, the session and the lane queue, which code outside the
//! lifecycle only reads. Defined only here, in the editor module's tests: no shipped header gives these to anyone else.
#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Sim/UCSimSubsystem.h"

struct FUCSimLifecycleTestAccess
{
    /** An allowed caller's entry for the test's own top level (or a callback standing in for the scenario's handler). */
    static UUCSimSubsystem::FLifecycleEntry Entry(UUCSimSubsystem& S) { return UUCSimSubsystem::FLifecycleEntry(S, UUCSimSubsystem::FLifecycleKey(), TEXT("test")); }
    static void EmplaceEntry(TOptional<UUCSimSubsystem::FLifecycleEntry>& Out, UUCSimSubsystem& S) { Out.Emplace(S, UUCSimSubsystem::FLifecycleKey(), TEXT("test")); }
    static FUCShipIdentity& Ledger(UUCSimSubsystem& S) { return S.Ledger; }
    static FUCSimSession* Session(UUCSimSubsystem& S) { return S.Session.Get(); }
    static FUCLaneQueue& Lanes(UUCSimSubsystem& S) { return S.LaneQueue; }
};

namespace UCSimTest
{
inline FUCShipIdentity& LedgerOf(UUCSimSubsystem* S) { return FUCSimLifecycleTestAccess::Ledger(*S); }
inline FUCSimSession* SessionOf(UUCSimSubsystem* S) { return S ? FUCSimLifecycleTestAccess::Session(*S) : nullptr; }
inline FUCLaneQueue& LanesOf(UUCSimSubsystem* S) { return FUCSimLifecycleTestAccess::Lanes(*S); }
} // namespace UCSimTest
#endif
