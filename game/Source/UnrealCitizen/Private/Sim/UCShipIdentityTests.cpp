// WP-F9 PR 1 (§9, game automation): the identity ledger, the lane queue and the strict session through ucsim.dll, on a live
// strict session over the repository's toy bundle (crates/ucsim/builtin/toy.pack) attached to a test registrar of its own.
// The harness drives the ledger and the queue as UUCSimSubsystem does (every publication to the ledger, then its tick), so
// these tests need no PIE and no archive:
//   UnrealCitizen.Sim.Identity.Placed          matched APPLIED, stamped (id, 1), registered, the pilot seat claimed,
//                                              UC_PILOT applied (UcActuation.pilot)
//   UnrealCitizen.Sim.Identity.FailedPlacement a refused create (bad ordinal) Failed, reservation released, nothing
//                                              destroyed; a registration refused after APPLIED torn down and retired
//   UnrealCitizen.Sim.Identity.DeniedDestroy   a member that cannot leave: DENIED, resubmitted when the frame has none
//   UnrealCitizen.Sim.Identity.MembersLeave    the teardown reframes a member out of the ship's frame, then destroys
//   UnrealCitizen.Sim.Identity.MembersLeaveRetry a member's reframe refused (UC_FULL) or admitted and STALE: retried
//                                              against fresh state until the member is out, then one destroy (review r2)
//   UnrealCitizen.Sim.Identity.DeniedReevacuate a member boarding after the empty observation: DENIED, evacuated by the
//                                              teardown, destroyed again (review r3 #6)
//   UnrealCitizen.Sim.Identity.CallbackSnapshot OnGone gets a snapshot, safe across the redraw's inserts (review r3 #2)
//   UnrealCitizen.Sim.Identity.ActorGone       a busy registration whose actor went: torn down, never registered
//   UnrealCitizen.Sim.Identity.LostReceipts    create APPLIED and DENIED (a live id) recovered across a resync; a lost
//                                              destroy APPLIED retired, also with the first retirement UC_BUSY
//   UnrealCitizen.Sim.Identity.BeforeAdmission UC_FULL then admitted; UC_LATE retargeted; a create unadmitted for 600 ticks
//                                              Failed by name; a destroy refused UC_FULL retried until admitted
//   UnrealCitizen.Sim.Identity.BeforeFirstLatch submits and a registration refused as busy or full before the session's first
//                                              latch, at a late start label: their 600 ticks count from that latch
//   UnrealCitizen.Sim.Identity.DestroyRequested a destroy before the create is admitted (never sent) and before its receipt is
//                                              read (torn down unpresented, unregistered; denied: Gone): accepted, carried out
//   UnrealCitizen.Sim.Identity.Invariant       a foreign lane receipt: UCSIM_IDENTITY_INVARIANT, fail closed, no destroy;
//                                              a reserved id refused to a second placement
//   UnrealCitizen.Sim.Identity.Recreation      seat and door held on (ShipX, 1); teardown, (ShipX, 2) under a larger handle;
//                                              delayed old-incarnation operations denied or STALE
//   UnrealCitizen.Sim.Identity.InvariantHalts  a genuine invariant (a raw destroy racing the teardown's) halts the ledger:
//                                              no later receipt, submission or placement (review r5 #6)
//   UnrealCitizen.Sim.Identity.RegisterBusyBound a registration busy through the 600-tick bound: refused, torn down (r5 #15)
//   UnrealCitizen.Sim.Identity.Stale           a stale placement reference and a stale session epoch dropped and counted
//   UnrealCitizen.Sim.Identity.Lanes           lane classes from header shapes, unknown kinds refused, another lane
//                                              admitted while an exclusive request holds its lane
//   UnrealCitizen.Sim.Identity.Audit           the counts equal; a raw submit and a direct grant submission detected
//   UnrealCitizen.Sim.Identity.Content         the content queries on the toy bundle
//   UnrealCitizen.Sim.Identity.Negotiation     an old table prefix: legacy only; the strict open's argument rules
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Sim/UCLaneQueue.h"
#include "Sim/UCShipIdentity.h"
#include "Sim/UCSimSession.h"
#include "Sim/UCSimTestAccess.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
constexpr uint64 ShipX = 40;

TArray<uint8> ToyPack()
{
    TArray<uint8> Bytes;
    FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(FPaths::ProjectDir(), TEXT("../crates/ucsim/builtin/toy.pack")));
    return Bytes;
}
UcShipResource Row(uint32 Kind, uint32 Index, bool bPilot = false)
{
    UcShipResource R = UCSim::Record<UcShipResource>();
    R.kind = Kind;
    R.index = Index;
    R.pilot = bPilot ? 1 : 0;
    return R;
}
UcCreate ShipCreate(uint32 Content = 0, uint32 Frame = 0)
{
    UcCreate C;
    FMemory::Memzero(C);
    C.kind = UC_KIND_SHIP;
    C.frame = Frame;
    C.content = Content;
    return C;
}

/** A live strict session on the toy bundle, its queue and ledger, driven as the subsystem drives them. */
struct FHarness
{
    uint64 Token = 0, Actor = 0, Epoch = 0;
    TUniquePtr<FUCSimSession> S;
    FUCLaneQueue Lanes;
    FUCShipIdentity Ledger{Lanes};
    FUCSimTestAccess::FLanes Q{Lanes};
    FUCSimTestAccess::FLedger L{Ledger};
    FUCSimPublication P;
    UcCursor Cursor = UCSim::FreshCursor();
    bool bHave = false;
    double SkipUntil = 0;
    int32 FailClosed = 0, Resyncs = 0;
    TArray<UcEvent> Events;
    TArray<UcActuation> Actuations;

