// WP-N5b: the arbiter extension point without a world. The two-client Authority gate is in UnrealCitizenEditor
// (UCGrantPIETests.cpp).
//   UnrealCitizen.Grants.Ids        persistent ids are stable (a fixed FNV-1a value), case-blind, scoped by kind and
//                                   never zero; door states and lift states round-trip through their lease values.
//   UnrealCitizen.Grants.Immediate  without a provider every request is granted inside the call (the viewer and single
//                                   player as before WP-N5b).
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "SCGrants.h"
#include "SCLift.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"

namespace
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantIdsTest, "UnrealCitizen.Grants.Ids", Flags)
bool FUCGrantIdsTest::RunTest(const FString&)
{
    // FNV-1a 64 of "pad:a:b" (lower case UTF-8): the same in every game instance and build.
    TestEqual(TEXT("fixed value"), SCGrants::Id(TEXT("pad"), TEXT("a:b")), 0x5d26783a11485c7bull);
    TestEqual(TEXT("case-blind"), SCGrants::PadId(TEXT("Data/Hangar.socpak"), TEXT("Elevator")), SCGrants::PadId(TEXT("data/hangar.SOCPAK"), TEXT("ELEVATOR")));
    TestNotEqual(TEXT("kinds differ"), SCGrants::Id(TEXT("pad"), TEXT("x")), SCGrants::Id(TEXT("seat"), TEXT("x")));
    TestEqual(TEXT("fleet by entity, record prefix ignored"), SCGrants::FleetId(TEXT("you"), TEXT("EntityClassDefinition.CRUS_Starlifter_C2")),
              SCGrants::FleetId(TEXT("you"), TEXT("CRUS_Starlifter_C2")));
    TestNotEqual(TEXT("fleet by owner"), SCGrants::FleetId(TEXT("you"), TEXT("CRUS_Starlifter_C2")), SCGrants::FleetId(TEXT("crew"), TEXT("CRUS_Starlifter_C2")));
    TestNotEqual(TEXT("seats by ship"), SCGrants::SeatId(1, TEXT("hardpoint_seat_pilot")), SCGrants::SeatId(2, TEXT("hardpoint_seat_pilot")));
    TestNotEqual(TEXT("never zero"), SCGrants::Id(TEXT(""), TEXT("")), uint64(0));
    for (const bool bOpen : {false, true})
        for (const bool bLocked : {false, true})
        {
            bool O = !bOpen, L = !bLocked;
            const int64 V = SCGrants::DoorValue(bOpen, bLocked);
            TestTrue(TEXT("door value decodes"), SCGrants::DecodeDoor(V, O, L) && O == bOpen && L == bLocked && V != 0);
        }
    bool O, L;
    TestFalse(TEXT("an unwritten door (0) decodes to nothing"), SCGrants::DecodeDoor(0, O, L));
    // A lift's published state (WP-N5b review): stop, target, queued stops in order and revision round-trip; never zero.
    FSCLiftIntent Lift;
    Lift.At = 0;
    Lift.Target = 2;
    Lift.Queue = {1, 3, 0};
    Lift.bDoorsOpen = true;
    Lift.Revision = 41;
    const int64 LV = SCGrants::LiftValue(Lift);
    FSCLiftIntent Back;
    TestTrue(TEXT("lift value decodes"), LV > 0 && SCGrants::DecodeLift(LV, Back));
    TestTrue(TEXT("lift state round-trips (the doors with it)"), Back.SameState(Lift) && Back.bDoorsOpen && Back.Final() == 0);
    FSCLiftIntent Idle;
    Idle.At = 3;
    TestTrue(TEXT("an idle lift: no target, nothing queued, final is where it stands"),
             SCGrants::DecodeLift(SCGrants::LiftValue(Idle), Back) && Back.Target == INDEX_NONE && Back.Queue.IsEmpty() && Back.Final() == 3);
    Idle.Revision = 32766;
    TestTrue(TEXT("the revision wraps, never zero"), SCGrants::LiftValue(Idle) > 0 && SCGrants::DecodeLift(SCGrants::LiftValue(Idle), Back));
    TestFalse(TEXT("an unwritten lift (0) decodes to nothing"), SCGrants::DecodeLift(0, Back));
    TestFalse(TEXT("a pre-review target value (1 + stop) is not a lift state"), SCGrants::DecodeLift(3, Back));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantImmediateTest, "UnrealCitizen.Grants.Immediate", Flags)
