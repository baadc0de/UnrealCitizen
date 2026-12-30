//! The tests' way to what the four classes of the session (its subsystem, arbiter, lane queue and identity ledger) and the
//! session's wrapper keep private: the calls that change them out of their owner's order, and the injections. Not a public
//! header: the tests of this module and of UnrealCitizenEditor include it by path, and nothing else can name these calls
//! (UCSurfaceTests.cpp checks that).
#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Sim/UCGrantSubsystem.h"
#include "Sim/UCSimSubsystem.h"

/** One call of the class a proxy stands for (T), by its own name. */
#define UC_TEST_FORWARD(Name) \
    template <typename... ArgTypes> \
    decltype(auto) Name(ArgTypes&&... Args) const \
    { \
        return T->Name(Forward<ArgTypes>(Args)...); \
    }

struct FUCSimTestAccess
{
    struct FLanes
    {
        explicit FLanes(FUCLaneQueue& Q) : T(&Q), NextTarget(Q.NextTarget), ResolvePlacement(Q.ResolvePlacement) {}
        FUCLaneQueue* T;
        TFunction<uint64()>& NextTarget;
        TFunction<bool(uint64, uint64)>& ResolvePlacement;
        UC_TEST_FORWARD(AcceptedCount)
        UC_TEST_FORWARD(IsClosed)
        UC_TEST_FORWARD(StalePlacementDrops)
        UC_TEST_FORWARD(StaleSessionDrops)
        UC_TEST_FORWARD(Bind)
        UC_TEST_FORWARD(Unbind)
        UC_TEST_FORWARD(Submit)
        UC_TEST_FORWARD(SubmitRaw)
        UC_TEST_FORWARD(InjectBusy)
        UC_TEST_FORWARD(InjectCall)
        UC_TEST_FORWARD(InjectDisposition)
        UC_TEST_FORWARD(InjectSealedTarget)
    };
    struct FLedger
    {
        explicit FLedger(FUCShipIdentity& L)
            : T(&L), OnFailClosed(L.OnFailClosed), OnGone(L.OnGone), OnBeforeRegister(L.OnBeforeRegister), BeforeDestroyForTests(L.BeforeDestroyForTests),
              InjectMembersReadForTests(L.InjectMembersReadForTests)
        {
        }
        FUCShipIdentity* T;
        TFunction<void(uint64, uint64, const FString&)>& OnFailClosed;
        TFunction<void(const FUCPlacement&)>& OnGone;
        TFunction<bool(const FUCPlacement&, FString&)>& OnBeforeRegister;
        TFunction<void(const FUCPlacement&)>& BeforeDestroyForTests;
        uint32& InjectMembersReadForTests;
        UC_TEST_FORWARD(All)
        UC_TEST_FORWARD(Find)
        UC_TEST_FORWARD(Holder)
        UC_TEST_FORWARD(Invariants)
        UC_TEST_FORWARD(IsHalted)
        UC_TEST_FORWARD(Num)
        UC_TEST_FORWARD(RegisterCalls)
        UC_TEST_FORWARD(Resolve)
        UC_TEST_FORWARD(Bind)
        uint64 Place(uint64 Id, const UcCreate& Create, TArray<UcShipResource> Rows, FName Producer, FString& OutError) const
        {
            return T->Place(Id, Create, MoveTemp(Rows), Producer, OutError);
        }
        UC_TEST_FORWARD(Teardown)
        UC_TEST_FORWARD(OnPublication)
        UC_TEST_FORWARD(Tick)
        UC_TEST_FORWARD(InjectForeignLaneReceipt)
        UC_TEST_FORWARD(InjectInvariantOnPublication)
        UC_TEST_FORWARD(InjectRegisterBusy)
        UC_TEST_FORWARD(InjectRetireBusy)
        UC_TEST_FORWARD(InjectStaleLeave)
        UC_TEST_FORWARD(SkipMembersLeaving)
    };
    struct FSim
    {
        explicit FSim(UUCSimSubsystem& S) : T(&S), DuringSpawnForTests(S.DuringSpawnForTests) {}
        const FSim* operator->() const { return this; }
        UUCSimSubsystem* T;
        TFunction<void()>& DuringSpawnForTests;
        UC_TEST_FORWARD(AuditJson)
        UC_TEST_FORWARD(CheckAudit)
        UC_TEST_FORWARD(DeliverPending)
        UC_TEST_FORWARD(FailSession)
        UC_TEST_FORWARD(NextTargetTick)
        UC_TEST_FORWARD(PinRequest)
        UC_TEST_FORWARD(UnpinRequest)
        UC_TEST_FORWARD(RequestFailSession)
        UC_TEST_FORWARD(Shutdown)
        UC_TEST_FORWARD(ShutdownDrain)
        UC_TEST_FORWARD(HoldDeliveriesForTests)
        UC_TEST_FORWARD(InjectAuditCodeForTests)
        UC_TEST_FORWARD(InjectBusyLaneReceipts)
        UC_TEST_FORWARD(InjectBusyStatusReads)
        UC_TEST_FORWARD(InjectBusySubmits)
        UC_TEST_FORWARD(InjectPartialSubmit)
        UC_TEST_FORWARD(InjectReadCode)
        UC_TEST_FORWARD(SetAuditEveryFrame)
        UC_TEST_FORWARD(SetRequestCapacity)
        UC_TEST_FORWARD(SkipReadsFor)
        /** A session put in place without a game instance's lifecycle (a subsystem that was never initialized). */
        void PutSession(TUniquePtr<FUCSimSession> Session) const { T->Session = MoveTemp(Session); }
    };
    struct FArbiter
    {
        explicit FArbiter(UUCGrantSubsystem& G) : T(&G) {}
        const FArbiter* operator->() const { return this; }
        UUCGrantSubsystem* T;
        UC_TEST_FORWARD(BusyNextReleaseReads)
        UC_TEST_FORWARD(BusyNextShipReads)
        UC_TEST_FORWARD(DropNextAcks)
        UC_TEST_FORWARD(FailReadAfter)
        UC_TEST_FORWARD(ForcePoseInStrict)
        UC_TEST_FORWARD(ForgetHeld)
        UC_TEST_FORWARD(ForgetRecordForTests)
        UC_TEST_FORWARD(HoldDeferredReleases)
        UC_TEST_FORWARD(HoldQueue)
        UC_TEST_FORWARD(InjectReadFailure)
        UC_TEST_FORWARD(InjectReadViewCodeForTests)
        UC_TEST_FORWARD(InjectSubmitCode)
        UC_TEST_FORWARD(InjectViewCode)
        UC_TEST_FORWARD(LoseHoldForTests)
        UC_TEST_FORWARD(PauseLatch)
        UC_TEST_FORWARD(PauseWatch)
        UC_TEST_FORWARD(QueuePoseSample)
        UC_TEST_FORWARD(SetPoseSamples)
        UC_TEST_FORWARD(TerminalNextShipRead)
    };

