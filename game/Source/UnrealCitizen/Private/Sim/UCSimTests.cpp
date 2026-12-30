// WP-N1b: the game's side of the ucsim ABI without a world: negotiation, a live session ticking on its own scheduler and
// joining its workers on destroy, repeated create / destroy with no surviving thread, reads that grow their buffers, a
// cursor from another session resynchronising, the corpus through the DLL, and display interpolation.
// PIE lifetime (repeated PIE, travel, two clients) is in UnrealCitizenEditor (UCSimPIETests.cpp).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Sim/UCSimCorpus.h"
#include "Sim/UCSimInterp.h"
#include "Sim/UCSimRequests.h"
#include "Sim/UCSimSession.h"
#include "Sim/UCSimTestAccess.h"
#include "Sim/UCSimGame.h"
#include "Sim/UCCanon.h"
#include "SCRpcJson.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

/** Wait until the live session's scheduler has published at least Ticks ticks (status), up to TimeoutS. */
uint64 WaitTicks(FUCSimSession& S, uint64 Ticks, double TimeoutS = 5)
{
    const double End = FPlatformTime::Seconds() + TimeoutS;
    UcStatus St;
    while (FPlatformTime::Seconds() < End)
    {
        if (S.Status(St) == UC_OK && St.tick >= Ticks) return St.tick;
        FPlatformProcess::SleepNoStats(0.005f);
    }
    return S.Status(St) == UC_OK ? St.tick : 0;
}
int32 SimThreads()
{
    int32 P = 0, S = 0;
    UCSim::CountThreads(P, S);
    return S;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimApiTest, "UnrealCitizen.Sim.Api", Flags)
bool FUCSimApiTest::RunTest(const FString&)
{
    const UcApi* A = UCSim::Api();
    if (!TestNotNull(TEXT("ABI v3 negotiated"), A)) return false;
    TestEqual(TEXT("version"), A->version, uint32(UC_ABI_VERSION));
    TestEqual(TEXT("whole table copied"), A->size, uint32(sizeof(UcApi)));
    for (const uint64 Cap : {uint64(UC_CAP_OFFLINE), uint64(UC_CAP_LIVE), uint64(UC_CAP_LOOPBACK), uint64(UC_CAP_CORPUS), uint64(UC_CAP_REGISTRY),
                             uint64(UC_CAP_TOMBSTONES), uint64(UC_CAP_FLIGHT), uint64(UC_CAP_ENVIRONMENT), uint64(UC_CAP_QUANTUM), uint64(UC_CAP_FP_MODE),
                             uint64(UC_CAP_WALK), uint64(UC_CAP_SKY)})
        TestTrue(FString::Printf(TEXT("capability 0x%llx"), (unsigned long long)Cap), (A->capabilities & Cap) != 0);
    // Code review r6: the negotiation accepts this table, and refuses it without any capability the game needs (an F4
    // library lacks UC_CAP_ENVIRONMENT and runs the old rotating-link rule; a v3.3 library lacks UC_CAP_WALK and refuses
    // the v3.4 buffers Read submits: review of PR #107, Kimi finding 8).
    TestEqual(TEXT("this table accepted"), UCSim::CheckApi(UC_OK, *A), uint32(UC_OK));
    for (const uint64 Cap : {uint64(UC_CAP_SCHEDULE), uint64(UC_CAP_REGISTRY), uint64(UC_CAP_TOMBSTONES), uint64(UC_CAP_FLIGHT),
                             uint64(UC_CAP_ENVIRONMENT), uint64(UC_CAP_QUANTUM), uint64(UC_CAP_WALK)})
    {
        UcApi Older = *A;
        Older.capabilities &= ~Cap;
        TestEqual(FString::Printf(TEXT("refused without 0x%llx"), (unsigned long long)Cap), UCSim::CheckApi(UC_OK, Older),
                  uint32(UC_INCOMPATIBLE));
    }
    TestEqual(TEXT("toy config record"), A->toy_config.size, uint32(sizeof(UcConfig)));
    // An older major (the v2 game) is refused before any record is exchanged.
    UcApi Other;
    TestEqual(TEXT("major 2 refused"), UCSim::Call(uc_get_api, uint32(2), uint32(sizeof(Other)), &Other), uint32(UC_INCOMPATIBLE));
    // A config with another rules digest is refused at creation.
    UcConfig Bad = UCSim::ToyConfig(UC_OFFLINE);
    Bad.rules_digest[0] ^= 1;
    uint32 Code = 0;
    TestNull(TEXT("incompatible rules refused"), FUCSimSession::Create(Bad, Code).Get());
    TestEqual(TEXT("incompatible code"), Code, uint32(UC_INCOMPATIBLE));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimLiveTest, "UnrealCitizen.Sim.Session.Live", Flags)
bool FUCSimLiveTest::RunTest(const FString&)
{
    const int32 Before = SimThreads();
    const int32 SessionsBefore = UCSim::LiveSessions();
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> S = FUCSimSession::Create(UC_LIVE, Code);
    if (!TestNotNull(TEXT("live session"), S.Get())) return false;
    TestEqual(TEXT("scheduler and loopback sender started"), SimThreads(), Before + 2);
    // The scheduler ticks without being asked: 60 Hz for a quarter of a second.
    const uint64 Tick = WaitTicks(*S, 12);
    TestTrue(FString::Printf(TEXT("ticked on its own (%llu)"), (unsigned long long)Tick), Tick >= 12);
    // The registry starts empty: create the toy content a few ticks ahead.
    {
        TArray<UcAdmission> Toy;
        TestEqual(TEXT("toy content submitted"), FUCSimTestAccess::Submit(*S, UCSim::ToyContent(Tick + 4), Toy), uint32(UC_OK));
        for (const UcAdmission& T : Toy) TestEqual(TEXT("toy content admitted"), T.code, uint32(UC_ACCEPTED));
        WaitTicks(*S, Tick + 5);
    }
    TestTrue(TEXT("clock estimate within 5 ms"), [&] {
        UcStatus St;
        const uint64 Mine = S->NowNs();
        return S->Status(St) == UC_OK && FMath::Abs(double(St.now_ns) - double(Mine)) < 5e6;
    }());
    // Walk the publications from the latest baseline: every successor is the next serial, one tick on.
    FUCSimPublication P;
    TestEqual(TEXT("baseline"), S->Read(UCSim::FreshCursor(), P), uint32(UC_OK));
    UcCursor C = P.Header.cursor;
    uint64 LastTick = P.Header.tick;
    int32 Walked = 0;
    for (int32 I = 0; I < 200 && Walked < 10; ++I)
    {
        const uint32 Rc = S->Read(C, P);
        if (Rc == UC_NO_DATA || Rc == UC_BUSY)
        {
            FPlatformProcess::SleepNoStats(0.004f);
            continue;
        }
        TestEqual(TEXT("successor"), Rc, uint32(UC_OK));
        TestEqual(TEXT("next serial"), P.Header.cursor.serial, C.serial + 1);
        TestEqual(TEXT("next tick"), P.Header.tick, LastTick + 1);
        TestEqual(TEXT("the toy content"), P.Entities.Num(), 3);
        if (P.Entities.Num() > 0) TestEqual(TEXT("entity sampled at the tick"), P.Entities[0].sample_tick, P.Header.tick);
        C = P.Header.cursor;
        LastTick = P.Header.tick;
        ++Walked;
    }
    TestEqual(TEXT("walked ten publications"), Walked, 10);
    // A thrust for the next tick is admitted now and applied at its tick.
    const uint64 Target = LastTick + 3;
    const UcCommand Cmd = UCSim::Command(UC_THRUST, 1, 2, 2, Target, 40, S->NowNs());
    TArray<UcAdmission> A;
    TestEqual(TEXT("submit"), FUCSimTestAccess::Submit(*S, TConstArrayView<UcCommand>(&Cmd, 1), A), uint32(UC_OK));
    TestEqual(TEXT("accepted"), A[0].code, uint32(UC_ACCEPTED));
    bool bApplied = false;
    for (int32 I = 0; I < 400 && !bApplied; ++I)
    {
        const uint32 Rc = S->Read(C, P);
        if (Rc != UC_OK && Rc != UC_RESYNC)
        {
            FPlatformProcess::SleepNoStats(0.004f);
            continue;
        }
        C = P.Header.cursor;
        for (const UcReceipt& R : P.Receipts)
            if (R.lane == 1 && R.request_id == 2)
            {
                TestEqual(TEXT("applied"), R.code, uint32(UC_APPLIED));
                TestEqual(TEXT("at its tick"), R.tick, Target);
                bApplied = true;
            }
    }
    TestTrue(TEXT("terminal receipt seen"), bApplied);
    S.Reset();
    TestEqual(TEXT("workers joined on destroy"), SimThreads(), Before);
    TestEqual(TEXT("no session left"), UCSim::LiveSessions(), SessionsBefore);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimRepeatTest, "UnrealCitizen.Sim.Session.Repeated", Flags)