bool FUCGrantImmediateTest::RunTest(const FString&)
{
    ISCArbiter& A = SCGrants::Immediate();
    TestFalse(TEXT("not shared"), A.IsShared());
    TestEqual(TEXT("no actor"), A.Actor(), uint64(0));
    const FSCGrantKey Seat{ESCGrantKind::Seat, SCGrants::SeatId(7, TEXT("seat"))};
    int32 Calls = 0;
    bool bGranted = false, bImmediate = false;
    A.Claim(Seat, [&](const FSCGrantOutcome& O) {
        ++Calls;
        bGranted = O.bGranted;
        bImmediate = O.bImmediate;
    });
    TestEqual(TEXT("claim decided inside the call"), Calls, 1);
    TestTrue(TEXT("granted, immediately"), bGranted && bImmediate);
    TestTrue(TEXT("held"), A.Holds(Seat));
    TestFalse(TEXT("nothing pending"), A.IsPending(Seat));
    int64 Written = 0;
    A.Write({ESCGrantKind::Door, 9}, SCGrants::DoorValue(true, false), [&](const FSCGrantOutcome& O) { Written = O.bGranted ? O.Value : -1; });
    TestEqual(TEXT("write decided inside the call"), Written, SCGrants::DoorValue(true, false));
    A.Release(Seat, [&](const FSCGrantOutcome& O) { Calls += O.bGranted; });
    TestEqual(TEXT("release decided inside the call"), Calls, 2);
    TestFalse(TEXT("released"), A.Holds(Seat));
    FSCGrantView V;
    TestFalse(TEXT("no view: the immediate arbiter keeps no state"), A.Read(Seat, V));
    return true;
}

namespace
{
/** A shared arbiter for one test world: the registrar knows no value for any door; writes are granted at epoch 1 and kept. */
class FRecordingArbiter final : public ISCArbiter
{
public:
    TArray<int64> Writes;
    bool IsShared() const override { return true; }
    // A live session (review r8 #7: a shared arbiter without one refuses door orders at enqueue).
    uint64 SessionGeneration() const override { return 1; }
    uint64 Actor() const override { return 7; }
    uint64 Claim(const FSCGrantKey&, FSCGrantDone Done, FSCGrantLost) override { return Answer(Done, true); }
    uint64 Release(const FSCGrantKey&, FSCGrantDone Done) override { return Answer(Done, true); }
    uint64 Use(const FSCGrantKey&, int64, FSCGrantDone Done) override { return Answer(Done, true); }
    uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) override { return WriteAt(Key, Value, 0, MoveTemp(Done)); }
    uint64 WriteAt(const FSCGrantKey&, int64 Value, uint64, FSCGrantDone Done) override
    {
        Writes.Add(Value);
        FSCGrantOutcome O;
        O.bGranted = true;
        O.Epoch = O.CurrentEpoch = Writes.Num();
        O.Value = Value;
        if (Done) Done(O);
        return Writes.Num();
    }
    bool Holds(const FSCGrantKey&) const override { return false; }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override { return [](const FSCGrantKey&, FSCGrantDone) { return uint64(0); }; }
    bool Read(const FSCGrantKey&, FSCGrantView& Out) const override
    {
        Out = FSCGrantView(); // never written: value 0 at epoch 0
        return true;
    }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}

private:
    static uint64 Answer(const FSCGrantDone& Done, bool bGranted)
    {
        FSCGrantOutcome O;
        O.bGranted = bGranted;
        if (Done) Done(O);
        return 0;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantUnwrittenRestTest, "UnrealCitizen.Grants.UnwrittenRest", Flags)
bool FUCGrantUnwrittenRestTest::RunTest(const FString&)
{
    // Round four (Astra, 7): a door the registrar has no value for is at its authored rest. A first lock-only order on a
    // door that starts open writes "open and locked", never "closed and locked".
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FRecordingArbiter Fake;
    const TFunction<ISCArbiter*(const UObject*)> Saved = SCGrants::GetProvider();
    SCGrants::SetProvider([&Fake, World, Saved](const UObject* Context) -> ISCArbiter* {
        if (Context && Context->GetWorld() == World) return &Fake;
        return Saved ? Saved(Context) : nullptr;
    });
    ON_SCOPE_EXIT
    {
        SCGrants::SetProvider(Saved);
        World->DestroyWorld(false);
    };
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    Ship->GrantShipId = SCGrants::Id(TEXT("ship"), TEXT("test:unwritten")); // a persistent identity: shared, not local
    Ship->bGrantLocal = false;
    for (const bool bStartsOpen : {true, false})
    {
        USCRigComponent* Rig = NewObject<USCRigComponent>(Ship);
        Rig->SetupAttachment(Ship->GetRootComponent());
        Rig->RegisterComponent();
        FSCDoorInteraction& Door = Ship->Doors.AddDefaulted_GetRef();
        Door.Rig = Rig;
        Door.bStartsOpen = bStartsOpen;
        Door.Fragment = bStartsOpen ? TEXT("open_door") : TEXT("closed_door");
    }
    Ship->BuildShipDoors();
    TestTrue(TEXT("the test ship uses the shared (fake) arbiter"), SCGrants::For(Ship).IsShared());
    Ship->RequestDoorGrant(0, ESCShipDoorAction::Lock, NAME_None, {}, {}, false);
    Ship->RequestDoorGrant(1, ESCShipDoorAction::Lock, NAME_None, {}, {}, false);
    TestEqual(TEXT("two first writes"), Fake.Writes.Num(), 2);
    if (Fake.Writes.Num() == 2)
    {
        TestEqual(TEXT("a door that starts open: its first lock writes open and locked"), Fake.Writes[0], SCGrants::DoorValue(true, true));
        TestEqual(TEXT("a door that starts closed: closed and locked"), Fake.Writes[1], SCGrants::DoorValue(false, true));
    }
    AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW unwritten_rest starts_open_lock=%lld starts_closed_lock=%lld"), Fake.Writes.IsValidIndex(0) ? Fake.Writes[0] : -1,
                            Fake.Writes.IsValidIndex(1) ? Fake.Writes[1] : -1));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantDoorIdsTest, "UnrealCitizen.Grants.DoorIds", Flags)