    bool Open(FAutomationTestBase& T, uint64 InActor = 7, bool bStrict = true, uint64 StartTick = 0)
    {
        uint32 Code = 0;
        Token = UCSim::CreateRegistrar(Code);
        if (!T.TestEqual(TEXT("test registrar"), Code, uint32(UC_OK))) return false;
        Actor = InActor;
        const TArray<uint8> Pack = ToyPack();
        if (!T.TestTrue(TEXT("crates/ucsim/builtin/toy.pack reads"), Pack.Num() > 0)) return false;
        S = FUCSimSession::CreateWithPack(UCSim::ToyConfig(UC_LIVE, Token, Actor), Pack, bStrict, Code, StartTick);
        if (!T.TestEqual(TEXT("the strict open"), Code, uint32(UC_OK)) || !S) return false;
        Epoch = UCSim::NextSessionEpoch();
        Q.Bind(S.Get(), Epoch);
        Q.NextTarget = [this] { return NextTarget(); };
        Q.ResolvePlacement = [this](uint64 Tok, uint64 Lane) { return L.Resolve(Tok, Lane); };
        L.Bind(S.Get(), Epoch);
        L.OnFailClosed = [this](uint64, uint64, const FString&) { ++FailClosed; };
        return true;
    }
    ~FHarness()
    {
        L.Bind(nullptr, Epoch);
        Q.Unbind();
        if (S) S->Close();
        S.Reset();
        if (Token) UCSim::Call(UCSim::Api()->registrar_destroy, Token);
    }
    uint64 NextTarget()
    {
        UcSchedule Sc;
        return S && S->Schedule(Sc) == UC_OK ? Sc.next_tick + 1 : 0;
    }
    /** Read every publication since the cursor into the ledger, then tick it (the subsystem's latch). */
    void Pump()
    {
        if (!S || S->IsClosed()) return;
        if (FPlatformTime::Seconds() < SkipUntil) return;
        ReadAll();
        L.Tick(P.Header.tick);
    }
    void ReadAll()
    {
        for (int32 I = 0; I < int32(UC_HISTORY_CAPACITY) + 2; ++I)
        {
            const uint32 Rc = S->Read(bHave ? Cursor : UCSim::FreshCursor(), P);
            if (Rc != UC_OK && Rc != UC_RESYNC) break;
            Resyncs += Rc == UC_RESYNC;
            L.OnPublication(P, Rc == UC_RESYNC || !bHave);
            Events.Append(P.Events);
            Actuations = P.Actuations;
            Cursor = P.Header.cursor;
            bHave = true;
        }
    }
    bool Until(TFunctionRef<bool()> Cond, double Seconds = 10)
    {
        const double End = FPlatformTime::Seconds() + Seconds;
        while (FPlatformTime::Seconds() < End)
        {
            Pump();
            if (Cond()) return true;
            FPlatformProcess::Sleep(0.002f);
        }
        return false;
    }
    /** Miss more than the publication history: the next read is a baseline (a resync). */
    void SkipReads(double Seconds = 1.0) { SkipUntil = FPlatformTime::Seconds() + Seconds; }
    const FUCPlacement* Find(uint64 Tok) const { return L.Find(Tok); }
    bool Is(uint64 Tok, EUCPlacementState State) const { return Find(Tok) && Find(Tok)->State == State; }
    uint64 Place(uint64 Id, TArray<UcShipResource> Rows = {Row(UC_SHIP_SEAT, 1, true), Row(UC_SHIP_DOOR, 0)}, UcCreate C = ShipCreate())
    {
        FString Error;
        return L.Place(Id, C, MoveTemp(Rows), TEXT("test"), Error);
    }
    /** A grant request on this session; its admission code (0x200 + the call's code when the call failed). */
    uint32 Grant(uint64 Request, uint32 Kind, uint64 Resource, uint32 Operation, uint64 Epoch0, int64 Value = 0)
    {
        UcGrantCommand C = UCSim::Record<UcGrantCommand>();
        C.request_id = Request;
        C.kind = Kind;
        C.resource = Resource;
        C.operation = Operation;
        C.epoch = Epoch0;
        C.value = Value;
        UcGrantAdmission A;
        const uint32 Rc = S->GrantSubmit(C, A);
        return Rc == UC_OK ? A.code : 0x200 + Rc;
    }
    UcGrantView View(uint32 Kind, uint64 Resource, uint64 Request)
    {
        UcGrantView V;
        for (int32 I = 0; I < 256 && S->GrantRead(Kind, Resource, Actor, Request, V) == UC_BUSY; ++I) FPlatformProcess::YieldThread();
        return V;
    }
    bool Decided(uint32 Kind, uint64 Resource, uint64 Request, uint32& OutTerminal)
    {
        return Until([&] {
            OutTerminal = View(Kind, Resource, Request).terminal;
            return OutTerminal != 0;
        });
    }
    uint64 Pilot(uint64 Ship) const
    {
        const UcActuation* A = Actuations.FindByPredicate([Ship](const UcActuation& V) { return V.entity == Ship; });
        return A ? A->pilot : 0;
    }
    /** A command of the test transport on Lane (fence from the latest publication). */
    uint32 Raw(uint32 Kind, uint64 Lane, uint64 Generation, const UcPayload& Payload, uint64 Target = 0)
    {
        UcCommand C;
        FMemory::Memzero(C);
        C.header.size = sizeof(UcCommand);
        C.header.version = UC_ABI_VERSION;
        C.header.kind = Kind;
        C.header.entity = Lane;
        C.header.generation = Generation;
        C.header.authority_epoch = 1;
        C.header.target_tick = Target ? Target : NextTarget();
        if (const UcEntityView* E = P.Find(Lane); E && Kind != UC_CREATE)
        {
            C.header.frame = E->frame;
            C.header.frame_epoch = E->membership_epoch;
        }
        C.payload = Payload;
        UcAdmission A;
        const uint32 Rc = Q.SubmitRaw(C, A);
        return Rc == UC_OK ? A.code : 0x200 + Rc;
    }
};
uint64 Res(uint64 H, uint32 Index) { return (H << 24) | Index; }
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityPlacedTest, "UnrealCitizen.Sim.Identity.Placed", Flags)
bool FUCIdentityPlacedTest::RunTest(const FString&)
{
    if (!UCSim::HasIncarnations()) return TestTrue(TEXT("the library advertises F9's features"), false);
    FHarness H;
    if (!H.Open(*this)) return false;
    const uint64 Tok = H.Place(ShipX);
    TestEqual(TEXT("the first placement token"), Tok, uint64(1));
    TestEqual(TEXT("the id reserved"), H.L.Holder(ShipX), Tok);
    TestTrue(TEXT("stamped and registered"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }));
    const FUCPlacement* P = H.Find(Tok);
    if (!TestNotNull(TEXT("placement"), P)) return false;
    TestEqual(TEXT("stamped (ShipX, 1)"), P->Generation, uint64(1));
    TestTrue(TEXT("a handle"), P->Handle >= 1);
    // The pilot seat claimed through the registrar; UC_PILOT applied (the published holder is the actor).
    TestEqual(TEXT("claim admitted"), H.Grant(1, UC_SHIP_SEAT, Res(P->Handle, 1), UC_CLAIM, 0), uint32(UC_ACCEPTED));
    uint32 Terminal = 0;
    TestTrue(TEXT("claim decided"), H.Decided(UC_SHIP_SEAT, Res(P->Handle, 1), 1, Terminal));
    TestEqual(TEXT("claim granted"), Terminal, uint32(UC_GRANTED));
    const UcGrantView V = H.View(UC_SHIP_SEAT, Res(P->Handle, 1), 1);
    TestEqual(TEXT("the flight fence names ShipX"), V.flight_ship, ShipX);
    TestEqual(TEXT("flight epoch 1"), V.flight_epoch, uint64(1));
    TestTrue(TEXT("UC_PILOT applied"), H.Until([&] { return H.Pilot(ShipX) == H.Actor; }));
    // Legacy kinds are refused to a strict actor at admission.
    TestEqual(TEXT("UC_SEAT refused"), H.Grant(2, UC_SEAT, 17, UC_CLAIM, 0), uint32(0x200 + UC_INVALID));
    TestEqual(TEXT("UC_POSE refused"), H.Grant(3, UC_POSE, H.Actor, UC_USE, 1, 5), uint32(0x200 + UC_INVALID));
    TestEqual(TEXT("no invariant"), H.L.Invariants(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityFailedTest, "UnrealCitizen.Sim.Identity.FailedPlacement", Flags)
bool FUCIdentityFailedTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    // An invalid vehicle ordinal: DENIED, Failed, the reservation released at once, nothing created or destroyed.
    const uint64 Bad = H.Place(ShipX, {}, ShipCreate(99));
    TestTrue(TEXT("the refused create fails"), H.Until([&] { return H.Is(Bad, EUCPlacementState::Failed); }));
    TestEqual(TEXT("the reservation released"), H.L.Holder(ShipX), uint64(0));
    TestNull(TEXT("nothing created"), H.P.Find(ShipX));
    TestEqual(TEXT("no destroy"), H.Find(Bad)->DestroyAttempts, 0);
    // A registration refused after a proven APPLIED (257 rows): torn down, destroyed, retired, Gone.
    TArray<UcShipResource> Many;
    for (uint32 I = 0; I < 257; ++I) Many.Add(Row(UC_SHIP_DOOR, I));
    const uint64 Tok = H.Place(ShipX, Many);
    TestNotEqual(TEXT("a new token"), Tok, Bad);
    TestTrue(TEXT("torn down to Gone"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }));
    TestTrue(TEXT("the failure named"), H.Find(Tok)->Failure.Contains(TEXT("registration refused")));
    TestNull(TEXT("tombstoned"), H.P.Find(ShipX));
    TestEqual(TEXT("one destroy"), H.Find(Tok)->DestroyAttempts, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityDeniedDestroyTest, "UnrealCitizen.Sim.Identity.DeniedDestroy", Flags)
bool FUCIdentityDeniedDestroyTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    // A member that cannot leave (its reframe not submitted): the destroy is DENIED and waits for the frame to empty.
    H.L.SkipMembersLeaving(true);
    const uint64 Tok = H.Place(ShipX);
    if (!TestTrue(TEXT("live"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }))) return false;
    // A body created inside the ship's own frame: a member aboard.
    const UcFrame* Own = H.P.Frames.FindByPredicate([](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == ShipX; });
    if (!TestNotNull(TEXT("the ship's frame"), Own)) return false;
    UcPayload Body;
    FMemory::Memzero(Body);
    Body.create.kind = UC_KIND_BODY;
    Body.create.frame = Own->frame;
    TestEqual(TEXT("the member's create"), H.Raw(UC_CREATE, 77, 0, Body), uint32(UC_ACCEPTED));
    TestTrue(TEXT("the member aboard"), H.Until([&] { return H.P.Find(77) != nullptr; }));
    FString Error;
    TestTrue(TEXT("teardown"), H.L.Teardown(Tok, Error));
    TestTrue(TEXT("DENIED: waiting for the frame to empty"), H.Until([&] { return H.Find(Tok)->bWaitMembers; }));
    // The member leaves (its own destroy): the retry follows the publication, never a timer.
    UcPayload None;
    FMemory::Memzero(None);
    TestEqual(TEXT("the member's destroy"), H.Raw(UC_DESTROY, 77, H.P.Find(77)->generation, None), uint32(UC_ACCEPTED));
    TestTrue(TEXT("then APPLIED and Gone"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }));
    TestEqual(TEXT("two destroys"), H.Find(Tok)->DestroyAttempts, 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityInvariantHaltsTest, "UnrealCitizen.Sim.Identity.InvariantHalts", Flags)
bool FUCIdentityInvariantHaltsTest::RunTest(const FString&)
{
    // Review r5 #6: a genuine broken invariant (a raw destroy races the teardown's own: its receipt comes back for an absent
    // id) halts the whole ledger at once: no later receipt of that publication, no submission of a second placement ready to
    // submit (its create held unadmitted, UC_FULL, then let through), no new placement, until the owner closes the session.
    AddExpectedError(TEXT("UCSIM_IDENTITY_INVARIANT"), EAutomationExpectedErrorFlags::Contains, 1);
    FHarness H;
    if (!H.Open(*this)) return false;
    const uint64 A = H.Place(ShipX);
    if (!TestTrue(TEXT("A live"), H.Until([&] { return H.Is(A, EUCPlacementState::Live); }))) return false;
    constexpr uint64 ShipY = 41;
    H.Q.InjectDisposition(ShipY, UC_FULL, 1000000);
    const uint64 B = H.Place(ShipY);
    H.Pump();
    TestTrue(TEXT("B ready to submit (its create refused UC_FULL so far)"), H.Find(B) && H.Find(B)->bHasPending && !H.Find(B)->bAdmitted);
    UcPayload None;
    FMemory::Memzero(None);
    TestEqual(TEXT("the raw destroy of A"), H.Raw(UC_DESTROY, ShipX, H.Find(A)->Generation, None), uint32(UC_ACCEPTED));
    FString Error;
    TestTrue(TEXT("A's teardown (its destroy races the raw one)"), H.L.Teardown(A, Error));
    TestTrue(TEXT("the invariant raised"), H.Until([&] { return H.FailClosed > 0; }));
    H.Q.InjectDisposition(ShipY, UC_FULL, 0); // B could now be admitted
    for (int32 I = 0; I < 60; ++I)
    {
        H.Pump();
        FPlatformProcess::Sleep(0.01f);
    }
    TestEqual(TEXT("one invariant reported"), H.FailClosed, 1);
    TestTrue(TEXT("B never submitted after the invariant (still pending, not admitted, nothing created)"),
             H.Find(B) && H.Find(B)->State == EUCPlacementState::Requested && !H.Find(B)->bAdmitted && !H.P.Find(ShipY));
    TestEqual(TEXT("a new placement refused"), H.Place(42), uint64(0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityRegisterBusyBoundTest, "UnrealCitizen.Sim.Identity.RegisterBusyBound", Flags)
bool FUCIdentityRegisterBusyBoundTest::RunTest(const FString&)
{
    // Review r5 #15: a registration that stays busy through the 600-tick bound is a refusal: the proven incarnation is torn
    // down and retired (the busy retries never register it late).
    FHarness H;
    if (!H.Open(*this)) return false;
    H.L.InjectRegisterBusy(1000000);
    const uint64 Tok = H.Place(ShipX);
    TestTrue(TEXT("awaiting its registration"), H.Until([&] { return H.Find(Tok) && H.Find(Tok)->bAwaitingRegister; }));
    TestTrue(TEXT("refused at the bound, torn down and Gone"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }, 30));
    TestTrue(FString::Printf(TEXT("the failure names the busy refusal (%s)"), H.Find(Tok) ? *H.Find(Tok)->Failure : TEXT("-")),
             H.Find(Tok) && H.Find(Tok)->Failure.Contains(TEXT("registration refused: busy")));
    TestEqual(TEXT("never registered (no handle)"), H.Find(Tok) ? H.Find(Tok)->Handle : uint64(1), uint64(0));
    H.L.InjectRegisterBusy(0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityMembersLeaveTest, "UnrealCitizen.Sim.Identity.MembersLeave", Flags)
bool FUCIdentityMembersLeaveTest::RunTest(const FString&)
{
    // Review r1 finding 2: the teardown's members-leave step. A member aboard is reframed out of the ship's frame by the
    // teardown itself (the test never moves it), and the destroy goes once a publication shows the frame empty.
    FHarness H;
    if (!H.Open(*this)) return false;
    const uint64 Tok = H.Place(ShipX);
    if (!TestTrue(TEXT("live"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }))) return false;
    const UcFrame* Own = H.P.Frames.FindByPredicate([](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == ShipX; });
    if (!TestNotNull(TEXT("the ship's frame"), Own)) return false;
    const uint32 OwnFrame = Own->frame;
    UcPayload Body;
    FMemory::Memzero(Body);
    Body.create.kind = UC_KIND_BODY;
    Body.create.frame = OwnFrame;
    TestEqual(TEXT("the member's create"), H.Raw(UC_CREATE, 78, 0, Body), uint32(UC_ACCEPTED));
    TestTrue(TEXT("the member aboard"), H.Until([&] { return H.P.Find(78) != nullptr; }));
    FString Error;
    TestTrue(TEXT("teardown"), H.L.Teardown(Tok, Error));
    TestTrue(TEXT("Gone without the test moving the member"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }));
    TestEqual(TEXT("one destroy (never DENIED for members)"), H.Find(Tok)->DestroyAttempts, 1);
    const UcEntityView* M = H.P.Find(78);
    TestTrue(TEXT("the member lives on outside the ship's frame"), M && M->frame != OwnFrame);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityMembersLeaveRetryTest, "UnrealCitizen.Sim.Identity.MembersLeaveRetry", Flags)