    /** An allowed caller's entry for the test's own top level (or a callback standing in for the scenario's handler). */
    static UUCSimSubsystem::FLifecycleEntry Entry(UUCSimSubsystem& S) { return UUCSimSubsystem::FLifecycleEntry(S, UUCSimSubsystem::FLifecycleKey(), TEXT("test")); }
    static void EmplaceEntry(TOptional<UUCSimSubsystem::FLifecycleEntry>& Out, UUCSimSubsystem& S) { Out.Emplace(S, UUCSimSubsystem::FLifecycleKey(), TEXT("test")); }
    using FScope = UUCSimSubsystem::FLifecycleScope;
    static FLedger Ledger(UUCSimSubsystem& S) { return FLedger(S.Ledger); }
    static FLanes Lanes(UUCSimSubsystem& S) { return FLanes(S.LaneQueue); }
    static FUCSimSession* Session(UUCSimSubsystem& S) { return S.Session.Get(); }

    static void HideSky(bool bHide) { FUCSimSession::HideSkyForTests(bHide); }
    static void SetToy(bool bOn) { UUCSimSubsystem::SetToyForTests(bOn); }
    static void ForceShipIds(TArray<uint64> Ids) { UUCSimSubsystem::ForceShipIdsForTests(MoveTemp(Ids)); }
    static void RefuseNextOpen(uint32 Code, bool bSync) { UUCSimSubsystem::RefuseNextOpenForTests(Code, bSync); }
    static void PoisonNextCancelledClose(bool bOn) { UUCSimSubsystem::PoisonNextCancelledCloseForTests(bOn); }
    static void FailNextLegacyOpen(uint32 Code) { UUCSimSubsystem::FailNextLegacyOpenForTests(Code); }
    static void FailNextGrantOpens(int32 N) { UUCGrantSubsystem::FailNextOpens(N); }

    /** The wrapper's submission outside the queue: the ABI tests' own sessions, and the negative controls the audit must
     *  report. */
    static uint32 Submit(FUCSimSession& S, TConstArrayView<UcCommand> Commands, TArray<UcAdmission>& Out) { return S.Submit(Commands, Out); }
    static int32 SubmitInOrder(FUCSimSession& S, TArray<UcCommand>& Commands, TArray<UcAdmission>& Out, TFunctionRef<uint64()> NextTarget, uint32& OutCode,
                               int32& OutRetargeted, int32 Retries = 2)
    {
        return S.SubmitInOrder(Commands, Out, NextTarget, OutCode, OutRetargeted, Retries);
    }
};
#undef UC_TEST_FORWARD

namespace UCSimTest
{
inline FUCSimTestAccess::FLedger LedgerOf(UUCSimSubsystem* S) { return FUCSimTestAccess::Ledger(*S); }
inline FUCSimTestAccess::FLanes LanesOf(UUCSimSubsystem* S) { return FUCSimTestAccess::Lanes(*S); }
inline FUCSimSession* SessionOf(UUCSimSubsystem* S) { return S ? FUCSimTestAccess::Session(*S) : nullptr; }
/** The private calls of a subsystem: Of(Sim)->FailSession(...), Of(Grants)->HoldQueue(true). */
inline FUCSimTestAccess::FSim Of(UUCSimSubsystem* S) { return FUCSimTestAccess::FSim(*S); }
inline FUCSimTestAccess::FArbiter Of(UUCGrantSubsystem* G) { return FUCSimTestAccess::FArbiter(*G); }
} // namespace UCSimTest
#endif
