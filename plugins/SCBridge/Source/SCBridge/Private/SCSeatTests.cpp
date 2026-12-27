// The seat runtime's choice of a seat's actions for an entrance (WP-P6). The pack writer has the same rule and its own test
// (crates/scviewer-core/src/interior_data_tests.rs).
#include "Misc/AutomationTest.h"
#include "SCSeatRuntime.h"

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
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