bool FUCIdentityMembersLeaveRetryTest::RunTest(const FString&)
{
    // Review r2 finding 1: a member's evacuation is reconciled against fresh state until the member is out. (a) its first
    // reframe refused at admission (UC_FULL on the member's lane); (b) its first reframe admitted with a fence that is
    // stale when it applies. Each is retried; the ship is destroyed once, the member outside its frame.
    for (const bool bStale : {false, true})
    {
        const FString Case = bStale ? TEXT("stale") : TEXT("refused");
        FHarness H;
        if (!H.Open(*this)) return false;
        const uint64 Tok = H.Place(ShipX);
        if (!TestTrue(Case + TEXT(": live"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }))) return false;
        const UcFrame* Own = H.P.Frames.FindByPredicate([](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == ShipX; });
        if (!TestNotNull(Case + TEXT(": the ship's frame"), Own)) return false;
        const uint32 OwnFrame = Own->frame;
        UcPayload Body;
        FMemory::Memzero(Body);
        Body.create.kind = UC_KIND_BODY;
        Body.create.frame = OwnFrame;
        TestEqual(Case + TEXT(": the member's create"), H.Raw(UC_CREATE, 78, 0, Body), uint32(UC_ACCEPTED));
        TestTrue(Case + TEXT(": the member aboard"), H.Until([&] { return H.P.Find(78) != nullptr; }));
        if (bStale) H.L.InjectStaleLeave(1);
        else H.Q.InjectDisposition(78, UC_FULL, 1);
        FString Error;
        TestTrue(Case + TEXT(": teardown"), H.L.Teardown(Tok, Error));
        TestTrue(Case + TEXT(": Gone without the test moving the member"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }, 20));
        const FUCPlacement* P = H.Find(Tok);
        TestEqual(Case + TEXT(": one destroy (never DENIED for members)"), P ? P->DestroyAttempts : -1, 1);
        TestTrue(Case + TEXT(": the evacuation retried"), P && P->LeaveCommands >= (bStale ? 2 : 1));
        const UcEntityView* M = H.P.Find(78);
        TestTrue(Case + TEXT(": the member lives on outside the ship's frame"), M && M->frame != OwnFrame);
        TestEqual(Case + TEXT(": no invariant"), H.L.Invariants(), 0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityDeniedReevacuateTest, "UnrealCitizen.Sim.Identity.DeniedReevacuate", Flags)
