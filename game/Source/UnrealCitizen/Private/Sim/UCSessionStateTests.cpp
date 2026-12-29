// Review round 9 (Astra, `d92123d`): a vehicle's per-session grant state (I2's plugin side, S2) and the grant routes' key,
// without a world's sessions: a fake shared arbiter whose session generation and decisions the test controls.
//   UnrealCitizen.Grants.DoorWaitersAtEndPlay   (#9)  door orders outstanding when the actor goes are answered once each.
//   UnrealCitizen.Grants.LocalHeadAfterSwap     (#10) a local order behind a settled shared head is issued, never stranded.
//   UnrealCitizen.Grants.SensorCloseExplicit    (#7)  a sensor's exit closes explicitly (never a toggle resolved against
//                                                     the registrar), and the sensor's open is a session's: cleared at a swap.
//   UnrealCitizen.Grants.EnvironmentUnwrittenLock (#19) an unwritten shared door is unlocked for environment access too.
//   UnrealCitizen.Grants.ResourceIdStrict       (#20) a grant route's resource id is the whole hex string, at most 16 digits.
//   UnrealCitizen.Grants.SensorOwnTransition    (r10 #14) a sensor arms only on its own accepted open.
//   UnrealCitizen.Grants.CargoAccessRegistrarLock (r10 #12) cargo access reads a discovered access door's lock from the
//                                                     registrar snapshot, never the rendered bit.
//   UnrealCitizen.Grants.UnknownMovesNothing    an answer without authority plays no door and starts no follow-up order.
//   UnrealCitizen.Cargo.AccessRefused           a grid whose way in was refused stays closed and is asked for again.
//   UnrealCitizen.Sim.AuditUnavailable          an audit read the library does not have fails no session; a terminal one does.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Cargo/SCCargoGridComponent.h"
#include "Cargo/SCCargoSubsystem.h"
#include "SCEnvironmentAccess.h"
#include "SCGrants.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "Sim/UCSimGame.h"
#include "Sim/UCSimTestAccess.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;

/** A shared arbiter in a session the test names (Generation), whose writes are held until the test answers them, and whose
 *  reads return the door value the test sets (0: never written). */
class FHeldArbiter final : public ISCArbiter
{
public:
    uint64 Generation = 1;
    int64 DoorValue = 0;
    uint64 DoorEpoch = 0;
    TArray<int64> Writes;
    TArray<FSCGrantDone> Held;
    bool IsShared() const override { return true; }
    uint64 SessionGeneration() const override { return Generation; }
    uint64 Actor() const override { return 7; }
    uint64 Claim(const FSCGrantKey&, FSCGrantDone Done, FSCGrantLost) override { return Hold(MoveTemp(Done)); }
    uint64 Release(const FSCGrantKey&, FSCGrantDone Done) override { return Hold(MoveTemp(Done)); }
    uint64 Use(const FSCGrantKey&, int64, FSCGrantDone Done) override { return Hold(MoveTemp(Done)); }
    uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) override { return WriteAt(Key, Value, 0, MoveTemp(Done)); }
    uint64 WriteAt(const FSCGrantKey&, int64 Value, uint64, FSCGrantDone Done) override
    {
        Writes.Add(Value);
        return Hold(MoveTemp(Done));
    }
    bool Holds(const FSCGrantKey&) const override { return false; }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return !Held.IsEmpty(); }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override { return [](const FSCGrantKey&, FSCGrantDone) { return uint64(0); }; }
    bool Read(const FSCGrantKey&, FSCGrantView& Out) const override
    {
        Out = FSCGrantView();
        Out.Value = DoorValue;
        Out.Epoch = DoorEpoch;
        return true;
    }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}

private:
    uint64 Hold(FSCGrantDone Done)
    {
        Held.Add(MoveTemp(Done));
        return uint64(Held.Num());
    }
};

