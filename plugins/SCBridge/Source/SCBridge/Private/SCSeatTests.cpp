// Seat route admission and collision at the point where walking resumes (WP-P6).
#include "Misc/AutomationTest.h"
#include "SCSeatRuntime.h"
#include "SCFirstPersonCharacter.h"
#include "SCVehicle.h"
#include "SCClipCatalog.h"
#include "SCRigComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatRouteActionsTest, "SCBridge.Seat.RouteActions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatRouteActionsTest::RunTest(const FString&)
{
    const TArray<FName> States = {TEXT("Enter"), TEXT("Retract"), TEXT("Select"), TEXT("Idle"), TEXT("Deselect"), TEXT("Deploy"), TEXT("Exit")};
    FSCSeatEntrance Entrance;
    Entrance.Enter.FragmentTags = Entrance.Exit.FragmentTags = TEXT("Canopy");
    auto Add = [](FSCSeatDefinition& Seat, FName State, FName Animation) -> FSCSeatAction& {
        FSCSeatAction& Action = Seat.Actions.AddDefaulted_GetRef();
        Action.State = State;
        Action.Animation = Animation;
        Action.QueryTags = {TEXT("ship"), State, TEXT("Canopy")};
        return Action;
    };
    // A seat with all seven, but for one state: that one plays nothing (Empty) or is not there.
    auto Seat = [&](FName Other, bool bEmpty) {
        FSCSeatDefinition Out;
        for (const FName State : States)
            if (State != Other) Add(Out, State, TEXT("clip"));
            else if (bEmpty) Add(Out, State, NAME_None);
        return Out;
    };
    TMap<FName, FSCSeatAction> Actions;
    TestTrue(TEXT("all seven: a route"), FSCSeatRuntime::RouteActions(Seat(NAME_None, false), Entrance, Actions) && Actions.Num() == 7);
    for (const FName State : States)
    {
        const bool bPassage = State == TEXT("Select") || State == TEXT("Deselect");
        TestEqual(FString::Printf(TEXT("%s plays nothing"), *State.ToString()), FSCSeatRuntime::RouteActions(Seat(State, true), Entrance, Actions), bPassage);
        if (bPassage) TestTrue(TEXT("it is kept as one that plays nothing"), Actions.FindChecked(State).PlaysNothing());
        TestFalse(FString::Printf(TEXT("without %s"), *State.ToString()), FSCSeatRuntime::RouteActions(Seat(State, false), Entrance, Actions));
    }
    // One that plays counts before one that does not, whichever comes first; a clip that does not run counts as neither.
    FSCSeatDefinition Both = Seat(TEXT("Select"), true);
    Add(Both, TEXT("Select"), TEXT("select")).Speed = 0.f;
    TestTrue(TEXT("a clip at speed 0 does not replace it"), FSCSeatRuntime::RouteActions(Both, Entrance, Actions) && Actions.FindChecked(TEXT("Select")).PlaysNothing());
    Add(Both, TEXT("Select"), TEXT("select"));
    Add(Both, TEXT("Select"), NAME_None);
    TestTrue(TEXT("a clip that plays does"), FSCSeatRuntime::RouteActions(Both, Entrance, Actions) && Actions.FindChecked(TEXT("Select")).Animation == TEXT("select"));
    // Enter and Exit are the entrance's own.
    FSCSeatDefinition Elsewhere = Seat(TEXT("Enter"), false);
    Add(Elsewhere, TEXT("Enter"), TEXT("clip")).QueryTags = {TEXT("ship"), TEXT("Enter"), TEXT("ZeroG")};
    TestFalse(TEXT("another entrance's Enter"), FSCSeatRuntime::RouteActions(Elsewhere, Entrance, Actions));

    FSCSeatDefinition Direct = Seat(TEXT("Deploy"), false);
    Direct.Actions.RemoveAll([](const FSCSeatAction& Action) { return Action.State == TEXT("Retract"); });
    Entrance.Enter.SkipState = Entrance.Exit.SkipState = TEXT("SkipBoth");
    TestTrue(TEXT("direct entry and exit need neither rig transition"),
        FSCSeatRuntime::RouteActions(Direct, Entrance, Actions) && Actions.Num() == 5);
    Entrance.Exit.SkipState = TEXT("SkipRetract");
    TestFalse(TEXT("exit still needs Deploy and blocked-exit recovery"), FSCSeatRuntime::RouteActions(Direct, Entrance, Actions));
    Entrance.Exit.SkipState = TEXT("SkipBoth");
    Entrance.Enter.SkipState = TEXT("SkipDeploy");
    TestFalse(TEXT("entry still needs Retract"), FSCSeatRuntime::RouteActions(Direct, Entrance, Actions));
    Entrance.Enter.SkipState = TEXT("Unrecognized");
    TestFalse(TEXT("unknown skip state refuses even a seat with all actions"),
        FSCSeatRuntime::RouteActions(Seat(NAME_None, false), Entrance, Actions));

    Entrance.Enter.SkipState = Entrance.Exit.SkipState = NAME_None;
    FSCSeatDefinition Local = Seat(NAME_None, false);
    Local.bAnimationBasedTransition = true;
    Local.Actions.RemoveAll([](const FSCSeatAction& Action) {
        return Action.State != TEXT("Enter") && Action.State != TEXT("Idle") && Action.State != TEXT("Exit");
    });
    for (FSCSeatAction& Action : Local.Actions) Action.QueryTags.RemoveAt(0);
    TestTrue(TEXT("a template-free seat can author traversal and idle only"),
        FSCSeatRuntime::RouteActions(Local, Entrance, Actions) && Actions.Num() == 7 && Actions.FindChecked(TEXT("Deploy")).PlaysNothing());
    Local.Actions.RemoveAll([](const FSCSeatAction& Action) { return Action.State == TEXT("Idle"); });
    TestFalse(TEXT("a template-free seat still needs an authored occupied body pose"), FSCSeatRuntime::RouteActions(Local, Entrance, Actions));

    FSCSeatDefinition LookOnly = Seat(TEXT("Idle"), false);
    LookOnly.bLookOnlyIdle = true;
    TestTrue(TEXT("an authored look-only Idle can hold Select's body pose"),
        FSCSeatRuntime::RouteActions(LookOnly, Entrance, Actions) && !Actions.Contains(TEXT("Idle")));
    LookOnly.Actions.FindByPredicate([](const FSCSeatAction& A) { return A.State == TEXT("Select"); })->Animation = NAME_None;
    TestFalse(TEXT("a look-only Idle still needs a Select body clip"), FSCSeatRuntime::RouteActions(LookOnly, Entrance, Actions));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatConditionsTest, "SCBridge.Seat.EntranceConditions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatConditionsTest::RunTest(const FString&)
{
    const FName Yes = TEXT("True"), No = TEXT("False"), Idle = TEXT("idle"), Landed = TEXT("landed"), ZeroG = TEXT("zero_g"), Docked = TEXT("docked"),
                Quantum = TEXT("in_quantum");
    // The sets of the game's data: the ladder of a parked ship (Gladius, M50), the way in from space, the docking collar.
    const TMap<FName, FName> Ladder = {{Idle, Yes}, {Landed, Yes}, {ZeroG, No}}, Eva = {{Idle, Yes}, {Quantum, No}, {Landed, No}, {ZeroG, Yes}, {Docked, No}},
                             Collar = {{Docked, Yes}, {Idle, Yes}, {Landed, No}};
    auto Check = [&](const TCHAR* What, bool bIdle, bool bSpace, bool bLadder, bool bEva) {
        TestEqual(FString::Printf(TEXT("%s: the ladder"), What), FSCSeatRuntime::ConditionsHold(Ladder, bIdle, bSpace), bLadder);
        TestEqual(FString::Printf(TEXT("%s: from space"), What), FSCSeatRuntime::ConditionsHold(Eva, bIdle, bSpace), bEva);
        TestFalse(FString::Printf(TEXT("%s: the docking collar"), What), FSCSeatRuntime::ConditionsHold(Collar, bIdle, bSpace));
        TestTrue(FString::Printf(TEXT("%s: no condition"), What), FSCSeatRuntime::ConditionsHold({}, bIdle, bSpace));
        TestFalse(FString::Printf(TEXT("%s: an unknown condition"), What), FSCSeatRuntime::ConditionsHold({{TEXT("landing_gear_up"), No}}, bIdle, bSpace));
    };
    Check(TEXT("parked"), true, false, true, false);
    Check(TEXT("moving under gravity"), false, false, false, false);
    Check(TEXT("at rest in space"), true, true, false, true);
    Check(TEXT("moving in space"), false, true, false, false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatStandingPlaceTest, "SCBridge.Seat.StandingPlace", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatStandingPlaceTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AActor* Owner = World->SpawnActor<AActor>();
    auto Block = [&](FVector Lo, FVector Hi, AActor* Blocker = nullptr) {
        auto* Box = NewObject<UBoxComponent>(Blocker ? Blocker : Owner);
        Box->SetBoxExtent((Hi - Lo) / 2);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetWorldLocation((Lo + Hi) / 2);
        Box->RegisterComponentWithWorld(World);
        return Box;
    };
    // A floor at height 0; a capsule of 34 x 88 cm stands with its centre at 88.
    Block(FVector(-500, -500, -50), FVector(500, 500, 0));
    const FCollisionShape Capsule = FCollisionShape::MakeCapsule(34, 88);
    auto Place = [&](double Feet, double X = 0) {
        return FSCSeatRuntime::StandingPlace(*World, Capsule, FCollisionQueryParams::DefaultQueryParam, FVector(X, 0, Feet + 88), 45.f, .7f);
    };
    const TOptional<FVector> Above = Place(10), Sunk = Place(-21), Deep = Place(-46);
    TestTrue(TEXT("above the floor: where the motion ends"), Above && FMath::IsNearlyEqual(Above->Z, 98., .01));
    TestTrue(TEXT("21 cm into the floor (the Gladius): on it"), Sunk && Sunk->Z > 88 && Sunk->Z < 91);
    TestFalse(TEXT("more than a step into the floor: no place"), Deep.IsSet());
    // A ceiling that leaves no room to stand on that floor; one that does, though not a step higher; a wall beside the end.
    UBoxComponent* Ceiling = Block(FVector(-100, -100, 160), FVector(100, 100, 170));
    TestFalse(TEXT("no room under a ceiling"), Place(-21).IsSet());
    Ceiling->DestroyComponent();
    Ceiling = Block(FVector(-100, -100, 190), FVector(100, 100, 200));
    TestTrue(TEXT("room under a low overhang"), Place(-21).IsSet());
    Ceiling->DestroyComponent();
    Block(FVector(320, -100, 0), FVector(340, 100, 300));
    TestFalse(TEXT("in a wall"), Place(-21, 330).IsSet());

    const FVector Rim(30, 250, 90), Approach(120, 250, 90);
    Block(FVector(0, 200, 0), FVector(18, 300, 300));
    auto ExitAtRim = [&] {
        return FSCSeatRuntime::ExitStandingPlace(*World, Capsule, FCollisionQueryParams::DefaultQueryParam,
            *Owner, Rim, Approach, 45.f, .7f);
    };
    const TOptional<FVector> AtRim = ExitAtRim();
    TestTrue(TEXT("exit clears a fixed ship rim toward the approach"), AtRim && AtRim->Equals(FVector(64, 250, 90)));
    Block(FVector(25, 245, 0), FVector(35, 255, 180), World->SpawnActor<AActor>());
    TestFalse(TEXT("a separate blocking box refuses the exit"), ExitAtRim().IsSet());

    const FVector AtConsole(130, -250, 90), AtDoor(310, -250, 90);
    Block(FVector(0, -300, 0), FVector(220, -200, 300));
    auto ExitAtDoor = [&](bool bInteriorGateway) {
        return FSCSeatRuntime::ExitStandingPlace(*World, Capsule, FCollisionQueryParams::DefaultQueryParam,
            *Owner, AtConsole, AtDoor, 45.f, .7f, bInteriorGateway);
    };
    TestFalse(TEXT("a seat without an interior gateway keeps its local exit"), ExitAtDoor(false).IsSet());
    const TOptional<FVector> ThroughDoor = ExitAtDoor(true);
    TestTrue(TEXT("an interior gateway can return to the clear standing approach"), ThroughDoor && ThroughDoor->Equals(AtDoor));
    Block(FVector(280, -275, 0), FVector(350, -225, 180), World->SpawnActor<AActor>());
    TestFalse(TEXT("a box at the standing approach refuses the gateway exit"), ExitAtDoor(true).IsSet());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatAttachmentTest, "SCBridge.Seat.AttachmentOwner", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatAttachmentTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    auto Anchor = [&](FVector Location) {
        auto* Component = NewObject<USceneComponent>(Ship);
        Component->SetupAttachment(Ship->GetRootComponent());
        Component->SetRelativeLocation(Location);
        Component->RegisterComponent();
        return Component;
    };
    USceneComponent* Hull = Anchor(FVector(100, 0, 0));
    USceneComponent* Chair = Anchor(FVector(200, 0, 0));
    USceneComponent* Access = Anchor(FVector(300, 0, 0));
    Ship->RootItemAnchor = Hull;
    Ship->PortAnchors.Add(TEXT("chair"), Chair);
    Ship->PortAnchors.Add(TEXT("access"), Access);
    Ship->AttachmentHelpers.FindOrAdd(Chair).Frames.Add(TEXT("anchor"), FTransform(FVector(1, 0, 0)));
    Ship->AttachmentHelpers.FindOrAdd(Hull).Frames.Add(TEXT("anchor"), FTransform(FVector(2, 0, 0)));
    Ship->AttachmentHelpers.FindOrAdd(Access).Frames.Add(TEXT("point"), FTransform::Identity);
    Ship->Manifest.Children.SetNum(2);
    FSCSceneInstance& SeatItem = Ship->Manifest.Children[0];
    SeatItem.PortPath = {TEXT("chair")};
    SeatItem.Seat.Emplace();
    FSCSeatDefinition& Seat = SeatItem.Seat.GetValue();
    Seat.Role = ESCSeatRole::Driver;
    Seat.Attachment = TEXT("anchor");
    for (FName State : {FName(TEXT("Enter")), FName(TEXT("Select")), FName(TEXT("Idle")), FName(TEXT("Deselect")), FName(TEXT("Exit"))})
    {
        auto& Action = Seat.Actions.AddDefaulted_GetRef();
        Action.State = State;
        Action.Animation = TEXT("clip");
        Action.QueryTags = {TEXT("template"), State};
    }
    FSCSceneInstance& AccessItem = Ship->Manifest.Children[1];
    AccessItem.PortPath = {TEXT("access")};
    FSCSeatEntrance& Entrance = AccessItem.SeatEntrances.AddDefaulted_GetRef();
    Entrance.SeatPortPath = SeatItem.PortPath;
    Entrance.Enter.Interaction = TEXT("enter");
    Entrance.Exit.Interaction = TEXT("exit");
    Entrance.Enter.SkipState = Entrance.Exit.SkipState = TEXT("SkipBoth");
    FSCInteractionPoint& Point = AccessItem.InteractionPoints.AddDefaulted_GetRef();
    Point.bHasHelperTransform = true;
    Point.HelperName = TEXT("point");
    Point.Radius = 1.f;
    Point.Interactions.AddDefaulted_GetRef().Name = Entrance.Enter.Interaction;

    FSCSeatRuntime Runtime;
    auto ExpectSocket = [&](const TCHAR* Description, double X) {
        Runtime.Setup(*Ship);
        if (TestEqual(Description, Runtime.Routes.Num(), 1))
            TestEqual(Description, Runtime.Routes[0].Socket().GetLocation().X, X);
    };
    ExpectSocket(TEXT("legacy package attaches to the seat item"), 201.);
    Seat.AttachmentType = Entrance.Enter.AttachmentType = Entrance.Exit.AttachmentType = TEXT("Host");
    ExpectSocket(TEXT("Host selects the hull even when the seat has a helper with the same name"), 102.);
    Entrance.Exit.AttachmentType = TEXT("Seat");
    Runtime.Setup(*Ship);
    TestTrue(TEXT("different attachment owners require a transition between owners"), Runtime.Routes.IsEmpty());
    Entrance.Exit.AttachmentType = TEXT("Host");
    Ship->AttachmentHelpers.Remove(Hull);
    Runtime.Setup(*Ship);
    TestTrue(TEXT("absent host helper does not use a same-name seat helper"), Runtime.Routes.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatPointOptionsTest, "SCBridge.Seat.PointOptions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatPointOptionsTest::RunTest(const FString&)
{
    FSCSeatRuntime Runtime;
    USceneComponent* Access = NewObject<USceneComponent>();
    const FName Pilot(TEXT("Pilot")), Copilot(TEXT("Copilot"));
    auto Route = [&](USceneComponent* At, int32 Point, FName Interaction) {
        auto& R = Runtime.Routes.AddDefaulted_GetRef();
        R.Access = At;
        R.Point.Index = Point;
        R.Point.Interactions.AddDefaulted_GetRef().Name = Pilot;
        R.Point.Interactions.AddDefaulted_GetRef().Name = Copilot;
        R.Press.Name = Interaction;
    };
    Route(Access, 0, Copilot);
    Route(Access, 1, Pilot);
    Route(Access, 0, Pilot);
    Route(NewObject<USceneComponent>(), 0, Pilot);
    FSCSeatRuntime::FAccessOptions Options = {0, 1, 2, 3};
    Runtime.KeepPointOptions(0, Options);
    if (TestEqual(TEXT("only routes on the focused interaction point"), Options.Num(), 2))
    {
        TestEqual(TEXT("pilot is the first authored choice"), Options[0], 2);
        TestEqual(TEXT("copilot is the second authored choice"), Options[1], 0);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatBlockedExitTest, "SCBridge.Seat.ExitBlocked", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatBlockedExitTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    ASCFirstPersonCharacter* Character = World->SpawnActor<ASCFirstPersonCharacter>();
    FSCSeatRuntime Runtime;
    Runtime.Host = Ship;
    Runtime.Active = 0;
    auto& Route = Runtime.Routes.AddDefaulted_GetRef();
    Route.SeatAnchor = Route.SocketAnchor = Ship->GetRootComponent();
    Route.bStaticSocket = true;
    Route.Entrance.Name = TEXT("fixture");
    Route.Entrance.Exit.SkipState = TEXT("SkipBoth");
    Route.Actions.Add(TEXT("Select"));

    // A box moves onto the exit endpoint while the player is leaving.
    const FVector ExitCentre(250, 0, 100);
    auto* Box = NewObject<UBoxComponent>(World->SpawnActor<AActor>());
    Box->SetBoxExtent(FVector(40, 40, 90));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->SetWorldLocation(ExitCentre + FVector(0, 300, 0));
    Box->RegisterComponentWithWorld(World);
    TestTrue(TEXT("exit was clear"), FSCSeatRuntime::StandingClear(*Character, ExitCentre));
    Box->SetWorldLocation(ExitCentre);
    Character->SetActorLocation(ExitCentre, false, nullptr, ETeleportType::TeleportPhysics);
    Runtime.Phase = FSCSeatRuntime::EPhase::Exit;
    AddExpectedMessage(TEXT("SEAT_EXIT_BLOCKED route=fixture"), ELogVerbosity::Display, EAutomationExpectedMessageFlags::Contains, 1);
    Runtime.FinishExit(*Character, Route);
    TestTrue(TEXT("the exit returns to Select without a skipped rig transition"), Runtime.Phase == FSCSeatRuntime::EPhase::Select);
    TestTrue(TEXT("the body returns to the seat socket"), Character->GetActorLocation().Equals(Route.Socket().GetLocation()));
    return true;
}

namespace
{
/** An arbiter that answers every claim and release with Answer and shows View. */
class FAnsweringArbiter final : public ISCArbiter
{
public:
    FSCGrantOutcome Answer;
    FSCGrantView View;
    int32 Releases = 0;
    uint64 Generation = 0;
    TArray<uint64> Fences; // of every write
    bool IsShared() const override { return true; }
    uint64 Actor() const override { return 7; }
    uint64 SessionGeneration() const override { return Generation; }
    uint64 Claim(const FSCGrantKey&, FSCGrantDone Done, FSCGrantLost) override { return Say(Done); }
    uint64 Release(const FSCGrantKey&, FSCGrantDone Done) override { ++Releases; return Say(Done); }
    uint64 Use(const FSCGrantKey&, int64, FSCGrantDone Done) override { return Say(Done); }
    uint64 Write(const FSCGrantKey&, int64, FSCGrantDone Done) override { return Say(Done); }
    uint64 WriteAt(const FSCGrantKey&, int64, uint64 Expected, FSCGrantDone Done) override { Fences.Add(Expected); return Say(Done); }
    bool Holds(const FSCGrantKey&) const override { return false; }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override { return [this](const FSCGrantKey& Key, FSCGrantDone Done) { return Release(Key, MoveTemp(Done)); }; }
    bool Read(const FSCGrantKey&, FSCGrantView& Out) const override { Out = View; return true; }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}

private:
    uint64 Say(const FSCGrantDone& Done) const
    {
        if (Done) Done(Answer);
        return 0;
    }
};
/** A world on an answering arbiter, with a ship that shares its doors and seats, and a character. */
struct FAnsweringWorld
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FAnsweringArbiter Arbiter;
    ASCVehicle* Ship = nullptr;
    ASCFirstPersonCharacter* Character = nullptr;

    FAnsweringWorld()
    {
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        SCGrants::SetProvider([this](const UObject* Context) -> ISCArbiter* {
            if (Context && Context->GetWorld() == World) return &Arbiter;
            return Saved ? Saved(Context) : nullptr;
        });
        Ship = World->SpawnActor<ASCVehicle>();
        Ship->GrantShipId = SCGrants::Id(TEXT("ship"), TEXT("test:seat"));
        Ship->bGrantLocal = false;
        Character = World->SpawnActor<ASCFirstPersonCharacter>();
    }
    ~FAnsweringWorld()
    {
        SCGrants::SetProvider(Saved);
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    }

private:
    const TFunction<ISCArbiter*(const UObject*)> Saved = SCGrants::GetProvider();
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatGatewayFenceTest, "SCBridge.Seat.GatewayFence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatGatewayFenceTest::RunTest(const FString&)
{
    // The seat closes the shared door that it opened, and not one that somebody opened again since.
    FAnsweringWorld W;
    ASCVehicle* Ship = W.Ship;
    Ship->ClipCatalog = NewObject<USCClipCatalog>(Ship);
    USCRigComponent* Rig = NewObject<USCRigComponent>(Ship);
    Rig->SetupAttachment(Ship->GetRootComponent());
    Rig->RegisterComponent();
    FSCDoorInteraction& Door = Ship->Doors.AddDefaulted_GetRef();
    Door.Rig = Rig;
    Door.Fragment = TEXT("SCItemDoor");
    for (const FName Tag : {Door.OpenTag, Door.CloseTag}) // a door that is only heard: it moves at once
    {
        FSCClipFragment& F = Ship->ClipCatalog->SoundOnlyFragments.AddDefaulted_GetRef();
        F.Fragment = Door.Fragment;
        F.FragmentTags = {Tag};
        F.OptionId = Tag.ToString();
        F.OptionWeight = 1;
    }
    Ship->BuildShipDoors();
    FSCSeatRuntime Runtime;
    Runtime.Host = Ship;
    Runtime.Active = 0;
    FSCSeatRuntime::FRoute& Route = Runtime.Routes.AddDefaulted_GetRef();
    Route.GatewayDoors = {0};
    Route.Entrance.Gateways.AddDefaulted();
    using EPhase = FSCSeatRuntime::EPhase;
    auto Registrar = [&](bool bOpen, uint64 Epoch) {
        W.Arbiter.View.Value = SCGrants::DoorValue(bOpen, false);
        W.Arbiter.View.Epoch = Epoch;
    };
    auto Open = [&] {
        Registrar(false, 4);
        W.Arbiter.Fences.Reset();
        W.Arbiter.Answer = FSCGrantOutcome();
        W.Arbiter.Answer.bGranted = true;
        W.Arbiter.Answer.Epoch = 5;
        Runtime.StartGateways(EPhase::OpenForEnter);
        return Runtime.UpdateGateways(*W.Character, Route, true, true) && Ship->IsDoorOpen(0) && W.Arbiter.Fences == TArray<uint64>({4});
    };
    W.Arbiter.Generation = 1;
    TestTrue(TEXT("the seat opens its way in"), Open());
    Registrar(true, 9); // closed and opened by somebody else
    W.Arbiter.Answer = FSCGrantOutcome();
    Runtime.StartGateways(EPhase::CloseOnEnter);
    TestTrue(TEXT("the way in is done with"), Runtime.UpdateGateways(*W.Character, Route, true, false));
    TestTrue(TEXT("closed at the epoch of the seat's own open"), W.Arbiter.Fences == TArray<uint64>({4, 5}) && Ship->IsDoorOpen(0));

    TestTrue(TEXT("opened again"), Open());
    W.Arbiter.Generation = 2;
    Registrar(true, 5);
    Runtime.StartGateways(EPhase::CloseOnEnter);
    TestTrue(TEXT("in the next session no close follows it"), Runtime.UpdateGateways(*W.Character, Route, true, false) && W.Arbiter.Fences.Num() == 1);

    // Found open: nothing is written, and the close is fenced on the state that was found.
    for (const uint64 Since : {9, 7}) // opened again by somebody else in between, or as it was
    {
        Registrar(true, 7);
        W.Arbiter.Fences.Reset();
        W.Arbiter.Answer = FSCGrantOutcome();
        W.Arbiter.Answer.bGranted = Since == 7;
        Runtime.StartGateways(EPhase::OpenForEnter);
        TestTrue(TEXT("found open"), Runtime.UpdateGateways(*W.Character, Route, true, true) && Ship->IsDoorOpen(0) && W.Arbiter.Fences.IsEmpty());
        Registrar(true, Since);
        Runtime.StartGateways(EPhase::CloseOnEnter);
        Runtime.UpdateGateways(*W.Character, Route, true, false);
        TestTrue(TEXT("closed at the epoch it was found at"), W.Arbiter.Fences == TArray<uint64>({7}) && Ship->IsDoorOpen(0) == (Since != 7));
    }
    TestTrue(TEXT("the seat orders its gateway open"), Open());
    Ship->MarkDoorUnsettled(0);
    TestFalse(TEXT("boarding cannot continue after the gateway stops short"), Runtime.UpdateGateways(*W.Character, Route, true, true));
    TestFalse(TEXT("the interrupted boarding leaves the wait phase"), Runtime.IsActive());
    TestEqual(TEXT("the seat never reorders the interrupted door"), W.Arbiter.Fences.Num(), 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCSeatUndecidedTest, "SCBridge.Seat.UndecidedGrant", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCSeatUndecidedTest::RunTest(const FString&)
{
    // A claim or a release that nobody decided is no denial and no pose: only the registrar's word is.
    FAnsweringWorld W;
    FAnsweringArbiter& Arbiter = W.Arbiter;
    ASCVehicle* Ship = W.Ship;
    ASCFirstPersonCharacter* Character = W.Character;
    FSCGrantOutcome Unknown, Rejected, Local, Denied;
    Unknown.bUnknown = true;
    Rejected.AdmissionCode = 5;
    Local.bRefusedLocally = true;
    Denied.Holder = 9;

    auto Claim = [&](const FSCGrantOutcome& O) {
        Arbiter.Answer = O;
        FSCSeatRuntime Runtime;
        Runtime.Host = Ship;
        Runtime.Active = 0;
        Runtime.Routes.AddDefaulted_GetRef().SeatId = 11;
        Runtime.RequestSeat(*Character);
        TestTrue(TEXT("the claim is over"), Runtime.Phase == FSCSeatRuntime::EPhase::Walk && !Runtime.GrantInfo.bHeld);
        return Runtime.GrantInfo;
    };
    for (const FSCGrantOutcome& O : {Unknown, Rejected, Local})
    {
        const FSCSeatGrantState G = Claim(O);
        TestTrue(TEXT("undecided: refused, not denied"), G.Refusals == 1 && G.Denials == 0);
        TestEqual(TEXT("with its reason, and no holder"), G.Denied, FString(O.UndecidedReason()));
    }
    const FSCSeatGrantState Held = Claim(Denied);
    TestTrue(TEXT("decided: a denial by its holder"), Held.Denials == 1 && Held.Refusals == 0 && Held.Denied.Contains(TEXT("holder 9")));

    // A release rejected before admission carries no pose (bSeated is unset): the registrar's own view decides.
    auto Release = [&](const FSCGrantOutcome& O, bool bSeated, FSCSeatRuntime& Runtime) {
        Arbiter.Answer = O;
        Arbiter.View = FSCGrantView();
        Arbiter.View.bPoseKnown = true;
        Arbiter.View.bSeated = bSeated;
        Arbiter.View.Holder = bSeated ? Arbiter.Actor() : 0;
        Arbiter.View.PoseEpoch = 21;
        Runtime.SeatShip = Ship;
        Runtime.GrantInfo.bHeld = true;
        Runtime.GrantInfo.Seat = 11;
        Runtime.Cleanup = Arbiter.Releaser();
        Runtime.SubmitRelease();
        return Runtime.ResolveRelease();
    };
    using EReleased = FSCSeatRuntime::EReleased;
    AddExpectedMessage(TEXT("SEAT_RELEASE_DENIED"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
    AddExpectedMessage(TEXT("SEAT_RELEASE_BASELINE"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
    for (const FSCGrantOutcome& O : {Rejected, Local})
    {
        FSCSeatRuntime Seated, Walking;
        TestTrue(TEXT("still seated there: the seat is kept and the release goes again"),
                 Release(O, true, Seated) == EReleased::Waiting && Seated.GrantInfo.bHeld && Seated.GrantInfo.ReleaseRetries == 1);
        const int32 Before = Arbiter.Releases;
        Seated.RetryAt = 0;
        Arbiter.Answer = FSCGrantOutcome();
        Arbiter.Answer.bGranted = true;
        TestTrue(TEXT("and is confirmed"), Seated.ResolveRelease() == EReleased::Walking && Arbiter.Releases == Before + 1 && !Seated.GrantInfo.bHeld);
        TestTrue(TEXT("walking there: a baseline"), Release(O, false, Walking) == EReleased::Walking && Walking.GrantInfo.ReleaseBaselines == 1 &&
                                                         Walking.GrantInfo.PoseEpoch == 21);
    }
    return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