bool FUCIdentityDeniedReevacuateTest::RunTest(const FString&)
{
    // Review r3 #6: a member boarding after the members step found the frame empty, before UC_DESTROY executes: the destroy
    // is DENIED, and the teardown evacuates the member itself (the test never moves it), then destroys again.
    FHarness H;
    if (!H.Open(*this)) return false;
    const uint64 Tok = H.Place(ShipX);
    if (!TestTrue(TEXT("live"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }))) return false;
    const UcFrame* Own = H.P.Frames.FindByPredicate([](const UcFrame& F) { return F.kind == UC_FRAME_SHIP && F.owner == ShipX; });
    if (!TestNotNull(TEXT("the ship's frame"), Own)) return false;
    const uint32 OwnFrame = Own->frame;
    // The destroy is held back (its lane refuses it: UC_FULL) until the member is aboard.
    H.Q.InjectDisposition(ShipX, UC_FULL, 1000000);
    FString Error;
    TestTrue(TEXT("teardown (the frame empty: the destroy goes)"), H.L.Teardown(Tok, Error));
    UcPayload Body;
    FMemory::Memzero(Body);
    Body.create.kind = UC_KIND_BODY;
    Body.create.frame = OwnFrame;
    TestEqual(TEXT("the member's create"), H.Raw(UC_CREATE, 79, 0, Body), uint32(UC_ACCEPTED));
    TestTrue(TEXT("the member aboard before the destroy executes"), H.Until([&] { return H.P.Find(79) != nullptr; }));
    H.Q.InjectDisposition(ShipX, UC_FULL, 0);
    TestTrue(TEXT("Gone without the test moving the member"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }, 20));
    const FUCPlacement* P = H.Find(Tok);
    TestEqual(TEXT("the first destroy DENIED, the second after the evacuation"), P ? P->DestroyAttempts : -1, 2);
    const UcEntityView* M = H.P.Find(79);
    TestTrue(TEXT("the member lives on outside the ship's frame"), M && M->frame != OwnFrame);
    TestEqual(TEXT("no invariant"), H.L.Invariants(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityCallbackSnapshotTest, "UnrealCitizen.Sim.Identity.CallbackSnapshot", Flags)
bool FUCIdentityCallbackSnapshotTest::RunTest(const FString&)
{
    // Review r3 #2: OnGone's owner places again from inside it (§3.1's redraw), which inserts into the ledger's map and can
    // move its storage. The callback is handed a snapshot, never a reference into that map, so whatever it reads after the
    // insert is the gone placement's own. The redraw here crosses many growth boundaries of the map.
    FHarness H;
    if (!H.Open(*this)) return false;
    bool bIntoMap = false, bSame = true;
    int32 Calls = 0;
    H.L.OnGone = [&](const FUCPlacement& P) {
        if (Calls++) return;
        bIntoMap = H.L.Find(P.Token) == &P;
        const uint64 Token = P.Token, Id = P.Id;
        FString Error;
        for (int32 I = 0; I < 64; ++I) H.L.Place(1000 + I, ShipCreate(99), {}, TEXT("test"), Error); // refused creates: they fail later
        bSame = P.Token == Token && P.Id == Id;
    };
    const uint64 Bad = H.Place(ShipX, {}, ShipCreate(99));
    TestTrue(TEXT("the refused create fails (OnGone runs)"), H.Until([&] { return H.Is(Bad, EUCPlacementState::Failed); }));
    TestFalse(TEXT("OnGone is handed a snapshot, not the ledger's entry"), bIntoMap);
    TestTrue(TEXT("the placement OnGone reads is the gone one after the inserts"), bSame);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityActorGoneTest, "UnrealCitizen.Sim.Identity.ActorGone", Flags)
bool FUCIdentityActorGoneTest::RunTest(const FString&)
{
    // Review r1 finding 3: the presentation is checked before each registration attempt. A proven placement whose
    // registration is busy loses its actor; the retry finds it gone and tears the incarnation down unregistered.
    FHarness H;
    if (!H.Open(*this)) return false;
    bool bActor = true;
    H.L.OnBeforeRegister = [&bActor](const FUCPlacement&, FString& OutWhy) {
        if (!bActor) OutWhy = TEXT("the test removed the actor");
        return bActor;
    };
    H.L.InjectRegisterBusy(1000000);
    const uint64 Tok = H.Place(ShipX);
    TestTrue(TEXT("proven, its registration busy"), H.Until([&] {
        const FUCPlacement* P = H.Find(Tok);
        return P && P->bAwaitingRegister;
    }));
    bActor = false;
    H.L.InjectRegisterBusy(0);
    TestTrue(TEXT("torn down, never registered"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }));
    const FUCPlacement* P = H.Find(Tok);
    TestTrue(TEXT("no handle, the failure named"), P && P->Handle == 0 && P->Failure.Contains(TEXT("removed the actor")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityLostReceiptsTest, "UnrealCitizen.Sim.Identity.LostReceipts", Flags)
bool FUCIdentityLostReceiptsTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    // An APPLIED create whose publication is skipped past the history: recovered from the lane and stamped.
    TestTrue(TEXT("a cursor first"), H.Until([&] { return H.bHave; }));
    H.SkipReads();
    const uint64 Tok = H.Place(ShipX);
    TestTrue(TEXT("recovered and stamped"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }));
    TestTrue(TEXT("through a resync"), H.Resyncs > 0 && H.Find(Tok)->Recoveries == 1);
    // A destroy APPLIED whose tombstone publication was lost, with the first retirement UC_BUSY: Retiring, no second
    // UC_DESTROY, the retirement retried, then Gone.
    H.L.InjectRetireBusy(1);
    H.SkipReads();
    FString Error;
    TestTrue(TEXT("teardown"), H.L.Teardown(Tok, Error));
    TestTrue(TEXT("Gone"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }));
    TestEqual(TEXT("one destroy only"), H.Find(Tok)->DestroyAttempts, 1);
    TestEqual(TEXT("one busy retirement"), H.Find(Tok)->RetireBusy, 1);
    TestEqual(TEXT("the reservation released"), H.L.Holder(ShipX), uint64(0));
    // A registration that finds the session busy (a step in progress) is retried on the next latches, never refused.
    H.L.InjectRegisterBusy(3);
    const uint64 Busy = H.Place(ShipX);
    TestTrue(TEXT("busy registration: stamped after retries"), H.Until([&] { return H.Is(Busy, EUCPlacementState::Live); }));
    TestTrue(TEXT("and registered"), H.Find(Busy) && H.Find(Busy)->Handle != 0 && H.Find(Busy)->Failure.IsEmpty());
    TestTrue(TEXT("busy registration: torn down"), H.L.Teardown(Busy, Error) && H.Until([&] { return H.Is(Busy, EUCPlacementState::Gone); }));
    // A create DENIED because the id is live (made live outside the reservation): recovered as denied, not as success.
    UcPayload C;
    FMemory::Memzero(C);
    C.create = ShipCreate();
    TestEqual(TEXT("ShipX live outside the ledger"), H.Raw(UC_CREATE, ShipX, 0, C), uint32(UC_ACCEPTED));
    TestTrue(TEXT("ShipX live"), H.Until([&] { return H.P.Find(ShipX) != nullptr; }));
    H.SkipReads();
    const uint64 Second = H.Place(ShipX);
    TestTrue(TEXT("recovered as denied"), H.Until([&] { return H.Is(Second, EUCPlacementState::Failed); }));
    TestEqual(TEXT("no invariant"), H.L.Invariants(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityBeforeAdmissionTest, "UnrealCitizen.Sim.Identity.BeforeAdmission", Flags)
bool FUCIdentityBeforeAdmissionTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    // UC_FULL: Pending with its lane closed, no receipt awaited, then admitted and APPLIED.
    H.Q.InjectDisposition(ShipX, UC_FULL, 3);
    const uint64 Tok = H.Place(ShipX);
    TestTrue(TEXT("pending, the lane closed"), H.Find(Tok)->bHasPending && !H.Find(Tok)->bAdmitted && H.Q.IsClosed(ShipX));
    TestEqual(TEXT("UC_FULL named"), H.Find(Tok)->PendingCause, uint32(UC_FULL));
    TestTrue(TEXT("admitted later and stamped"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }));
    TestFalse(TEXT("the lane open again"), H.Q.IsClosed(ShipX));
    // UC_LATE (the target sealed just before the submit): retargeted after the lane's earlier commands, admitted.
    H.Q.InjectSealedTarget();
    const uint64 Late = H.Place(41);
    TestTrue(TEXT("UC_LATE retargeted and stamped"), H.Until([&] { return H.Is(Late, EUCPlacementState::Live); }));
    // UC_BUSY on a request's first submission admits nothing: its lane stays open and the request goes again later
    // (the PIE gates on the real bundle found a busy first destroy refused forever by its own lane closure).
    {
        H.Q.InjectBusy(1);
        FString BusyError;
        TestTrue(TEXT("teardown with a busy first submission"), H.L.Teardown(Late, BusyError));
        TestFalse(TEXT("busy: the lane stays open"), H.Q.IsClosed(41));
        TestTrue(TEXT("busy: then admitted and Gone"), H.Until([&] { return H.Is(Late, EUCPlacementState::Gone); }));
    }
    // A create unadmitted for 600 ticks fails by name (a full lane table, test-sized: every submission refused).
    H.Q.InjectDisposition(42, UC_FULL, 1000000);
    const uint64 Never = H.Place(42);
    TestTrue(TEXT("failed after 600 ticks"), H.Until([&] { return H.Is(Never, EUCPlacementState::Failed); }, 15));
    TestTrue(TEXT("by name"), H.Find(Never)->Failure.Contains(TEXT("600")) || H.Find(Never)->Failure.Contains(TEXT("not admitted")));
    TestNull(TEXT("nothing created"), H.P.Find(42));
    // A destroy refused UC_FULL: retried on later frames until admitted, then APPLIED.
    H.Q.InjectDisposition(ShipX, UC_FULL, 5);
    FString Error;
    TestTrue(TEXT("teardown"), H.L.Teardown(Tok, Error));
    TestTrue(TEXT("the destroy retried, admitted, Gone"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Gone); }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityBeforeFirstLatchTest, "UnrealCitizen.Sim.Identity.BeforeFirstLatch", Flags)
bool FUCIdentityBeforeFirstLatchTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this, 7, true, 108'000'000'000)) return false; // as the wall clock's label
    // One latch's publications, read until 40 is proven and its registration came back busy; the ledger has not ticked yet.
    H.L.InjectRegisterBusy(2); // the second on the first tick
    H.ReadAll();
    const uint64 Registering = H.Place(ShipX);
    for (int32 I = 0; I < 1000 && !H.Find(Registering)->bAwaitingRegister; ++I)
    {
        FPlatformProcess::Sleep(0.002f);
        H.ReadAll();
    }
    TestTrue(TEXT("a busy registration before the first tick"), H.Find(Registering)->bAwaitingRegister);
    // A create the session was too busy for, and one that its full queue refused.
    H.Q.InjectBusy(1);
    const uint64 Busy = H.Place(41);
    H.Q.InjectDisposition(42, UC_FULL, 1);
    const uint64 Full = H.Place(42);
    TestTrue(TEXT("neither create admitted"), !H.Find(Busy)->bAdmitted && !H.Find(Full)->bAdmitted);
    for (const uint64 Tok : {Registering, Busy, Full})
        TestTrue(FString::Printf(TEXT("placement %llu live (%s)"), (unsigned long long)Tok, *H.Find(Tok)->Failure),
                 H.Until([&] { return H.Is(Tok, EUCPlacementState::Live) && H.Find(Tok)->Handle; }, 2));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityDestroyRequestedTest, "UnrealCitizen.Sim.Identity.DestroyRequested", Flags)
bool FUCIdentityDestroyRequestedTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    TestTrue(TEXT("a cursor first"), H.Until([&] { return H.bHave; }));
    FString Error;
    // The create not submitted (the session busy), and refused with its lane closed (UC_FULL): never sent again.
    H.Q.InjectBusy(1);
    const uint64 Unsent = H.Place(ShipX);
    H.Q.InjectDisposition(41, UC_FULL, 1);
    const uint64 Full = H.Place(41);
    if (!TestTrue(TEXT("neither create admitted"), H.Find(Unsent) && H.Find(Full) && !H.Find(Unsent)->bAdmitted && !H.Find(Full)->bAdmitted)) return false;
    TestTrue(TEXT("destroy before the create is submitted"), H.L.Teardown(Unsent, Error));
    TestTrue(TEXT("destroy of a create refused UC_FULL"), H.L.Teardown(Full, Error));
    TestTrue(TEXT("both Gone at once"), H.Is(Unsent, EUCPlacementState::Gone) && H.Is(Full, EUCPlacementState::Gone));
    TestTrue(TEXT("reservations and lanes let go"), !H.L.Holder(ShipX) && !H.L.Holder(41) && !H.Q.IsClosed(ShipX) && !H.Q.IsClosed(41));
    const uint64 Tick = H.P.Header.tick;
    TestTrue(TEXT("half a second on"), H.Until([&] { return H.P.Header.tick > Tick + 30; }));
    TestTrue(TEXT("no ship appeared"), !H.P.Find(ShipX) && !H.P.Find(41));
    TestFalse(TEXT("an ended reference is refused"), H.L.Teardown(Unsent, Error));

    // Admitted, its receipt not read yet (the ledger ticks, no publication is latched).
    int32 Presented = 0;
    H.L.OnBeforeRegister = [&Presented](const FUCPlacement&, FString&) { ++Presented; return true; };
    auto Admitted = [&](uint64 Tok) {
        for (int32 I = 0; I < 500 && H.Find(Tok) && !H.Find(Tok)->bAdmitted; ++I)
        {
            FPlatformProcess::Sleep(0.002f);
            H.L.Tick(H.P.Header.tick);
        }
        return H.Find(Tok) && H.Find(Tok)->bAdmitted && H.Is(Tok, EUCPlacementState::Requested);
    };
    const uint64 Sent = H.Place(ShipX);
    if (!TestTrue(TEXT("the create admitted, its receipt not latched"), Admitted(Sent))) return false;
    TestTrue(TEXT("destroy before the receipt"), H.L.Teardown(Sent, Error));
    TestFalse(TEXT("a second destroy is refused, as for a ship that leaves"), H.L.Teardown(Sent, Error));
    TestTrue(TEXT("torn down to Gone"), H.Until([&] { return H.Is(Sent, EUCPlacementState::Gone); }));
    TestTrue(TEXT("never presented or registered, one destroy"), Presented == 0 && H.Find(Sent)->Handle == 0 && H.Find(Sent)->DestroyAttempts == 1);
    TestTrue(TEXT("the ship is gone, its id free"), !H.P.Find(ShipX) && !H.L.Holder(ShipX));
    // A create that is denied: nothing was made, and it ends as destroyed (Failed would draw another id for it).
    const uint64 Denied = H.Place(ShipX, {}, ShipCreate(99));
    if (!TestTrue(TEXT("the bad create admitted"), Admitted(Denied))) return false;
    TestTrue(TEXT("destroy before the denial"), H.L.Teardown(Denied, Error));
    TestTrue(TEXT("Gone, nothing destroyed"), H.Until([&] { return !H.Is(Denied, EUCPlacementState::Leaving); }) && H.Is(Denied, EUCPlacementState::Gone) &&
                                                 H.Find(Denied)->DestroyAttempts == 0);
    // The receipt lost over a resync.
    H.SkipReads();
    const uint64 Lost = H.Place(ShipX);
    TestTrue(TEXT("destroy before a receipt that is lost"), Admitted(Lost) && H.L.Teardown(Lost, Error));
    TestTrue(TEXT("recovered and torn down"), H.Until([&] { return H.Is(Lost, EUCPlacementState::Gone); }) && H.Find(Lost)->Recoveries == 1);
    // The id is good for the next ship.
    const uint64 Next = H.Place(ShipX);
    TestTrue(TEXT("the next placement of the id lives"), H.Until([&] { return H.Is(Next, EUCPlacementState::Live); }) && H.Find(Next)->Handle != 0);
    TestEqual(TEXT("no invariant"), H.L.Invariants(), 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityInvariantTest, "UnrealCitizen.Sim.Identity.Invariant", Flags)
