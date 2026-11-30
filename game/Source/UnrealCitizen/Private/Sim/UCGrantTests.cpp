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