/** A world whose vehicles use Fake (shared, persistent ids), and the provider and strict query put back afterwards. */
struct FFakeWorld
{
    UWorld* World = nullptr;
    TFunction<ISCArbiter*(const UObject*)> SavedProvider;
    TFunction<bool(const UObject*)> SavedStrict;
    bool bStrictWorld = false;
    explicit FFakeWorld(FHeldArbiter& Fake, bool bStrict) : bStrictWorld(bStrict)
    {
        World = UWorld::CreateWorld(EWorldType::Game, false);
        SavedProvider = SCGrants::GetProvider();
        SavedStrict = SCGrants::GetStrictQuery();
        UWorld* W = World;
        const TFunction<ISCArbiter*(const UObject*)> Saved = SavedProvider;
        SCGrants::SetProvider([&Fake, W, Saved](const UObject* Context) -> ISCArbiter* {
            if (Context && Context->GetWorld() == W) return &Fake;
            return Saved ? Saved(Context) : nullptr;
        });
        const TFunction<bool(const UObject*)> OtherStrict = SavedStrict;
        SCGrants::SetStrictQuery([W, bStrict, OtherStrict](const UObject* Context) {
            return Context && Context->GetWorld() == W ? bStrict : OtherStrict && OtherStrict(Context);
        });
    }
    ~FFakeWorld()
    {
        SCGrants::SetProvider(SavedProvider);
        SCGrants::SetStrictQuery(SavedStrict);
        World->DestroyWorld(false);
    }
    /** A shared ship with Doors doors (rigs without clips: a door that cannot move answers "Door cannot move"); bOpen: each
     *  rendered open (one tag for open and close, so its recorded rest reads open). */
    ASCVehicle* Ship(int32 Doors, const TCHAR* Name, bool bOpen = false)
    {
        ASCVehicle* S = World->SpawnActor<ASCVehicle>();
        S->GrantShipId = SCGrants::Id(TEXT("ship"), Name);
        S->bGrantLocal = false;
        // A strict world's shared ship is a registered incarnation (an Unreal-placed one is local there, WP-F9 §3.7).
        if (bStrictWorld) S->StampGrantRegistration(1, 1, {});
        for (int32 I = 0; I < Doors; ++I)
        {
            USCRigComponent* Rig = NewObject<USCRigComponent>(S);
            Rig->SetupAttachment(S->GetRootComponent());
            Rig->RegisterComponent();
            FSCDoorInteraction& Door = S->Doors.AddDefaulted_GetRef();
            Door.Rig = Rig;
            Door.Fragment = TEXT("door");
            if (bOpen) Door.OpenTag = Door.CloseTag = TEXT("Toggle");
        }
        S->BuildShipDoors();
        if (bOpen) S->ApplyDoorRestPoses();
        return S;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantDoorWaitersAtEndPlayTest, "UnrealCitizen.Grants.DoorWaitersAtEndPlay", Flags)
bool FUCGrantDoorWaitersAtEndPlayTest::RunTest(const FString&)
{
    // Review r9 #9 (I2, I4): a shared door write in flight and an order queued behind it, each with a waiter; the actor goes.
    // Its per-session state is settled when its ownership ends: each waiter answered exactly once (before: the write's
    // completion found no actor and returned, and the order behind it was never answered).
    FHeldArbiter Fake;
    FFakeWorld W(Fake, false);
    ASCVehicle* S = W.Ship(1, TEXT("test:endplay"));
    TestTrue(TEXT("the ship uses the shared (fake) arbiter"), SCGrants::For(S).IsShared());
    const TSharedRef<TArray<FString>> Head = MakeShared<TArray<FString>>(), Behind = MakeShared<TArray<FString>>();
    S->RequestDoorGrant(0, ESCShipDoorAction::Lock, NAME_None, {}, [Head](const FString& Why) { Head->Add(Why); }, false);
    S->RequestDoorGrant(0, ESCShipDoorAction::Unlock, NAME_None, {}, [Behind](const FString& Why) { Behind->Add(Why); }, false);
    TestEqual(TEXT("the head's write is in flight"), Fake.Held.Num(), 1);
    TestTrue(TEXT("both orders pending"), S->IsDoorGrantPending(0));
    S->Destroy();
    TestEqual(TEXT("the head's waiter answered once"), Head->Num(), 1);
    TestEqual(TEXT("the waiter behind it answered once"), Behind->Num(), 1);
    TestTrue(TEXT("answered as not done"), Head->Num() == 1 && !(*Head)[0].IsEmpty() && Behind->Num() == 1 && !(*Behind)[0].IsEmpty());
    // The write's late completion changes nothing and answers nobody again.
    FSCGrantOutcome O;
    O.bGranted = true;
    for (FSCGrantDone& Done : Fake.Held)
        if (Done) Done(O);
    TestTrue(TEXT("still once each after the late completion"), Head->Num() == 1 && Behind->Num() == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantLocalHeadAfterSwapTest, "UnrealCitizen.Grants.LocalHeadAfterSwap", Flags)
bool FUCGrantLocalHeadAfterSwapTest::RunTest(const FString&)
{
    // Review r9 #10 (I2): a shared door write in flight (session 1); the ship turns local (an Unreal-placed ship once a bundle
    // world opens) and a local order queues behind that head; the session is replaced. The shared head is settled and the
    // local order behind it is issued (before: it stayed behind the removed head and was never started).
    FHeldArbiter Fake;
    FFakeWorld W(Fake, false);
    ASCVehicle* S = W.Ship(1, TEXT("test:swap"));
    const TSharedRef<TArray<FString>> Shared = MakeShared<TArray<FString>>(), Local = MakeShared<TArray<FString>>();
    S->RequestDoorGrant(0, ESCShipDoorAction::Lock, NAME_None, {}, [Shared](const FString& Why) { Shared->Add(Why); }, false);
    TestEqual(TEXT("the shared write is in flight"), Fake.Held.Num(), 1);
    S->bGrantLocal = true; // from here the immediate arbiter decides this ship's orders
    TestFalse(TEXT("the ship is local now"), SCGrants::For(S).IsShared());
    S->RequestDoorGrant(0, ESCShipDoorAction::Unlock, NAME_None, {}, [Local](const FString& Why) { Local->Add(Why); }, false);
    Fake.Generation = 2; // the replacement session, adopted
    TArray<TFunction<void()>> Answers;
    S->SettleArbiterSession(Answers);
    for (TFunction<void()>& A : Answers) A(); // the owner's delivery point
    TestEqual(TEXT("the shared head settled once"), Shared->Num(), 1);
    TestEqual(TEXT("the local order behind it answered (issued)"), Local->Num(), 1);
    TestFalse(TEXT("nothing stranded"), S->IsDoorGrantPending(0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantSensorCloseExplicitTest, "UnrealCitizen.Grants.SensorCloseExplicit", Flags)
bool FUCGrantSensorCloseExplicitTest::RunTest(const FString&)
{
    // Review r9 #7 (I2): (a) strict, the door rendered open while the registrar already says closed; the sensor's exit asks
    // for a close, which that snapshot satisfies: nothing is written (before: a toggle resolved against the registrar ordered
    // an open). (b) The sensor's open belongs to the session it was made in: a replacement session clears it (before: it
    // survived the adoption and its delayed close went through the replacement).
    FHeldArbiter Fake;
    FFakeWorld W(Fake, true);
    ASCVehicle* S = W.Ship(1, TEXT("test:sensor"), /*bOpen=*/true); // rendered open: a presentation the registrar moved on from
    TestTrue(TEXT("a strict door"), S->IsStrictDoor(0));
    TestTrue(TEXT("rendered open"), S->IsDoorOpen(0));
    Fake.DoorValue = SCGrants::DoorValue(false, false); // written: closed, unlocked
    Fake.DoorEpoch = 4;
    S->MarkOpenedBySensorForTests(0, 1.f);
    S->UpdateDoorSensors(FVector(1.0e9), 10.0); // the player far outside, past the exit delay
    TestFalse(TEXT("no open written by the sensor's exit"), Fake.Writes.Contains(SCGrants::DoorValue(true, false)));
    TestFalse(TEXT("the sensor's open is spent"), S->IsDoorOpenedBySensor(0));
    S->MarkOpenedBySensorForTests(0, 1.f);
    Fake.Generation = 2;
    TArray<TFunction<void()>> Answers;
    S->SettleArbiterSession(Answers);
    for (TFunction<void()>& A : Answers) A();
    TestFalse(TEXT("a replacement session clears the sensor's open"), S->IsDoorOpenedBySensor(0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantEnvironmentUnwrittenLockTest, "UnrealCitizen.Grants.EnvironmentUnwrittenLock", Flags)
bool FUCGrantEnvironmentUnwrittenLockTest::RunTest(const FString&)
{
    // Review r9 #19 (§5, registrar authority): a shared door the registrar has never written is at its authored rest,
    // unlocked, for environment access as for orders, whatever its rendered lock bit says (before: the rendered bit stayed).
    FHeldArbiter Fake;
    FFakeWorld W(Fake, true);
    ASCVehicle* S = W.Ship(1, TEXT("test:envlock"));
    S->ApplyGrantedDoorState(0, false, true); // rendered closed and locked
    Fake.DoorValue = 0;                       // never written
    Fake.DoorEpoch = 3;
    bool bLocked = true;
    TestTrue(TEXT("the snapshot reads"), S->RegistrarDoorLock(0, bLocked));
    TestFalse(TEXT("an unwritten door is unlocked"), bLocked);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantResourceIdStrictTest, "UnrealCitizen.Grants.ResourceIdStrict", Flags)
bool FUCGrantResourceIdStrictTest::RunTest(const FString&)
{
    // Review r9 #20: the whole id is hexadecimal and at most 16 digits (before: a valid prefix addressed another resource).
    auto Read = [](const TCHAR* Text, uint64& Out) {
        const TSharedRef<FJsonObject> B = MakeShared<FJsonObject>();
        B->SetStringField(TEXT("id"), Text);
        return UCSimGame::ResourceId(B, Out);
    };
    uint64 V = 0;
    TestTrue(TEXT("16 digits"), Read(TEXT("0000000001000002"), V) && V == 0x1000002ull);
    TestTrue(TEXT("fewer digits"), Read(TEXT("1000002"), V) && V == 0x1000002ull);
    TestFalse(TEXT("a valid prefix with a tail"), Read(TEXT("0000000001000002oops"), V));
    TestFalse(TEXT("17 digits"), Read(TEXT("10000000000000002"), V));
    TestFalse(TEXT("a sign"), Read(TEXT("-1"), V));
    TestFalse(TEXT("a prefix"), Read(TEXT("0x1000002"), V));
    TestFalse(TEXT("zero"), Read(TEXT("0000000000000000"), V));
    TestFalse(TEXT("empty"), Read(TEXT(""), V));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantSensorOwnTransitionTest, "UnrealCitizen.Grants.SensorOwnTransition", Flags)
bool FUCGrantSensorOwnTransitionTest::RunTest(const FString&)
{
    // Review r10 #14 (I2): a strict door rendered closed while the registrar already shows it open (another actor opened it):
    // the sensor's open is satisfied by that snapshot, writes nothing, and takes no credit for the open (before: the
    // satisfied order's success armed the sensor, whose exit later closed a door it never opened).
    FHeldArbiter Fake;
    FFakeWorld W(Fake, true);
    ASCVehicle* S = W.Ship(1, TEXT("test:sensorown"));
    TestTrue(TEXT("a strict door, rendered closed"), S->IsStrictDoor(0) && !S->IsDoorOpen(0));
    Fake.DoorValue = SCGrants::DoorValue(true, false); // written: open (another actor's)
    Fake.DoorEpoch = 5;
    FSCDoorSensor Sensor;
    Sensor.Anchor = S->GetRootComponent();
    Sensor.Box = FBox(FVector(-1.0e6), FVector(1.0e6));
    Sensor.ExitDelay = 1.f;
    Sensor.Doors.Add(S->Doors[0].Rig);
    S->DoorSensors.Add(Sensor);
    S->UpdateDoorSensors(S->GetActorLocation(), 1.0); // the player inside
    TestTrue(TEXT("nothing written (satisfied by the snapshot)"), Fake.Writes.IsEmpty());
    TestFalse(TEXT("the sensor takes no credit for another actor's open"), S->IsDoorOpenedBySensor(0));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantCargoAccessRegistrarLockTest, "UnrealCitizen.Grants.CargoAccessRegistrarLock", Flags)
bool FUCGrantCargoAccessRegistrarLockTest::RunTest(const FString&)
{
    // Review r10 #12 (§5, registrar authority): a ship hold's previously discovered access door, on a registered strict ship.
    // A guest's access is judged on the registrar's lock, as orders are: refused when the registrar shows it locked though it
    // is rendered unlocked (an owner's lock ahead of its presentation), not refused for a lock only the rendering shows
    // (before: the rendered bit decided both).
    FHeldArbiter Fake;
    FFakeWorld W(Fake, true);
    USCCargoSubsystem* Cargo = W.World->GetSubsystem<USCCargoSubsystem>();
    if (!TestNotNull(TEXT("cargo subsystem"), Cargo)) return false;
    ASCVehicle* S = W.Ship(1, TEXT("test:cargo-access"));
    auto* Grid = NewObject<USCCargoGridComponent>(S);
    Grid->OwnerVehicle = S;
    Grid->AccessDoors.Add(0);
    Grid->Kind = ESCCargoGridKind::Vehicle;
    const FName Guest(TEXT("Guest"));
    FString Refusal;
    S->ApplyGrantedDoorState(0, false, false); // rendered closed, unlocked
    Fake.DoorValue = SCGrants::DoorValue(false, true); // the registrar: closed and locked
    Fake.DoorEpoch = 4;
    TestFalse(TEXT("refused on the registrar's lock"), Cargo->RequestAccess(Grid, true, 0, Guest, &Refusal));
    TestEqual(TEXT("as the owner's lock"), Refusal, FString(TEXT("Hold locked by owner")));
    Refusal.Reset();
    S->ApplyGrantedDoorState(0, false, true); // rendered closed and locked
    Fake.DoorValue = SCGrants::DoorValue(false, false); // the registrar: closed, unlocked
    Cargo->RequestAccess(Grid, true, 0, Guest, &Refusal);
    TestNotEqual(TEXT("no refusal for a lock only the rendering shows"), Refusal, FString(TEXT("Hold locked by owner")));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantUnknownMovesNothingTest, "UnrealCitizen.Grants.UnknownMovesNothing", Flags)
bool FUCGrantUnknownMovesNothingTest::RunTest(const FString&)
{
    // A door write the registrar granted, delivered after its session began to fail: unknown, with the receipt. The order ends
    // there: its waiter told, the door as it was, no further write (before, a grant here closed it).
    FHeldArbiter Fake;
    FFakeWorld W(Fake, true);
    ASCVehicle* S = W.Ship(1, TEXT("test:unknown"), /*bOpen=*/true);
    Fake.DoorValue = SCGrants::DoorValue(true, false);
    Fake.DoorEpoch = 3;
    const TSharedRef<TArray<FString>> Told = MakeShared<TArray<FString>>();
    S->RequestDoorGrant(0, ESCShipDoorAction::Close, NAME_None, {}, [Told](const FString& Why) { Told->Add(Why); }, false);
    if (!TestEqual(TEXT("one write in flight"), Fake.Held.Num(), 1)) return false;
    FSCGrantOutcome O;
    O.bUnknown = O.bAdmitted = true;
    O.RegistrarTerminal = 1; // decided there all the same
    FSCGrantDone Done = MoveTemp(Fake.Held[0]);
    Done(O);
    TestTrue(TEXT("the waiter told once, not as done"), Told->Num() == 1 && !(*Told)[0].IsEmpty());
    TestFalse(TEXT("nothing pending"), S->IsDoorGrantPending(0));
    TestTrue(TEXT("the door as it was"), S->IsDoorOpen(0) && !S->IsDoorPlaying(0));
    TestEqual(TEXT("no further write"), Fake.Writes.Num(), 1);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCCargoAccessRefusedTest, "UnrealCitizen.Cargo.AccessRefused", Flags)
bool FUCCargoAccessRefusedTest::RunTest(const FString&)
{
    // What discovery and a request do with the access rule's answer. Refused: the grid is closed, not opened, so the next
    // request asks again (before: discovery took a refused environment grid for open). Opened: the door is waited for.
    FHeldArbiter Fake;
    FFakeWorld W(Fake, true);
    USCCargoSubsystem* Cargo = W.World->GetSubsystem<USCCargoSubsystem>();
    if (!TestNotNull(TEXT("cargo subsystem"), Cargo)) return false;
    auto* Grid = NewObject<USCCargoGridComponent>(W.Ship(1, TEXT("test:gate")));
    Grid->OwnerVehicle = Cast<ASCVehicle>(Grid->GetOwner());
    Grid->Kind = ESCCargoGridKind::Environment;
    Grid->bAccessRule = true;
    FSCAccessResult Result;
    Result.Refusal = TEXT("Access door refused");
    FString Refusal;
    TestFalse(TEXT("refused"), Cargo->OpenAccess(Grid, Result, 0, Refusal));
    TestEqual(TEXT("the reason handed on"), Refusal, Result.Refusal);
    Cargo->UpdateAccess(Grid, 0);
    TestTrue(TEXT("closed, and not taken for opened"), !Grid->bAccessOpened && Grid->Access == ESCCargoGridAccess::Closed);
    Result.Refusal.Reset();
    FSCAccessMove& Gate = Result.Moves.AddDefaulted_GetRef();
    Gate.bDoor = true;
    Gate.Door = 0;
    TestTrue(TEXT("opened"), Cargo->OpenAccess(Grid, Result, 0, Refusal));
    TestTrue(TEXT("its door is waited for"), Grid->bAccessOpened && Grid->AccessDoors == TArray<int32>{0});
    Cargo->UpdateAccess(Grid, 0); // the gate stands closed: shut again since
    TestTrue(TEXT("closed with its gate"), !Grid->bAccessOpened && Grid->Access == ESCCargoGridAccess::Closed);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCSimAuditUnavailableTest, "UnrealCitizen.Sim.AuditUnavailable", Flags)
bool FUCSimAuditUnavailableTest::RunTest(const FString&)
{
    // The admission counts came with the incarnation calls, which a legacy session runs without: its diagnostic says so and the
    // session goes on (before: reading /sim/state failed it closed). A terminal code still stops it, whoever reads.
    UUCSimSubsystem* Sim = NewObject<UUCSimSubsystem>(NewObject<UGameInstance>(GEngine)); // never initialized: no lifecycle runs
    const auto Hidden = UCSimTest::Of(Sim);
    ON_SCOPE_EXIT { Hidden->PutSession(nullptr); };
    uint32 Code = 0;
    Hidden->PutSession(FUCSimSession::Create(UC_LIVE, Code));
    if (!TestTrue(TEXT("a legacy session"), Sim->HasSession() && Code == UC_OK)) return false;
    TSharedRef<FJsonObject> Audit = Hidden->AuditJson();
    TestTrue(TEXT("the counts of a library that has them"), Audit->GetBoolField(TEXT("available")) && Audit->HasField(TEXT("library_commands")));
    Hidden->InjectAuditCodeForTests(UC_UNSUPPORTED);
    Audit = Hidden->AuditJson();
    TestTrue(TEXT("unavailable, no counts made up"), !Audit->GetBoolField(TEXT("available")) && !Audit->HasField(TEXT("library_commands")));
    TestFalse(TEXT("the session goes on"), Sim->IsFailPending());
    Hidden->InjectAuditCodeForTests(UC_POISONED);
    Hidden->AuditJson();
    TestTrue(TEXT("a terminal code is its stop"), Sim->IsFailPending());
    return true;
}
#endif
