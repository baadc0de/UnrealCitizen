// WP-I1-4 tests: the package fields of the interaction feedback (`hover_images[]`, `usable_interactions[]`) and the light
// panel's choice of the hover render for the row under the crosshair.
#if WITH_DEV_AUTOMATION_TESTS
#include "SCPackageReader.h"
#include "SCPackageSource.h"
#include "SCFloorPanel.h"
#include "SCVehicle.h"
#include "SCFirstPersonCharacter.h"
#include "SCViewerShell.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderInteractionFeedbackTest, "SCBridge.Reader.InteractionFeedbackFields",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderInteractionFeedbackTest::RunTest(const FString&)
{
    class FSource : public FSCPackageSource
    {
    public:
        FString Text;
        bool Exists(const FString& Path) const override { return Path == TEXT("scene.json"); }
        bool ReadBytes(const FString& Path, TArray<uint8>& Out, FString& Error) const override
        {
            FTCHARToUTF8 Utf8(*Text);
            Out.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
            return true;
        }
        TArray<FString> ListFiles(const FString&) const override { return {TEXT("scene.json")}; }
    } Source;
    // Synthetic names; the shapes of cache format 43.
    Source.Text = TEXT(R"({"version":2,"export_kind":"Decomposed","root_entity":{"entity_name":"Ship"},
      "interiors":[{"name":"hold","container_transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],
        "placements":[
          {"cgf_path":"pad.cgf","entity_id":"pad","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],
           "ui_bindings":[{"binding_kind":"physical","generated_image_path":"Data/UI/pad.png","image_size_px":[100,100],
             "buttons":[{"node":"DoorButton","interaction":"OpenDoor","rect_px":[0,0,100,70]}],
             "state_images":[{"state_type":"DoorOpenState","state":"DoorOpened","generated_image_path":"Data/UI/pad_open.png"},
               {"state_type":"LightState","state":"LightsLow","generated_image_path":"Data/UI/pad_low.png","buttons":[{"node":"Shelf","interaction":"LightsOn","rect_px":[0,80,50,20]}]},
               {"state_type":"PowerState","state":"PowerLost","generated_image_path":"Data/UI/pad_dead.png","buttons":[]}],
             "hover_images":[{"node":"DoorButton","states":[],"generated_image_path":"Data/UI/pad__hover_doorbutton.png"},
               {"node":"DoorButton","states":[{"state_type":"DoorOpenState","state":"DoorOpened"}],"generated_image_path":"Data/UI/pad_open__hover_doorbutton.png"},
               {"node":"","states":[],"generated_image_path":"Data/UI/unnamed.png"}]}]},
          {"cgf_path":"bed.cgf","entity_id":"bed","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],
           "usable_interactions":["Rest","Perch",""],
           "usable":{"archetype":"Bed","slots":[
             {"helper":"$place","points":[0,4],"view_limits":{"min_yaw":-30,"max_yaw":60},
              "exit":{"interaction":"Leave","on_input":true,"on_movement":true},
              "uses":[
                {"interaction":"Rest","stance":"ProneBack","actions":[
                  {"state":"enter","layers":[{"layer":0,"animation":"rest_left","speed":1.5,"blend_in":0.2}],"procedurals":[{"type":"PositionAdjust","blend":0.4}]},
                  {"state":"enter","layers":[{"layer":0,"animation":"rest_right"}]},
                  {"state":"idle","layers":[{"layer":0,"animation":"rest_idle"}]},
                  {"state":"exit","layers":[{"layer":0,"animation":"rest_out"}]}]},
                {"interaction":"Perch","stance":"Seated","actions":[{"state":"enter","layers":[{"layer":0,"animation":"perch_in"}]}]}]},
             {"helper":"$unused","points":[1],"uses":[]}]},
           "interaction_points":[{"index":4,"helper_name":"$IP_a","radius":1.6,"interactions":[{"name":"Rest","display_name":"Rest","primary":false},
             {"name":"Leave","display_name":"Leave","primary":false}]}]}]}]})");
    FSCSceneManifest M;
    FString Error;
    if (!TestTrue(TEXT("reads: ") + Error, FSCPackageReader::Read(Source, M, Error)) || !TestEqual(TEXT("interior"), M.Interiors.Num(), 1) ||
        !TestEqual(TEXT("placements"), M.Interiors[0].Placements.Num(), 2))
        return false;
    const FSCSceneInstance& Pad = M.Interiors[0].Placements[0];
    if (TestEqual(TEXT("binding"), Pad.UiBindings.Num(), 1))
    {
        const TArray<FSCUiHoverImage>& H = Pad.UiBindings[0].HoverImages;
        if (TestEqual(TEXT("hover images (one without a node dropped)"), H.Num(), 2))
        {
            TestEqual(TEXT("the default's hover: no state key"), H[0].StateKey(), FString());
            TestEqual(TEXT("a state's hover: its state key"), H[1].StateKey(), FString(TEXT("DoorOpenState.DoorOpened")));
            TestEqual(TEXT("as the state image's key"), H[1].StateKey(), Pad.UiBindings[0].StateImages[0].Key());
            TestEqual(TEXT("face key"), FSCUiHoverImage::FaceKey(H[1].Node, H[1].StateKey()), FString(TEXT("DoorButton|DoorOpenState.DoorOpened")));
        }
        // Cache format 62: a state's own buttons. None listed: the default render's hold; an empty list: the state has none.
        const TArray<FSCUiStateImage>& S = Pad.UiBindings[0].StateImages;
        if (TestEqual(TEXT("state images"), S.Num(), 3))
        {
            TestTrue(TEXT("a state with the default's buttons"), !S[0].bOwnButtons && S[0].Buttons.IsEmpty());
            TestTrue(TEXT("a state with its own"), S[1].bOwnButtons && S[1].Buttons.Num() == 1 && S[1].Buttons[0].Interaction == TEXT("LightsOn") &&
                                                       S[1].Buttons[0].RectPx.Max.Equals(FVector2D(50, 100)));
            TestTrue(TEXT("a state without buttons"), S[2].bOwnButtons && S[2].Buttons.IsEmpty());
        }
    }
    const FSCSceneInstance& Bed = M.Interiors[0].Placements[1];
    TestTrue(TEXT("usable interactions (an empty name dropped)"),
             Bed.UsableInteractions == TArray<FName>{FName(TEXT("Rest")), FName(TEXT("Perch"))});
    TestTrue(TEXT("not a usable"), Pad.UsableInteractions.IsEmpty() && Pad.UsableSlots.IsEmpty());
    // Cache format 56 (WP-P6-4): its places. One without a use, and a use that cannot be left again, are left out.
    TestTrue(TEXT("the point's number in the entity's list"), Bed.InteractionPoints.Num() == 1 && Bed.InteractionPoints[0].Index == 4);
    if (TestTrue(TEXT("one place with one use"), Bed.UsableSlots.Num() == 1 && Bed.UsableSlots[0].Uses.Num() == 1))
    {
        FSCUsableSlot Slot = Bed.UsableSlots[0];
        TestTrue(TEXT("place"), Slot.Helper == TEXT("$place") && Slot.Points == TArray<int32>{0, 4} && Slot.ExitInteraction == TEXT("Leave") && Slot.bExitOnMovement);
        TestTrue(TEXT("limits of the view"), Slot.MinYaw.Get(0) == -30 && Slot.MaxYaw.Get(0) == 60 && !Slot.MinPitch && !Slot.MaxPitch);
        const FSCUsableUse& Use = Slot.Uses[0];
        if (TestTrue(TEXT("use"), Use.Interaction == TEXT("Rest") && Use.Stance == TEXT("ProneBack") && Use.Enter.Num() == 2 && Use.Idle.Num() == 1 && Use.Exit.Num() == 1))
            TestTrue(TEXT("an option's clip"), Use.Enter[0].Animation == TEXT("rest_left") && Use.Enter[0].Speed == 1.5f && Use.Enter[0].BlendIn == .2f &&
                                                   Use.Enter[0].PositionAdjust == .4f && Use.Enter[1].Speed == 1.f);
        TArray<FString> Names;
        Slot.ClipNames(Names);
        TestTrue(TEXT("clips"), Names == TArray<FString>{TEXT("rest_left"), TEXT("rest_right"), TEXT("rest_idle"), TEXT("rest_out")});
        TestNull(TEXT("a place whose helper is not in the mesh is not used"), Slot.FindUse(4, TEXT("Rest")));
        Slot.bLocated = true;
        TestTrue(TEXT("found by its point and interaction"), Slot.FindUse(4, TEXT("Rest")) && !Slot.FindUse(1, TEXT("Rest")) && !Slot.FindUse(4, TEXT("Perch")));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCButtonPanelHoverImageTest, "SCBridge.Screens.ButtonPanelHoverImage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCButtonPanelHoverImageTest::RunTest(const FString&)
{
    FSCFloorPanel P;
    P.Kind = ESCPanelKind::Buttons;
    P.DefaultImage = TEXT("default.png");
    FSCUiStateImage Alarm;
    Alarm.ImagePath = TEXT("alarm.png");
    Alarm.States = {TEXT("LightState.LightsAlarm")};
    P.StateImages = {Alarm};
    P.Layout.Options = {{INDEX_NONE, TEXT("LightsOn"), TEXT("On"), FBox2D(FVector2D(0, 0), FVector2D(1, 0.5)), TEXT("OnButton")},
                        {INDEX_NONE, TEXT("LightsAlarm"), TEXT("Alarm"), FBox2D(FVector2D(0, 0.5), FVector2D(1, 1)), TEXT("AlarmButton")}};
    auto Hover = [](const TCHAR* Node, std::initializer_list<const TCHAR*> States, const TCHAR* Path) {
        FSCUiHoverImage H;
        H.Node = Node;
        for (const TCHAR* S : States) H.States.Add(S);
        H.ImagePath = Path;
        return H;
    };
    P.HoverImages = {Hover(TEXT("OnButton"), {}, TEXT("default__on.png")), Hover(TEXT("AlarmButton"), {}, TEXT("default__alarm.png")),
                     Hover(TEXT("OnButton"), {TEXT("LightState.LightsAlarm")}, TEXT("alarm__on.png"))};
    TestEqual(TEXT("the default render, its row aimed at"), P.HoverImageFor(TEXT("default.png"), 1), FString(TEXT("default__alarm.png")));
    TestEqual(TEXT("a state's render keeps its state"), P.HoverImageFor(TEXT("alarm.png"), 0), FString(TEXT("alarm__on.png")));
    TestEqual(TEXT("no hover render of that state and row: none (our frame)"), P.HoverImageFor(TEXT("alarm.png"), 1), FString());
    TestEqual(TEXT("no row aimed at"), P.HoverImageFor(TEXT("default.png"), INDEX_NONE), FString());
    TestEqual(TEXT("an image the panel does not list"), P.HoverImageFor(TEXT("other.png"), 0), FString());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPadDoorButtonTest, "SCBridge.Screens.PadDoorButton",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPadDoorButtonTest::RunTest(const FString&)
{
    // A pad's buttons and state machine as the C2 exports them (synthetic names): the lock and light buttons set the pad's
    // own states, the door button's open/close acts on the door.
    auto Button = [](const TCHAR* Node, const TCHAR* I) { return FSCUiButton{Node, FName(I), FBox2D(FVector2D(0, 0), FVector2D(1, 1))}; };
    const TArray<FSCUiButton> Buttons = {Button(TEXT("Shelf"), TEXT("Latch")), Button(TEXT("Big"), TEXT("Swing")), Button(TEXT("Big"), TEXT("Unswing"))};
    FSCUiStateType Lock;
    Lock.Name = TEXT("LockState");
    Lock.Transitions = {{FString(), TEXT("Latch"), TEXT("Latched")}};
    FSCUiStateType Open; // set only by the door's own events
    Open.Name = TEXT("OpenState");
    Open.Transitions = {{TEXT("Closed"), TEXT("SyncOpen"), TEXT("Opening")}};
    TestEqual(TEXT("the button that sets none of the pad's states"), FSCPanelAim::DoorButtonOf(Buttons, {Lock, Open}), FString(TEXT("Big")));
    TestEqual(TEXT("every button sets one: none"), FSCPanelAim::DoorButtonOf({Buttons[0]}, {Lock, Open}), FString());
    return !HasAnyErrors();
}

// WP-O1-2 review: F1 on the first-person character opens the application's menu, and nothing while no application
// registered one (the viewer): the player keeps moving and looking.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCMenuNeedsApplicationTest, "SCBridge.Interaction.MenuNeedsApplication",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCMenuNeedsApplicationTest::RunTest(const FString&)
{
    const bool bHadMenu = SCViewerShell::HasMenu();
    const FText Registered = SCViewerShell::MenuName();
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Character = World->SpawnActor<ASCFirstPersonCharacter>(ASCFirstPersonCharacter::StaticClass(), FTransform(FVector(0, 0, 5000)), Params);
    if (TestNotNull(TEXT("character"), Character))
    {
        SCViewerShell::ClearMenu();
        Character->SetMenuOpen(true);
        TestFalse(TEXT("without an application menu F1 opens nothing"), Character->bMenuOpen);
        SCViewerShell::SetMenu(FText::FromString(TEXT("Test menu")));
        Character->SetMenuOpen(true);
        TestTrue(TEXT("with one it opens"), Character->bMenuOpen);
        Character->SetMenuOpen(false);
        TestFalse(TEXT("and closes"), Character->bMenuOpen);
    }
    SCViewerShell::ClearMenu();
    if (bHadMenu) SCViewerShell::SetMenu(Registered);
    World->DestroyWorld(false);
    return !HasAnyErrors();
}
#endif
