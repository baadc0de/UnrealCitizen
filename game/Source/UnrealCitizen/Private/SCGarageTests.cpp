#if WITH_DEV_AUTOMATION_TESTS
#include "SCGarageSubsystem.h"
#include "SCSceneManifest.h"
#include "SCVehicle.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SCVehicleInstances.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UCScenarioSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageStorePolicyTest, "SCBridge.Garage.StorePolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageStorePolicyTest::RunTest(const FString&)
{
    TestTrue(TEXT("own ship clear to store"), FSCGaragePolicy::StoreRefusal(true, false, false).IsEmpty());
    TestFalse(TEXT("someone else's ship"), FSCGaragePolicy::StoreRefusal(false, false, false).IsEmpty());
    TestFalse(TEXT("player still aboard"), FSCGaragePolicy::StoreRefusal(true, true, false).IsEmpty());
    TestFalse(TEXT("a transfer uses the ship's grids"), FSCGaragePolicy::StoreRefusal(true, false, true).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageAboardTest, "SCBridge.Garage.Aboard", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageAboardTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    ASCVehicle* Hangar = World->SpawnActor<ASCVehicle>(); // the environment is one too
    AActor* Crate = World->SpawnActor<AActor>();
    const UPrimitiveComponent* Deck = NewObject<UBoxComponent>(Ship);
    const UPrimitiveComponent* Floor = NewObject<UBoxComponent>(Hangar);
    const UPrimitiveComponent* Box = NewObject<UBoxComponent>(Crate);
    // The ship's volume: a tetrahedron from the floor, about knee-high where the player stands.
    const FVector A(0, 0, 0), B(300, 0, 0), C(0, 300, 0), D(0, 0, 100);
    Ship->PhysicsGridTriangles = {A, C, B, A, B, D, A, D, C, B, C, D};
    for (const FVector& P : Ship->PhysicsGridTriangles) Ship->PhysicsGridBounds += P;
    const FVector Feet(80, 80, 2), Head(80, 80, 178), Away(1000, 0, 0);
    TestTrue(TEXT("in the air or in a seat, only the feet in the volume"), FSCGaragePolicy::IsAboard(*Ship, nullptr, Feet, Head));
    TestTrue(TEXT("on a box in the volume"), FSCGaragePolicy::IsAboard(*Ship, Box, Feet, Head));
    TestFalse(TEXT("on a box outside"), FSCGaragePolicy::IsAboard(*Ship, Box, Feet + Away, Head + Away));
    TestFalse(TEXT("on the hangar's floor, in a lowered volume"), FSCGaragePolicy::IsAboard(*Ship, Floor, Feet, Head));
    TestTrue(TEXT("on the ship itself, outside its volume"), FSCGaragePolicy::IsAboard(*Ship, Deck, Feet + Away, Head + Away));
    return true;
}

// GAME-3: placement waits for a scenario's scene (its ship stored or replaced while it starts fails the scenario).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageSceneLoadingTest, "SCBridge.Garage.SceneLoadingRefusal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageSceneLoadingTest::RunTest(const FString&)
{
    TestEqual(TEXT("refused while the scenario's scene loads or starts"), FSCGaragePolicy::SceneLoadingRefusal(true), FString(TEXT("The hangar is still loading")));
    TestTrue(TEXT("no scenario, or one that runs, failed or was refused: no refusal"), FSCGaragePolicy::SceneLoadingRefusal(false).IsEmpty());
    // The states that refuse: exactly Loading and Starting.
    using EState = UUCScenarioSubsystem::EState;
    UUCScenarioSubsystem* Scenario = NewObject<UUCScenarioSubsystem>(NewObject<UGameInstance>(GEngine)); // not initialized: its state only
    for (const EState State : {EState::None, EState::Refused, EState::Loading, EState::Starting, EState::Running, EState::Failed})
    {
        Scenario->SetStateForTest(State);
        TestEqual(FString::Printf(TEXT("scene loading in state %s"), UUCScenarioSubsystem::StateName(State)), Scenario->IsSceneLoading(),
                  State == EState::Loading || State == EState::Starting);
    }
    // A world with no scenario subsystem (no game instance): the Garage's checks go ahead.
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    TestNull(TEXT("no scenario in a bare world"), UUCScenarioSubsystem::Get(World));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageKioskRoleTest, "SCBridge.Garage.KioskRole",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageKioskRoleTest::RunTest(const FString&)
{
    FSCUiBinding Binding;
    Binding.bClassified = Binding.bOwnerResolved = Binding.bOperated = true;
    Binding.Kind = TEXT("physical");
    Binding.SourceItemType = TEXT("Display");
    FSCUiStateType& Main = Binding.StateTypes.AddDefaulted_GetRef();
    Main.Name = TEXT("Main");
    Main.States = {TEXT("Attract"), TEXT("VehicleList"), TEXT("RetrievingVehicle")};
    Binding.Buttons.Add({TEXT("TouchHere"), TEXT("UseConsole"), FBox2D(ForceInit)});
    TestTrue(TEXT("a vehicle retrieval panel by authored states"), FSCGaragePolicy::IsVehicleKiosk(Binding));
    Main.States = {TEXT("Attract"), TEXT("FreightList")};
    TestFalse(TEXT("a freight terminal belongs to another interaction"), FSCGaragePolicy::IsVehicleKiosk(Binding));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageBayPolicyTest, "SCBridge.Garage.BayPolicy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageBayPolicyTest::RunTest(const FString&)
{
    bool bNeedsConfirmation = false;
    TestFalse(TEXT("another owner's vehicle cannot be automatically stored"),
        FSCGaragePolicy::BayRefusal(false, true, bNeedsConfirmation).IsEmpty());
    TestFalse(TEXT("an unowned vehicle never requests confirmation"), bNeedsConfirmation);
    TestFalse(TEXT("replacing your ship needs confirmation"), FSCGaragePolicy::BayRefusal(true, false, bNeedsConfirmation).IsEmpty());
    TestTrue(TEXT("own ship is replaceable when confirmed"), bNeedsConfirmation);
    TestTrue(TEXT("confirmed replacement may proceed"), FSCGaragePolicy::BayRefusal(true, true, bNeedsConfirmation).IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageFleetCatalogTest, "SCBridge.Garage.FleetCatalog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageFleetCatalogTest::RunTest(const FString&)
{
    FSCEntityHit Entry;
    Entry.Category = TEXT("Ships");
    TestFalse(TEXT("a record with no geometry is not retrievable"), FSCGaragePolicy::IsFleetCandidate(Entry));
    Entry.GeometryPath = TEXT("synthetic.cgf");
    TestTrue(TEXT("the vehicle browser category determines eligibility"), FSCGaragePolicy::IsFleetCandidate(Entry));
    Entry.DisplayName = TEXT("<= PLACEHOLDER =>");
    TestFalse(TEXT("localization placeholders are excluded despite usable geometry"), FSCGaragePolicy::IsFleetCandidate(Entry));
    Entry.DisplayName.Reset();
    Entry.Category = TEXT("Other");
    TestFalse(TEXT("props are not offered by the garage"), FSCGaragePolicy::IsFleetCandidate(Entry));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageFloorSearchTest, "SCBridge.Garage.FloorSearch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageFloorSearchTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AActor* Floor = World->SpawnActor<AActor>();
    UBoxComponent* Slab = NewObject<UBoxComponent>(Floor);
    Floor->SetRootComponent(Slab);
    Slab->SetBoxExtent(FVector(4000, 4000, 50));
    Slab->SetRelativeLocation(FVector(0, 0, -50));
    Slab->SetCollisionProfileName(TEXT("BlockAll"));
    Slab->RegisterComponent();
    UBoxComponent* Scenery = NewObject<UBoxComponent>(Floor);
    Scenery->SetupAttachment(Slab);
    Scenery->SetBoxExtent(FVector(400000, 400000, 50));
    Scenery->SetCollisionProfileName(TEXT("NoCollision"));
    Scenery->RegisterComponent();
    FSCVehiclePlacementQuery Query;
    Query.LocalEnvelope = FBox(FVector(-730, -800, -230), FVector(730, 800, 292));
    Query.SearchArea = FSCVehiclePlacement::FloorSearchArea(*Floor);
    if (!TestTrue(TEXT("visual scenery leaves the hangar floor bounds alone"),
                  Query.SearchArea == FBox(FVector(-4000, -4000, 0), FVector(4000, 4000, 0)))) return false;
    Query.KeepOut.Add(FBox(FVector(-2400, -1600, 0), FVector(1800, 1600, 1100)));
    const FSCVehiclePlacementResult Result = FSCVehiclePlacement::FindFreeFloor(World, Query);
    TestTrue(TEXT("a supported floor placement beside a larger vessel: ") + Result.Reason, Result.bFound);
    if (Result.bFound)
    {
        TestTrue(TEXT("does not occupy the larger ship's keep-out"),
            !Query.KeepOut[0].Intersect(FSCVehiclePlacement::WorldBox(Query.LocalEnvelope, Result.Transform)));
        TestTrue(TEXT("bounded search"), Result.Tested < 10000);
    }
    AActor* Obstruction = World->SpawnActor<AActor>();
    UBoxComponent* Overhead = NewObject<UBoxComponent>(Obstruction);
    Obstruction->SetRootComponent(Overhead);
    Overhead->SetBoxExtent(FVector(100, 100, 20));
    Overhead->SetRelativeLocation(FVector(0, 0, 180));
    Overhead->SetCollisionProfileName(TEXT("BlockAll"));
    Overhead->RegisterComponent();
    Query.SearchArea = FBox(FVector::ZeroVector, FVector::ZeroVector);
    Query.KeepOut.Reset();
    Query.Yaws = {0};
    const FSCVehiclePlacementResult Blocked = FSCVehiclePlacement::FindFreeFloor(World, Query);
    TestFalse(TEXT("the ship may not occupy the overhead obstruction"), Blocked.bFound);
    TestTrue(TEXT("an obstruction is distinguished from missing floor"), Blocked.Reason.Contains(TEXT("0 without flat floor")));
    TestTrue(TEXT("the clearance check reports the blocked spot"), Blocked.Reason.Contains(TEXT("1 blocked")));
    return !HasAnyErrors();
}
/** A floor the size of the XL hangar, a pad on it that keeps nearly all of it, and a ship the size of a Golem: the search
 *  reaches the floor that is left, in whichever direction the ship fits, or says that there is none. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGarageFloorSearchLargeTest, "SCBridge.Garage.FloorSearchLarge",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGarageFloorSearchLargeTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AActor* Floor = World->SpawnActor<AActor>();
    UBoxComponent* Slab = NewObject<UBoxComponent>(Floor);
    Floor->SetRootComponent(Slab);
    Slab->SetBoxExtent(FVector(18200, 12800, 50));
    Slab->SetRelativeLocation(FVector(0, 0, -50));
    Slab->SetCollisionProfileName(TEXT("BlockAll"));
    Slab->RegisterComponent();
    FSCVehiclePlacementQuery Query;
    Query.LocalEnvelope = FBox(FVector(-1095, -405, -300), FVector(1095, 405, 870));
    Query.SearchArea = FBox(FVector(-18200, -12800, 0), FVector(18200, 12800, 0));

    // 32 m are free at one end, further away than 60,000 other positions.
    Query.KeepOut = {FBox(FVector(-18200, -12800, 0), FVector(15000, 12800, 3000))};
    const FSCVehiclePlacementResult Far = FSCVehiclePlacement::FindFreeFloor(World, Query);
    TestTrue(TEXT("the far end of the floor is found: ") + Far.Reason, Far.bFound);
    TestTrue(TEXT("... in the preferred direction"), FMath::IsNearlyZero(Far.Transform.Rotator().Yaw, 0.01));
    TestTrue(TEXT("... clear of the pad and on the floor"), Far.Transform.GetLocation().X >= 15000 + 1095 + Query.ClearanceCm
        && Far.Transform.GetLocation().X <= 18200 - 1095 * 0.9);

    // 20 m are free there: the ship fits only across.
    Query.KeepOut[0].Max.X = 16200;
    const FSCVehiclePlacementResult Across = FSCVehiclePlacement::FindFreeFloor(World, Query);
    TestTrue(TEXT("a place across is found: ") + Across.Reason, Across.bFound);
    TestTrue(TEXT("... turned by a quarter"), FMath::IsNearlyEqual(FMath::Abs(Across.Transform.Rotator().Yaw), 90.0, 0.01));

    // 6 m are free: none in any direction, and that is known, not given up.
    Query.KeepOut[0].Max.X = 17600;
    const FSCVehiclePlacementResult None = FSCVehiclePlacement::FindFreeFloor(World, Query);
    TestFalse(TEXT("no place"), None.bFound);
    TestTrue(TEXT("... and the search says so: ") + None.Reason, None.Reason.StartsWith(TEXT("no free floor")));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCGaragePreparedDetailsTest, "SCBridge.Garage.PreparedDetails",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCGaragePreparedDetailsTest::RunTest(const FString&)
{
    // The records as DataCore answers them (WP-O1-4b-3c: the prep step reads them as the Garage does).
    FSCGarageShipDetails D;
    FString Maker;
    TestTrue(TEXT("a class record reads"), USCGarageSubsystem::ReadClassDetails(
        TEXT("{\"vehicleRole\": \"Heavy Freight\", \"Components\": [{\"Other\": 1}, {\"AttachDef\": {\"Manufacturer\": \"SCItemManufacturer.CRUS\", \"Size\": 6}}]}"),
        D, Maker));
    TestEqual(TEXT("... its role"), D.Role, FString(TEXT("Heavy Freight")));
    TestEqual(TEXT("... its size (the first AttachDef's)"), D.Size, FString(TEXT("6")));
    TestEqual(TEXT("... its manufacturer reference"), Maker, FString(TEXT("SCItemManufacturer.CRUS")));
    FSCGarageShipDetails Keyed;
    USCGarageSubsystem::ReadClassDetails(TEXT("{\"vehicleRole\": \"@vehicle_role_key\"}"), Keyed, Maker);
    TestTrue(TEXT("a localisation key is no role"), Keyed.Role.IsEmpty());
    TestTrue(TEXT("... and no manufacturer"), Maker.IsEmpty());
    TestFalse(TEXT("a record that does not read"), USCGarageSubsystem::ReadClassDetails(TEXT("not json"), Keyed, Maker));
    TestEqual(TEXT("a manufacturer's code"), USCGarageSubsystem::ReadManufacturerCode(TEXT("{\"Code\": \"CRUS\"}")), FString(TEXT("CRUS")));
    TestTrue(TEXT("... none"), USCGarageSubsystem::ReadManufacturerCode(TEXT("{}")).IsEmpty());

    // The table round-trips (a scratch file, not the prepared one).
    const FString File = FPaths::ProjectSavedDir() / TEXT("Temp") / TEXT("garage_details_test.json");
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
    TMap<FString, FSCGarageShipDetails> Table;
    D.Manufacturer = TEXT("CRUS");
    Table.Add(TEXT("CRUS_Starlifter_C2"), D);
    FString Error;
    TestTrue(TEXT("the table saves"), USCGarageSubsystem::SavePreparedDetails(Table, Error, File));
    TMap<FString, FSCGarageShipDetails> Back;
    TestTrue(TEXT("... and loads"), USCGarageSubsystem::LoadPreparedDetails(Back, File));
    const FSCGarageShipDetails* Row = Back.Find(TEXT("CRUS_Starlifter_C2"));
    TestTrue(TEXT("... the ship's row"), Row && Row->Manufacturer == TEXT("CRUS") && Row->Role == TEXT("Heavy Freight") && Row->Size == TEXT("6"));
    FFileHelper::SaveStringToFile(TEXT("{\"DRAK_Golem\": {}}"), *File);
    TestFalse(TEXT("a row without its fields does not read"), USCGarageSubsystem::LoadPreparedDetails(Back, File));
    FFileHelper::SaveStringToFile(TEXT("{\"DRAK_Golem\": {\"manufacturer\": \"DRAK\", \"role\": \"\", \"size\": 2}}"), *File);
    TestFalse(TEXT("... nor one with a number for a string"), USCGarageSubsystem::LoadPreparedDetails(Back, File));
    FFileHelper::SaveStringToFile(TEXT("{\"DRAK_Golem\": {\"manufacturer\": \"DRAK\", \"role\": \"\", \"size\": \"2\", \"fleet\": 0}}"), *File);
    TestFalse(TEXT("... nor one with a number for the fleet flag"), USCGarageSubsystem::LoadPreparedDetails(Back, File));
    FFileHelper::SaveStringToFile(TEXT("{\"DRAK_Golem\": 3}"), *File);
    TestFalse(TEXT("... nor one that is no object"), USCGarageSubsystem::LoadPreparedDetails(Back, File));
    // A save that did not finish: the table set aside is read, and the next save keeps its rows.
    IFileManager::Get().Delete(*File);
    FFileHelper::SaveStringToFile(TEXT("{\"DRAK_Golem\": {\"manufacturer\": \"DRAK\", \"role\": \"\", \"size\": \"2\"}}"), *(File + TEXT(".older")));
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*(File + TEXT(".older"))); };
    TestTrue(TEXT("the set-aside table reads"), USCGarageSubsystem::LoadPreparedDetails(Back, File) && Back.Contains(TEXT("DRAK_Golem")));
    Back.Add(TEXT("CRUS_Starlifter_C2"), D);
    TestTrue(TEXT("... a save after it"), USCGarageSubsystem::SavePreparedDetails(Back, Error, File));
    TestTrue(TEXT("... keeps its rows"), USCGarageSubsystem::LoadPreparedDetails(Back, File) && Back.Contains(TEXT("DRAK_Golem")) &&
                                         Back.Contains(TEXT("CRUS_Starlifter_C2")) && !IFileManager::Get().FileExists(*(File + TEXT(".older"))));
    TMap<FString, FSCGarageShipDetails> None;
    TestFalse(TEXT("no table: nothing"), USCGarageSubsystem::LoadPreparedDetails(None, File + TEXT(".missing")) || !None.IsEmpty());
    return !HasAnyErrors();
}
#endif