bool FUCGrantDoorIdsTest::RunTest(const FString&)
{
    // Found by round four's game regression: instances of one door entity without a port (the C2's corridor circle doors)
    // shared one door id, so the state-driven watch presented one door's state on the others. Each rig has its own id;
    // two interactions of one rig share it; the ids are the same in another instance of the ship.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto Build = [World] {
        ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
        Ship->GrantShipId = SCGrants::Id(TEXT("ship"), TEXT("test:door-ids"));
        Ship->bGrantLocal = false;
        TArray<USCRigComponent*> Rigs;
        for (int32 I = 0; I < 3; ++I)
        {
            USCRigComponent* Rig = NewObject<USCRigComponent>(Ship);
            Rig->SetupAttachment(Ship->GetRootComponent());
            Rig->RegisterComponent();
            Rig->OwnerEntity = TEXT("CircleDoor"); // one entity name for the three instances, no port
            Rigs.Add(Rig);
        }
        for (USCRigComponent* Rig : {Rigs[0], Rigs[1], Rigs[1], Rigs[2]}) // rig 1 has two interactions
        {
            FSCDoorInteraction& Door = Ship->Doors.AddDefaulted_GetRef();
            Door.Rig = Rig;
            Door.Fragment = TEXT("SCItemDoor");
        }
        USCRigComponent* Other = NewObject<USCRigComponent>(Ship);
        Other->SetupAttachment(Ship->GetRootComponent());
        Other->RegisterComponent();
        Other->OwnerEntity = TEXT("RearRamp");
        FSCDoorInteraction& Unique = Ship->Doors.AddDefaulted_GetRef();
        Unique.Rig = Other;
        Unique.Fragment = TEXT("SCItemDoor");
        return Ship;
    };
    ASCVehicle* A = Build();
    ASCVehicle* B = Build();
    const uint64 Ship = A->GrantShipId;
    TSet<uint64> Rigs = {SCGrants::DoorId(*A, 0, Ship), SCGrants::DoorId(*A, 1, Ship), SCGrants::DoorId(*A, 3, Ship), SCGrants::DoorId(*A, 4, Ship)};
    TestEqual(TEXT("four rigs, four door ids"), Rigs.Num(), 4);
    TestEqual(TEXT("two interactions of one rig share its id"), SCGrants::DoorId(*A, 1, Ship), SCGrants::DoorId(*A, 2, Ship));
    bool bSame = true;
    for (int32 I = 0; I < A->Doors.Num(); ++I) bSame &= SCGrants::DoorId(*A, I, Ship) == SCGrants::DoorId(*B, I, Ship);
    TestTrue(TEXT("another instance of the ship has the same door ids"), bSame);
    TestEqual(TEXT("a door whose key is unique keeps the plain id"), SCGrants::DoorId(*A, 4, Ship),
              SCGrants::Id(TEXT("door"), FString::Printf(TEXT("%016llx:RearRamp:SCItemDoor:None"), (unsigned long long)Ship)));
    AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW door_ids distinct=%d shared_rig=%d same_across_instances=%d"), Rigs.Num(),
                            SCGrants::DoorId(*A, 1, Ship) == SCGrants::DoorId(*A, 2, Ship), bSame));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantLiftQueueLimitTest, "UnrealCitizen.Grants.LiftQueueLimit", Flags)