bool FUCIdentityInvariantTest::RunTest(const FString&)
{
    AddExpectedError(TEXT("UCSIM_IDENTITY_INVARIANT"), EAutomationExpectedErrorFlags::Contains, 1);
    FHarness H;
    if (!H.Open(*this)) return false;
    const uint64 Tok = H.Place(ShipX);
    TestEqual(TEXT("a reserved id is refused to a second placement"), H.Place(ShipX), uint64(0));
    // The create's lane receipt replaced by another request's across a resync: a broken invariant, fail closed, no destroy.
    H.L.InjectForeignLaneReceipt(true);
    H.SkipReads();
    TestTrue(TEXT("fail closed"), H.Until([&] { return H.FailClosed > 0; }));
    TestEqual(TEXT("one invariant"), H.L.Invariants(), 1);
    TestEqual(TEXT("no destroy submitted"), H.Find(Tok)->DestroyAttempts, 0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityRecreationTest, "UnrealCitizen.Sim.Identity.Recreation", Flags)
bool FUCIdentityRecreationTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    const uint64 First = H.Place(ShipX);
    if (!TestTrue(TEXT("(ShipX, 1) live"), H.Until([&] { return H.Is(First, EUCPlacementState::Live); }))) return false;
    const uint64 H1 = H.Find(First)->Handle;
    // A seat and a door held on (ShipX, 1).
    H.Grant(1, UC_SHIP_SEAT, Res(H1, 1), UC_CLAIM, 0);
    H.Grant(2, UC_SHIP_DOOR, Res(H1, 0), UC_CLAIM, 0);
    uint32 T = 0;
    TestTrue(TEXT("seat held"), H.Decided(UC_SHIP_SEAT, Res(H1, 1), 1, T) && T == UC_GRANTED);
    TestTrue(TEXT("door held"), H.Decided(UC_SHIP_DOOR, Res(H1, 0), 2, T) && T == UC_GRANTED);
    TestTrue(TEXT("pilot applied"), H.Until([&] { return H.Pilot(ShipX) == H.Actor; }));
    FString Error;
    TestTrue(TEXT("teardown of (ShipX, 1)"), H.L.Teardown(First, Error));
    TestTrue(TEXT("(ShipX, 1) gone"), H.Until([&] { return H.Is(First, EUCPlacementState::Gone); }));
    TestEqual(TEXT("the retirement stood the pilot"), H.View(UC_SHIP_SEAT, Res(H1, 1), 0).movement, uint32(UC_WALKING));
    // (ShipX, 2) under a larger handle; the same actor's claim granted at once.
    const uint64 Second = H.Place(ShipX);
    TestTrue(TEXT("(ShipX, 2) live"), H.Until([&] { return H.Is(Second, EUCPlacementState::Live); }));
    const uint64 H2 = H.Find(Second)->Handle;
    TestEqual(TEXT("generation 2"), H.Find(Second)->Generation, uint64(2));
    TestTrue(TEXT("a larger handle"), H2 > H1);
    H.Grant(3, UC_SHIP_SEAT, Res(H2, 1), UC_CLAIM, 0);
    TestTrue(TEXT("the new seat granted at once"), H.Decided(UC_SHIP_SEAT, Res(H2, 1), 3, T) && T == UC_GRANTED);
    // Delayed old-incarnation operations: a seat claim and a door write on the old handle (denied).
    H.Grant(4, UC_SHIP_SEAT, Res(H1, 1), UC_CLAIM, 0);
    H.Grant(5, UC_SHIP_DOOR, Res(H1, 0), UC_SET, 0, 2);
    TestTrue(TEXT("old seat denied"), H.Decided(UC_SHIP_SEAT, Res(H1, 1), 4, T) && T == UC_DENIED);
    TestTrue(TEXT("old door denied"), H.Decided(UC_SHIP_DOOR, Res(H1, 0), 5, T) && T == UC_DENIED);
    // A destroy naming generation 1 executes STALE; (ShipX, 2)'s seat, door (unwritten) and pilot unaffected.
    UcPayload None;
    FMemory::Memzero(None);
    TestEqual(TEXT("an old destroy admitted"), H.Raw(UC_DESTROY, ShipX, 1, None), uint32(UC_ACCEPTED));
    TestTrue(TEXT("(ShipX, 2) keeps its pilot"), H.Until([&] { return H.Pilot(ShipX) == H.Actor && H.P.Find(ShipX) && H.P.Find(ShipX)->generation == 2; }));
    TestTrue(TEXT("the old destroy STALE"),
             H.Until([&] { return H.Events.ContainsByPredicate([](const UcEvent& E) { return E.entity == ShipX && E.code == UC_STALE && E.request_id != 0; }); }));
    TestEqual(TEXT("(ShipX, 2)'s door unwritten"), H.View(UC_SHIP_DOOR, Res(H2, 0), 0).epoch, uint64(0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityStaleTest, "UnrealCitizen.Sim.Identity.Stale", Flags)
bool FUCIdentityStaleTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    // ShipX destroyed and re-created without a restart; the first placement's reference resolves to nothing.
    const uint64 First = H.Place(ShipX);
    TestTrue(TEXT("live"), H.Until([&] { return H.Is(First, EUCPlacementState::Live); }));
    FString Error;
    TestTrue(TEXT("teardown"), H.L.Teardown(First, Error));
    TestTrue(TEXT("gone"), H.Until([&] { return H.Is(First, EUCPlacementState::Gone); }));
    const uint64 Second = H.Place(ShipX);
    TestTrue(TEXT("re-created"), H.Until([&] { return H.Is(Second, EUCPlacementState::Live); }));
    TestFalse(TEXT("the old reference is refused"), H.L.Teardown(First, Error));
    // A held teardown step of the first placement delivered now: dropped at the queue, nothing submitted.
    UcCommand Late;
    FMemory::Memzero(Late);
    Late.header.size = sizeof(UcCommand);
    Late.header.version = UC_ABI_VERSION;
    Late.header.kind = UC_DESTROY;
    Late.header.entity = ShipX;
    Late.header.generation = 2;
    Late.header.authority_epoch = 1;
    UcAdmission A;
    const int32 Drops = H.Q.StalePlacementDrops();
    TestEqual(TEXT("a stale placement step"), H.Q.Submit(Late, H.Epoch, TEXT("test"), A, First), uint32(UCSim::StalePlacement));
    TestEqual(TEXT("counted"), H.Q.StalePlacementDrops(), Drops + 1);
    // A request made under another session epoch: dropped before any ABI call.
    TestEqual(TEXT("a stale session step"), H.Q.Submit(Late, H.Epoch - 1, TEXT("test"), A), uint32(UCSim::StaleSession));
    TestEqual(TEXT("counted"), H.Q.StaleSessionDrops(), 1);
    TestTrue(TEXT("the second placement stays live"), H.Is(Second, EUCPlacementState::Live));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityLanesTest, "UnrealCitizen.Sim.Identity.Lanes", Flags)
bool FUCIdentityLanesTest::RunTest(const FString&)
{
    auto Shape = [](uint32 Kind, uint32 Action = 0) {
        UcCommand C;
        FMemory::Memzero(C);
        C.header.kind = Kind;
        C.payload.walk.action = Action;
        return UCSim::LaneClassOf(C);
    };
    TestTrue(TEXT("create, destroy exclusive"), Shape(UC_CREATE) == EUCLaneClass::Exclusive && Shape(UC_DESTROY) == EUCLaneClass::Exclusive);
    TestTrue(TEXT("orders reconciled"), Shape(UC_QUANTUM) == EUCLaneClass::Reconciled && Shape(UC_REFRAME) == EUCLaneClass::Reconciled &&
                                            Shape(UC_DOOR_ORDER) == EUCLaneClass::Reconciled && Shape(UC_LIFT_CALL) == EUCLaneClass::Reconciled);
    TestTrue(TEXT("a walk with an action reconciled"), Shape(UC_WALK, UC_WALK_PLACE) == EUCLaneClass::Reconciled);
    TestTrue(TEXT("demand and a plain walk latched"), Shape(UC_DEMAND) == EUCLaneClass::Latched && Shape(UC_WALK) == EUCLaneClass::Latched);
    TestTrue(TEXT("toy and test commands ordered"), Shape(UC_THRUST) == EUCLaneClass::Ordered && Shape(UC_CLAIM) == EUCLaneClass::Ordered &&
                                                        Shape(UC_RELEASE) == EUCLaneClass::Ordered);
    TestTrue(TEXT("command 23 and the pilot command unknown"), Shape(23) == EUCLaneClass::Unknown && Shape(UC_PILOT) == EUCLaneClass::Unknown);
    FHarness H;
    if (!H.Open(*this)) return false;
    UcCommand Unknown;
    FMemory::Memzero(Unknown);
    Unknown.header.kind = 23;
    Unknown.header.entity = 5;
    UcAdmission A;
    TestEqual(TEXT("an unknown kind refused before submission"), H.Q.Submit(Unknown, H.Epoch, TEXT("test"), A), uint32(UCSim::UnknownKind));
    // While an exclusive request holds ShipX's lane, another lane is not held.
    H.Q.InjectDisposition(ShipX, UC_FULL, 1000);
    const uint64 Tok = H.Place(ShipX);
    TestTrue(TEXT("ShipX's lane closed"), H.Q.IsClosed(ShipX));
    UcPayload Body;
    FMemory::Memzero(Body);
    Body.create.kind = UC_KIND_BODY;
    TestEqual(TEXT("another lane admitted"), H.Raw(UC_CREATE, 9, 0, Body), uint32(UC_ACCEPTED));
    UcCommand Thrust = UCSim::Command(UC_THRUST, ShipX, 0, 0, H.NextTarget());
    TestEqual(TEXT("ShipX's lane takes no other producer"), H.Q.Submit(Thrust, H.Epoch, TEXT("test"), A), uint32(UCSim::LaneClosed));
    // An older demand admitted for a later tick (the test transport) beside a create: the exclusive request is targeted
    // after it, so its lane receipt is its own.
    H.Q.InjectDisposition(ShipX, UC_FULL, 0);
    TestTrue(TEXT("stamped"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityAuditTest, "UnrealCitizen.Sim.Identity.Audit", Flags)
bool FUCIdentityAuditTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    const uint64 Tok = H.Place(ShipX);
    TestTrue(TEXT("live"), H.Until([&] { return H.Is(Tok, EUCPlacementState::Live); }));
    uint64 Commands = 0, Grants = 0;
    TestEqual(TEXT("counts"), H.S->AdmittedCounts(Commands, Grants), uint32(UC_OK));
    TestEqual(TEXT("the library's command count equals the queue's"), int64(Commands), int64(H.Q.AcceptedCount()));
    TestEqual(TEXT("no grant yet"), Grants, uint64(0));
    // A raw submit outside the queue, made during a forced resync (no event of it survives): the counts report it.
    H.SkipReads();
    UcCommand Raw = UCSim::Command(UC_THRUST, ShipX, 99, 99, H.NextTarget());
    Raw.header.generation = 1;
    TArray<UcAdmission> Out;
    TestEqual(TEXT("the raw submit"), FUCSimTestAccess::Submit(*H.S, TConstArrayView<UcCommand>(&Raw, 1), Out), uint32(UC_OK));
    TestTrue(TEXT("through the resync"), H.Until([&] { return H.Resyncs > 0; }, 3));
    H.S->AdmittedCounts(Commands, Grants);
    TestEqual(TEXT("the bypass is one command"), int64(Commands), int64(H.Q.AcceptedCount()) + 1);
    // A direct ABI grant submission outside the arbiter: the registrar's count exceeds the arbiter's (zero here).
    H.Grant(1, UC_DOOR, 9, UC_SET, 0, 1);
    H.Grant(1, UC_DOOR, 9, UC_SET, 0, 1); // an exact retry: not counted again
    H.S->AdmittedCounts(Commands, Grants);
    TestEqual(TEXT("one first admission"), Grants, uint64(1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityContentTest, "UnrealCitizen.Sim.Identity.Content", Flags)
bool FUCIdentityContentTest::RunTest(const FString&)
{
    FHarness H;
    if (!H.Open(*this)) return false;
    uint32 N = 0;
    TestEqual(TEXT("vehicles"), H.S->ContentCount(UC_CONTENT_VEHICLE, N), uint32(UC_OK));
    TestEqual(TEXT("one vehicle"), N, uint32(1));
    FString Id;
    H.S->ContentId(UC_CONTENT_VEHICLE, 0, Id);
    TestEqual(TEXT("its section id"), Id, FString(TEXT("vehicle")));
    H.S->ContentCount(UC_CONTENT_ENVIRONMENT, N);
    UcContentItem It;
    TestEqual(TEXT("the environment"), H.S->ContentItem(UC_CONTENT_ENVIRONMENT, 0, It), uint32(UC_OK));
    TestEqual(TEXT("bound by content frame 1"), It.frame, uint32(1));
    TestEqual(TEXT("pads are Part B's"), H.S->ContentCount(UC_CONTENT_PAD, N), uint32(UC_UNSUPPORTED));
    TestEqual(TEXT("out of range"), H.S->ContentItem(UC_CONTENT_VEHICLE, 9, It), uint32(UC_INVALID));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCIdentityNegotiationTest, "UnrealCitizen.Sim.Identity.Negotiation", Flags)
bool FUCIdentityNegotiationTest::RunTest(const FString&)
{
    UcApi Old;
    FMemory::Memzero(Old);
    const uint32 OldSize = uint32(offsetof(UcApi, create_strict_with_pack));
    TestEqual(TEXT("an old prefix negotiates"), UCSim::Call(uc_get_api, uint32(UC_ABI_VERSION), OldSize, &Old), uint32(UC_OK));
    TestEqual(TEXT("the game accepts it"), UCSim::CheckApi(UC_OK, Old), uint32(UC_OK));
    TestFalse(TEXT("legacy only: no F9 slot"), UCSim::HasIncarnations(Old));
    TestTrue(TEXT("the full table has F9"), UCSim::HasIncarnations());
    TestEqual(TEXT("UC_CAP_LOG not advertised"), UCSim::Api()->capabilities & UC_CAP_LOG, uint64(0));
    // The strict open's own rules: live, a registrar and an actor.
    const TArray<uint8> Pack = ToyPack();
    uint32 Code = 0;
    TestNull(TEXT("offline refused"), FUCSimSession::CreateWithPack(UCSim::ToyConfig(UC_OFFLINE, 1, 1), Pack, true, Code).Get());
    TestEqual(TEXT("UC_INVALID"), Code, uint32(UC_INVALID));
    TestNull(TEXT("unbound refused"), FUCSimSession::CreateWithPack(UCSim::ToyConfig(UC_LIVE), Pack, true, Code).Get());
    TestEqual(TEXT("UC_INVALID"), Code, uint32(UC_INVALID));
    // A close reports both codes, and a second close what the first did.
    FHarness H;
    if (!H.Open(*this)) return false;
    const FUCSimClose C = H.S->Close();
    TestTrue(TEXT("close ok"), C.Ok());
    TestTrue(TEXT("idempotent"), H.S->Close().Ok() && H.S->IsClosed());
    return true;
}
#endif