bool FUCSimRepeatTest::RunTest(const FString&)
{
    const int32 Before = SimThreads();
    int32 Process0 = 0, Sim0 = 0;
    UCSim::CountThreads(Process0, Sim0);
    const uint64 Peak0 = FPlatformMemory::GetStats().UsedPhysical;
    uint64 High = Peak0;
    TSet<uint64> Epochs;
    for (int32 I = 0; I < 40; ++I)
    {
        uint32 Code = 0;
        TUniquePtr<FUCSimSession> S = FUCSimSession::Create(UC_LIVE, Code);
        if (!TestNotNull(TEXT("session"), S.Get())) return false;
        WaitTicks(*S, 2);
        FUCSimPublication P;
        TestEqual(TEXT("baseline"), S->Read(UCSim::FreshCursor(), P), uint32(UC_OK));
        TestFalse(TEXT("a new publication epoch each time"), Epochs.Contains(P.Header.cursor.epoch));
        Epochs.Add(P.Header.cursor.epoch);
        // Stop is idempotent; destroy (the destructor) joins.
        TestEqual(TEXT("stop"), S->Stop(), uint32(UC_OK));
        TestEqual(TEXT("stop again"), S->Stop(), uint32(UC_OK));
        S.Reset();
        TestEqual(FString::Printf(TEXT("no worker survives session %d"), I), SimThreads(), Before);
        High = FMath::Max(High, uint64(FPlatformMemory::GetStats().UsedPhysical));
    }
    int32 Process1 = 0, Sim1 = 0;
    UCSim::CountThreads(Process1, Sim1);
    AddInfo(FString::Printf(TEXT("UCSIM_REPEAT sessions=40 threads %d -> %d ucsim %d -> %d used_mb %.1f high_mb %.1f"), Process0, Process1, Sim0, Sim1,
                            double(Peak0) / 1048576.0, double(High) / 1048576.0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimReadTest, "UnrealCitizen.Sim.Session.ReadBuffers", Flags)
bool FUCSimReadTest::RunTest(const FString&)
{
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> A = FUCSimSession::Create(UC_OFFLINE, Code);
    TUniquePtr<FUCSimSession> B = FUCSimSession::Create(UC_OFFLINE, Code);
    if (!TestNotNull(TEXT("A"), A.Get()) || !TestNotNull(TEXT("B"), B.Get())) return false;
    // Empty buffers: the first read grows them and repeats.
    FUCSimPublication P;
    TestEqual(TEXT("fresh read"), A->Read(UCSim::FreshCursor(), P), uint32(UC_OK));
    TestTrue(TEXT("grew"), A->Grown > 0);
    TestEqual(TEXT("an empty registry"), P.Entities.Num(), 0);
    TestEqual(TEXT("the root and the toy content frame"), P.Frames.Num(), 2);
    TestEqual(TEXT("tick zero"), P.Header.tick, uint64(0));
    // The toy content at tick 1; claims of the seat ship's test seat at tick 2 make receipts and events.
    TArray<UcAdmission> Adm;
    TestEqual(TEXT("toy content"), FUCSimTestAccess::Submit(*A, UCSim::ToyContent(1), Adm), uint32(UC_OK));
    const UcCommand Claims[2] = {UCSim::Command(UC_CLAIM, 2, 2, 2, 2), UCSim::Command(UC_CLAIM, 1, 2, 2, 2)};
    TestEqual(TEXT("submit"), FUCSimTestAccess::Submit(*A, Claims, Adm), uint32(UC_OK));
    TestEqual(TEXT("step"), A->Step(2), uint32(UC_OK));
    const UcCursor Base = P.Header.cursor;
    TestEqual(TEXT("successor"), A->Read(Base, P), uint32(UC_OK));
    TestEqual(TEXT("three created"), P.Entities.Num(), 3);
    TestEqual(TEXT("and the seat ship's frame"), P.Frames.Num(), 3);
    TestEqual(TEXT("next successor"), A->Read(P.Header.cursor, P), uint32(UC_OK));
    TestEqual(TEXT("two receipts"), P.Receipts.Num(), 2);
    TestEqual(TEXT("first claim granted"), P.Receipts[0].code, uint32(UC_GRANTED));
    TestEqual(TEXT("second denied"), P.Receipts[1].code, uint32(UC_DENIED));
    TestEqual(TEXT("caught up"), A->Read(P.Header.cursor, P), uint32(UC_NO_DATA));
    // A cursor of another session resynchronises with that session's baseline.
    FUCSimPublication Q;
    TestEqual(TEXT("B baseline"), B->Read(UCSim::FreshCursor(), Q), uint32(UC_OK));
    TestNotEqual(TEXT("distinct epochs"), Q.Header.cursor.epoch, Base.epoch);
    TestEqual(TEXT("foreign cursor"), B->Read(Base, Q), uint32(UC_RESYNC));
    TestEqual(TEXT("B's own baseline"), Q.Header.tick, uint64(0));
    // History expiry: more steps than retained publications, then the old cursor resynchronises.
    TestEqual(TEXT("step past history"), A->Step(UC_HISTORY_CAPACITY + 4), uint32(UC_OK));
    TestEqual(TEXT("expired cursor"), A->Read(Base, P), uint32(UC_RESYNC));
    TestEqual(TEXT("latest baseline"), P.Header.tick, uint64(UC_HISTORY_CAPACITY + 6));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimCorpusTest, "UnrealCitizen.Sim.Corpus", Flags)
bool FUCSimCorpusTest::RunTest(const FString&)
{
    const int32 Before = UCSim::LiveSessions();
    const FUCSimCorpusResult R = UCSimCorpus::Run(UCSimCorpus::DefaultDir());
    for (const FString& E : R.Errors) AddError(E);
    TestTrue(TEXT("corpus passes through the DLL"), R.bPass);
    TestTrue(FString::Printf(TEXT("negative control named tick 2 (%s)"), *R.Perturbed), R.Perturbed.Contains(TEXT("tick=2")));
    TestEqual(TEXT("fifty-three cases (forty-eight corpus logs, eight on the WP-F5 world toy, ten WP-F6 quantum cases on the route bundle and fifteen WP-F8 walk cases on the walk bundle among them; five arbitration traces)"), R.Cases, 53);
    TestEqual(TEXT("sessions released"), UCSim::LiveSessions(), Before);
    for (const FString& L : R.Lines) AddInfo(L);
    return true;
}

/** Code review r6: a case's `pack` read as the Rust reader reads it. Absent or null: the toy's config; the world toy's
 *  digest: that config; empty, short or not hex: the case's parse error, never the toy. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimCasePackTest, "UnrealCitizen.Sim.CasePack", Flags)
bool FUCSimCasePackTest::RunTest(const FString&)
{
    const UcConfig Toy = UCSim::ToyConfig(UC_OFFLINE);
    UcConfig World;
    FString Error;
    if (!TestTrue(FString::Printf(TEXT("the world toy's config (%s)"), *Error), UCSimCorpus::WorldToyConfig(UCSimCorpus::DefaultDir(), World, Error))) return false;
    const FString Body = TEXT("\"name\":\"probe\",\"ticks\":1,\"commands\":[]");
    for (const FString& Absent : {FString::Printf(TEXT("{%s}"), *Body), FString::Printf(TEXT("{%s,\"pack\":null}"), *Body)})
    {
        UcConfig C;
        TestTrue(FString::Printf(TEXT("absent pack read (%s)"), *Error), UCSimCorpus::ConfigOfCase(Absent, C, Error));
        TestTrue(TEXT("absent pack is the toy"), FMemory::Memcmp(C.pack_digest, Toy.pack_digest, 32) == 0);
    }
    UcConfig C;
    const FString Named = FString::Printf(TEXT("{%s,\"pack\":\"%s\"}"), *Body, *UCSim::Hex(World.pack_digest));
    TestTrue(FString::Printf(TEXT("world pack read (%s)"), *Error), UCSimCorpus::ConfigOfCase(Named, C, Error));
    TestTrue(TEXT("the named digest"), FMemory::Memcmp(C.pack_digest, World.pack_digest, 32) == 0);
    // Code review r7: the same digest with every other hex digit uppercased (as uc-conformance's case_pack test writes
    // it) names the same bytes.
    FString Mixed = UCSim::Hex(World.pack_digest);
    for (int32 I = 0; I < Mixed.Len(); I += 2) Mixed[I] = FChar::ToUpper(Mixed[I]);
    TestFalse(TEXT("mixed case differs"), Mixed.Equals(UCSim::Hex(World.pack_digest), ESearchCase::CaseSensitive));
    UcConfig M;
    TestTrue(FString::Printf(TEXT("mixed-case pack read (%s)"), *Error),
             UCSimCorpus::ConfigOfCase(FString::Printf(TEXT("{%s,\"pack\":\"%s\"}"), *Body, *Mixed), M, Error));
    TestTrue(TEXT("mixed case: the same digest"), FMemory::Memcmp(M.pack_digest, World.pack_digest, 32) == 0);
    for (const TCHAR* Bad : {TEXT("\"\""), TEXT("\"zz\""), TEXT("\"0123\""), TEXT("7"), TEXT("2e63")})
    {
        Error.Reset();
        const FString Json = FString::Printf(TEXT("{%s,\"pack\":%s}"), *Body, Bad);
        TestFalse(FString::Printf(TEXT("pack %s refused"), Bad), UCSimCorpus::ConfigOfCase(Json, C, Error));
        TestTrue(FString::Printf(TEXT("the error names the case and its pack (%s)"), *Error), Error.Contains(TEXT("case=probe")) && Error.Contains(TEXT("pack")));
    }
    // Code review r10: the key is spelled exactly, as Rust's Case (deny_unknown_fields) requires: "Pack" with the world
    // toy's digest is an unknown field, never the world toy.
    Error.Reset();
    const FString Capital = FString::Printf(TEXT("{%s,\"Pack\":\"%s\"}"), *Body, *UCSim::Hex(World.pack_digest));
    TestFalse(TEXT("\"Pack\" refused"), UCSimCorpus::ConfigOfCase(Capital, C, Error));
    TestTrue(FString::Printf(TEXT("the error names the field (%s)"), *Error), Error.Contains(TEXT("unknown field 'Pack'"), ESearchCase::CaseSensitive));
    // Code review r11: a repeated pack (null, then the world's) is refused, never the last value.
    Error.Reset();
    const FString Twice = FString::Printf(TEXT("{%s,\"pack\":null,\"pack\":\"%s\"}"), *Body, *UCSim::Hex(World.pack_digest));
    TestFalse(TEXT("a repeated pack refused"), UCSimCorpus::ConfigOfCase(Twice, C, Error));
    TestTrue(FString::Printf(TEXT("the error names the duplicate (%s)"), *Error), Error.Contains(TEXT("duplicate field 'pack'"), ESearchCase::CaseSensitive));
    return true;
}

/** Code review r11: the case reader's contract shared with the Rust runner. `case-parsing.json` (generated by
 *  uc-conformance's case_parsing test from serde's reading and the Rust replay) lists case texts with Rust's verdict;
 *  each is read and replayed here, and the verdicts must agree. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimCaseParsingTest, "UnrealCitizen.Sim.CaseParsing", Flags)
bool FUCSimCaseParsingTest::RunTest(const FString&)
{
    const int32 Before = UCSim::LiveSessions();
    FString Text;
    const FString Path = UCSimCorpus::DefaultDir() / TEXT("case-parsing.json");
    if (!TestTrue(FString::Printf(TEXT("read %s"), *Path), FFileHelper::LoadFileToString(Text, *Path))) return false;
    TArray<TSharedPtr<FJsonValue>> Entries;
    if (!TestTrue(TEXT("the contract is a JSON array"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Entries))) return false;
    int32 Accepted = 0;
    for (const TSharedPtr<FJsonValue>& V : Entries)
    {
        const TSharedPtr<FJsonObject> E = V->AsObject();
        const FString Why = E->GetStringField(TEXT("why"));
        const bool bAccept = E->GetBoolField(TEXT("accept"));
        FString Error;
        const bool bGot = UCSimCorpus::ReplayCaseJson(E->GetStringField(TEXT("input")), Error);
        TestEqual(FString::Printf(TEXT("%s (%s)"), *Why, *Error), bGot, bAccept);
        Accepted += bGot;
    }
    TestTrue(TEXT("the contract has inputs"), Entries.Num() > 60);
    AddInfo(FString::Printf(TEXT("UCSIM_CASE_PARSING inputs=%d accepted=%d"), Entries.Num(), Accepted));
    TestEqual(TEXT("sessions released"), UCSim::LiveSessions(), Before);
    return true;
}

/** WP-F5 §2.6: on the world toy, the published frames (the JSON the /sim snapshot carries) show the spinning body's
 *  quaternion words change between consecutive ticks, and the city's stay its stored words. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimSpinPublicationTest, "UnrealCitizen.Sim.SpinPublication", Flags)
bool FUCSimSpinPublicationTest::RunTest(const FString&)
{
    UcConfig Config;
    FString Error;
    if (!TestTrue(FString::Printf(TEXT("the world toy's config (%s)"), *Error), UCSimCorpus::WorldToyConfig(UCSimCorpus::DefaultDir(), Config, Error))) return false;
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> S = FUCSimSession::Create(Config, Code);
    if (!TestNotNull(FString::Printf(TEXT("uc_create (%s)"), UCSim::CodeName(Code)), S.Get())) return false;
    // Frame 3 is the spinning body, 4 the city on its pole (uc-pack's body fixture: world frame k is content frame k + 1).
    auto Words = [](const TArray<TSharedPtr<FJsonValue>>& Frames, int32 Id) {
        TArray<int32> Out;
        for (const TSharedPtr<FJsonValue>& V : Frames)
            if (const TSharedPtr<FJsonObject> F = V->AsObject(); F && int32(F->GetNumberField(TEXT("frame"))) == Id)
                for (const TSharedPtr<FJsonValue>& W : F->GetArrayField(TEXT("orientation"))) Out.Add(int32(W->AsNumber()));
        return Out;
    };
    TArray<TArray<int32>> Body;
    for (int32 Tick = 0; Tick <= 3; ++Tick)
    {
        if (Tick > 0) TestEqual(TEXT("step"), S->Step(1), uint32(UC_OK));
        FUCSimPublication P;
        TestEqual(TEXT("read"), S->Read(UCSim::FreshCursor(), P), uint32(UC_OK));
        TestEqual(TEXT("tick"), P.Header.tick, uint64(Tick));
        const TArray<TSharedPtr<FJsonValue>> Frames = UCSim::FramesJson(P.Frames);
        Body.Add(Words(Frames, 3));
        TestEqual(TEXT("the city keeps its stored words"), Words(Frames, 4), TArray<int32>({0, 0, 0, 1 << 30}));
        AddInfo(FString::Printf(TEXT("tick %d frame 3 orientation [%s]"), Tick, *FString::JoinBy(Body.Last(), TEXT(","), [](int32 W) { return FString::FromInt(W); })));
    }
    TestEqual(TEXT("q(0) is the epoch"), Body[0], TArray<int32>({0, 0, 0, 1 << 30}));
    for (int32 I = 1; I < Body.Num(); ++I) TestTrue(FString::Printf(TEXT("the body turns between ticks %d and %d"), I - 1, I), Body[I].Num() == 4 && Body[I] != Body[I - 1]);
    return true;
}

/** WP-F6 §8.1, §12 "ABI": the quantum route bundle through the game's session: the Golem 1 km from the station toward
 *  the planet, Spool and Target at tick 1, Engage at 391 (k_min); the published UcQuantum (and its JSON, which the /sim
 *  snapshot carries) shows Spooled and calibrated at 390, Transit with the leg's frame, destination and predicted
 *  arrival, and Cooldown after one QT_ARRIVED at 1,548 into the planet's frame. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimQuantumTest, "UnrealCitizen.Sim.Quantum", Flags)
bool FUCSimQuantumTest::RunTest(const FString&)
{
    UcConfig Config;
    FString Error;
    if (!TestTrue(FString::Printf(TEXT("the route bundle's config (%s)"), *Error), UCSimCorpus::RouteConfig(UCSimCorpus::DefaultDir(), Config, Error))) return false;
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> S = FUCSimSession::Create(Config, Code);
    if (!TestNotNull(FString::Printf(TEXT("uc_create (%s)"), UCSim::CodeName(Code)), S.Get())) return false;
    const int64 Pos[3] = {1000000, 0, 0};
    const int64 Still[3] = {0, 0, 0};
    auto Order = [](uint64 Seq, uint64 Target, uint32 Kind, uint32 Action, uint32 Destination) {
        UcCommand C = UCSim::Command(Kind, 1, Seq, Seq, Target);
        C.header.frame_epoch = 0;
        FMemory::Memzero(C.payload);
        if (Kind == UC_PILOT)
        {
            C.payload.pilot.actor = 7;
            C.payload.pilot.flight_epoch = 1;
        }
        else
        {
            C.payload.quantum.pilot = 7;
            C.payload.quantum.flight_epoch = 1;
            C.payload.quantum.action = Action;
            C.payload.quantum.destination = Destination;
        }
        return C;
    };
    TArray<UcCommand> Batch = {UCSim::Create(1, UC_KIND_SHIP, 5, 0, Pos, Still, 1, 1, 1), Order(2, 1, UC_PILOT, 0, 0),
                               Order(3, 1, UC_QUANTUM, UC_QT_SPOOL, 0), Order(4, 1, UC_QUANTUM, UC_QT_TARGET, 1)};
    TArray<UcAdmission> A;
    TestEqual(TEXT("submit"), FUCSimTestAccess::Submit(*S, Batch, A), uint32(UC_OK));
    for (const UcAdmission& Adm : A) TestEqual(TEXT("accepted"), Adm.code, uint32(UC_ACCEPTED));
    FUCSimPublication P;
    auto Quantum = [&]() -> UcQuantum {
        TestEqual(TEXT("read"), S->Read(UCSim::FreshCursor(), P), uint32(UC_OK));
        return P.Quantums.Num() == 1 ? P.Quantums[0] : UCSim::Record<UcQuantum>();
    };
    TestEqual(TEXT("step to 390"), S->Step(390), uint32(UC_OK));
    UcQuantum Q = Quantum();
    TestEqual(TEXT("Spooled"), Q.state, 2u);
    TestEqual(TEXT("spool ticks"), Q.spool_ticks, 318u);
    TestEqual(TEXT("calibrated and aligned"), Q.flags & 3u, 3u);
    TestEqual(TEXT("calibration_ppm"), Q.calibration_ppm, 1000000u);
    const UcCommand Engage = Order(5, 391, UC_QUANTUM, UC_QT_ENGAGE, 0);
    TestEqual(TEXT("engage"), FUCSimTestAccess::Submit(*S, TConstArrayView<UcCommand>(&Engage, 1), A), uint32(UC_OK));
    TestEqual(TEXT("step"), S->Step(1), uint32(UC_OK));
    Q = Quantum();
    TestEqual(TEXT("Transit"), Q.state, 3u);
    TestEqual(TEXT("the planet + 1"), Q.destination, 2u);
    TestEqual(TEXT("the star frame"), Q.route_frame, 2u);
    TestEqual(TEXT("departure"), Q.departure_tick, uint64(391));
    TestEqual(TEXT("predicted arrival"), Q.arrival_tick, uint64(1548));
    TestEqual(TEXT("length"), Q.length_mm, int64(1287993655000));
    const TArray<TSharedPtr<FJsonValue>> J = UCSim::QuantumJson(P.Quantums);
    TestEqual(TEXT("the snapshot's quantum array"), J.Num(), 1);
    if (J.Num() == 1) TestEqual(TEXT("JSON arrival_tick"), J[0]->AsObject()->GetStringField(TEXT("arrival_tick")), FString(TEXT("1548")));
    TestEqual(TEXT("step to 1548"), S->Step(1548 - 391), uint32(UC_OK));
    Q = Quantum();
    int32 Arrived = 0;
    for (const UcEvent& E : P.Events) Arrived += E.code == UC_QT_ARRIVED;
    TestEqual(TEXT("one QT_ARRIVED at 1,548"), Arrived, 1);
    TestEqual(TEXT("Cooldown"), Q.state, 4u);
    TestEqual(TEXT("cooldown end"), Q.cooldown_end, uint64(1548 + 864));
    const UcEntityView* Ship = P.Find(1);
    TestTrue(TEXT("in the planet's frame"), Ship && Ship->frame == 3);
    AddInfo(FString::Printf(TEXT("UCSIM_QUANTUM arrival tick=%llu frame=%u membership=%llu"), (unsigned long long)P.Header.tick, Ship ? Ship->frame : 0u,
                            (unsigned long long)(Ship ? Ship->membership_epoch : 0)));
    return true;
}

/** WP-F5 code review r3: a frame's u64 epoch reaches the /sim snapshot as decimal text, so adjacent epochs above 2^53
 *  (which a double merges) stay distinct. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimFramesJsonTest, "UnrealCitizen.Sim.FramesJson", Flags)
bool FUCSimFramesJsonTest::RunTest(const FString&)
{
    TArray<UcFrame> Frames;
    for (const uint64 Epoch : {uint64(1) << 53, (uint64(1) << 53) + 1, ~uint64(0)})
    {
        UcFrame& F = Frames.AddZeroed_GetRef();
        F.frame = 7;
        F.parent = 3;
        F.epoch = Epoch;
        F.orientation[3] = 1 << 30;
    }
    const TArray<TSharedPtr<FJsonValue>> J = UCSim::FramesJson(Frames);
    auto Epoch = [&](int32 I) { return J[I]->AsObject()->GetStringField(TEXT("epoch")); };
    TestEqual(TEXT("2^53"), Epoch(0), FString(TEXT("9007199254740992")));
    TestEqual(TEXT("2^53 + 1"), Epoch(1), FString(TEXT("9007199254740993")));
    TestEqual(TEXT("u64::MAX"), Epoch(2), FString(TEXT("18446744073709551615")));
    TestNotEqual(TEXT("adjacent epochs stay distinct"), Epoch(0), Epoch(1));
    TestEqual(TEXT("frame id"), int32(J[0]->AsObject()->GetNumberField(TEXT("frame"))), 7);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimIdTest, "UnrealCitizen.Sim.Ids", Flags)
bool FUCSimIdTest::RunTest(const FString&)
{
    // RPC ids travel as decimal strings: a JSON number would lose an id with the high bit set.
    const uint64 High = 0x8000000000000005ull;
    uint64 Back = 0;
    TestTrue(TEXT("parses"), UCSim::ParseId(UCSim::IdString(High), Back));
    TestEqual(TEXT("round trip"), Back, High);
    TestEqual(TEXT("decimal"), UCSim::IdString(High), FString(TEXT("9223372036854775813")));
    TestTrue(TEXT("max"), UCSim::ParseId(TEXT("18446744073709551615"), Back) && Back == MAX_uint64);
    TestFalse(TEXT("overflow refused"), UCSim::ParseId(TEXT("18446744073709551616"), Back));
    TestFalse(TEXT("not a number"), UCSim::ParseId(TEXT("1.5"), Back));
    TestNotEqual(TEXT("a double would lose it"), uint64(double(High) + 0.0) - High, uint64(0));
    // The route's parser (/sim/submit, /sim/wait): a high-bit id as a string arrives exactly; invalid ids are refused.
    auto Parse = [&](const TFunction<void(FJsonObject&)>& Fill, uint64& Out, FString& Error) {
        TSharedPtr<FJsonObject> B = MakeShared<FJsonObject>();
        Fill(*B);
        return UCSimGame::EntityId(B, TEXT("entity"), 1, Out, Error);
    };
    uint64 Id = 0;
    FString Error;
    TestTrue(TEXT("high-bit string"), Parse([&](FJsonObject& B) { B.SetStringField(TEXT("entity"), UCSim::IdString(High)); }, Id, Error));
    TestEqual(TEXT("high-bit id exact through the route parser"), Id, High);
    TestTrue(TEXT("absent: the default"), Parse([](FJsonObject&) {}, Id, Error) && Id == 1);
    TestTrue(TEXT("a small id as a string"), Parse([](FJsonObject& B) { B.SetStringField(TEXT("entity"), TEXT("2")); }, Id, Error) && Id == 2);
    TestFalse(TEXT("a number refused"), Parse([](FJsonObject& B) { B.SetNumberField(TEXT("entity"), 2); }, Id, Error));
    TestFalse(TEXT("null refused"), Parse([](FJsonObject& B) { B.SetField(TEXT("entity"), MakeShared<FJsonValueNull>()); }, Id, Error));
    // The raw body as the route receives it: the parser rounds this token to 1.0, which must not select body 1.
    {
        TSharedPtr<FJsonObject> Raw;
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(TEXT("{\"entity\": 1.00000000000000001}"));
        if (TestTrue(TEXT("raw body parses"), FJsonSerializer::Deserialize(Reader, Raw) && Raw.IsValid()))
            TestFalse(TEXT("a rounded fractional token refused"), UCSimGame::EntityId(Raw, TEXT("entity"), 1, Id, Error));
        const TSharedRef<TJsonReader<>> High2 = TJsonReaderFactory<>::Create(TEXT("{\"entity\": \"9223372036854775813\"}"));
        TestTrue(TEXT("raw high-bit string parses"), FJsonSerializer::Deserialize(High2, Raw) && UCSimGame::EntityId(Raw, TEXT("entity"), 1, Id, Error) && Id == High);
    }
    TestFalse(TEXT("a word refused"), Parse([](FJsonObject& B) { B.SetStringField(TEXT("entity"), TEXT("body")); }, Id, Error));
    TestFalse(TEXT("an overflowing string refused"), Parse([](FJsonObject& B) { B.SetStringField(TEXT("entity"), TEXT("18446744073709551616")); }, Id, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimPoseParserTest, "UnrealCitizen.Sim.PoseParser", Flags)
bool FUCSimPoseParserTest::RunTest(const FString&)
{
    // Review r4 #12: /sim/ship/create's pose is an external input: each coordinate an integer in its range (pos_mm: int64,
    // exact; orientation: int32), the fields arrays of numbers. A fraction, a value out of range or a field of another type
    // is refused with the reason, never truncated, wrapped or taken as omitted.
    // Review r5 #9: through the RPC server's own reader (SCRpcJson::Parse), so that the number tokens are the request's.
    auto Parse = [](const TCHAR* Json, FString& Error) {
        const TSharedPtr<FJsonObject> B = SCRpcJson::Parse(Json);
        Error.Reset();
        return UCCanon::FRpcPoseParser::Parse(B, Error);
    };
    FString Error;
    {
        const TOptional<UCCanon::FCallerPose> P = Parse(TEXT("{\"pos_mm\": [1, -2, 400000], \"orientation\": [0, 0, 0, 1073741824]}"), Error);
        if (TestTrue(TEXT("integers parse"), P.IsSet()))
        {
            TestEqual(TEXT("x"), P->PosMm()[0], int64(1));
            TestEqual(TEXT("y"), P->PosMm()[1], int64(-2));
            TestEqual(TEXT("w"), P->Orientation()[3], int32(1073741824));
        }
    }
    TestTrue(TEXT("absent fields: zeros (the identity)"), Parse(TEXT("{}"), Error).IsSet());
    {
        // 2^53 + 1 is not a double: sent as a decimal string it arrives exactly.
        const TOptional<UCCanon::FCallerPose> P = Parse(TEXT("{\"pos_mm\": [\"9007199254740993\", \"-9223372036854775808\", 0]}"), Error);
        TestTrue(FString::Printf(TEXT("exact 64-bit strings (%s)"), *Error), P.IsSet() && P->PosMm()[0] == 9007199254740993ll && P->PosMm()[1] == MIN_int64);
    }
    TestFalse(TEXT("a fraction refused"), Parse(TEXT("{\"pos_mm\": [1.5, 0, 0]}"), Error).IsSet());
    TestTrue(FString::Printf(TEXT("the reason names the field (%s)"), *Error), Error.Contains(TEXT("pos_mm")));
    {
        // Review r5 #9: the request's token decides: a number past 2^53 arrives exactly; a fraction that a double would round
        // to an integer is still a fraction.
        const TOptional<UCCanon::FCallerPose> P = Parse(TEXT("{\"pos_mm\": [9007199254740993, -9223372036854775808, 0]}"), Error);
        TestTrue(FString::Printf(TEXT("exact 64-bit number tokens (%s)"), *Error), P.IsSet() && P->PosMm()[0] == 9007199254740993ll && P->PosMm()[1] == MIN_int64);
    }
    TestFalse(TEXT("a fraction rounding to an integer refused (4503599627370496.5)"), Parse(TEXT("{\"pos_mm\": [4503599627370496.5, 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("a fraction below the double's precision refused (1.00000000000000001)"), Parse(TEXT("{\"pos_mm\": [1.00000000000000001, 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("a number past int64 refused"), Parse(TEXT("{\"pos_mm\": [9223372036854775808, 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("an exponent refused (1e3)"), Parse(TEXT("{\"pos_mm\": [1e3, 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("out of int64 refused"), Parse(TEXT("{\"pos_mm\": [1e30, 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("an overflowing string refused"), Parse(TEXT("{\"pos_mm\": [\"9223372036854775808\", 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("orientation out of int32 refused"), Parse(TEXT("{\"orientation\": [0, 0, 0, 2147483648]}"), Error).IsSet());
    TestFalse(TEXT("orientation fraction refused"), Parse(TEXT("{\"orientation\": [0, 0, 0.25, 1]}"), Error).IsSet());
    TestFalse(TEXT("pos_mm of another type refused, not taken as omitted"), Parse(TEXT("{\"pos_mm\": \"1,2,3\"}"), Error).IsSet());
    TestFalse(TEXT("orientation of another type refused"), Parse(TEXT("{\"orientation\": {\"w\": 1}}"), Error).IsSet());
    TestFalse(TEXT("an element of another type refused"), Parse(TEXT("{\"pos_mm\": [true, 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("a word refused"), Parse(TEXT("{\"pos_mm\": [\"x\", 0, 0]}"), Error).IsSet());
    TestFalse(TEXT("null refused"), Parse(TEXT("{\"pos_mm\": null}"), Error).IsSet());
    TestFalse(TEXT("two elements refused"), Parse(TEXT("{\"pos_mm\": [1, 2]}"), Error).IsSet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimRecoverTest, "UnrealCitizen.Sim.RecoverCreate", Flags)
bool FUCSimRecoverTest::RunTest(const FString&)
{
    // A create whose receipt a baseline skipped: decided from its lane's latest receipt, or the baseline when a later
    // request replaced it; a busy lookup decides nothing (asked again). The create targeted tick 7.
    UcReceipt Lane = UCSim::Record<UcReceipt>();
    UcEntityView Live = UCSim::Record<UcEntityView>();
    Live.entity = 2;
    Live.generation = 1;
    uint32 T = 0;
    uint64 Tick = 0;
    TestFalse(TEXT("busy: undecided"), UCSim::RecoverCreate(UC_BUSY, Lane, 1, 7, &Live, T, Tick));
    Lane.request_id = 1;
    Lane.code = UC_DENIED;
    Lane.tick = 7;
    TestTrue(TEXT("its own receipt"), UCSim::RecoverCreate(UC_OK, Lane, 1, 7, &Live, T, Tick));
    TestEqual(TEXT("a denied create stays denied (the baseline's id does not override it)"), T, uint32(UC_DENIED));
    TestEqual(TEXT("its own receipt's tick"), Tick, uint64(7));
    Lane.code = UC_APPLIED;
    TestTrue(TEXT("applied"), UCSim::RecoverCreate(UC_OK, Lane, 1, 7, nullptr, T, Tick) && T == UC_APPLIED);
    // A later request of the lane, executed at tick 12, replaced it: the create's tick is its own target, not 12.
    Lane.request_id = 2;
    Lane.tick = 12;
    TestTrue(TEXT("replaced, live at generation one"), UCSim::RecoverCreate(UC_OK, Lane, 1, 7, &Live, T, Tick) && T == UC_APPLIED);
    TestEqual(TEXT("the create's tick, not the later request's"), Tick, uint64(7));
    Live.generation = 2;
    TestTrue(TEXT("replaced, another incarnation"), UCSim::RecoverCreate(UC_OK, Lane, 1, 7, &Live, T, Tick) && T == UCSim::OutcomeUnknown && Tick == 0);
    TestTrue(TEXT("replaced, absent"), UCSim::RecoverCreate(UC_OK, Lane, 1, 7, nullptr, T, Tick) && T == UCSim::OutcomeUnknown);
    TestTrue(TEXT("no receipt on the lane"), UCSim::RecoverCreate(UC_NO_DATA, Lane, 1, 7, &Live, T, Tick) && T == UCSim::OutcomeUnknown);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimInterpTest, "UnrealCitizen.Sim.Interpolation", Flags)
bool FUCSimInterpTest::RunTest(const FString&)
{
    TArray<FUCSimSample> H;
    double X[2], T = 0;
    TestFalse(TEXT("nothing to show"), UCSimInterp::At(H, 0, X, T));
    for (uint64 Tick = 1; Tick <= 3; ++Tick)
    {
        FUCSimSample S;
        S.Tick = Tick;
        S.PublishedNs = Tick * 1000;
        S.XMm[0] = int64(Tick) * 10;
        S.XMm[1] = -int64(Tick) * 10;
        H.Add(S);
    }
    TestTrue(TEXT("between"), UCSimInterp::At(H, 1500, X, T));
    TestEqual(TEXT("halfway body 1"), X[0], 15.0);
    TestEqual(TEXT("halfway body 2"), X[1], -15.0);
    TestEqual(TEXT("fractional tick"), T, 1.5);
    UCSimInterp::At(H, 100, X, T);
    TestEqual(TEXT("before the oldest: the oldest"), X[0], 10.0);
    UCSimInterp::At(H, 9000, X, T);
    TestEqual(TEXT("after the newest: held, no extrapolation"), X[0], 30.0);
    UCSimInterp::At(H, 2000, X, T);
    TestEqual(TEXT("on a publication"), X[0], 20.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimScheduleTest, "UnrealCitizen.Sim.Session.Schedule", Flags)
bool FUCSimScheduleTest::RunTest(const FString&)
{
    // The scheduler's own timeline: the next tick follows the sealed one, its deadline lies on the reported origin, and
    // a command for it is admitted and applied at that tick.
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> S = FUCSimSession::Create(UC_LIVE, Code);
    if (!TestNotNull(TEXT("live session"), S.Get())) return false;
    WaitTicks(*S, 6);
    UcSchedule Sch;
    TestEqual(TEXT("schedule"), S->Schedule(Sch), uint32(UC_OK));
    TestEqual(TEXT("next after sealed"), Sch.next_tick, Sch.sealed_tick + 1);
    TestEqual(TEXT("interval"), Sch.interval_ns, UCSim::TickNanos);
    TestEqual(TEXT("deadline on the timeline"), Sch.next_deadline_ns, Sch.origin_ns + (Sch.next_tick - Sch.origin_tick) * Sch.interval_ns);
    TestEqual(TEXT("no debt discarded"), Sch.debt_resets, uint64(0));
    const uint64 Target = Sch.next_deadline_ns > S->NowNs() + 1500000 ? Sch.next_tick : Sch.next_tick + 1;
    const UcCommand Cmd = UCSim::Command(UC_THRUST, 1, 1, 1, Target, 3, S->NowNs());
    TArray<UcAdmission> A;
    TestEqual(TEXT("submit"), FUCSimTestAccess::Submit(*S, TConstArrayView<UcCommand>(&Cmd, 1), A), uint32(UC_OK));
    TestEqual(TEXT("admitted for the reported tick"), A[0].code, uint32(UC_ACCEPTED));
    uint32 Code2 = 0;
    TUniquePtr<FUCSimSession> Off = FUCSimSession::Create(UC_OFFLINE, Code2);
    UcSchedule O;
    TestEqual(TEXT("offline schedule"), Off->Schedule(O), uint32(UC_OK));
    TestEqual(TEXT("offline: no deadline"), O.next_deadline_ns, uint64(0));
    TestEqual(TEXT("offline: next tick"), O.next_tick, uint64(1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimRequestRetentionTest, "UnrealCitizen.Sim.RequestRetention", Flags)
bool FUCSimRequestRetentionTest::RunTest(const FString&)
{
    // One bounded policy for every submission path: the oldest resolved go first; unresolved ones are kept, and a full
    // history of them refuses the next.
    FUCSimRequests R(8);
    for (uint64 I = 1; I <= 40; ++I)
    {
        FUCSimRequest* Q = R.Add({1, I});
        if (!TestNotNull(FString::Printf(TEXT("room for resolved history %llu"), (unsigned long long)I), Q)) return false;
        Q->Admission = UC_ACCEPTED;
        Q->Terminals = 1; // resolved
        TestTrue(TEXT("bounded"), R.Num() <= 8);
    }
    TestNotNull(TEXT("the newest kept"), R.Find({1, 40}));
    TestNull(TEXT("the oldest evicted"), R.Find({1, 1}));
    // Unresolved requests are never evicted.
    FUCSimRequests U(4);
    for (uint64 I = 1; I <= 4; ++I) U.Add({2, I})->Admission = UC_ACCEPTED;
    TestFalse(TEXT("full of unresolved: no room"), U.MakeRoom());
    TestNull(TEXT("refused"), U.Add({2, 5}));
    for (uint64 I = 1; I <= 4; ++I) TestNotNull(TEXT("unresolved kept"), U.Find({2, I}));
    U.Find({2, 2})->Terminals = 1; // one resolves
    FUCSimRequest* Next = U.Add({2, 5});
    TestNotNull(TEXT("room once one resolved"), Next);
    TestNull(TEXT("the resolved one made room"), U.Find({2, 2}));
    TestNotNull(TEXT("the older unresolved kept"), U.Find({2, 1}));
    // A request that was not admitted is resolved too.
    FUCSimRequests N(1);
    N.Add({1, 1})->Admission = UC_LATE;
    TestNotNull(TEXT("an unadmitted request makes room"), N.Add({1, 2}));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimOrderedSubmitTest, "UnrealCitizen.Sim.Session.OrderedSubmit", Flags)
bool FUCSimOrderedSubmitTest::RunTest(const FString&)
{
    // A batch with an older late command and a newer admissible one for the same actor. Submitted as one batch, the newer
    // command raises the actor's watermark and the older one's retry is a duplicate. Submitted in order, the late one is
    // retargeted and admitted first.
    auto Batch = [] {
        return TArray<UcCommand>{UCSim::Command(UC_THRUST, 1, 1, 1, 1, 5), UCSim::Command(UC_THRUST, 1, 2, 2, 10, 6)};
    };
    uint32 Code = 0;
    TUniquePtr<FUCSimSession> Control = FUCSimSession::Create(UC_OFFLINE, Code);
    TUniquePtr<FUCSimSession> S = FUCSimSession::Create(UC_OFFLINE, Code);
    if (!TestNotNull(TEXT("sessions"), Control.Get()) || !TestNotNull(TEXT("sessions"), S.Get())) return false;
    TestEqual(TEXT("seal three ticks"), Control->Step(3), uint32(UC_OK));
    TestEqual(TEXT("seal three ticks"), S->Step(3), uint32(UC_OK));
    TArray<UcCommand> C = Batch();
    TArray<UcAdmission> A;
    TestEqual(TEXT("control batch"), FUCSimTestAccess::Submit(*Control, C, A), uint32(UC_OK));
    TestEqual(TEXT("control: the older is late"), A[0].code, uint32(UC_LATE));
    TestEqual(TEXT("control: the newer is admitted"), A[1].code, uint32(UC_ACCEPTED));
    C[0].header.target_tick = 4;
    TestEqual(TEXT("control retry"), FUCSimTestAccess::Submit(*Control, TConstArrayView<UcCommand>(&C[0], 1), A), uint32(UC_OK));
    TestEqual(TEXT("control: the retry is now a duplicate"), A[0].code, uint32(UC_DUPLICATE));
    TArray<UcCommand> D = Batch();
    uint32 Rc = 0;
    int32 Retargeted = 0;
    const int32 Done = FUCSimTestAccess::SubmitInOrder(*S, D, A, [&S] {
        UcSchedule Sch;
        return S->Schedule(Sch) == UC_OK ? Sch.next_tick : 0;
    }, Rc, Retargeted);
    TestEqual(TEXT("both submitted"), Done, 2);
    TestEqual(TEXT("call code"), Rc, uint32(UC_OK));
    TestEqual(TEXT("one retarget"), Retargeted, 1);
    TestEqual(TEXT("the older admitted"), A[0].code, uint32(UC_ACCEPTED));
    TestEqual(TEXT("at the next tick"), D[0].header.target_tick, uint64(4));
    TestEqual(TEXT("the newer admitted after it"), A[1].code, uint32(UC_ACCEPTED));
    // Both apply: the older at tick 4, the newer at tick 10.
    TestEqual(TEXT("step"), S->Step(7), uint32(UC_OK));
    UcStatus St;
    TestEqual(TEXT("status"), S->Status(St), uint32(UC_OK));
    TestEqual(TEXT("nothing pending"), St.pending, uint32(0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimRequestReserveTest, "UnrealCitizen.Sim.RequestReserve", Flags)
bool FUCSimRequestReserveTest::RunTest(const FString&)
{
    // Room for a whole queued batch: resolved requests are evicted for it, unresolved ones limit it.
    FUCSimRequests R(8);
    for (uint64 I = 1; I <= 5; ++I) R.Add({1, I})->Admission = UC_ACCEPTED; // unresolved
    TestTrue(TEXT("three more fit"), R.MakeRoom(3));
    TestFalse(TEXT("four do not"), R.MakeRoom(4));
    R.Find({1, 1})->Terminals = 1;
    R.Find({1, 2})->Terminals = 1;
    TestTrue(TEXT("five fit once two resolved"), R.MakeRoom(5));
    TestEqual(TEXT("the two resolved evicted for them"), R.Num(), 3);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimRequestPinnedTest, "UnrealCitizen.Sim.RequestPinned", Flags)
bool FUCSimRequestPinnedTest::RunTest(const FString&)
{
    // A resolved request a waiter holds is not evicted at capacity; the next oldest resolved one goes instead.
    FUCSimRequests R(3);
    for (uint64 I = 1; I <= 3; ++I)
    {
        FUCSimRequest* Q = R.Add({1, I});
        Q->Admission = UC_ACCEPTED;
        Q->Terminals = 1;
    }
    R.Find({1, 1})->Waiters = 1;
    TestNotNull(TEXT("room for a fourth"), R.Add({1, 4}));
    TestNotNull(TEXT("the pinned oldest kept"), R.Find({1, 1}));
    TestNull(TEXT("the next oldest evicted"), R.Find({1, 2}));
    FUCSimRequests One(1);
    One.Add({1, 1})->Terminals = 1;
    One.Find({1, 1})->Waiters = 1;
    TestFalse(TEXT("a pinned record is never evicted"), One.MakeRoom());
    One.Find({1, 1})->Waiters = 0;
    TestTrue(TEXT("released, it can go"), One.MakeRoom());
    return true;
}
#if PLATFORM_CPU_X86_FAMILY
namespace
{
constexpr unsigned int HostileMxcsr = UC_MXCSR_DEFAULT | (1u << 15) | (1u << 6); // FTZ | DAZ
/** Run one call with this thread's MXCSR at Mode, then put back the test framework's value at once: only the call itself
 *  (and the lambda around it) runs in Mode. OutAfter: MXCSR as the call left it. */
template <typename TCall> uint32 UnderMxcsr(unsigned int Mode, unsigned int& OutAfter, TCall&& Call)
{
    const unsigned int Saved = _mm_getcsr();
    _mm_setcsr(Mode);
    const uint32 Rc = Call();
    OutAfter = _mm_getcsr();
    _mm_setcsr(Saved);
    return Rc;
}
/** A raw session handle the test owns: stopped and destroyed through the call scope when the test leaves, an early return
 *  after a failed check included (review r4). */
struct FOwnedSession
{
    const UcApi* A = nullptr;
    UcSession* S = nullptr;
    FOwnedSession() = default;
    FOwnedSession(const FOwnedSession&) = delete;
    FOwnedSession& operator=(const FOwnedSession&) = delete;
    ~FOwnedSession()
    {
        if (!S) return;
        UCSim::Call(A->stop, S);
        UCSim::Call(A->destroy, S);
    }
};
} // namespace

// docs/04-persistent-universe.md section 3, "The floating-point mode": the game's call scope at the real boundary. With
// FTZ | DAZ set on this thread, calls through UCSim::Call succeed, publish the state a default-mode caller gets, and
// leave the caller's MXCSR exactly as it was; a raw call, without the scope, is refused UC_BAD_FP_MODE and changes nothing,
// but for the bootstrap (exempt, it announces UC_CAP_FP_MODE); raised exception flags alone are no reason to refuse. The
// framework's own MXCSR, whatever it is, is left as the test found it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimFpModeTest, "UnrealCitizen.Sim.FpMode", Flags)
bool FUCSimFpModeTest::RunTest(const FString&)
{
    // Whatever mode the framework runs this test in, the test leaves it exactly so (UnderMxcsr and the call scope restore
    // what they found).
    const unsigned int Framework = _mm_getcsr();
    const UcApi* A = UCSim::Api();
    if (!TestNotNull(TEXT("ABI v3 negotiated"), A)) return false;
    const UcConfig Config = UCSim::ToyConfig(UC_OFFLINE);
    const TArray<UcCommand> Toy = UCSim::ToyContent(1);
    TArray<UcAdmission> Admissions;
    Admissions.SetNumZeroed(Toy.Num());
    // Every call of one run under Mode, through the scope: create, the toy content, 30 steps, the header's state hash. It
    // stops at the first unexpected code; a created session belongs to Out from the create on.
    auto Run = [&](unsigned int Mode, FOwnedSession& Out, UcPublication& OutHeader) {
        unsigned int After = 0;
        auto Scoped = [&](const TCHAR* What, uint32 Expected, auto&& Call) {
            const bool bCode = TestEqual(FString::Printf(TEXT("%s under 0x%x"), What, Mode), UnderMxcsr(Mode, After, Call), Expected);
            const bool bMode = TestEqual(FString::Printf(TEXT("%s: the caller's MXCSR after 0x%x"), What, Mode), After, Mode);
            return bCode && bMode;
        };
        UcBuffers Empty = UCSim::Record<UcBuffers>();
        Empty.frame_stride = sizeof(UcFrame);
        Empty.entity_stride = sizeof(UcEntityView);
        Empty.receipt_stride = sizeof(UcReceipt);
        Empty.event_stride = sizeof(UcEvent);
        Empty.tombstone_stride = sizeof(UcTombstone);
        Empty.motion_stride = sizeof(UcMotion);
        Empty.actuation_stride = sizeof(UcActuation);
        Empty.quantum_stride = sizeof(UcQuantum);
        Empty.walker_stride = sizeof(UcWalker);
        Empty.lift_stride = sizeof(UcLiftState);
        Empty.aperture_stride = sizeof(UcAperture);
        const UcCursor Fresh = UCSim::FreshCursor();
        OutHeader = UCSim::Record<UcPublication>();
        Out.A = A;
        UcSession* Handle = nullptr;
        const bool bCreated = Scoped(TEXT("create"), UC_OK, [&] { return UCSim::Call(A->create, &Config, &Handle); });
        Out.S = Handle;
        return bCreated && Handle &&
               Scoped(TEXT("submit"), UC_OK, [&] { return UCSim::Call(A->submit, Handle, Toy.GetData(), uint32(Toy.Num()), Admissions.GetData()); }) &&
               Scoped(TEXT("step"), UC_OK, [&] { return UCSim::Call(A->step, Handle, 30u); }) &&
               Scoped(TEXT("read"), UC_TOO_SMALL, [&] { return UCSim::Call(A->read, Handle, &Fresh, &Empty, &OutHeader); });
    };
    FOwnedSession Reference, Hostile;
    UcPublication ReferenceHeader, HostileHeader;
    if (!Run(UC_MXCSR_DEFAULT, Reference, ReferenceHeader) || !Run(HostileMxcsr, Hostile, HostileHeader)) return false;
    TestEqual(TEXT("tick"), HostileHeader.tick, uint64(30));
    TestEqual(TEXT("the default mode's state hash under FTZ | DAZ"), UCSim::Hex(HostileHeader.state_hash), UCSim::Hex(ReferenceHeader.state_hash));

    // A raw call (no scope) under FTZ | DAZ: refused, MXCSR untouched, the session as it was.
    // The size query first, then a buffer of that size; an empty array when either call fails.
    auto Checkpoint = [&](UcSession* S) {
        uint32 Required = 0;
        TArray<uint8> Bytes;
        if (!TestEqual(TEXT("checkpoint size"), UCSim::Call(A->checkpoint, S, nullptr, 0u, &Required), uint32(UC_TOO_SMALL))) return Bytes;
        Bytes.SetNumZeroed(int32(Required));
        if (!TestEqual(TEXT("checkpoint"), UCSim::Call(A->checkpoint, S, Bytes.GetData(), uint32(Bytes.Num()), &Required), uint32(UC_OK))) Bytes.Reset();
        return Bytes;
    };
    const TArray<uint8> Before = Checkpoint(Hostile.S);
    unsigned int After = 0;
    TestEqual(TEXT("a raw step under FTZ | DAZ refused"), UnderMxcsr(HostileMxcsr, After, [&] { return A->step(Hostile.S, 1); }), uint32(UC_BAD_FP_MODE));
    TestEqual(TEXT("the library never writes MXCSR"), After, HostileMxcsr);
    UcStatus Raw = UCSim::Record<UcStatus>();
    TestEqual(TEXT("a raw status under FTZ | DAZ refused"), UnderMxcsr(HostileMxcsr, After, [&] { return A->status(Hostile.S, &Raw); }), uint32(UC_BAD_FP_MODE));
    TestEqual(TEXT("no status written"), Raw.tick, uint64(0));
    // The bootstrap is exempt: a raw negotiation under FTZ | DAZ succeeds and announces the check.
    UcApi Negotiated;
    FMemory::Memzero(Negotiated);
    if (TestEqual(TEXT("a raw uc_get_api under FTZ | DAZ served"),
                  UnderMxcsr(HostileMxcsr, After, [&] { return uc_get_api(uint32(UC_ABI_VERSION), uint32(sizeof(UcApi)), &Negotiated); }), uint32(UC_OK)))
        TestTrue(TEXT("UC_CAP_FP_MODE announced"), (Negotiated.capabilities & UC_CAP_FP_MODE) != 0);
    TestTrue(TEXT("a checkpoint before"), Before.Num() > 0);
    TestTrue(TEXT("the session unchanged"), Checkpoint(Hostile.S) == Before);
    UcStatus St = UCSim::Record<UcStatus>();
    TestEqual(TEXT("status"), UCSim::Call(A->status, Hostile.S, &St), uint32(UC_OK));
    TestEqual(TEXT("still at tick 30"), St.tick, uint64(30));
    TestEqual(TEXT("not terminal"), St.terminal_error, uint32(UC_OK));
    // Raised exception flags are status, not mode: a raw call with every flag set is served.
    const unsigned int Flagged = UC_MXCSR_DEFAULT | UC_MXCSR_FLAGS;
    TestEqual(TEXT("a raw step with every exception flag raised"), UnderMxcsr(Flagged, After, [&] { return A->step(Hostile.S, 1); }), uint32(UC_OK));
    for (FOwnedSession* Owned : {&Reference, &Hostile})
    {
        TestEqual(TEXT("stop"), UCSim::Call(A->stop, Owned->S), uint32(UC_OK));
        TestEqual(TEXT("destroy"), UCSim::Call(A->destroy, Owned->S), uint32(UC_OK));
        Owned->S = nullptr;
    }
    TestEqual(TEXT("the test framework's MXCSR as it entered"), _mm_getcsr(), Framework);
    return true;
}

// WP-F8 §10 PR 2, "the floating-point mode" (Astra r3 of PR #107, finding 17): walking through the game's call scope. On the
// walk bundle, every call of one run made with this thread's MXCSR at Mode — a ship created, a walker created 300 mm above
// its deck (the cast and the landing), its lift called, a door opened, a walk, 60 ticks stepped, a full read, a checkpoint,
// a fresh session restored from it and both stepped one tick — each leaves the caller's MXCSR exactly Mode; under FTZ | DAZ
// the publication (the header's hash and counts, every entity, walker, lift and aperture row) and the checkpoint equal
// the default mode's, and the restored tick equals the uninterrupted one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimFpModeWalkingTest, "UnrealCitizen.Sim.FpModeWalking", Flags)
bool FUCSimFpModeWalkingTest::RunTest(const FString&)
{
    const unsigned int Framework = _mm_getcsr();
    const UcApi* A = UCSim::Api();
    if (!TestNotNull(TEXT("ABI v3 negotiated"), A)) return false;
    UcConfig Config;
    FString Error;
    if (!TestTrue(FString::Printf(TEXT("the walk bundle's config (%s)"), *Error), UCSimCorpus::WalkConfig(UCSimCorpus::DefaultDir(), Config, Error))) return false;
    auto Cmd = [](uint32 Kind, uint64 Lane, uint64 Generation, uint64 Seq, uint64 Target) {
        UcCommand C;
        FMemory::Memzero(C);
        C.header.size = sizeof(UcCommand);
        C.header.version = UC_ABI_VERSION;
        C.header.kind = Kind;
        C.header.entity = Lane;
        C.header.generation = Generation;
        C.header.authority_epoch = 1;
        C.header.source_seq = Seq;
        C.header.request_id = Seq;
        C.header.target_tick = Target;
        return C;
    };
    struct FRun
    {
        FOwnedSession Session;
        UcPublication Header;
        TArray<UcEntityView> Entities;
        TArray<UcWalker> Walkers;
        TArray<UcLiftState> Lifts;
        TArray<UcAperture> Apertures;
        TArray<uint8> Checkpoint;
        uint8 NextHash[32] = {};
        uint8 RestoredHash[32] = {};
    };
    auto Run = [&](unsigned int Mode, FRun& Out) {
        unsigned int After = 0;
        auto Scoped = [&](const TCHAR* What, uint32 Expected, auto&& Call) {
            const bool bCode = TestEqual(FString::Printf(TEXT("%s under 0x%x"), What, Mode), UnderMxcsr(Mode, After, Call), Expected);
            const bool bMode = TestEqual(FString::Printf(TEXT("%s: the caller's MXCSR after 0x%x"), What, Mode), After, Mode);
            return bCode && bMode;
        };
        UcAdmission Adm;
        FMemory::Memzero(Adm);
        auto Submit = [&](const TCHAR* What, UcCommand C) {
            return Scoped(What, UC_OK, [&] { return UCSim::Call(A->submit, Out.Session.S, &C, 1u, &Adm); }) && TestEqual(FString::Printf(TEXT("%s admitted"), What), Adm.code, uint32(UC_ACCEPTED));
        };
        Out.Session.A = A;
        UcSession* Handle = nullptr;
        if (!Scoped(TEXT("create"), UC_OK, [&] { return UCSim::Call(A->create, &Config, &Handle); }) || !Handle) return false;
        Out.Session.S = Handle;
        const int64 Still[3] = {0, 0, 0};
        if (!Submit(TEXT("the ship"), UCSim::Create(40, UC_KIND_SHIP, 1, 0, {0, 0, 10000}, Still, 1, 1, 1))) return false;
        if (!Scoped(TEXT("step 2"), UC_OK, [&] { return UCSim::Call(A->step, Handle, 2u); })) return false;
        // The ship's frame is the first after the content frames (the hangar is 1).
        if (!Submit(TEXT("the walker"), UCSim::Create(7, UC_KIND_WALKER, 2, 0, {3000, 0, 300}, Still, 1, 1, 3))) return false;
        UcCommand Call = Cmd(UC_LIFT_CALL, 40, 1, 2, 5);
        Call.payload.raw[0] = 7;
        UcCommand Door = Cmd(UC_DOOR_ORDER, 40, 1, 3, 6);
        Door.payload.raw[0] = 7;
        Door.payload.raw[1] = 1 | (uint64(UC_DOOR_OPEN) << 32);
        UcCommand Walk = Cmd(UC_WALK, 7, 1, 2, 20);
        Walk.header.frame = 2;
        Walk.header.frame_epoch = 1;
        Walk.payload.raw[0] = 1;
        Walk.payload.raw[4] = 30;
        if (!Submit(TEXT("the lift call"), Call) || !Submit(TEXT("the door order"), Door) || !Submit(TEXT("the walk"), Walk)) return false;
        if (!Scoped(TEXT("step 60"), UC_OK, [&] { return UCSim::Call(A->step, Handle, 60u); })) return false;
        // A full read: generous buffers, the five F8 arrays among them.
        Out.Entities.SetNumZeroed(64);
        Out.Walkers.SetNumZeroed(16);
        Out.Lifts.SetNumZeroed(16);
        Out.Apertures.SetNumZeroed(64);
        TArray<UcFrame> Frames;
        Frames.SetNumZeroed(64);
        TArray<UcReceipt> Receipts;
        Receipts.SetNumZeroed(256);
        TArray<UcEvent> Events;
        Events.SetNumZeroed(1024);
        TArray<UcTombstone> Tombstones;
        Tombstones.SetNumZeroed(64);
        TArray<UcMotion> Motions;
        Motions.SetNumZeroed(64);
        TArray<UcActuation> Actuations;
        Actuations.SetNumZeroed(64);
        TArray<UcQuantum> Quantums;
        Quantums.SetNumZeroed(16);
        UcBuffers B = UCSim::Record<UcBuffers>();
        auto Set = [](auto*& Ptr, uint32& Cap, uint32& Stride, auto& Arr) {
            Ptr = Arr.GetData();
            Cap = uint32(Arr.Num());
            Stride = sizeof(*Arr.GetData());
        };
        Set(B.frames, B.frame_capacity, B.frame_stride, Frames);
        Set(B.entities, B.entity_capacity, B.entity_stride, Out.Entities);
        Set(B.receipts, B.receipt_capacity, B.receipt_stride, Receipts);
        Set(B.events, B.event_capacity, B.event_stride, Events);
        Set(B.tombstones, B.tombstone_capacity, B.tombstone_stride, Tombstones);
        Set(B.motions, B.motion_capacity, B.motion_stride, Motions);
        Set(B.actuations, B.actuation_capacity, B.actuation_stride, Actuations);
        Set(B.quantums, B.quantum_capacity, B.quantum_stride, Quantums);
        Set(B.walkers, B.walker_capacity, B.walker_stride, Out.Walkers);
        Set(B.lifts, B.lift_capacity, B.lift_stride, Out.Lifts);
        Set(B.apertures, B.aperture_capacity, B.aperture_stride, Out.Apertures);
        const UcCursor Fresh = UCSim::FreshCursor();
        Out.Header = UCSim::Record<UcPublication>();
        if (!Scoped(TEXT("read"), UC_OK, [&] { return UCSim::Call(A->read, Handle, &Fresh, &B, &Out.Header); })) return false;
        Out.Entities.SetNum(Out.Header.entity_count);
        Out.Walkers.SetNum(Out.Header.walker_count);
        Out.Lifts.SetNum(Out.Header.lift_count);
        Out.Apertures.SetNum(Out.Header.aperture_count);
        uint32 Required = 0;
        if (!Scoped(TEXT("checkpoint size"), UC_TOO_SMALL, [&] { return UCSim::Call(A->checkpoint, Handle, nullptr, 0u, &Required); })) return false;
        Out.Checkpoint.SetNumZeroed(int32(Required));
        if (!Scoped(TEXT("checkpoint"), UC_OK, [&] { return UCSim::Call(A->checkpoint, Handle, Out.Checkpoint.GetData(), uint32(Out.Checkpoint.Num()), &Required); }))
            return false;
        // The restored tick: a fresh session restored from the checkpoint, both stepped once.
        FOwnedSession Twin;
        Twin.A = A;
        UcSession* TwinHandle = nullptr;
        if (!Scoped(TEXT("create the twin"), UC_OK, [&] { return UCSim::Call(A->create, &Config, &TwinHandle); }) || !TwinHandle) return false;
        Twin.S = TwinHandle;
        if (!Scoped(TEXT("restore"), UC_OK, [&] { return UCSim::Call(A->restore, TwinHandle, Out.Checkpoint.GetData(), uint32(Out.Checkpoint.Num())); })) return false;
        UcStatus St = UCSim::Record<UcStatus>();
        for (UcSession* S : {Handle, TwinHandle})
        {
            if (!Scoped(TEXT("step 1"), UC_OK, [&] { return UCSim::Call(A->step, S, 1u); })) return false;
            UcPublication H = UCSim::Record<UcPublication>();
            UcBuffers None = UCSim::Record<UcBuffers>();
            None.frame_stride = sizeof(UcFrame);
            None.entity_stride = sizeof(UcEntityView);
            None.receipt_stride = sizeof(UcReceipt);
            None.event_stride = sizeof(UcEvent);
            None.tombstone_stride = sizeof(UcTombstone);
            None.motion_stride = sizeof(UcMotion);
            None.actuation_stride = sizeof(UcActuation);
            None.quantum_stride = sizeof(UcQuantum);
            None.walker_stride = sizeof(UcWalker);
            None.lift_stride = sizeof(UcLiftState);
            None.aperture_stride = sizeof(UcAperture);
            if (!Scoped(TEXT("read the hash"), UC_TOO_SMALL, [&] { return UCSim::Call(A->read, S, &Fresh, &None, &H); })) return false;
            FMemory::Memcpy(S == Handle ? Out.NextHash : Out.RestoredHash, H.state_hash, 32);
        }
        return Scoped(TEXT("status"), UC_OK, [&] { return UCSim::Call(A->status, Handle, &St); });
    };
    FRun Reference, Hostile;
    if (!Run(UC_MXCSR_DEFAULT, Reference) || !Run(HostileMxcsr, Hostile)) return false;
    TestEqual(TEXT("one walker published"), Reference.Walkers.Num(), 1);
    AddInfo(FString::Printf(TEXT("published: %d entities, %d walkers, %d lifts, %d apertures"), Reference.Entities.Num(), Reference.Walkers.Num(),
                            Reference.Lifts.Num(), Reference.Apertures.Num()));
    TestTrue(TEXT("the lift and the door published their rows"), Reference.Lifts.Num() == 1 && Reference.Apertures.Num() >= 1);
    TestEqual(TEXT("the state hash under FTZ | DAZ"), UCSim::Hex(Hostile.Header.state_hash), UCSim::Hex(Reference.Header.state_hash));
    TestEqual(TEXT("the tick"), Hostile.Header.tick, Reference.Header.tick);
    auto Same = [&](const TCHAR* What, const auto& X, const auto& Y) {
        TestTrue(FString::Printf(TEXT("%s equal under FTZ | DAZ"), What),
                 X.Num() == Y.Num() && FMemory::Memcmp(X.GetData(), Y.GetData(), X.Num() * sizeof(*X.GetData())) == 0);
    };
    Same(TEXT("the entity rows"), Hostile.Entities, Reference.Entities);
    Same(TEXT("the walker rows"), Hostile.Walkers, Reference.Walkers);
    Same(TEXT("the lift rows"), Hostile.Lifts, Reference.Lifts);
    Same(TEXT("the aperture rows"), Hostile.Apertures, Reference.Apertures);
    Same(TEXT("the checkpoint"), Hostile.Checkpoint, Reference.Checkpoint);
    for (FRun* R : {&Reference, &Hostile})
        TestEqual(TEXT("the restored tick equals the uninterrupted one"), UCSim::Hex(R->RestoredHash), UCSim::Hex(R->NextHash));
    TestEqual(TEXT("the next tick's hash under FTZ | DAZ"), UCSim::Hex(Hostile.NextHash), UCSim::Hex(Reference.NextHash));
    TestEqual(TEXT("the test framework's MXCSR as it entered"), _mm_getcsr(), Framework);
    return true;
}

// Review r3 (Astra, P1): the bootstrap is exempt from the mode check, so it must not compute anything a mode can change
// and cache it for the process. A second, cold instance of the library (a copy loaded beside the game's: its own
// statics) is negotiated first under round-down; its toy configuration must carry the canonical pack digest (the game's
// table, negotiated in the default mode), and a default-mode create with that digest must succeed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimColdBootstrapTest, "UnrealCitizen.Sim.FpModeColdBootstrap", Flags)
bool FUCSimColdBootstrapTest::RunTest(const FString&)
{
    const unsigned int Framework = _mm_getcsr();
    const UcApi* A = UCSim::Api();
    if (!TestNotNull(TEXT("ABI v3 negotiated"), A)) return false;
    constexpr unsigned int RoundDownMxcsr = UC_MXCSR_DEFAULT | (1u << 13);
    const FString Source = UCSim::LibraryDir() / TEXT("ucsim.dll");
    const FString Copy = FPaths::ConvertRelativePathToFull(
        FPaths::ProjectSavedDir() / TEXT("UCSimCold") / FString::Printf(TEXT("ucsim-cold-%u.dll"), FPlatformProcess::GetCurrentProcessId()));
    if (!TestEqual(TEXT("the library copied"), IFileManager::Get().Copy(*Copy, *Source), uint32(COPY_OK))) return false;
    void* Dll = FPlatformProcess::GetDllHandle(*Copy);
    if (TestNotNull(TEXT("a second, cold instance loaded"), Dll))
    {
        using FGetApi = uint32 (*)(uint32, uint32, UcApi*);
        const FGetApi GetApi = reinterpret_cast<FGetApi>(FPlatformProcess::GetDllExport(Dll, TEXT("uc_get_api")));
        if (TestNotNull(TEXT("uc_get_api exported"), reinterpret_cast<void*>(GetApi)))
        {
            UcApi Cold;
            FMemory::Memzero(Cold);
            unsigned int After = 0;
            // The cold instance's first call: the negotiation, raw, under round-down.
            const uint32 Rc = UnderMxcsr(RoundDownMxcsr, After, [&] { return GetApi(uint32(UC_ABI_VERSION), uint32(sizeof(UcApi)), &Cold); });
            if (TestEqual(TEXT("negotiated under round-down"), Rc, uint32(UC_OK)) && TestEqual(TEXT("the whole table"), Cold.size, uint32(sizeof(UcApi))))
            {
                TestEqual(TEXT("the canonical toy digest"), UCSim::Hex(Cold.toy_config.pack_digest), UCSim::Hex(A->toy_config.pack_digest));
                const UcConfig Canonical = A->toy_config;
                UcSession* S = nullptr;
                const uint32 Created = UCSim::Call(Cold.create, &Canonical, &S);
                TestEqual(TEXT("a default-mode create with the canonical digest"), Created, uint32(UC_OK));
                if (Created == UC_OK && S) TestEqual(TEXT("destroy"), UCSim::Call(Cold.destroy, S), uint32(UC_OK));
            }
        }
        FPlatformProcess::FreeDllHandle(Dll);
    }
    IFileManager::Get().Delete(*Copy, false, false, true);
    TestEqual(TEXT("the test framework's MXCSR as it entered"), _mm_getcsr(), Framework);
    return true;
}
#endif
#endif