bool FUCGrantLiftQueueLimitTest::RunTest(const FString&)
{
    // Round four (Astra, queue limit): a lift queues at most five stops, the number its published state carries. A sixth
    // distinct stop is refused visibly; the published state of five queued stops round-trips.
    FSCLift Lift;
    Lift.Stops.SetNum(8);
    for (int32 I = 0; I < 8; ++I) Lift.Stops[I].Name = FString::Printf(TEXT("stop %d"), I);
    int32 Accepted = 0;
    for (int32 Stop = 1; Stop <= 5; ++Stop) Accepted += Lift.RequestStop(Stop, TEXT("test"), NAME_None);
    TestEqual(TEXT("five stops queued"), Accepted, 5);
    AddExpectedError(TEXT("LIFT_QUEUE_FULL"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("a sixth distinct stop is refused"), Lift.RequestStop(6, TEXT("test"), NAME_None));
    TestTrue(TEXT("a stop already queued is still accepted"), Lift.RequestStop(3, TEXT("test"), NAME_None));
    FSCLiftIntent Intent;
    Intent.At = 0;
    for (const FSCLiftRequest& R : Lift.Queue) Intent.Queue.Add(R.Stop);
    FSCLiftIntent Back;
    TestTrue(TEXT("the five queued stops round-trip"), SCGrants::DecodeLift(SCGrants::LiftValue(Intent), Back) && Back.Queue == Intent.Queue && Back.Final() == 5);
    AddInfo(FString::Printf(TEXT("UCGRANT_REVIEW lift_queue accepted=%d sixth_refused=1 queued=%d"), Accepted, Lift.Queue.Num()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantLiftCallMappingTest, "UnrealCitizen.Grants.LiftCallMapping", Flags)
bool FUCGrantLiftCallMappingTest::RunTest(const FString&)
{
    // Review r4 #11: the one mapping from a lift input to its call (FSCInteractionNetwork::CallOf), which the press path,
    // the console orders and the panels' mappings share. A carriage's stop slots call their stop; a node's ascent and
    // descent requests call its stop; door orders and a cancel call nothing (they write no call and renew nothing).
    using N = FSCInteractionNetwork;
    TestEqual(TEXT("carriage: From Elevator call 2"), N::CallOf(TEXT("From Elevator call 2")), 2);
    TestEqual(TEXT("carriage: Request ascent from 1"), N::CallOf(TEXT("Request ascent from 1")), 1);
    TestEqual(TEXT("carriage: Request descent from 0"), N::CallOf(TEXT("Request descent from 0")), 0);
    TestEqual(TEXT("carriage: a door order calls nothing"), N::CallOf(TEXT("CloseAllDoors")), int32(INDEX_NONE));
    TestEqual(TEXT("carriage: OpenInnerDoor calls nothing"), N::CallOf(TEXT("OpenInnerDoor")), int32(INDEX_NONE));
    TestEqual(TEXT("node 3: AscentRequest"), N::CallOf(TEXT("AscentRequest"), 3), 3);
    TestEqual(TEXT("node 3: DescentRequest"), N::CallOf(TEXT("DescentRequest"), 3), 3);
    TestEqual(TEXT("node 3: DoorOpen calls nothing (the old press path called the node's stop)"), N::CallOf(TEXT("DoorOpen"), 3), int32(INDEX_NONE));
    TestEqual(TEXT("node 3: DoorClose calls nothing"), N::CallOf(TEXT("DoorClose"), 3), int32(INDEX_NONE));
    TestEqual(TEXT("node 3: CancelStop calls nothing"), N::CallOf(TEXT("CancelStop"), 3), int32(INDEX_NONE));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCGrantImmediateUnlockTest, "UnrealCitizen.Grants.ImmediateUnlock", Flags)
bool FUCGrantImmediateUnlockTest::RunTest(const FString&)
{
    // Round three (Astra, blocker 7): with the immediate arbiter an unlock of a door already unlocked is accepted without a
    // write, and still cancels a pending secure (as on main): the door does not lock when its secure close finishes.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    USCRigComponent* Rig = NewObject<USCRigComponent>(Ship);
    Rig->SetupAttachment(Ship->GetRootComponent());
    Rig->RegisterComponent();
    Ship->Doors.AddDefaulted_GetRef().Rig = Rig;
    Ship->BuildShipDoors();
    TestFalse(TEXT("the test world's ship uses the immediate arbiter"), SCGrants::For(Ship).IsShared());
    Ship->ShipDoors[0].bSecurePending = true;
    TestFalse(TEXT("the door is unlocked"), Ship->IsDoorLocked(0));
    const FString Result = Ship->RequestDoorGrant(0, ESCShipDoorAction::Unlock, NAME_None, {}, {}, false);
    TestEqual(TEXT("the unlock is accepted inside the call"), Result, FString());
    TestFalse(TEXT("and it cancels the pending secure"), Ship->ShipDoors[0].bSecurePending);
    TestFalse(TEXT("nothing is pending"), Ship->IsDoorGrantPending(0));
    return true;
}
#endif
