// C2 fixes (synthetic geometry and clips; no game data):
// - SCBridge.Doors.RestStateAndToggle: a door spawns in its data state (closed: a single-procedural door holds its transition's
//   start; opened: an open/close door holds its open end), toggling plays from the current pose (no snap, also mid-stroke),
//   a single-procedural door closes by its transition backwards, item-port links move the port's door, ResetPose restores.
// - SCBridge.Doors.OpenAloneClosesInReverse: a part with an Open clip that the game times itself and no Close for it closes by
//   that clip backwards, at rest on its first frame, whether or not another item closes in the same fragment.
// - SCBridge.Doors.ReopenPlaysClip: a sensor door, a pad door and a single-procedural ramp, three cycles each: every stroke
//   plays its clip from the start of play with no jump, crosses its sound exactly once and ends with state and pose agreeing
//   (an open/close door used to resume the other fragment's stale held playhead: a snap, no sound); a door turned around
//   mid-stroke plays the new direction's start sound once; a raw clip records or forgets the door's state; ResetPose drops
//   the sensors' pending exits; a targeted layer whose rig is gone poses nothing.
// - SCBridge.Panels.ButtonPanel: the shared operable-panel mechanism on a game panel (light control): the crosshair on a
//   node of the render picks it (nothing between nodes, nothing from behind), E switches the panel's light groups to the
//   state the group's own interaction names, the panel's state machine takes the press and follows the group, and the face
//   shows the render of that state.
// - SCBridge.Panels.DoorPadLights: a door pad with a light shelf, pressed by a character: its light button switches the
//   pad's light group and leaves the door, the door's button and the lock leave the lights, the pad shows the render of both
//   states and that render's own buttons, and a pad without a link to a group offers its light button greyed.
// - SCBridge.Lift.RiderPassesPath: a moving carriage carries the capsule on it (LiftRiddenBy), the leg's path obstacles are
//   what it passes through (not the carriage, not a door, not the surface the leg ends on), and a character standing over
//   a slab that reaches into the shaft rides the whole leg at a steady height on the carriage.
// - SCBridge.Lift.HullDoor: a lift shaft's door without a mesh stands for the hull's door at the port it opens (a gateway door
//   of the lift); that door, closed, blocks the leg although its origin is elsewhere, a press that opens it is offered and
//   opens it, one that does not is refused with the door's name, and an open door, a rail beside the shaft or a part that
//   hangs between the carriage's high rails over a rider's head is no obstacle, and a rider is carried past them.
// - SCBridge.Lift.CallPoint: a call button without a mesh is used from the ground under the ship: within its radius and its
//   angle of the view, through the closed door that its press opens and not through the hull or a deck behind that door, and
//   after a door's pad or another door under the crosshair, by nobody inside the ship or on the carriage; a press calls the
//   lift down and opens the door.
// - SCBridge.Platform.Doors: an order on any door of a loading platform moves its gates and the platform one after another,
//   with the light group in transit meanwhile and every pad showing doors on their way; turned round on the way it goes back;
//   a pose reset ends it.
// - SCBridge.Platform.Registrar: two instances of one hangar on one registrar: a loading platform is one door there. A lock
//   written before any order moves nothing, an open one reaches the others, one that joins and one that was reset, front gate
//   included; a lock, a use and a lift of any door refuse an order of each.
// - SCBridge.Platform.CargoAccess: a cargo access asked for while the platform starts to close turns it round.
// - SCBridge.Reader.C2FixesFields: the cache-format-39 fields reach the records (and format 40's interaction_distance).
// - SCBridge.Doors.ExteriorPanelReach: a door panel high on the outside of a closed door (the C2's ramp and hatch pads,
//   3.5-4 m from a standing player's eye) resolves to its door from as far as its own UI is operated (PanelReach, the
//   game's render-to-texture interactionDistance), not beyond, not through an occluder; anything that is not a panel keeps
//   the 3 m reach; E on it plays the door like the interior pad.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SCVehicle.h"
#include "SCShipLinkSubsystem.h"
#include "SCViewerSubsystem.h"
#include "Engine/GameInstance.h"
#include "SCEnvironment.h"
#include "SCEnvironmentAccess.h"
#include "SCGrants.h"
#include "SCAudioSystem.h"
#include "SCAudioSource.h"
#include "SCLights.h"
#include "SCLift.h"
#include "SCVehicleLifts.h"
#include "SCRigComponent.h"
#include "SCClipCatalog.h"
#include "SCSkeletonBuilder.h"
#include "SCPackageReader.h"
#include "SCPackageSource.h"
#include "SCFirstPersonCharacter.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "HAL/IConsoleManager.h"
#include "StaticMeshAttributes.h"

namespace
{
/** A rig of one bone ("Bone", index 1) and its clips: keys of the bone's X position, one per frame at 10 fps. */
USCRigComponent* AddRig(ASCVehicle* V, const TCHAR* Owner)
{
    FSCDerivedMesh Data;
    FSCRigNode Node;
    Node.SourceName = TEXT("Bone");
    Data.RigNodes.Add(Node);
    USkeleton* Skeleton;
    USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, V, Skeleton);
    FString Error;
    FSCSkeletalMeshImporter::Build(Data, Mesh, Error);
    auto* Rig = NewObject<USCRigComponent>(V);
    V->AddInstanceComponent(Rig);
    Rig->SetSkeletalMesh(Mesh);
    Rig->OwnerEntity = Owner;
    Rig->RegisterComponent();
    Rig->ResetPose();
    V->Rigs.Add(Rig);
    V->SkeletalMeshes.Add(Mesh);
    return Rig;
}
void AddClip(ASCVehicle* V, USCRigComponent* Rig, const TCHAR* Id, FName Tag, std::initializer_list<double> Xs)
{
    FSCImportedClip Clip;
    Clip.Id = Id;
    Clip.Fps = 10;
    Clip.LastFrame = int32(Xs.size()) - 1;
    FSCClipBinding Binding;
    Binding.Mesh = Rig->GetSkeletalMeshAsset();
    FSCBoneTrack Track;
    Track.Bone = 1;
    Track.bPosition = true;
    Track.Fps = 10;
    for (const double X : Xs) Track.Keys.Add(FTransform(FVector(X, 0, 0)));
    Binding.Tracks.Add(Track);
    Clip.Bindings.Add(Binding);
    FSCClipFragment F;
    F.Fragment = TEXT("SCItemDoor");
    F.FragmentTags.Add(Tag);
    F.Scopes = {TEXT("SCItemDoor")};
    F.Speed = 1;
    F.OptionWeight = 1;
    F.AnimationNames.Add(Clip.Id);
    F.OptionId = Clip.Id.ToString();
    Clip.Fragments.Add(F);
    V->ClipCatalog->Clips.Add(Clip);
}
double BoneX(const USCRigComponent* Rig) { return Rig->LocalPose.IsValidIndex(1) ? Rig->LocalPose[1].GetTranslation().X : -1; }
const FSCClipPlayback* Playing(const ASCVehicle* V, const USCRigComponent* Rig)
{
    return V->Playback.FindByPredicate([&](const FSCClipPlayback& P) { return P.TargetRig.Get() == Rig; });
}
TSharedPtr<FJsonObject> ParseJson(const FString& Text)
{
    TSharedPtr<FJsonObject> O;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O);
    return O;
}
/** A light group "lg" of interior 0 that links "chip": what it receives (its linking tags) and the light state each ends in. */
FSCLightGroup TestLightGroup()
{
    return {0, TEXT("lg"), TEXT("LG_Test"), {TEXT("chip")},
            {{TEXT("Override Disabled"), FString(), TEXT("DisableOverride")},
             {TEXT("Default Override"), TEXT("/Interaction/LightGroup/SetDefault"), TEXT("Default")},
             {TEXT("Auxiliary Override"), TEXT("/Interaction/LightGroup/SetAuxiliary"), TEXT("Auxiliary")},
             {TEXT("Emergency Override"), TEXT("/Interaction/LightGroup/SetEmergency"), TEXT("Emergency")}},
            FString()};
}
/** A light of Group in interior 0 with the authored states of Json. */
UPointLightComponent* AddGroupLight(ASCVehicle* V, const TCHAR* Group, const TCHAR* Json)
{
    auto* L = NewObject<UPointLightComponent>(V);
    L->SetupAttachment(V->GetRootComponent());
    L->RegisterComponent();
    FSCImportedLightState S;
    S.Component = L;
    S.GroupEntityId = Group;
    S.Interior = 0;
    S.Json = ParseJson(Json);
    FSCLights::AuthorStates(S); // as the import does
    V->LightStates.Add(S);
    return L;
}
/** The panels' light states: LightState follows the group, LightSwitchState the panel's own presses. */
TArray<FSCUiStateType> TestLightStates()
{
    FSCUiStateType Light;
    Light.Name = TEXT("LightState");
    Light.DefaultState = TEXT("LightsOn");
    Light.Linked = {{TEXT("/State/LightGroup/Default"), TEXT("LightsOn")}, {TEXT("/State/LightGroup/Auxiliary"), TEXT("LightsLow")},
                    {TEXT("/State/LightGroup/Emergency"), TEXT("LightsAlarm")}};
    FSCUiStateType Switch;
    Switch.Name = TEXT("LightSwitchState");
    Switch.DefaultState = TEXT("LightSwitchOn");
    Switch.Transitions = {{FString(), TEXT("LightsOn"), TEXT("LightSwitchOn")}, {FString(), TEXT("LightsLow"), TEXT("LightSwitchLow")},
                          {FString(), TEXT("LightsAlarm"), TEXT("LightSwitchAlarm")}};
    Switch.Linked = {{TEXT("/State/LightSwitch/Default"), TEXT("LightSwitchOn")}, {TEXT("/State/LightSwitch/Auxiliary"), TEXT("LightSwitchLow")},
                     {TEXT("/State/LightSwitch/Emergency"), TEXT("LightSwitchAlarm")}};
    return {Light, Switch};
}
FSCUiStateImage TestStateImage(const TCHAR* Path, std::initializer_list<const TCHAR*> Pins)
{
    FSCUiStateImage I;
    I.ImagePath = Path;
    for (const TCHAR* S : Pins) I.States.Add(S);
    I.States.Sort();
    if (I.States.Num() == 1) I.States[0].Split(TEXT("."), &I.StateType, &I.State);
    return I;
}
/** A door that opens and closes by a clip each, its bone at 0 closed and at Travel open; bOpened: how it loads. */
USCRigComponent* AddOpenCloseDoor(ASCVehicle* V, const TCHAR* Name, double Travel, bool bOpened)
{
    USCRigComponent* Rig = AddRig(V, Name);
    AddClip(V, Rig, *(FString(Name) + TEXT("_open")), TEXT("Open"), {0, Travel / 2, Travel});
    AddClip(V, Rig, *(FString(Name) + TEXT("_close")), TEXT("Close"), {Travel, Travel / 2, 0});
    FSCDoorRecord R;
    R.Door.bValid = true;
    R.Door.OpenTag = TEXT("Open");
    R.Door.CloseTag = TEXT("Close");
    R.Door.bIsOpened = bOpened;
    V->DoorRecords.Add(Rig, R);
    return Rig;
}
/** A hangar with one loading platform as it loads: the platform up, its front gate closed. Bones at 0 closed, at Travel open. */
struct FTestPlatform
{
    ASCVehicle* V = nullptr;
    USCRigComponent *Pad = nullptr, *Gate = nullptr;
    int32 DPad = INDEX_NONE, DGate = INDEX_NONE;
    double Travel = 0;

    FTestPlatform(UWorld* World, double InTravel) : Travel(InTravel)
    {
        V = World->SpawnActor<ASCVehicle>();
        V->ClipCatalog = NewObject<USCClipCatalog>(V);
        Pad = AddOpenCloseDoor(V, TEXT("Pad"), Travel, true);
        Gate = AddOpenCloseDoor(V, TEXT("Gate"), Travel, false);
        V->LightGroups.Add(TestLightGroup());
        FSCLoadingPlatform P;
        P.Platform = Pad;
        P.FrontGate = Gate;
        P.LightGroup = 0;
        P.InTransitLight = TEXT("Emergency");
        P.IdleOpenLight = P.IdleClosedLight = TEXT("Default");
        V->LoadingPlatforms.Add(P);
        V->BuildExploration();
        DPad = V->DoorForRig(Pad);
        DGate = V->DoorForRig(Gate);
    }
    void Settle() const { for (int32 I = 0; I < 3; ++I) V->Tick(1.f); }
    /** At rest there, by its poses. */
    bool Stands(bool bUp, bool bGateOpen) const
    {
        return !V->IsDoorPlaying(DPad) && FMath::IsNearlyEqual(BoneX(Pad), bUp ? Travel : 0., 1e-3) && FMath::IsNearlyEqual(BoneX(Gate), bGateOpen ? Travel : 0., 1e-3);
    }
};
/** A switch "switch" of interior 0 whose press goes over Links; Vehicle's exploration is built again. */
void AddSwitch(ASCVehicle* V, std::initializer_list<FSCItemPortLink> Links)
{
    USceneComponent* Switch = NewObject<USceneComponent>(V);
    Switch->SetupAttachment(V->GetRootComponent());
    Switch->RegisterComponent();
    FSCInterior Interior;
    FSCSceneInstance& Placement = Interior.Placements.AddDefaulted_GetRef();
    Placement.EntityId = TEXT("switch");
    Placement.ItemPortLinks = Links;
    Placement.InteractionPoints.AddDefaulted_GetRef().Interactions = {{TEXT("Press"), TEXT("Press"), true}};
    TMap<FString, FSCLiftBuildPart> Parts;
    Parts.Add(Placement.EntityId, {Switch, nullptr});
    SCVehicleLifts::BuildInteriorLifts(V, 0, Interior, V->GetRootComponent(), false, Parts);
    V->BuildExploration();
}
/** One registrar for every ship of a test world: a value and an epoch per key; a write is granted at the epoch it names. */
class FTestRegistrar final : public ISCArbiter
{
public:
    struct FState { int64 Value = 0; uint64 Epoch = 0; };
    TMap<uint64, FState> States;
    uint64 Generation = 1;              // the live session (0: an arbiter without sessions)
    bool bFailing = false;              // the session is failing: its decisions are told as unknown, and nothing reads
    bool bHold = false;                 // writes and claims wait for Decide
    TOptional<FSCGrantOutcome> Claimed; // the answer to every claim (unset: denied)
    TSet<uint64> Held;                  // what this actor holds
    TArray<TFunction<void()>> Waiting;
    TArray<uint64> Fences;              // of every write submitted
    TFunction<void()> OnRead;           // what the outside does while the registrar is read
    void Decide()
    {
        const TArray<TFunction<void()>> Now = MoveTemp(Waiting);
        Waiting.Reset();
        for (const TFunction<void()>& D : Now) D();
    }
    bool IsShared() const override { return true; }
    uint64 SessionGeneration() const override { return Generation; }
    uint64 Actor() const override { return 7; }
    uint64 Claim(const FSCGrantKey& Key, FSCGrantDone Done, FSCGrantLost) override
    {
        if (!Claimed) return Refuse(Done);
        TFunction<void()> Decision = [this, Key, O = *Claimed, Done = MoveTemp(Done)] {
            if (O.bGranted) Held.Add(Key.Id);
            if (Done) Done(O);
        };
        if (bHold) Waiting.Add(MoveTemp(Decision));
        else Decision();
        return 1;
    }
    uint64 Release(const FSCGrantKey&, FSCGrantDone Done) override { return Refuse(Done); }
    uint64 Use(const FSCGrantKey&, int64, FSCGrantDone Done) override { return Refuse(Done); }
    uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) override { return WriteAt(Key, Value, States.FindRef(Key.Id).Epoch, MoveTemp(Done)); }
    uint64 WriteAt(const FSCGrantKey& Key, int64 Value, uint64 Expected, FSCGrantDone Done) override
    {
        Fences.Add(Expected);
        TFunction<void()> Decision = [this, Key, Value, Expected, Done = MoveTemp(Done)] {
            FState& S = States.FindOrAdd(Key.Id);
            FSCGrantOutcome O;
            O.bGranted = S.Epoch == Expected;
            if (O.bGranted) S = {Value, S.Epoch + 1};
            O.Epoch = O.CurrentEpoch = S.Epoch;
            O.Value = S.Value;
            if (bFailing)
            {
                O = FSCGrantOutcome();
                O.bUnknown = true;
            }
            if (Done) Done(O);
        };
        if (bHold) Waiting.Add(MoveTemp(Decision));
        else Decision();
        return 1;
    }
    bool Holds(const FSCGrantKey& Key) const override { return Held.Contains(Key.Id); }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override { return [](const FSCGrantKey&, FSCGrantDone) { return uint64(0); }; }
    bool Read(const FSCGrantKey& Key, FSCGrantView& Out) const override
    {
        if (const TFunction<void()> Outside = OnRead) Outside();
        Out = FSCGrantView();
        if (bFailing) return false;
        const FState S = States.FindRef(Key.Id);
        Out.Value = S.Value;
        Out.Epoch = S.Epoch;
        Out.Holder = Held.Contains(Key.Id) ? Actor() : 0;
        return true;
    }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}

private:
    static uint64 Refuse(const FSCGrantDone& Done)
    {
        if (Done) Done(FSCGrantOutcome());
        return 0;
    }
};
/** A world on a test registrar. bStrict: a bundle world, whose vehicles are its environment (their doors stay shared). */
struct FRegistrarWorld
{
    UWorld* World;
    FTestRegistrar Registrar;

    /** Of: an existing world, which stays its owner's (default: one of its own). */
    explicit FRegistrarWorld(bool bStrict, UWorld* Of = nullptr) : World(Of ? Of : UWorld::CreateWorld(EWorldType::Game, false)), bOwn(!Of)
    {
        SCGrants::SetProvider([this](const UObject* Context) -> ISCArbiter* {
            if (Context && Context->GetWorld() == World) return &Registrar;
            return Provider ? Provider(Context) : nullptr;
        });
        SCGrants::SetStrictQuery([this, bStrict](const UObject* Context) {
            if (Context && Context->GetWorld() == World) return bStrict;
            return Strict && Strict(Context);
        });
        SCGrants::EnvironmentForTests() = [this](const ASCVehicle& V) { return V.GetWorld() == World || (Environment && Environment(V)); };
    }
    ~FRegistrarWorld()
    {
        if (bOwn) World->DestroyWorld(false);
        SCGrants::SetProvider(Provider);
        SCGrants::SetStrictQuery(Strict);
        SCGrants::EnvironmentForTests() = Environment;
    }
    /** The next session; the answers that the old one owes V, not yet delivered. */
    TArray<TFunction<void()>> NextSession(ASCVehicle* V)
    {
        ++Registrar.Generation;
        Registrar.Held.Reset();
        TArray<TFunction<void()>> Answers;
        V->SettleArbiterSession(Answers);
        return Answers;
    }
    void EndSession(ASCVehicle* V)
    {
        for (const TFunction<void()>& A : NextSession(V)) A();
    }
    static void Identify(ASCVehicle* V)
    {
        V->GrantShipId = SCGrants::Id(TEXT("ship"), TEXT("test:registrar"));
        V->bGrantLocal = false;
    }
    /** A vehicle with one closed door. */
    ASCVehicle* Ship(int32& OutDoor)
    {
        ASCVehicle* V = World->SpawnActor<ASCVehicle>();
        Identify(V);
        V->ClipCatalog = NewObject<USCClipCatalog>(V);
        USCRigComponent* Rig = AddOpenCloseDoor(V, TEXT("Hatch"), 50, false);
        V->PortRigs.Add(TEXT("port_hatch"), Rig);
        V->BuildExploration();
        OutDoor = V->DoorForRig(Rig);
        return V;
    }

private:
    const bool bOwn;
    const TFunction<ISCArbiter*(const UObject*)> Provider = SCGrants::GetProvider();
    const TFunction<bool(const UObject*)> Strict = SCGrants::GetStrictQuery();
    const TFunction<bool(const ASCVehicle&)> Environment = SCGrants::EnvironmentForTests();
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorGrantSessionTest, "SCBridge.Doors.GrantSession", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorGrantSessionTest::RunTest(const FString&)
{
    const FName Visitor = TEXT("visitor");
    using EAction = ESCShipDoorAction;
    int32 Door = INDEX_NONE;
    auto Into = [](TArray<FString>& Answers) { return [&Answers](const FString& Why) { Answers.Add(Why.IsEmpty() ? FString(TEXT("done")) : Why); }; };
    {
        // Outside a bundle world an arbiter may have no sessions (the game's, before WP-F9 gives it one): it takes orders.
        FRegistrarWorld W(false);
        W.Registrar.Generation = 0;
        ASCVehicle* V = W.Ship(Door);
        TestEqual(TEXT("an arbiter without sessions takes the order"), V->OrderShipDoor(Door, EAction::Open, Visitor), FString());
        TestTrue(TEXT("and the door opens"), V->IsDoorOpen(Door) && W.Registrar.Fences.Num() == 1);
        // A second order of this instance behind its first is no competing write.
        W.Registrar.bHold = true;
        TArray<FString> Answers;
        V->OrderShipDoor(Door, EAction::Close, Visitor, {}, Into(Answers));
        V->FencedDoorPlay(Door, true, NAME_None, false, 0.f, Into(Answers));
        W.Registrar.Decide();
        W.Registrar.Decide();
        TestTrue(TEXT("the one behind is resolved after it"), Answers == TArray<FString>({TEXT("done"), TEXT("done")}) && V->IsDoorOpen(Door));
    }
    {
        FRegistrarWorld W(true);
        W.Registrar.Generation = 0;
        ASCVehicle* V = W.Ship(Door);
        TestEqual(TEXT("a bundle world without a session refuses"), V->OrderShipDoor(Door, EAction::Open, Visitor), FString(TEXT("Grant service unavailable")));
    }
    {
        // I3: while the order's snapshot is read, the session ends and another order is made in the next one.
        FRegistrarWorld W(true);
        ASCVehicle* V = W.Ship(Door);
        TArray<FString> First, Second;
        W.Registrar.OnRead = [&] {
            W.Registrar.OnRead = nullptr;
            W.Registrar.Generation = 2;
            V->OrderShipDoor(Door, EAction::Lock, NAME_None, {}, Into(Second));
        };
        V->RequestDoorGrant(Door, EAction::Open, Visitor, {}, Into(First), false);
        TestTrue(TEXT("the first is settled once with its session"), First == TArray<FString>({TEXT("Grant session ended")}));
        TestEqual(TEXT("the second is answered once"), Second.Num(), 1);
        TestTrue(TEXT("the first wrote nothing and moved nothing"), !V->IsDoorOpen(Door) && W.Registrar.Fences.Num() <= 1 && !V->IsDoorGrantPending(Door));
    }
    {
        // A failing session's answer is unknown, whatever was decided: it moves nothing, and nothing is written after it.
        FRegistrarWorld W(true);
        ASCVehicle* V = W.Ship(Door);
        TArray<FString> Open, Behind;
        bool bFollowed = false;
        W.Registrar.bHold = true;
        V->RequestDoorGrant(Door, EAction::Open, Visitor, {}, Into(Open), false, {}, [&](uint64) { bFollowed = true; });
        V->RequestDoorGrant(Door, EAction::Close, Visitor, {}, Into(Behind), false);
        W.Registrar.bFailing = true;
        W.Registrar.Decide();
        const TArray<FString> Refused = {TEXT("Grant service unavailable")};
        TestTrue(TEXT("both told once, not as done"), Open == Refused && Behind == Refused);
        TestTrue(TEXT("no motion, no follow-up, no write behind it"), !V->IsDoorOpen(Door) && !bFollowed && W.Registrar.Fences.Num() == 1 && !V->IsDoorGrantPending(Door));
    }
    {
        // I3: whoever is told of an order may end the session. Nothing of the call goes on in the next one.
        USCViewerSubsystem* Viewer = USCViewerSubsystem::CreateHeadless();
        if (!TestNotNull(TEXT("headless viewer"), Viewer)) return false;
        ON_SCOPE_EXIT { USCViewerSubsystem::DestroyHeadless(Viewer); };
        UWorld* World = Viewer->GetGameInstance()->GetWorld();
        USCShipLinkSubsystem* Link = World->GetSubsystem<USCShipLinkSubsystem>();
        FRegistrarWorld W(false, World);
        ASCVehicle* V = W.Ship(Door);
        V->Manifest.Root.EntityName = TEXT("TEST_Ship");
        Link->OnWorldBeginPlay(*World); // binds to the viewer
        Viewer->AdoptPackageVehicle(V);
        FRegistrarWorld::Identify(V);
        W.Registrar.States.Add(SCGrants::DoorKey(*V, Door).Id, {SCGrants::DoorValue(false, false), 1});
        bool bFollowed = false;
        V->RequestDoorGrant(Door, EAction::Close, Visitor, {}, [&](const FString&) { W.EndSession(V); }, false, {}, [&](uint64) { bFollowed = true; });
        TestFalse(TEXT("no follow-up of an order that was met already"), bFollowed);

        bool bEnd = false;
        const FDelegateHandle Listener = ASCVehicle::OnDoorMotion.AddLambda([&](ASCVehicle* Moved, int32, bool, ASCVehicle::EDoorMotion) {
            if (Moved == V && bEnd)
            {
                bEnd = false;
                W.EndSession(V);
            }
        });
        ON_SCOPE_EXIT { ASCVehicle::OnDoorMotion.Remove(Listener); };
        V->ShipDoors[Door].Group = ESCShipDoorGroup::Exterior;
        V->OrderShipDoor(Door, EAction::Open, Visitor);
        V->Tick(2.f);
        bEnd = true;
        const TArray<FSCShipDoorResult> Secured = V->SecureShip(Link->GetPlayer());
        TestTrue(TEXT("secured: the lock that would follow the close ends with the session"),
                 !bEnd && Secured.Num() == 1 && !Secured[0].bPending && !V->IsSecurePending(Door));

        V->Tick(2.f);
        AddSwitch(V, {{TEXT("Press"), TEXT("port_hatch"), TEXT("Open")}, {TEXT("Press"), TEXT("port_hatch"), TEXT("Close")}});
        W.Registrar.Fences.Reset();
        bEnd = true;
        V->SendInteractionIn(0, TEXT("switch"), TEXT("Press"), V->GetActorLocation());
        TestTrue(TEXT("a press: its second delivery is not the next session's"), !bEnd && W.Registrar.Fences.Num() == 1 && V->IsDoorOpen(Door));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorObservedFenceTest, "SCBridge.Doors.ObservedFence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorObservedFenceTest::RunTest(const FString&)
{
    // A write decided from an observed state is fenced on the epoch of that state: another actor's write since then wins.
    for (const bool bStrict : {true, false})
    {
        AddInfo(bStrict ? TEXT("a bundle world") : TEXT("a shared session outside a bundle world"));
        int32 Door = INDEX_NONE;
        FRegistrarWorld W(bStrict);
        ASCVehicle* V = W.Ship(Door);
        FTestRegistrar::FState& State = W.Registrar.States.Add(SCGrants::DoorKey(*V, Door).Id);
        State = {SCGrants::DoorValue(false, false), 1};
        if (bStrict)
        {
            // A switch of a vehicle port toggles the hull door for the player.
            AddSwitch(V, {{TEXT("Press"), TEXT("port_hatch"), TEXT("Toggle")}});
            int32 Reads = 0;
            W.Registrar.OnRead = [&] {
                if (++Reads == 2) State = {SCGrants::DoorValue(false, false), 5}; // after the press was decided, before its write
            };
            V->SendInteractionIn(0, TEXT("switch"), TEXT("Press"), V->GetActorLocation());
            W.Registrar.OnRead = nullptr;
            TestTrue(TEXT("the press is fenced on the state it was decided from"), W.Registrar.Fences == TArray<uint64>({1}));
            TestTrue(TEXT("and loses to the write since"), State.Epoch == 5 && !V->IsDoorOpen(Door));
            V->SendInteractionIn(0, TEXT("switch"), TEXT("Press"), V->GetActorLocation());
            TestTrue(TEXT("pressed again, it opens"), State.Epoch == 6 && V->IsDoorOpen(Door));
        }
        // A sensor: its close follows its own open.
        State = {SCGrants::DoorValue(false, false), 10};
        V->PresentGrantedDoors();
        V->Tick(2.f);
        FSCDoorSensor Sensor;
        Sensor.Anchor = V->GetRootComponent();
        Sensor.Box = FBox(FVector(-100), FVector(100));
        Sensor.ExitDelay = 0.5f;
        Sensor.Doors.Add(V->Doors[Door].Rig.Get());
        V->DoorSensors.Add(Sensor);
        const FVector Inside(0, 0, 0), Outside(1000, 0, 0);
        W.Registrar.Fences.Reset();
        W.Registrar.bHold = true;
        for (const double Now : {1.0, 1.1, 1.2}) V->UpdateDoorSensors(Inside, Now);
        TestTrue(TEXT("one order while its grant is awaited"), W.Registrar.Waiting.Num() == 1 && !V->IsDoorOpenedBySensor(Door));
        W.Registrar.Decide();
        W.Registrar.Decide();
        TestTrue(TEXT("one write, and the door is the sensor's"), W.Registrar.Fences.Num() == 1 && V->IsDoorOpenedBySensor(Door) && State.Epoch == 11);
        W.Registrar.bHold = false;
        V->UpdateDoorSensors(Outside, 3.0);
        TestTrue(TEXT("it closes the door it opened, at its open's epoch"), W.Registrar.Fences.Last() == 11 && State.Value == SCGrants::DoorValue(false, false) &&
                                                                                   !V->IsDoorOpenedBySensor(Door));
        V->Tick(2.f);
        V->UpdateDoorSensors(Inside, 4.0);
        TestTrue(TEXT("opened again"), V->IsDoorOpenedBySensor(Door) && State.Epoch == 13);
        State.Epoch = 15; // closed and opened again by somebody else
        V->UpdateDoorSensors(Outside, 6.0);
        TestTrue(TEXT("a door opened by somebody since stays open"), W.Registrar.Fences.Last() == 13 && State.Epoch == 15 && State.Value == SCGrants::DoorValue(true, false));
        // The close and lock after a cargo's own open, likewise.
        V->Tick(2.f);
        V->SetCargoRelockForTests(Door, true);
        State.Epoch = 17;
        W.Registrar.Fences.Reset();
        V->RestoreCargoDoorLocks();
        TestTrue(TEXT("a door opened again since the cargo's open is left alone"), W.Registrar.Fences.IsEmpty() && !V->HasCargoRelock(Door));
        V->SetCargoRelockForTests(Door, true);
        for (int32 I = 0; I < 4; ++I)
        {
            V->RestoreCargoDoorLocks();
            V->Tick(2.f);
        }
        TestTrue(TEXT("else it is closed at the epoch of that open, and locked"), W.Registrar.Fences == TArray<uint64>({17, 18}) &&
                                                                                     State.Value == SCGrants::DoorValue(false, true) && !V->HasCargoRelock(Door));
        // A shared door's lock is the registrar's, not the one that is drawn.
        State = {SCGrants::DoorValue(false, true), 30};
        V->SetDoorLocked(Door, false);
        TestEqual(TEXT("locked there"), V->DoorOrderRefusal(Door, ESCShipDoorAction::Open, TEXT("visitor")), FString(TEXT("Locked")));
        State = {SCGrants::DoorValue(false, false), 31};
        V->SetDoorLocked(Door, true);
        TestEqual(TEXT("unlocked there"), V->DoorOrderRefusal(Door, ESCShipDoorAction::Open, TEXT("visitor")), FString());
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorRestStateTest, "SCBridge.Doors.RestStateAndToggle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorRestStateTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    // A: a single-procedural ramp (its one transition opens 0 -> 100; its separate close clip ends 5 off the bind pose,
    // which the game does not play for this door), closed in the data.
    USCRigComponent* A = AddRig(V, TEXT("Ramp"));
    AddClip(V, A, TEXT("ramp_open"), TEXT("Open"), {0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100});
    AddClip(V, A, TEXT("ramp_close"), TEXT("Close"), {100, 80, 60, 40, 20, 5});
    FSCDoorRecord RA;
    RA.Door.bValid = true;
    RA.Door.TransitionTag = TEXT("Open");
    RA.Door.bIsOpened = false;
    V->DoorRecords.Add(A, RA);
    // B: an open/close door opened in the data, whose Open and Close go on to the door in port "port_c".
    USCRigComponent* B = AddRig(V, TEXT("Hatch"));
    AddClip(V, B, TEXT("hatch_open"), TEXT("Open"), {0, 25, 50});
    AddClip(V, B, TEXT("hatch_close"), TEXT("Close"), {50, 25, 0});
    FSCDoorRecord RB;
    RB.Door.bValid = true;
    RB.Door.OpenTag = TEXT("Open");
    RB.Door.CloseTag = TEXT("Close");
    RB.Door.bIsOpened = true;
    RB.PortLinks = {{TEXT("Open"), TEXT("port_c"), TEXT("Open")}, {TEXT("Close"), TEXT("port_c"), TEXT("Close")}};
    V->DoorRecords.Add(B, RB);
    // C: an open/close door without door data (Mannequin Open/Close), in port "port_c".
    USCRigComponent* C = AddRig(V, TEXT("Leaf"));
    AddClip(V, C, TEXT("leaf_open"), TEXT("Open"), {0, 30});
    AddClip(V, C, TEXT("leaf_close"), TEXT("Close"), {30, 0});
    V->PortRigs.Add(TEXT("port_c"), C);
    // D: a single-procedural door whose fragment has no Close clip at all (a door by its data alone).
    USCRigComponent* Dr = AddRig(V, TEXT("Hatch2"));
    AddClip(V, Dr, TEXT("hatch2_open"), TEXT("Open"), {0, 10, 20});
    FSCDoorRecord RD;
    RD.Door.bValid = true;
    RD.Door.TransitionTag = TEXT("Open");
    V->DoorRecords.Add(Dr, RD);
    // E: an open/close door closed in the data whose close fragment ends 7 off its bind pose: it spawns at that end.
    USCRigComponent* E = AddRig(V, TEXT("Locker"));
    AddClip(V, E, TEXT("locker_open"), TEXT("Open"), {7, 40});
    AddClip(V, E, TEXT("locker_close"), TEXT("Close"), {40, 7});
    FSCDoorRecord RE;
    RE.Door.bValid = true;
    RE.Door.OpenTag = TEXT("Open");
    RE.Door.CloseTag = TEXT("Close");
    RE.Door.bIsOpened = false;
    V->DoorRecords.Add(E, RE);
    V->BuildExploration();
    const int32 DA = V->DoorForRig(A), DB = V->DoorForRig(B), DC = V->DoorForRig(C);
    if (!TestTrue(TEXT("three doors"), DA != INDEX_NONE && DB != INDEX_NONE && DC != INDEX_NONE)) return false;
    TestTrue(TEXT("a door by its data alone (no Close clip)"), V->DoorForRig(Dr) != INDEX_NONE && V->Doors[V->DoorForRig(Dr)].bReverseClose);
    TestNearlyEqual(TEXT("a closed door holds its close fragment's end"), BoneX(E), 7.0, 1e-6);
    TestFalse(TEXT("and is recorded closed"), V->IsDoorOpen(V->DoorForRig(E)));

    // Spawn: the data state.
    TestTrue(TEXT("A single-procedural, closes backwards"), V->Doors[DA].bReverseClose && V->Doors[DA].OpenTag == FName(TEXT("Open")));
    TestFalse(TEXT("A closed at spawn"), V->IsDoorOpen(DA));
    TestNearlyEqual(TEXT("A holds its transition's start"), BoneX(A), 0.0, 1e-6);
    TestTrue(TEXT("B open at spawn (is_opened)"), V->IsDoorOpen(DB));
    TestNearlyEqual(TEXT("B holds its open end"), BoneX(B), 50.0, 1e-6);
    TestFalse(TEXT("C closed (no data)"), V->IsDoorOpen(DC));
    TestNearlyEqual(TEXT("C at bind"), BoneX(C), 0.0, 1e-6);

    // A opens from where it stands (frame 0), half way, then is turned around: it plays its transition backwards from the
    // frame it shows, and ends at its start (not at the separate close clip's end).
    TestTrue(TEXT("A opens"), V->ToggleDoor(DA));
    const FSCClipPlayback* P = Playing(V, A);
    TestTrue(TEXT("forward from frame 0"), P && P->Speed > 0 && FMath::IsNearlyZero(P->Frame));
    V->Tick(0.55f);
    TestNearlyEqual(TEXT("past half open, between keys"), BoneX(A), 55.0, 1e-3);
    TestTrue(TEXT("A turned around mid-stroke"), V->ToggleDoor(DA));
    P = Playing(V, A);
    TestTrue(TEXT("its transition, backwards, from the frame it shows"), P && P->Speed < 0 && FMath::IsNearlyEqual(P->Frame, 5.5, 1e-6) &&
                                                                        V->ClipCatalog->Clips[P->Clip].Id == FName(TEXT("ramp_open")));
    TestNearlyEqual(TEXT("no snap at the turn (the exact playhead)"), BoneX(A), 55.0, 1e-3);
    V->Tick(1.f);
    TestNearlyEqual(TEXT("closed at its transition's start"), BoneX(A), 0.0, 1e-3);
    TestFalse(TEXT("A recorded closed"), V->IsDoorOpen(DA));

    // B closes from its open pose (the close clip's first frame), and its link closes C (already closed: nothing plays);
    // opening B opens C along the port link.
    TestTrue(TEXT("B closes"), V->ToggleDoor(DB));
    P = Playing(V, B);
    TestTrue(TEXT("close clip from its frame matching the open pose"), P && P->Speed > 0 && FMath::IsNearlyZero(P->Frame) &&
                                                                         V->ClipCatalog->Clips[P->Clip].Id == FName(TEXT("hatch_close")));
    TestNull(TEXT("C does not move (closed already)"), Playing(V, C));
    V->Tick(1.f);
    TestTrue(TEXT("B opens"), V->ToggleDoor(DB));
    TestTrue(TEXT("the port link opens C"), V->IsDoorOpen(DC) && Playing(V, C) != nullptr);
    V->Tick(1.f);
    TestNearlyEqual(TEXT("C open"), BoneX(C), 30.0, 1e-3);

    // ResetPose: every door back at its data state.
    V->ResetPose();
    TestNearlyEqual(TEXT("A closed again"), BoneX(A), 0.0, 1e-6);
    TestTrue(TEXT("B open again"), V->IsDoorOpen(DB) && FMath::IsNearlyEqual(BoneX(B), 50.0, 1e-6));
    TestFalse(TEXT("C closed again"), V->IsDoorOpen(DC));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorOpenAloneTest, "SCBridge.Doors.OpenAloneClosesInReverse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorOpenAloneTest::RunTest(const FString&)
{
    for (const bool bOtherCloses : {false, true})
    {
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        ON_SCOPE_EXIT { World->DestroyWorld(false); };
        auto* V = World->SpawnActor<ASCVehicle>();
        V->ClipCatalog = NewObject<USCClipCatalog>(V);
        // A part's own clip, for that part only; bManual: the game sets the time of its layer.
        auto Own = [&](USCRigComponent* Rig, const TCHAR* Id, FName Tag, bool bManual, std::initializer_list<double> Xs) {
            AddClip(V, Rig, Id, Tag, Xs);
            FSCImportedClip& Clip = V->ClipCatalog->Clips.Last();
            Clip.Owner = Rig->OwnerEntity;
            Clip.Items = {Rig->OwnerEntity};
            if (bManual) Clip.Fragments[0].Json = TEXT(R"({"procedurals":[{"type":"LayerManualUpdate","params":{"ParamName":"time"}}]})");
        };
        USCRigComponent* Port = AddRig(V, TEXT("FuelPort"));
        Own(Port, TEXT("port_open"), TEXT("Open"), true, {5, 15, 25, 35, 45, 55, 65, 75, 85, 95, 105});
        USCRigComponent* Plain = AddRig(V, TEXT("Plain"));
        Own(Plain, TEXT("plain_open"), TEXT("Open"), false, {0, 10});
        USCRigComponent* Pair = AddRig(V, TEXT("Pair"));
        Own(Pair, TEXT("pair_open"), TEXT("Open"), true, {0, 10});
        if (bOtherCloses) Own(Pair, TEXT("pair_close"), TEXT("Close"), true, {10, 0});
        V->BuildExploration();
        const int32 D = V->DoorForRig(Port), DPair = V->DoorForRig(Pair);
        if (!TestTrue(TEXT("the port is a door that closes in reverse"), D != INDEX_NONE && V->Doors[D].bReverseClose)) return false;
        TestEqual(TEXT("an Open that the game does not time is no door"), V->DoorForRig(Plain), int32(INDEX_NONE));
        TestTrue(TEXT("a pair closes by its close clip"), DPair != INDEX_NONE && V->Doors[DPair].bReverseClose == !bOtherCloses);
        TestFalse(TEXT("closed at spawn"), V->IsDoorOpen(D));
        TestNearlyEqual(TEXT("at the first frame"), BoneX(Port), 5.0, 1e-6);

        TestTrue(TEXT("opens"), V->ToggleDoor(D));
        V->Tick(2.f);
        TestTrue(TEXT("open"), V->IsDoorOpen(D));
        TestNearlyEqual(TEXT("at the last frame"), BoneX(Port), 105.0, 1e-3);
        TestTrue(TEXT("closes"), V->ToggleDoor(D));
        const FSCClipPlayback* P = Playing(V, Port);
        TestTrue(TEXT("by its open clip backwards"), P && P->Speed < 0 && V->ClipCatalog->Clips[P->Clip].Id == FName(TEXT("port_open")));
        V->Tick(2.f);
        TestFalse(TEXT("closed"), V->IsDoorOpen(D));
        TestNearlyEqual(TEXT("back at the first frame"), BoneX(Port), 5.0, 1e-3);

        // Ordered again while it moves, it turns around where it stands.
        TestTrue(TEXT("opens again"), V->ToggleDoor(D));
        V->Tick(0.35f);
        TestNearlyEqual(TEXT("under way"), BoneX(Port), 40.0, 1e-3);
        TestTrue(TEXT("turned around"), V->ToggleDoor(D));
        P = Playing(V, Port);
        TestTrue(TEXT("backwards from the frame it shows"), P && P->Speed < 0 && FMath::IsNearlyEqual(P->Frame, 3.5, 1e-6));
        TestNearlyEqual(TEXT("without a snap"), BoneX(Port), 40.0, 1e-3);
        V->Tick(1.f);
        TestFalse(TEXT("closed after the turn"), V->IsDoorOpen(D));
        TestNearlyEqual(TEXT("at the first frame after the turn"), BoneX(Port), 5.0, 1e-3);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorReopenTest, "SCBridge.Doors.ReopenPlaysClip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorReopenTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    // Each clip's source carries the game's door sounds: an open/close door's at the start of its clip (t = 0.0001), a
    // single-procedural door's deploy forwards at its start and retract backwards at its end (t = 0.9999).
    auto Sound = [&](const TCHAR* Trigger, double Frame, int8 Direction) {
        FSCClipAudioEvent E;
        E.Frame = Frame;
        E.Direction = Direction;
        E.Trigger = Trigger;
        V->ClipCatalog->Clips.Last().Bindings[0].AudioEvents.Add(E);
    };
    auto OpenClose = [&](const TCHAR* Owner) {
        USCRigComponent* Rig = AddRig(V, Owner);
        AddClip(V, Rig, *FString::Printf(TEXT("%s_open"), Owner), TEXT("Open"), {0, 10, 20, 30, 40, 50});
        Sound(TEXT("Play_Door_Open"), 0.0005, 1);
        AddClip(V, Rig, *FString::Printf(TEXT("%s_close"), Owner), TEXT("Close"), {50, 40, 30, 20, 10, 0});
        Sound(TEXT("Play_Door_Close"), 0.0005, 1);
        FSCDoorRecord R;
        R.Door.bValid = true;
        R.Door.OpenTag = TEXT("Open");
        R.Door.CloseTag = TEXT("Close");
        R.Door.bIsOpened = false; // closed in the data: it spawns holding its close fragment's end
        V->DoorRecords.Add(Rig, R);
        return Rig;
    };
    USCRigComponent* S = OpenClose(TEXT("SensorDoor")); // the C2's circle doors: a proximity sensor opens and closes it
    USCRigComponent* P = OpenClose(TEXT("PadDoor"));    // the C2's side doors: a press (E, a pad) toggles it
    USCRigComponent* R = AddRig(V, TEXT("Ramp"));       // the C2's rear ramp: one transition, closed by playing it backwards
    AddClip(V, R, TEXT("ramp_transition"), TEXT("Open"), {0, 10, 20, 30, 40, 50});
    Sound(TEXT("Play_Ramp_Deploy"), 0.0005, 1);
    Sound(TEXT("Play_Ramp_Retract"), 4.9995, -1);
    FSCDoorRecord RR;
    RR.Door.bValid = true;
    RR.Door.TransitionTag = TEXT("Open");
    RR.Door.bIsOpened = false;
    V->DoorRecords.Add(R, RR);
    V->BuildExploration();
    const int32 DS = V->DoorForRig(S), DP = V->DoorForRig(P), DR = V->DoorForRig(R);
    if (!TestTrue(TEXT("three doors"), DS != INDEX_NONE && DP != INDEX_NONE && DR != INDEX_NONE)) return false;
    FSCDoorSensor Sensor;
    Sensor.Anchor = V->GetRootComponent();
    Sensor.Box = FBox(FVector(-100), FVector(100));
    Sensor.ExitDelay = 0.5f;
    Sensor.Doors.Add(S);
    V->DoorSensors.Add(Sensor);

    // One stroke: Act starts it; the door's clip must start at the start of play from the pose the door shows (frame 0 forward,
    // the last frame backwards), advance, cross its sound, and end at the state's pose, with the recorded state agreeing.
    auto Stroke = [&](const FString& What, USCRigComponent* Rig, int32 Door, bool bOpen, const TCHAR* Trigger, TFunctionRef<void()> Act) {
        const double Before = BoneX(Rig);
        TestNearlyEqual(*(What + TEXT(": at rest at the other state's pose")), Before, bOpen ? 0.0 : 50.0, 1e-3);
        const uint64 Events = V->ClipAudioEvents;
        Act();
        TestEqual(*(What + TEXT(": recorded state")), V->IsDoorOpen(Door), bOpen);
        const FSCClipPlayback* Clip = Playing(V, Rig);
        if (!TestNotNull(*(What + TEXT(": a clip plays")), Clip)) return;
        const double Start = Clip->Speed < 0 ? V->ClipCatalog->Clips[Clip->Clip].LastFrame : 0.0;
        TestTrue(*FString::Printf(TEXT("%s: from the start pose (frame %.2f, start of play %.0f)"), *What, Clip->Frame, Start), FMath::IsNearlyEqual(Clip->Frame, Start, 1e-3));
        TestNearlyEqual(*(What + TEXT(": no snap at the start")), BoneX(Rig), Before, 1e-3);
        V->Tick(0.25f);
        const double Mid = BoneX(Rig);
        TestTrue(*FString::Printf(TEXT("%s: the playhead advances (x %.2f mid-stroke)"), *What, Mid), Mid > 1.0 && Mid < 49.0);
        TestTrue(*FString::Printf(TEXT("%s: its sound fires (%llu events, last %s)"), *What, V->ClipAudioEvents - Events, *V->LastClipAudioTrigger),
                 V->ClipAudioEvents > Events && V->LastClipAudioTrigger == Trigger);
        V->Tick(1.f);
        TestEqual(*(What + TEXT(": one sound per stroke")), int64(V->ClipAudioEvents - Events), int64(1));
        TestNull(*(What + TEXT(": finished")), Playing(V, Rig));
        TestNearlyEqual(*(What + TEXT(": at the state's pose")), BoneX(Rig), bOpen ? 50.0 : 0.0, 1e-3);
        TestEqual(*(What + TEXT(": the state agrees")), V->IsDoorOpen(Door), bOpen);
    };
    const FVector Inside(0, 0, 0), Outside(1000, 0, 0);
    double Now = 10;
    for (int32 Cycle = 1; Cycle <= 3; ++Cycle)
    {
        // The sensor: walking in opens it; walking out closes it after the sensor's exit delay (not before).
        Stroke(FString::Printf(TEXT("sensor open %d"), Cycle), S, DS, true, TEXT("Play_Door_Open"), [&] { V->UpdateDoorSensors(Inside, Now); });
        V->UpdateDoorSensors(Inside, Now += 1.5);
        V->UpdateDoorSensors(Outside, Now += 0.3);
        TestTrue(*FString::Printf(TEXT("sensor %d: still open within the exit delay"), Cycle), V->IsDoorOpen(DS) && !Playing(V, S));
        Stroke(FString::Printf(TEXT("sensor close %d"), Cycle), S, DS, false, TEXT("Play_Door_Close"), [&] { V->UpdateDoorSensors(Outside, Now += 0.3); });
        Now += 2;
        // The pad door and the ramp: presses.
        Stroke(FString::Printf(TEXT("pad open %d"), Cycle), P, DP, true, TEXT("Play_Door_Open"), [&] { V->ToggleDoor(DP); });
        Stroke(FString::Printf(TEXT("pad close %d"), Cycle), P, DP, false, TEXT("Play_Door_Close"), [&] { V->ToggleDoor(DP); });
        Stroke(FString::Printf(TEXT("ramp open %d"), Cycle), R, DR, true, TEXT("Play_Ramp_Deploy"), [&] { V->ToggleDoor(DR); });
        Stroke(FString::Printf(TEXT("ramp close %d"), Cycle), R, DR, false, TEXT("Play_Ramp_Retract"), [&] { V->ToggleDoor(DR); });
    }
    // Turned around mid-stroke (the open/close door): the other clip from the frame nearest the pose, no snap, and the new
    // direction's start sound (authored at the start of play) plays once.
    TestTrue(TEXT("pad opens"), V->ToggleDoor(DP));
    V->Tick(0.25f);
    const double Mid = BoneX(P);
    uint64 Events = V->ClipAudioEvents;
    TestTrue(TEXT("pad turned around"), V->ToggleDoor(DP));
    const FSCClipPlayback* Turn = Playing(V, P);
    TestTrue(TEXT("its close clip from the frame showing the pose"), Turn && V->ClipCatalog->Clips[Turn->Clip].Id == FName(TEXT("PadDoor_close")) &&
                                                                     FMath::IsNearlyEqual(Turn->Frame, (50.0 - Mid) / 10.0, 0.06));
    TestNearlyEqual(TEXT("no snap at the turn"), BoneX(P), Mid, 0.6);
    V->Tick(1.f);
    TestTrue(TEXT("the close sound plays once at the turn"), V->ClipAudioEvents - Events == 1 && V->LastClipAudioTrigger == TEXT("Play_Door_Close"));
    TestNearlyEqual(TEXT("closed"), BoneX(P), 0.0, 1e-3);
    // The ramp turned around: its transition backwards from its exact playhead, its retract sound once.
    TestTrue(TEXT("ramp opens"), V->ToggleDoor(DR));
    V->Tick(0.25f);
    const double RampMid = BoneX(R);
    Events = V->ClipAudioEvents;
    TestTrue(TEXT("ramp turned around"), V->ToggleDoor(DR));
    TestNearlyEqual(TEXT("ramp: no snap at the turn"), BoneX(R), RampMid, 1e-3);
    V->Tick(1.f);
    TestTrue(TEXT("the retract sound plays once at the turn"), V->ClipAudioEvents - Events == 1 && V->LastClipAudioTrigger == TEXT("Play_Ramp_Retract"));

    // A clip outside the door interaction: the door's own open clip snapped to its end records the door open (a press then
    // closes it, from its close clip's start); another clip on the door's channels leaves the state unknown (read closed).
    const int32 PadOpenClip = V->ClipCatalog->Clips.IndexOfByPredicate([](const FSCImportedClip& C) { return C.Id == FName(TEXT("PadDoor_open")); });
    TestTrue(TEXT("raw snap of the open clip"), V->SnapClipAt(PadOpenClip, P, true));
    TestTrue(TEXT("recorded open with the open pose"), V->IsDoorOpen(DP) && FMath::IsNearlyEqual(BoneX(P), 50.0, 1e-3));
    Stroke(TEXT("pad close after a raw open"), P, DP, false, TEXT("Play_Door_Close"), [&] { V->ToggleDoor(DP); });
    AddClip(V, P, TEXT("pad_other"), TEXT("Wiggle"), {0, 30});
    V->ClipCatalog->Clips.Last().Fragments[0].Fragment = TEXT("Other");
    TestTrue(TEXT("raw clip on the door's channels"), V->SnapClipAt(V->ClipCatalog->Clips.Num() - 1, P, true));
    TestFalse(TEXT("its state unknown: read closed"), V->IsDoorOpen(DP));
    TestTrue(TEXT("a press opens it from the pose it shows"), V->ToggleDoor(DP) && V->IsDoorOpen(DP) && Playing(V, P) != nullptr);
    V->Tick(2.f);
    TestNearlyEqual(TEXT("open"), BoneX(P), 50.0, 1e-3);

    // ResetPose clears the sensors' pending exits: a door the sensor opened, reset, then opened by a press stays open.
    V->UpdateDoorSensors(Inside, Now += 1);
    V->Tick(2.f);
    V->ResetPose();
    TestTrue(TEXT("sensor door closed by the reset"), !V->IsDoorOpen(DS) && FMath::IsNearlyEqual(BoneX(S), 0.0, 1e-3));
    TestTrue(TEXT("pressed open"), V->ToggleDoor(DS));
    V->Tick(2.f);
    V->UpdateDoorSensors(Outside, Now += 5);
    TestTrue(TEXT("no stale sensor exit closes it"), V->IsDoorOpen(DS) && !Playing(V, S));

    // A targeted layer whose rig is gone poses nothing: not the sensor door that shares its mesh.
    auto* Twin = NewObject<USCRigComponent>(V);
    V->AddInstanceComponent(Twin);
    Twin->SetSkeletalMesh(S->GetSkeletalMeshAsset());
    Twin->RegisterComponent();
    Twin->ResetPose();
    V->Rigs.Add(Twin);
    const int32 SensorClose = V->ClipCatalog->Clips.IndexOfByPredicate([](const FSCImportedClip& C) { return C.Id == FName(TEXT("SensorDoor_close")); });
    TestTrue(TEXT("the twin plays the close clip"), V->PlayClipAt(SensorClose, Twin, 1.f));
    V->Rigs.Remove(Twin);
    Twin->DestroyComponent();
    V->Tick(0.25f);
    TestNearlyEqual(TEXT("the sensor door keeps its open pose"), BoneX(S), 50.0, 1e-3);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCButtonPanelTest, "SCBridge.Panels.ButtonPanel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCButtonPanelTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    // The panel's face: a 40 x 70 cm portrait quad facing +X, UV 0..1 over it (the render's image space).
    auto* Face = NewObject<UStaticMeshComponent>(V);
    Face->SetupAttachment(V->GetRootComponent());
    Face->SetRelativeLocation(FVector(0, 0, 100));
    Face->RegisterComponent();
    FSCButtonFace F;
    const FVector3f TL(0, 20, 35), TR(0, -20, 35), BL(0, 20, -35), BR(0, -20, -35);
    F.Geometry.Positions = {TL, BL, TR, TR, BL, BR};
    F.Geometry.UVs = {FVector2f(0, 0), FVector2f(0, 1), FVector2f(1, 0), FVector2f(1, 0), FVector2f(0, 1), FVector2f(1, 1)};
    F.Geometry.Fronts = {FVector3f(3, 0, 0), FVector3f(3, 0, 0)};
    F.Geometry.Nodes = {INDEX_NONE, INDEX_NONE};
    F.Geometry.Soft = {false, false};
    F.Component = Face;
    F.Slot = 0;
    F.EntityId = TEXT("panel");
    F.Links = {TEXT("chip")}; // the chipset the group links too
    F.Sendables = {{TEXT("LightsOn"), TEXT("/Interaction/LightGroup/SetDefault")},
                   {TEXT("LightsLow"), TEXT("/Interaction/LightGroup/SetAuxiliary")},
                   {TEXT("LightsAlarm"), TEXT("/Interaction/LightGroup/SetEmergency")}};
    F.ImageSizePx = FVector2D(720, 1280);
    auto Button = [](const TCHAR* Node, const TCHAR* I, double Y) { return FSCUiButton{Node, FName(I), FBox2D(FVector2D(89, Y), FVector2D(630, Y + 313))}; };
    F.Buttons = {Button(TEXT("OnLightsButton"), TEXT("LightsOn"), 117), Button(TEXT("AuxLightsButton"), TEXT("LightsLow"), 484),
                 Button(TEXT("EmergencyLightsButton"), TEXT("LightsAlarm"), 850)};
    F.StateTypes = TestLightStates();
    F.StateImages = {TestStateImage(TEXT("alarm.png"), {TEXT("LightState.LightsAlarm")}), TestStateImage(TEXT("low.png"), {TEXT("LightSwitchState.LightSwitchLow")}),
                     TestStateImage(TEXT("sw_alarm.png"), {TEXT("LightSwitchState.LightSwitchAlarm")}),
                     TestStateImage(TEXT("emergency.png"), {TEXT("LightState.LightsAlarm"), TEXT("LightSwitchState.LightSwitchAlarm")})};
    F.DefaultImage = TEXT("default.png");
    F.MakeMaterial = [V](UTexture*) -> UMaterialInterface* { return UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), V); };
    V->Interactions.At(0, TEXT("panel"));
    V->LightGroups.Add(TestLightGroup());
    UPointLightComponent* L1 = AddGroupLight(V, TEXT("lg"), TEXT(R"({"color":[1,1,1],"states":{"defaultState":{"color":[1,1,1],"intensity_candela_proxy":100},
        "auxiliaryState":{"color":[1,1,1],"intensity_candela_proxy":40},"emergencyState":{"color":[1,0.1,0.1],"intensity_candela_proxy":25}}})"));
    UPointLightComponent* L2 = AddGroupLight(V, TEXT("lg"), TEXT(R"({"color":[1,1,1],"states":{"defaultState":{"color":[1,1,1],"intensity_candela_proxy":80},
        "emergencyState":{"color":[1,0,0],"intensity_candela_proxy":10}}})"));
    UPointLightComponent* Other = AddGroupLight(V, TEXT("other"), TEXT(R"({"states":{"defaultState":{"intensity_candela_proxy":70},"emergencyState":{"intensity_candela_proxy":1}}})"));
    for (UPointLightComponent* L : {L1, L2, Other}) L->SetIntensity(50);
    TArray<FSCButtonFace> Faces = {F};
    V->BuildButtonPanels(Faces, [](const FString&) -> UTexture2D* { return nullptr; });
    if (!TestEqual(TEXT("one operable game panel"), V->FloorPanels.Num(), 1)) return false;
    const FSCFloorPanel& P = V->FloorPanels[0];
    TestTrue(TEXT("a Buttons panel with the render's nodes"), P.Kind == ESCPanelKind::Buttons && P.Layout.Options.Num() == 3);
    TestEqual(TEXT("its face"), P.Face, 0);
    TestEqual(TEXT("the group it drives (the chipset both link)"), V->LightGroupsLinkedBy(0, P.Links), TArray<int32>{0});
    TestEqual(TEXT("default render at rest"), P.ImageForState(), FString(TEXT("default.png")));

    // Aim: a ray at each node's centre picks that node; between nodes nothing; from behind nothing.
    for (int32 O = 0; O < 3; ++O)
    {
        FVector At;
        TestTrue(TEXT("world point"), V->FloorPanelWorldPoint(0, O, At));
        int32 Panel = INDEX_NONE, Option = INDEX_NONE;
        TestTrue(*FString::Printf(TEXT("aim at node %d"), O), V->AimFloorPanel(At + FVector(80, 10, 5), (At - (At + FVector(80, 10, 5))).GetSafeNormal(), 300, nullptr, Panel, Option));
        TestEqual(*FString::Printf(TEXT("node %d under the crosshair"), O), Option, O);
    }
    {
        const FVector Gap = Face->GetComponentTransform().TransformPosition(FVector(0, 0, 35 - 70 * (430.0 / 1280.0) - 2)); // between On and Auxiliary
        int32 Panel = INDEX_NONE, Option = INDEX_NONE;
        TestTrue(TEXT("on the face between nodes"), V->AimFloorPanel(Gap + FVector(80, 0, 0), FVector(-1, 0, 0), 300, nullptr, Panel, Option));
        TestEqual(TEXT("no node between nodes"), Option, INDEX_NONE);
        TestFalse(TEXT("nothing from behind"), V->AimFloorPanel(Gap - FVector(80, 0, 0), FVector(1, 0, 0), 300, nullptr, Panel, Option));
    }

    // E on Emergency: the group's Emergency on its lights (only those), the panel's switch and light states, its render.
    TestTrue(TEXT("Emergency pressed"), V->PressFloorPanel(0, 2) > 0);
    TestNearlyEqual(TEXT("light 1 emergency"), double(L1->Intensity), 25.0, 1e-3);
    TestTrue(TEXT("light 1 red"), L1->GetLightColor().Equals(FLinearColor(1, 0.1f, 0.1f), 1e-3f));
    TestNearlyEqual(TEXT("light 2 emergency"), double(L2->Intensity), 10.0, 1e-3);
    TestNearlyEqual(TEXT("a light of another group unchanged"), double(Other->Intensity), 50.0, 1e-3);
    TestEqual(TEXT("the group's state"), V->LightGroups[0].LightState, FString(TEXT("Emergency")));
    TestEqual(TEXT("switch state from the press"), V->FloorPanels[0].UiState.FindRef(TEXT("LightSwitchState")), FString(TEXT("LightSwitchAlarm")));
    TestEqual(TEXT("light state from the group"), V->FloorPanels[0].UiState.FindRef(TEXT("LightState")), FString(TEXT("LightsAlarm")));
    TestEqual(TEXT("the combined render"), V->FloorPanels[0].ImageForState(), FString(TEXT("emergency.png")));
    // Auxiliary: a light without that state keeps what it shows; the render pinning the switch alone.
    TestTrue(TEXT("Auxiliary pressed"), V->PressFloorPanel(0, 1) > 0);
    TestNearlyEqual(TEXT("light 1 auxiliary"), double(L1->Intensity), 40.0, 1e-3);
    TestNearlyEqual(TEXT("light 2 has no auxiliary state: unchanged"), double(L2->Intensity), 10.0, 1e-3);
    TestEqual(TEXT("render for LightSwitchLow + LightsLow"), V->FloorPanels[0].ImageForState(), FString(TEXT("low.png")));
    // On: back to the default render.
    TestTrue(TEXT("On pressed"), V->PressFloorPanel(0, 0) > 0);
    TestNearlyEqual(TEXT("light 2 default"), double(L2->Intensity), 80.0, 1e-3);
    TestEqual(TEXT("default render"), V->FloorPanels[0].ImageForState(), FString(TEXT("default.png")));
    // The group switched by another path (sc.Lights.Groups, another panel): the panel follows it.
    V->DeliverLightGroupTag(0, TEXT("/Interaction/LightGroup/SetEmergency"));
    TestEqual(TEXT("a panel follows its group however it changed"), V->FloorPanels[0].UiState.FindRef(TEXT("LightState")), FString(TEXT("LightsAlarm")));
    TestEqual(TEXT("its own switch state stays"), V->FloorPanels[0].UiState.FindRef(TEXT("LightSwitchState")), FString(TEXT("LightSwitchOn")));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorPadLightsTest, "SCBridge.Panels.DoorPadLights", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorPadLightsTest::RunTest(const FString&)
{
    FSCFloorPanel TagOnly;
    TagOnly.Sendables = {{TEXT("Lamp"), TEXT("/Interaction/LightGroup/SetAuxiliary")},
                        {TEXT("Door"), TEXT("/Interaction/Door/Open")}};
    TestTrue(TEXT("the sent LightGroup tag suffices without state transitions"), TagOnly.SwitchesLights(TEXT("Lamp")));
    TestFalse(TEXT("a sent tag in another family is not a light button"), TagOnly.SwitchesLights(TEXT("Door")));
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* Rig = AddRig(V, TEXT("Hatch"));
    AddClip(V, Rig, TEXT("hatch_open"), TEXT("Open"), {0, 25, 50});
    AddClip(V, Rig, TEXT("hatch_close"), TEXT("Close"), {50, 25, 0});
    FSCDoorRecord R;
    R.Door.bValid = true;
    R.Door.OpenTag = TEXT("Open");
    R.Door.CloseTag = TEXT("Close");
    V->DoorRecords.Add(Rig, R);
    V->LightGroups.Add(TestLightGroup());
    UPointLightComponent* Lamp = AddGroupLight(V, TEXT("lg"), TEXT(R"({"color":[1,1,1],"states":{"defaultState":{"color":[1,1,1],"intensity_candela_proxy":100},
        "auxiliaryState":{"color":[1,1,1],"intensity_candela_proxy":40},"emergencyState":{"color":[1,0.1,0.1],"intensity_candela_proxy":25}}})"));
    Lamp->SetIntensity(50); // as imported: no state applied yet

    // Pads of the door, their faces looking along -X: a door button over a shelf of a lock and two light buttons. While the
    // lights are low the first light button is another one, which the render of that state lists; so are the lock's button of a
    // locked door and the one button of a pad without power. No render of a hovered button: a package may have none.
    auto Button = [](const TCHAR* Node, const TCHAR* I, double X, double Y, double W, double H) { return FSCUiButton{Node, FName(I), FBox2D(FVector2D(X, Y), FVector2D(X + W, Y + H))}; };
    auto Shelf = [&](bool bLocked, bool bLow) {
        return TArray<FSCUiButton>{Button(TEXT("DoorButton"), TEXT("OpenDoor"), 0, 0, 720, 900), Button(TEXT("DoorButton"), TEXT("CloseDoor"), 0, 0, 720, 900),
                                   Button(bLocked ? TEXT("UnlockButton") : TEXT("LockButton"), bLocked ? TEXT("UnlockDoor") : TEXT("LockDoor"), 40, 1000, 200, 200),
                                   Button(bLow ? TEXT("LightButton_Normal") : TEXT("LightButton_Low"), bLow ? TEXT("LightsOn") : TEXT("LightsLow"), 260, 1000, 200, 200),
                                   Button(TEXT("LightButton_Emergency"), TEXT("LightsAlarm"), 480, 1000, 200, 200)};
    };
    TArray<FSCButtonFace> Faces;
    auto AddPad = [&](const TCHAR* Id, double Y, bool bLinked, bool bLightsAtRest = true) {
        auto* Pad = NewObject<UBoxComponent>(V);
        V->AddInstanceComponent(Pad);
        Pad->SetBoxExtent(FVector(2, 20, 35));
        Pad->SetCollisionProfileName(TEXT("BlockAll"));
        Pad->SetupAttachment(Rig);
        Pad->SetRelativeLocation(FVector(0, Y, 400));
        Pad->RegisterComponent();
        V->DoorControls.Add(Pad, Rig);
        auto* Screen = NewObject<UStaticMeshComponent>(V);
        Screen->SetupAttachment(Pad);
        Screen->SetRelativeLocation(FVector(-3, 0, 0));
        Screen->RegisterComponent();
        FSCButtonFace F;
        const FVector3f TL(0, -20, 35), TR(0, 20, 35), BL(0, -20, -35), BR(0, 20, -35);
        F.Geometry.Positions = {TL, BL, TR, TR, BL, BR};
        F.Geometry.UVs = {FVector2f(0, 0), FVector2f(0, 1), FVector2f(1, 0), FVector2f(1, 0), FVector2f(0, 1), FVector2f(1, 1)};
        F.Geometry.Fronts = {FVector3f(-3, 0, 0), FVector3f(-3, 0, 0)};
        F.Geometry.Nodes = {INDEX_NONE, INDEX_NONE};
        F.Geometry.Soft = {false, false};
        F.Component = Screen;
        F.Slot = 0;
        F.Panel = Pad;
        F.EntityId = Id;
        F.Interior = 0;
        // The unlinked one is a loadout item, of which the package lists neither links nor what it sends.
        if (bLinked)
        {
            F.Links = {TEXT("chip")};
            F.Sendables = {{TEXT("OpenDoor"), TEXT("/Interaction/Door/Open")}, {TEXT("LightsOn"), TEXT("/Interaction/LightGroup/SetDefault")},
                           {TEXT("LightsLow"), TEXT("/Interaction/LightGroup/SetAuxiliary")}, {TEXT("LightsAlarm"), TEXT("/Interaction/LightGroup/SetEmergency")}};
        }
        F.ImageSizePx = FVector2D(720, 1280);
        F.Buttons = Shelf(false, false);
        if (!bLightsAtRest) F.Buttons.SetNum(2); // the door's
        FSCUiStateType Lock;
        Lock.Name = TEXT("DoorLockState");
        Lock.DefaultState = TEXT("DoorUnlocked");
        Lock.Transitions = {{FString(), TEXT("LockDoor"), TEXT("DoorLocked")}, {FString(), TEXT("UnlockDoor"), TEXT("DoorUnlocked")}};
        FSCUiStateType Override;
        Override.Name = TEXT("OverrideableState");
        Override.DefaultState = TEXT("CannotOverride");
        Override.Transitions = {{FString(), TEXT("Override"), TEXT("CannotOverride")}};
        F.StateTypes = TestLightStates();
        F.StateTypes.Append({Lock, Override});
        F.DefaultImage = TEXT("pad.png");
        F.StateImages = {TestStateImage(TEXT("open.png"), {TEXT("DoorOpenState.DoorOpened")}), TestStateImage(TEXT("locked.png"), {TEXT("DoorLockState.DoorLocked")}),
                         TestStateImage(TEXT("low.png"), {TEXT("LightState.LightsLow")}),
                         TestStateImage(TEXT("open_low.png"), {TEXT("DoorOpenState.DoorOpened"), TEXT("LightState.LightsLow")}),
                         TestStateImage(TEXT("locked_low.png"), {TEXT("DoorLockState.DoorLocked"), TEXT("LightState.LightsLow")}),
                         TestStateImage(TEXT("no_power.png"), {TEXT("PowerState.PowerLost")})};
        FSCScreenFace& Face = V->ScreenFaces.AddDefaulted_GetRef();
        Face.Component = Screen;
        Face.Slot = 0;
        Face.Panel = Pad;
        Face.Default = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), V);
        for (FSCUiStateImage& I : F.StateImages)
        {
            Face.States.Add(I.Key(), UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), V));
            const bool bLocked = I.States.Contains(TEXT("DoorLockState.DoorLocked")), bLow = I.States.Contains(TEXT("LightState.LightsLow"));
            const bool bPowerLost = I.States.Contains(TEXT("PowerState.PowerLost"));
            I.bOwnButtons = bLocked || bLow || bPowerLost;
            if (bPowerLost) I.Buttons = {Button(TEXT("power_low_base"), TEXT("Override"), 18, 93, 684, 1094)};
            else if (I.bOwnButtons) I.Buttons = Shelf(bLocked, bLow);
        }
        Faces.Add(F);
    };
    AddPad(TEXT("pad"), 0, true);
    AddPad(TEXT("unlinked"), 100, false);
    AddPad(TEXT("lights_only_while_low"), 200, true, false);
    V->BuildButtonPanels(Faces, [](const FString&) -> UTexture2D* { return nullptr; });
    V->BuildExploration();
    V->bCollisionReady = true;
    const int32 Door = V->DoorForRig(Rig);
    if (!TestTrue(TEXT("the door, and its pads"), Door != INDEX_NONE && V->PanelAims.Num() == 3 && V->DoorPanelLocks.Num() == 3 && V->FloorPanels.IsEmpty())) return false;

    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Player = World->SpawnActor<ASCFirstPersonCharacter>(ASCFirstPersonCharacter::StaticClass(), FTransform(FVector(-150, 0, 400)), Params);
    Player->Vehicle = V;
    // The player looks straight at a button of a pad's face; the popout is for it. The action it offers, "-" before a greyed one.
    auto LookAt = [&](int32 Aim, const TCHAR* Node) -> FString {
        FVector At;
        if (!V->PanelButtonWorldPoint(Aim, Node, At)) return FString::Printf(TEXT("no button %s"), Node);
        Player->SetActorLocation(At - FVector(150, 0, 0) - (Player->GetInteractionOrigin() - Player->GetActorLocation()));
        Player->UpdatePrompt();
        const FSCPromptOption* O = Player->GetPrompt().SelectedOption();
        return O ? (O->bAvailable ? TEXT("") : TEXT("-")) + O->Label : FString();
    };
    auto Shown = [&](int32 Face) { return V->ScreenFaces[Face].Shown; };

    // The door's button: the door opens, the lights stay as imported.
    TestEqual(TEXT("the door's button offers the door"), LookAt(0, TEXT("DoorButton")), FString(TEXT("Open")));
    TestTrue(TEXT("E opens the door"), Player->Interact() && V->IsDoorOpen(Door));
    V->Tick(1.f);
    TestTrue(TEXT("the lights are left alone"), Lamp->Intensity == 50 && V->LightGroups[0].LightState.IsEmpty());
    TestEqual(TEXT("the pad shows the open door"), Shown(0), FString(TEXT("DoorOpenState.DoorOpened")));

    // The light button: the group's Auxiliary state on its light, the door stays open and still.
    TestEqual(TEXT("the light button offers its light state"), LookAt(0, TEXT("LightButton_Low")), FString(TEXT("Auxiliary")));
    TestTrue(TEXT("E switches the lights"), Player->Interact());
    TestNearlyEqual(TEXT("auxiliary light"), double(Lamp->Intensity), 40.0, 1e-3);
    TestTrue(TEXT("the door stays as it is"), V->IsDoorOpen(Door) && !V->IsDoorPlaying(Door));
    TestEqual(TEXT("the pad shows both states"), Shown(0), FString(TEXT("DoorOpenState.DoorOpened+LightState.LightsLow")));
    TestEqual(TEXT("a pad without a link does not follow the group"), Shown(1), FString(TEXT("DoorOpenState.DoorOpened")));

    // In its place that render has the button back to the default state.
    TestEqual(TEXT("the button that is gone"), LookAt(0, TEXT("LightButton_Low")), FString(TEXT("no button LightButton_Low")));
    TestEqual(TEXT("the button in its place"), LookAt(0, TEXT("LightButton_Normal")), FString(TEXT("Default")));
    TestTrue(TEXT("E switches back"), Player->Interact());
    TestNearlyEqual(TEXT("default light"), double(Lamp->Intensity), 100.0, 1e-3);
    TestEqual(TEXT("the pad shows the open door again"), Shown(0), FString(TEXT("DoorOpenState.DoorOpened")));

    // Emergency has no render of its own: the lights change, the pad keeps the door's. The door and the lock leave them.
    TestEqual(TEXT("the other light button"), LookAt(0, TEXT("LightButton_Emergency")), FString(TEXT("Emergency")));
    TestTrue(TEXT("E switches to emergency"), Player->Interact() && V->IsDoorOpen(Door));
    TestNearlyEqual(TEXT("emergency light"), double(Lamp->Intensity), 25.0, 1e-3);
    TestEqual(TEXT("the pad's render"), Shown(0), FString(TEXT("DoorOpenState.DoorOpened")));
    TestEqual(TEXT("the door's button closes the door"), LookAt(0, TEXT("DoorButton")), FString(TEXT("Close")));
    TestTrue(TEXT("E closes it"), Player->Interact() && !V->IsDoorOpen(Door));
    V->Tick(1.f);
    TestEqual(TEXT("the lock control is the door's (greyed: this player does not own the ship)"), LookAt(0, TEXT("LockButton")), FString(TEXT("-Lock")));
    TestTrue(TEXT("locked by its owner"), V->SetDoorLocked(Door, true) && V->IsDoorLocked(Door));
    TestTrue(TEXT("the lights stay in emergency"), FMath::IsNearlyEqual(Lamp->Intensity, 25.f) && V->LightGroups[0].LightState == TEXT("Emergency"));
    // Switched from elsewhere (a light panel, the Ship Link): the pad follows, beside the lock.
    V->DeliverLightGroupTag(0, TEXT("/Interaction/LightGroup/SetAuxiliary"));
    TestEqual(TEXT("locked, and the lights low"), Shown(0), FString(TEXT("DoorLockState.DoorLocked+LightState.LightsLow")));

    // On the locked pad each button is its own: the lights', and the door's lock control in its place.
    TestEqual(TEXT("a light button of the locked pad"), LookAt(0, TEXT("LightButton_Normal")), FString(TEXT("Default")));
    TestEqual(TEXT("its lock control"), LookAt(0, TEXT("UnlockButton")), FString(TEXT("-Unlock")));

    // The unlinked pad's light button is greyed and does nothing, to the door neither.
    TestEqual(TEXT("not connected"), LookAt(1, TEXT("LightButton_Emergency")), FString(TEXT("-LightsAlarm")));
    TestTrue(TEXT("with why"), Player->GetPrompt().SelectedOption() && !Player->GetPrompt().SelectedOption()->Note.IsEmpty());
    TestFalse(TEXT("E does nothing"), Player->Interact());
    TestTrue(TEXT("neither light nor door"), FMath::IsNearlyEqual(Lamp->Intensity, 40.f) && !V->IsDoorOpen(Door) && !V->IsDoorPlaying(Door) && V->IsDoorLocked(Door));

    // Without power the pad is one button, no light's: E is the door's all over it, where the lock's button was too.
    TestTrue(TEXT("unlocked"), V->SetDoorLocked(Door, false));
    V->ScreenFaces[0].Pinned = TEXT("PowerState.PowerLost");
    V->RefreshPanelScreens();
    TestEqual(TEXT("the pad without power"), Shown(0), FString(TEXT("PowerState.PowerLost")));
    TestEqual(TEXT("its button is the door's"), LookAt(0, TEXT("power_low_base")), FString(TEXT("Open")));
    const FSCPanelAim& Aim = V->PanelAims[0];
    Player->SetActorLocation(Player->GetActorLocation() + Aim.Frame().TransformPosition(Aim.Geometry.PointAt(Aim.Geometry.ContentFromUV(FVector2f(140.f / 720, 1100.f / 1280)))) -
                             Aim.Frame().TransformPosition(Aim.Geometry.PointAt(Aim.Geometry.ContentFromUV(FVector2f(360.f / 720, 640.f / 1280)))));
    Player->UpdatePrompt();
    TestTrue(TEXT("and so is the lock's place"), Player->GetPrompt().SelectedOption() && Player->GetPrompt().SelectedOption()->Label == TEXT("Open"));
    TestTrue(TEXT("E opens the door and leaves the lights"), Player->Interact() && V->IsDoorOpen(Door) && FMath::IsNearlyEqual(Lamp->Intensity, 40.f));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLiftRiderTest, "SCBridge.Lift.RiderPassesPath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLiftRiderTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* V = World->SpawnActor<ASCVehicle>(ASCVehicle::StaticClass(), FTransform::Identity, Params);
    auto Block = [&](AActor* Owner, USceneComponent* Parent, const FVector& Centre, const FVector& Extent) {
        auto* Box = NewObject<UBoxComponent>(Owner);
        Box->SetBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetupAttachment(Parent);
        Box->SetRelativeLocation(Centre);
        Box->RegisterComponent();
        return Box;
    };
    // A lift of two stops on a vertical shaft at (0, 0): top z 0, bottom z -1000 (container frame, cm); speed 3.5 m/s.
    auto* Container = NewObject<USceneComponent>(V);
    Container->SetupAttachment(V->GetRootComponent());
    Container->RegisterComponent();
    TSharedPtr<FSCLift> Lift = MakeShared<FSCLift>();
    Lift->Id = 0;
    Lift->MaxSpeed = 3.5f;
    Lift->EasingDistance = 2.f;
    Lift->OpenWaitTime = 0.f;
    Lift->QueueWaitTime = 0.f;
    Lift->IdlingPeriod = 120.f;
    FSCLiftStop Bottom, Top;
    Bottom.Index = 0; Bottom.Local = FVector(0, 0, -1000); Bottom.S = 0; Bottom.ZCm = -1000;
    Top.Index = 1; Top.Local = FVector::ZeroVector; Top.S = 10; Top.ZCm = 0;
    Lift->Stops = {Bottom, Top};
    Lift->RestStop = Lift->CurrentStop = 1;
    Lift->S = 10;
    auto* Anchor = NewObject<USceneComponent>(V);
    Anchor->SetupAttachment(Container);
    Anchor->ComponentTags.Add(TEXT("SCLift"));
    Anchor->RegisterComponent();
    auto* Carriage = NewObject<USceneComponent>(V);
    Carriage->SetupAttachment(Anchor);
    Carriage->RegisterComponent();
    Block(V, Carriage, FVector(0, 0, -10), FVector(150, 150, 10)); // the platform: top at the stop's height
    Lift->Anchor = Anchor;
    Lift->AnchorBase = FVector::ZeroVector;
    Lift->CarriageAnchor = Carriage;
    Lift->Host.PlayDoor = [](USCRigComponent*, bool, float) { return false; };
    Lift->Host.IsDoorOpen = [](const USCRigComponent*) { return true; };
    Lift->Host.IsDoorMoving = [](const USCRigComponent*) { return false; };
    V->Lifts.Add(Lift);
    // A slab reaching half way into the shaft 3 m under the top stop (the C2 hold's shoulder ceiling), the ground the leg ends
    // on just under the bottom stop, a wall beside the shaft outside the path.
    AActor* Set = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
    auto* SetRoot = NewObject<USceneComponent>(Set);
    Set->SetRootComponent(SetRoot);
    SetRoot->RegisterComponent();
    UBoxComponent* Slab = Block(Set, SetRoot, FVector(150, 0, -300), FVector(150, 400, 30));
    UBoxComponent* Ground = Block(Set, SetRoot, FVector(0, 0, -1020 - 50), FVector(500, 500, 50));
    UBoxComponent* Wall = Block(Set, SetRoot, FVector(600, 0, -500), FVector(50, 400, 600));
    // The vehicle's own lowest part under the shaft (its exploration bounds reach down there: the fall recovery is below it).
    Block(V, V->GetRootComponent(), FVector(0, 0, -1400), FVector(300, 300, 50));

    // The rider: standing on the platform over the slab's edge (its axis 90 cm toward the slab, its edge over it).
    auto* Character = World->SpawnActor<ASCFirstPersonCharacter>(ASCFirstPersonCharacter::StaticClass(), FTransform(FVector(90, 0, 200)), Params);
    const double Half = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    V->AddSpawnPoint(FSCSpawnKind::Interior, TEXT("carriage"), FTransform(FVector(90, 0, 0)));
    V->bCollisionReady = true;
    TestTrue(TEXT("explores onto the carriage"), Character->Explore(V));
    for (int32 I = 0; I < 30; ++I) { Character->Tick(1.f / 60); Character->GetCharacterMovement()->TickComponent(1.f / 60, LEVELTICK_All, nullptr); }
    const double Start = Character->GetActorLocation().Z - Half;
    TestNearlyEqual(TEXT("standing on the platform"), Start, 0.0, 3.0);

    // At rest nothing rides; on the leg the capsule over the carriage rides it, and the leg's obstacles are the slab only.
    TestEqual(TEXT("not moving: no rider"), V->LiftRiddenBy(Character->GetActorLocation() - FVector(0, 0, Half)), INDEX_NONE);
    Lift->RequestStop(0, TEXT("test"), NAME_None);
    for (int32 I = 0; I < 600 && Lift->State != ESCLiftState::Moving; ++I) Lift->Tick(1.0 / 60);
    if (!TestEqual(TEXT("the leg started"), Lift->State, ESCLiftState::Moving)) return false;
    TestEqual(TEXT("the capsule on the moving carriage rides it"),
              V->LiftRiddenBy(Character->GetActorLocation() - FVector(0, 0, Half)), 0);
    TestEqual(TEXT("not beside the carriage"), V->LiftRiddenBy(FVector(400, 0, -10)), INDEX_NONE);
    const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Passed = V->LiftPathObstacles(0);
    TestTrue(TEXT("the slab is passed through"), Passed.Contains(Slab));
    TestFalse(TEXT("the ground the leg ends on is not"), Passed.Contains(Ground));
    TestFalse(TEXT("a wall outside the path is not"), Passed.Contains(Wall));
    TestFalse(TEXT("the carriage's own platform is not"), Passed.ContainsByPredicate([&](const TWeakObjectPtr<UPrimitiveComponent>& C) { return C.Get() && V->LiftCarrying(C.Get()) == 0; }));

    // The ride, frame by frame as in the game loop (the vehicle, then the character, then its movement), from the stop it stands
    // at to To; returns the spread of the feet's height over the carriage (min, max).
    IConsoleVariable* Carry = IConsoleManager::Get().FindConsoleVariable(TEXT("sc.Lift.CarryRiders"));
    if (!TestNotNull(TEXT("sc.Lift.CarryRiders"), Carry)) return false;
    ON_SCOPE_EXIT { Carry->Set(1); };
    auto Ride = [&](int32 To, double& Min, double& Max) {
        Min = TNumericLimits<double>::Max();
        Max = -Min;
        if (Lift->State != ESCLiftState::Moving) Lift->RequestStop(To, TEXT("test"), NAME_None);
        for (int32 I = 0; I < 2400 && !(Lift->CurrentStop == To && Lift->State != ESCLiftState::Moving); ++I)
        {
            V->Tick(1.f / 60);
            Character->Tick(1.f / 60);
            Character->GetCharacterMovement()->TickComponent(1.f / 60, LEVELTICK_All, nullptr);
            if (Lift->State != ESCLiftState::Moving) continue;
            const double Rel = Character->GetActorLocation().Z - Half - Anchor->GetComponentLocation().Z;
            Min = FMath::Min(Min, Rel);
            Max = FMath::Max(Max, Rel);
        }
    };
    double Min, Max;
    // Without the rule (failing first): the capsule's edge lands on the slab and stays there while the carriage goes on.
    Carry->Set(0);
    Ride(0, Min, Max);
    TestEqual(TEXT("off: arrived at the bottom stop"), Lift->CurrentStop, 0);
    TestTrue(*FString::Printf(TEXT("off: the rider is caught on the slab (feet over the carriage %.2f .. %.2f cm)"), Min, Max), Max - Min > 100.0);
    TestTrue(TEXT("off: left on the slab"), Character->GetActorLocation().Z - Half > -400.0);
    // With the rule: back at the top, on the carriage again, down past the slab and up again.
    Carry->Set(1);
    Ride(1, Min, Max);
    TestTrue(TEXT("on the carriage at the top again"), Character->Explore(V));
    for (int32 I = 0; I < 30; ++I) { Character->Tick(1.f / 60); Character->GetCharacterMovement()->TickComponent(1.f / 60, LEVELTICK_All, nullptr); }
    Ride(0, Min, Max);
    TestEqual(TEXT("arrived at the bottom stop"), Lift->CurrentStop, 0);
    TestTrue(*FString::Printf(TEXT("down: rider kept on the carriage (feet over the carriage %.2f .. %.2f cm)"), Min, Max), Max - Min < 4.0 && Min > -3.0);
    TestNearlyEqual(TEXT("at the bottom with the carriage"), Character->GetActorLocation().Z - Half, -1000.0, 4.0);
    Ride(1, Min, Max);
    TestTrue(*FString::Printf(TEXT("up: rider kept on the carriage (feet over the carriage %.2f .. %.2f cm)"), Min, Max), Max - Min < 4.0 && Min > -3.0);
    TestNearlyEqual(TEXT("at the top with the carriage"), Character->GetActorLocation().Z - Half, 0.0, 4.0);

    // The leg sweep sees the hatch's actual rig in the shaft.
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* Hatch = AddRig(V, TEXT("Hatch"));
    Hatch->SetWorldLocation(V->GetActorTransform().TransformPosition(FVector(0, 0, -500)));
    AddClip(V, Hatch, TEXT("hatch_open"), TEXT("Open"), {0, 10, 20, 30, 40});
    AddClip(V, Hatch, TEXT("hatch_close"), TEXT("Close"), {40, 30, 20, 10, 0});
    FSCDoorInteraction& Door = V->Doors.AddDefaulted_GetRef();
    Door.Rig = Hatch;
    Door.Fragment = TEXT("SCItemDoor");
    Door.Joint = TEXT("Bone");
    FString By;
    auto Sweep = [&] { return V->SweepLiftLeg(0, 1, 0, By); };
    V->SeekPreviewClip(0, 2);
    TestTrue(TEXT("a scrubbed hatch obstructs the leg"), Sweep() == FSCLiftHost::ELeg::Blocked);
    V->PlayPreviewClip(0, ESCClipLoop::Loop, 1.f);
    TestTrue(TEXT("a looping hatch needs a new Open order"), Sweep() == FSCLiftHost::ELeg::Blocked);
    V->Interactions.At(0, TEXT("call")).Links = {{TEXT("Descend"), TEXT("hatch"), TEXT("Open")}};
    V->Interactions.At(0, TEXT("hatch")).DoorRig = Hatch;
    TestEqual(TEXT("the call's link opens the looping hatch"), V->RedeliverDoorLinks(0, TEXT("call"), TEXT("Descend")), 1);
    TestTrue(TEXT("the lift waits for the authored Open"), Sweep() == FSCLiftHost::ELeg::Wait);
    V->Tick(.5f);
    TestTrue(TEXT("the fully open hatch clears the leg"), Sweep() == FSCLiftHost::ELeg::Clear);
    V->PlayPreviewClip(1, ESCClipLoop::Once, 1.f);
    TestTrue(TEXT("the lift waits for an untargeted one-shot Close"), Sweep() == FSCLiftHost::ELeg::Wait);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLiftTransportDoorsTest, "SCBridge.Lift.TransportDoors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLiftTransportDoorsTest::RunTest(const FString&)
{
    const TCHAR* Cases[] = {TEXT("scrub while open"), TEXT("loop while open"), TEXT("scrub while idle"),
                            TEXT("scrub while waiting for the hatch"), TEXT("untargeted Close while open"),
                            TEXT("scrub during Closing"), TEXT("stop during Opening"), TEXT("scrub during Opening")};
    for (int32 Case = 0; Case < UE_ARRAY_COUNT(Cases); ++Case)
    {
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
        ON_SCOPE_EXIT { World->DestroyWorld(false); };
        auto* V = World->SpawnActor<ASCVehicle>();
        V->ClipCatalog = NewObject<USCClipCatalog>(V);
        auto Lift = MakeShared<FSCLift>();
        Lift->Id = Lift->Interior = 0;
        Lift->MaxSpeed = 3.f;
        Lift->EasingDistance = 1.f;
        Lift->Stops.SetNum(2);
        Lift->Stops[0].Index = 0;
        Lift->Stops[1].Index = 1;
        Lift->Stops[1].Local.Z = Lift->Stops[1].ZCm = 400.;
        Lift->Stops[1].S = 4.;
        USCRigComponent* Gate = AddRig(V, TEXT("Gate"));
        USCRigComponent* Landing = AddRig(V, TEXT("Landing"));
        Lift->Gate.Add({TEXT("gate"), Gate, 1.f});
        Lift->Stops[0].LandingDoors.Add({TEXT("landing"), Landing, 1.f});
        for (USCRigComponent* Rig : {Gate, Landing})
        {
            AddClip(V, Rig, *(Rig->OwnerEntity + TEXT("_open")), TEXT("Open"), {0, 10, 20, 30, 40});
            AddClip(V, Rig, *(Rig->OwnerEntity + TEXT("_close")), TEXT("Close"), {40, 30, 20, 10, 0});
            FSCDoorInteraction& Door = V->Doors.AddDefaulted_GetRef();
            Door.Rig = Rig;
            Door.Fragment = TEXT("SCItemDoor");
            Door.Joint = TEXT("Bone");
            V->LiftDrivenRigs.Add(Rig);
        }
        V->Lifts.Add(Lift);
        SCVehicleLifts::BindLift(V, *Lift);
        V->ResetPreviewPose();
        TestTrue(TEXT("reset keeps an idle lift at rest"), Lift->IsIdle() && V->LiftsAtRest());
        if (Case >= 6)
        {
            Lift->RequestStop(0, TEXT("call"), NAME_None);
            V->Tick(.02f);
            V->Tick(.06f);
            TestEqual(TEXT("the lift is opening its doors"), Lift->State, ESCLiftState::Opening);
            V->PausePreviewClip(0, true);
            const double Paused = BoneX(Gate);
            for (int32 I = 0; I < 30; ++I) V->Tick(.02f);
            TestEqual(TEXT("a paused opening keeps its pose"), BoneX(Gate), Paused);
            if (Case == 6) V->StopPreviewClip(0);
            else V->SeekPreviewClip(0, 2);
            const double Edited = BoneX(Gate);
            for (int32 I = 0; I < 30; ++I) V->Tick(.02f);
            TestTrue(TEXT("the interrupted opening ends without restarting the door"), Lift->IsIdle() && BoneX(Gate) == Edited);
            continue;
        }
        const bool bOpen = Case != 2 && Case != 3;
        if (bOpen)
        {
            Lift->RequestStop(0, TEXT("call"), NAME_None);
            for (int32 I = 0; I < 60 && Lift->State != ESCLiftState::Open; ++I) V->Tick(.02f);
            TestEqual(TEXT("both doors open at the stop"), BoneX(Gate) + BoneX(Landing), 80.);
        }
        bool bHatchWaiting = Case == 3;
        Lift->Host.SweepLeg = [&](int32, int32, FString&) { return bHatchWaiting ? FSCLiftHost::ELeg::Wait : FSCLiftHost::ELeg::Clear; };
        if (Case == 3 || Case == 5)
        {
            Lift->RequestStop(1, TEXT("call"), NAME_None);
            V->Tick(.02f);
            V->Tick(.02f);
            TestEqual(TEXT("the next leg is held before the edit"), Lift->State,
                Case == 3 ? ESCLiftState::WaitingForGateway : ESCLiftState::Closing);
        }
        for (const int32 Index : {0, 2})
        {
            if (Case == 1) V->PlayPreviewClip(Index, ESCClipLoop::Loop, 1.f);
            else if (Case == 4) V->PlayPreviewClip(Index + 1, ESCClipLoop::Once, 1.f);
            else V->SeekPreviewClip(Index + (Case == 5 ? 1 : 0), 2);
        }
        if (Case == 1 || Case == 4) V->Tick(.2f);
        TestEqual(TEXT("the preview put both doors at mid-travel"), BoneX(Gate) + BoneX(Landing), 40.);
        if (Case == 0 || Case == 2)
            TestTrue(TEXT("a parked lift can hold a paused door pose"), Lift->IsIdle());
        if (Case == 1 || Case == 4)
            TestFalse(TEXT("moving preview doors keep a parked lift busy"), Lift->IsIdle());
        if (Case == 0)
        {
            Lift->RequestStop(0, TEXT("call"), NAME_None);
            for (int32 I = 0; I < 30; ++I) V->Tick(.02f);
            TestEqual(TEXT("a call at the open stop reopens its scrubbed doors"), BoneX(Gate) + BoneX(Landing), 80.);
        }
        if (Case == 2)
        {
            Lift->ReceiveNode(0, TEXT("DoorClose"), TEXT("button"), NAME_None);
            for (int32 I = 0; I < 30; ++I) V->Tick(.02f);
            TestTrue(TEXT("a Close input at the idle stop closes its scrubbed doors"), V->IsDoorStateKnown(0) &&
                V->IsDoorStateKnown(1) && BoneX(Gate) == 0. && BoneX(Landing) == 0.);
        }
        if (Case == 0 || Case == 2)
            for (const int32 Index : {0, 2}) V->SeekPreviewClip(Index, 2);
        if (Case == 3) bHatchWaiting = false;
        else if (Case != 5) Lift->RequestStop(1, TEXT("call"), NAME_None);

        bool bDeparted = false;
        Lift->OnDeparted.AddLambda([&](int32) {
            bDeparted = true;
            TestTrue(FString(Cases[Case]) + TEXT(": the gate and landing door are closed at departure"),
                V->IsDoorStateKnown(0) && V->IsDoorStateKnown(1) && BoneX(Gate) == 0. && BoneX(Landing) == 0. &&
                !V->IsDoorPlaying(0) && !V->IsDoorPlaying(1));
        });
        for (int32 I = 0; I < 100 && !bDeparted; ++I) V->Tick(.02f);
        TestTrue(FString(Cases[Case]) + TEXT(": the lift departed"), bDeparted);

        V->SeekPreviewClip(2, 2);
        V->Interactions.At(0, TEXT("button")).Links = {{TEXT("Close"), TEXT("landing"), TEXT("Close")}};
        V->Interactions.At(0, TEXT("landing")).DoorRig = Landing;
        TestEqual(TEXT("an explicit Close link is handled"), V->SendInteractionIn(0, TEXT("button"), TEXT("Close")), 1);
        V->Tick(.5f);
        TestTrue(TEXT("the Close link moves a scrubbed landing door to its end"), V->IsDoorStateKnown(1) && BoneX(Landing) == 0.);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorSensorPreviewTest, "SCBridge.Doors.SensorPreview", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorSensorPreviewTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* Rig = AddRig(V, TEXT("Door"));
    AddClip(V, Rig, TEXT("open"), TEXT("Open"), {0, 10, 20, 30, 40});
    AddClip(V, Rig, TEXT("close"), TEXT("Close"), {40, 30, 20, 10, 0});
    FSCDoorInteraction& Door = V->Doors.AddDefaulted_GetRef();
    Door.Rig = Rig;
    Door.Fragment = TEXT("SCItemDoor");
    Door.Joint = TEXT("Bone");
    FSCDoorSensor& Sensor = V->DoorSensors.AddDefaulted_GetRef();
    Sensor.Anchor = V->GetRootComponent();
    Sensor.Box = FBox(FVector(-100), FVector(100));
    Sensor.ExitDelay = .5f;
    Sensor.Doors.Add(Rig);
    for (int32 Case = 0; Case < 3; ++Case)
    {
        V->ResetPreviewPose();
        V->UpdateDoorSensors(V->GetActorLocation(), 1.);
        V->Tick(.5f);
        TestEqual(TEXT("the sensor opened the door"), BoneX(Rig), 40.);
        if (Case == 0) V->SeekPreviewClip(0, 2);
        else
        {
            V->PlayPreviewClip(Case == 1 ? 0 : 1, Case == 1 ? ESCClipLoop::Loop : ESCClipLoop::Once, 1.f);
            V->Tick(.2f);
        }
        V->UpdateDoorSensors(V->GetActorLocation() + FVector(1000), 2.);
        TestNotNull(TEXT("the door sensor issues its own Close on exit"), Playing(V, Rig));
        V->Tick(.5f);
        TestTrue(TEXT("the sensor leaves the door closed"), V->IsDoorStateKnown(0) && BoneX(Rig) == 0. && !V->IsDoorPlaying(0));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorCargoRelockPreviewTest, "SCBridge.Doors.CargoRelockPreview", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorCargoRelockPreviewTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* Rig = AddRig(V, TEXT("Door"));
    AddClip(V, Rig, TEXT("open"), TEXT("Open"), {0, 10, 20, 30, 40});
    AddClip(V, Rig, TEXT("close"), TEXT("Close"), {40, 30, 20, 10, 0});
    FSCDoorInteraction& Door = V->Doors.AddDefaulted_GetRef();
    Door.Rig = Rig;
    Door.Fragment = TEXT("SCItemDoor");
    Door.Joint = TEXT("Bone");
    V->ShipDoors.SetNum(1);
    for (const ESCClipLoop Mode : {ESCClipLoop::Once, ESCClipLoop::Loop, ESCClipLoop::PingPong})
    {
        V->ResetPreviewPose();
        V->SetDoorLocked(0, false);
        if (Mode == ESCClipLoop::PingPong) V->SeekPreviewClip(0, 2);
        else
        {
            V->PlayPreviewClip(Mode == ESCClipLoop::Once ? 1 : 0, Mode, 1.f);
            V->Tick(.2f);
        }
        V->SetCargoRelockForTests(0, true);
        V->RestoreCargoDoorLocks();
        TestFalse(TEXT("cargo does not lock a mid-travel door"), V->IsDoorLocked(0));
        TestNotNull(TEXT("cargo issues its own Close before locking"), Playing(V, Rig));
        for (int32 I = 0; I < 30; ++I) V->Tick(.02f);
        TestTrue(TEXT("cargo closes and relocks the door"), V->IsDoorLocked(0) && BoneX(Rig) == 0. && !V->IsDoorPlaying(0));
        V->SetCargoRelockForTests(0, false);
    }
    return !HasAnyErrors();
}

// An open door is in the way by its own closed pose, not by the one of another item with the same mesh.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorAccessOwnClipTest, "SCBridge.Doors.AccessByOwnClip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorAccessOwnClipTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* Rig = AddRig(V, TEXT("Door"));
    AddClip(V, Rig, TEXT("other_close"), TEXT("Close"), {0, 200});
    AddClip(V, Rig, TEXT("open"), TEXT("Open"), {0, 200});
    AddClip(V, Rig, TEXT("close"), TEXT("Close"), {200, 0});
    V->ClipCatalog->Clips[0].Items = {TEXT("Other")};
    FSCDoorInteraction& Door = V->Doors.AddDefaulted_GetRef();
    Door.Rig = Rig;
    Door.Fragment = TEXT("SCItemDoor");
    Door.Joint = TEXT("Bone");
    V->ShipDoors.SetNum(1);
    // The leaf stands beside the container while the door is closed.
    auto* Leaf = NewObject<UBoxComponent>(V);
    Leaf->SetBoxExtent(FVector(10, 40, 40));
    Leaf->SetCollisionProfileName(TEXT("BlockAll"));
    Leaf->SetupAttachment(Rig, TEXT("Bone"));
    Leaf->SetRelativeLocation(FVector(150, 50, 50));
    Leaf->RegisterComponent();
    TestTrue(TEXT("the door opens"), V->PlayDoor(0, true));
    V->Tick(1);
    TestTrue(TEXT("it is open"), V->IsDoorOpen(0) && BoneX(Rig) == 200.);
    const FSCAccessResult Access = FSCEnvironmentAccess::Open(V, TEXT("container"), FTransform::Identity, FBox(FVector::ZeroVector, FVector(100)), 100, 1, 1);
    FSCEnvironmentAccess::Release(V, TEXT("container"));
    TestEqual(TEXT("the leaf is considered"), Access.RigsTested, 1);
    if (TestEqual(TEXT("the container depends on the open door"), Access.Moves.Num(), 1))
        TestTrue(TEXT("by the leaf's closed pose"), Access.Moves[0].Door == 0 && Access.Moves[0].BlockedBefore > 0 && Access.Moves[0].BlockedAfter == 0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLiftHullDoorTest, "SCBridge.Lift.HullDoor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLiftHullDoorTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    auto Component = [&](USceneComponent* Parent) {
        auto* C = NewObject<USceneComponent>(V);
        C->SetupAttachment(Parent);
        C->RegisterComponent();
        return C;
    };
    auto Block = [&](USceneComponent* Parent, const FVector& Centre, const FVector& Extent) {
        auto* Box = NewObject<UBoxComponent>(V);
        Box->SetBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetupAttachment(Parent);
        Box->SetRelativeLocation(Centre);
        Box->RegisterComponent();
        return Box;
    };
    // Two doors of the hull, closed, their origins 20 m from the shaft: the belly door's leaf lies across the shaft 5 m under
    // the upper stop, the other has a rail along the shaft's edge.
    auto HullDoor = [&](const TCHAR* Name, const FVector& Part, const FVector& Extent) {
        USCRigComponent* Rig = AddRig(V, Name);
        Rig->SetWorldLocation(FVector(2000, 0, 0));
        AddClip(V, Rig, *FString::Printf(TEXT("%s_open"), Name), TEXT("Open"), {0, 10, 20});
        FSCDoorRecord Record;
        Record.Door.bValid = true;
        Record.Door.TransitionTag = TEXT("Open");
        V->DoorRecords.Add(Rig, Record);
        Block(Rig, Part - FVector(2000, 0, 0), Extent);
        return Rig;
    };
    USCRigComponent* Belly = HullDoor(TEXT("Belly_Door"), FVector(0, 0, -500), FVector(200, 200, 5));
    USCRigComponent* Rail = HullDoor(TEXT("Rail_Door"), FVector(140, 0, -500), FVector(10, 200, 300));
    HullDoor(TEXT("Roof_Door"), FVector(0, 0, 250), FVector(100, 20, 10)); // hangs into the shaft over the upper stop
    V->PortRigs.Add(TEXT("hardpoint_belly"), Belly);
    V->BuildExploration();
    const int32 BellyDoor = V->DoorForRig(Belly);
    if (!TestTrue(TEXT("two doors, closed"), BellyDoor != INDEX_NONE && V->DoorForRig(Rail) != INDEX_NONE && !V->IsDoorOpen(BellyDoor))) return false;

    // The interior as exported: a lift of two stops 10 m apart, resting at the upper one; the shaft's door, which only passes
    // its opening on; a panel whose Exit asks for the lower stop and opens the shaft's door, and whose Drop only asks.
    FSCInterior Interior;
    auto Links = [](std::initializer_list<FSCInteractionLink> L) { return TArray<FSCInteractionLink>(L); };
    FSCSceneInstance& Platform = Interior.Placements.AddDefaulted_GetRef();
    Platform.EntityId = TEXT("platform");
    FSCSceneInstance& Panel = Interior.Placements.AddDefaulted_GetRef();
    Panel.EntityId = TEXT("panel");
    Panel.InteractionLinks = Links({{TEXT("Exit"), TEXT("platform"), TEXT("From Elevator call 0")}, {TEXT("Exit"), TEXT("shaft"), TEXT("Open")},
                                    {TEXT("Drop"), TEXT("platform"), TEXT("From Elevator call 0")},
                                    {TEXT("Flip"), TEXT("platform"), TEXT("From Elevator call 0")}, {TEXT("Flip"), TEXT("shaft"), TEXT("Toggle")},
                                    {TEXT("Up"), TEXT("platform"), TEXT("From Elevator call 1")}});
    FSCInteriorEntity& Shaft = Interior.Entities.AddDefaulted_GetRef();
    Shaft.EntityId = TEXT("shaft");
    Shaft.Kind = TEXT("door");
    Shaft.LocalMatrix.SetOrigin(FVector(0, 0, -5));
    Shaft.ItemPortLinks = {{TEXT("CloseTrigger"), TEXT("hardpoint_belly"), TEXT("Close")}, {TEXT("OpenTrigger"), TEXT("hardpoint_belly"), TEXT("Open")}};
    FSCLiftRecord& Record = Interior.Lifts.AddDefaulted_GetRef();
    Record.EntityId = TEXT("platform");
    Record.RestNodeId = TEXT("upper");
    Record.MaxSpeed = 3.5f;
    Record.EasingDistance = 2.f;
    for (const TCHAR* Node : {TEXT("lower"), TEXT("upper")})
    {
        FSCLiftStopRecord& Stop = Record.Stops.AddDefaulted_GetRef();
        Stop.Index = Record.Stops.Num() - 1;
        Stop.NodeEntityId = Node;
        Stop.Kind = TEXT("stop");
        Stop.Position = FVector(0, 0, Stop.Index ? 0 : -10);
    }
    USceneComponent* Container = Component(V->GetRootComponent());
    TMap<FString, FSCLiftBuildPart> Parts;
    Parts.Add(TEXT("platform"), {Component(Container), nullptr});
    Parts.Add(TEXT("panel"), {Component(Container), nullptr});
    Block(Parts[TEXT("platform")].Anchor, FVector(0, 0, -10), FVector(150, 150, 10));
    for (const double Side : {-140.0, 140.0}) Block(Parts[TEXT("platform")].Anchor, FVector(Side, 0, 150), FVector(5, 150, 150)); // 3 m rails
    SCVehicleLifts::BuildInteriorLifts(V, 0, Interior, Container, false, Parts);
    if (!TestEqual(TEXT("the lift"), V->Lifts.Num(), 1)) return false;
    const FSCLift& Lift = *V->Lifts[0];
    TestTrue(TEXT("the shaft's door stands for the hull's"), Lift.GatewayDoors.Num() == 1 && Lift.GatewayDoors[0].Rig.Get() == Belly);

    FString By;
    int32 Door = INDEX_NONE;
    TestTrue(TEXT("closed: in the way"), V->SweepLiftLeg(0, 1, 0, By, &Door) == FSCLiftHost::ELeg::Blocked);
    TestEqual(TEXT("the belly door, not the rail"), Door, BellyDoor);
    TestEqual(TEXT("a press that opens it is not refused"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Exit")), FString());
    TestEqual(TEXT("a toggle of the closed shaft door also opens the way"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Flip")), FString());
    FSCInteractionEndpoint& Relay = V->Interactions.At(0, TEXT("gate-relay"));
    Relay.bForwardsPortLinks = true;
    Relay.Links = {{TEXT("Forward"), TEXT("shaft"), TEXT("Open")}};
    V->Interactions.At(0, TEXT("panel")).Links.Append({{TEXT("RelayExit"), TEXT("platform"), TEXT("From Elevator call 0")},
                                                      {TEXT("RelayExit"), TEXT("gate-relay"), TEXT("Forward")}});
    TestEqual(TEXT("a press that opens the gate through a relay is also offered"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("RelayExit")), FString());
    TestEqual(TEXT("one that does not is, by the door's name"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Drop")),
              V->ShipDoorLabel(BellyDoor) + TEXT(" is closed"));
    // A skinned leaf with collision on the rig and its origin well beyond the lift's path.
    FSCDerivedMesh GateMesh;
    GateMesh.MaterialNames.Add(TEXT("Gate"));
    GateMesh.RigNodes.AddDefaulted_GetRef().SourceName = TEXT("Bone");
    GateMesh.RigNodes.AddDefaulted_GetRef().SourceName = TEXT("DoorJoint");
    GateMesh.GltfToRig.Add(0, 0);
    GateMesh.GltfToRig.Add(1, 1);
    FStaticMeshAttributes Attributes(GateMesh.Description);
    Attributes.Register();
    Attributes.GetVertexInstanceUVs().SetNumChannels(2);
    const FPolygonGroupID Group = GateMesh.Description.CreatePolygonGroup();
    TArray<FVertexInstanceID> Corners;
    for (const FVector3f Position : {FVector3f(-2200, -200, 0), FVector3f(-1800, -200, 0), FVector3f(-2000, 200, 0)})
    {
        const FVertexID Vertex = GateMesh.Description.CreateVertex();
        Attributes.GetVertexPositions()[Vertex] = Position;
        FSCVertexWeights& Weight = GateMesh.SkinWeights.Add(Vertex);
        Weight.Joints[0] = 0;
        Weight.Weights[0] = 1;
        const FVertexInstanceID Corner = GateMesh.Description.CreateVertexInstance(Vertex);
        Attributes.GetVertexInstanceNormals()[Corner] = FVector3f::UpVector;
        Attributes.GetVertexInstanceTangents()[Corner] = FVector3f::ForwardVector;
        Attributes.GetVertexInstanceBinormalSigns()[Corner] = 1.f;
        Attributes.GetVertexInstanceColors()[Corner] = FVector4f(1, 1, 1, 1);
        Corners.Add(Corner);
    }
    GateMesh.Description.CreateTriangle(Group, Corners);
    FString Error;
    USkeleton* Skeleton = nullptr;
    USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(GateMesh, V, Skeleton);
    if (!TestTrue(TEXT("the second gate builds: ") + Error, Mesh && FSCSkeletalMeshImporter::DeriveCollision(GateMesh, Error) &&
                                                                    FSCSkeletalMeshImporter::Build(GateMesh, Mesh, Error))) return false;
    USCRigComponent* Second = NewObject<USCRigComponent>(V);
    Second->SetSkeletalMesh(Mesh);
    Second->OwnerEntity = TEXT("Second_Gate");
    Second->SetWorldLocation(FVector(2000, 0, -700));
    if (!TestTrue(TEXT("the second gate has collision"), Second->InitializeCollision(GateMesh))) return false;
    Second->RegisterComponent();
    Second->ResetPose();
    FSCDoorInteraction& SecondDoor = V->Doors.AddDefaulted_GetRef();
    SecondDoor.Rig = Second;
    SecondDoor.Joint = TEXT("DoorJoint");
    SecondDoor.DisplayName = TEXT("Second gate");
    TestEqual(TEXT("opening the first gate still leaves the second in the way"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Exit")),
              FString(TEXT("Second gate is closed")));
    V->ClipCatalog->RootMesh = Mesh;
    TestTrue(TEXT("the hull skin does not become an obstruction because a door shares its rig"),
             V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Exit")).IsEmpty());
    UBoxComponent* HullPart = Block(Second, FVector(-2000, 0, 0), FVector(30, 30, 5));
    HullPart->AttachToComponent(Second, FAttachmentTransformRules::KeepWorldTransform, TEXT("Bone"));
    TestTrue(TEXT("a rigid hull collider on an unrelated joint does not block either"),
             V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Exit")).IsEmpty());
    HullPart->AttachToComponent(Second, FAttachmentTransformRules::KeepWorldTransform, SecondDoor.Joint);
    TestEqual(TEXT("the leaf on the root rig still blocks when it spans the shaft"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Exit")),
              FString(TEXT("Second gate is closed")));
    V->ClipCatalog->RootMesh = nullptr;
    V->Doors.Pop();
    Second->DestroyComponent();
    TestEqual(TEXT("the relayed exit reaches the lift and the door"), V->SendInteractionIn(0, TEXT("panel"), TEXT("RelayExit")), 2);
    TestTrue(TEXT("the belly door opens"), V->IsDoorOpen(BellyDoor));
    TestTrue(TEXT("opening: waited for"), V->SweepLiftLeg(0, 1, 0, By, &Door) == FSCLiftHost::ELeg::Wait);
    for (int32 I = 0; I < 120 && Lift.State != ESCLiftState::Moving; ++I) V->Tick(1.f / 60);
    TestEqual(TEXT("then the lift leaves"), Lift.State, ESCLiftState::Moving);
    TestEqual(TEXT("nobody closes the door while it passes"), V->DoorOrderRefusal(BellyDoor, ESCShipDoorAction::Close, NAME_None), FString(TEXT("The lift is moving")));
    TestEqual(TEXT("another door can be"), V->DoorInUse(V->DoorForRig(Rail)), FString());
    const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Passed = V->LiftPathObstacles(0);
    TestTrue(TEXT("a rider passes what the open door leaves in the shaft"), Passed.Contains(Cast<UPrimitiveComponent>(Belly->GetChildComponent(0))));
    TestTrue(TEXT("and the rail at its edge"), Passed.Contains(Cast<UPrimitiveComponent>(Rail->GetChildComponent(0))));
    for (int32 I = 0; I < 1200 && Lift.State == ESCLiftState::Moving; ++I) V->Tick(1.f / 60);
    TestEqual(TEXT("and arrives below"), Lift.CurrentStop, 0);
    TestEqual(TEXT("then it can be closed"), V->DoorInUse(BellyDoor), FString());
    V->PlayDoorRig(Belly, false, 1);
    TestEqual(TEXT("closing: a call that does not reopen it is refused"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Up")),
              V->ShipDoorLabel(BellyDoor) + TEXT(" is closing"));
    V->PlayDoorRig(Belly, true, 1);
    for (int32 I = 0; I < 60 && V->IsRigPlaying(Belly); ++I) V->Tick(1.f / 60);
    TestTrue(TEXT("a part between the rails, over a rider's head, is not in the way back up"), V->SweepLiftLeg(0, 0, 1, By) == FSCLiftHost::ELeg::Clear);
    // Under way to the upper stop with the belly door closed behind it: what it will not do is said there too.
    V->Lifts[0]->RequestStop(1, TEXT("panel"), TEXT("Up"));
    for (int32 I = 0; I < 2400 && !(Lift.State == ESCLiftState::Moving && Lift.S > 7); ++I) V->Tick(1.f / 60); // the door is at 5 m
    V->PlayDoorRig(Belly, false, 1);
    for (int32 I = 0; I < 60 && V->IsRigPlaying(Belly); ++I) V->Tick(1.f / 60);
    TestEqual(TEXT("still under way"), Lift.State, ESCLiftState::Moving);
    TestEqual(TEXT("a sweep from a moving carriage has a starting pose"), V->SweepLiftLeg(0, Lift.CurrentStop, 0, By), FSCLiftHost::ELeg::Blocked);
    TestEqual(TEXT("moving: the floor behind the closed door is refused"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Drop")), V->ShipDoorLabel(BellyDoor) + TEXT(" is closed"));
    TestEqual(TEXT("not by the press that opens it"), V->LiftOfferRefusal(0, TEXT("panel"), TEXT("Exit")), FString());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLiftCallPointTest, "SCBridge.Lift.CallPoint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLiftCallPointTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->SetActorLocation(FVector(5000, 0, 0)); // the points are kept in the ship's frame
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    auto Component = [&](USceneComponent* Parent, const FVector& At) {
        auto* C = NewObject<USceneComponent>(V);
        C->SetupAttachment(Parent);
        C->SetRelativeLocation(At);
        C->RegisterComponent();
        return C;
    };
    auto Block = [&](USceneComponent* Parent, const FVector& Centre, const FVector& Extent) {
        auto* Box = NewObject<UBoxComponent>(V);
        Box->SetBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetupAttachment(Parent);
        Box->SetRelativeLocation(Centre);
        Box->RegisterComponent();
        return Box;
    };
    // The hull's underside 5 m over the ground with the shaft's opening in it, closed by the belly door; beside it another
    // door that the button has nothing to do with, and a pad of that door.
    auto HullDoor = [&](const TCHAR* Name, const FVector& At, const FVector& Extent) {
        USCRigComponent* Rig = AddRig(V, Name);
        Rig->AttachToComponent(V->GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform);
        Rig->SetRelativeLocation(At);
        AddClip(V, Rig, *FString::Printf(TEXT("%s_open"), Name), TEXT("Open"), {0, 10, 20});
        FSCDoorRecord Record;
        Record.Door.bValid = true;
        Record.Door.TransitionTag = TEXT("Open");
        V->DoorRecords.Add(Rig, Record);
        Block(Rig, FVector::ZeroVector, Extent);
        return Rig;
    };
    USCRigComponent* Belly = HullDoor(TEXT("Belly_Door"), FVector(0, 0, 500), FVector(200, 200, 5));
    USCRigComponent* Other = HullDoor(TEXT("Other_Door"), FVector(250, 0, 250), FVector(5, 100, 100));
    USceneComponent* Pad = Component(V->GetRootComponent(), FVector(0, 250, 250));
    Block(Pad, FVector::ZeroVector, FVector(20, 5, 20));
    V->PortRigs.Add(TEXT("hardpoint_belly"), Belly);
    V->BuildExploration();
    V->DoorControls.Add(Pad, Other);
    const int32 BellyDoor = V->DoorForRig(Belly);

    // The interior as exported: a lift of two stops resting at the upper one; the shaft's door, which passes its opening on to
    // the belly door; the button: an entity without a mesh, 10 cm over that door, that asks the lower stop for the lift.
    FSCInterior Interior;
    Interior.Placements.AddDefaulted_GetRef().EntityId = TEXT("platform");
    FSCInteriorEntity Shaft;
    Shaft.EntityId = TEXT("shaft");
    Shaft.Kind = TEXT("door");
    Shaft.ItemPortLinks = {{TEXT("OpenTrigger"), TEXT("hardpoint_belly"), TEXT("Open")}};
    Interior.Entities.Add(Shaft);
    FSCInteriorEntity Button;
    Button.EntityId = TEXT("button");
    Button.Kind = TEXT("interaction");
    Button.LocalMatrix.SetOrigin(FVector(0, 0, 5));
    Button.InteractionLinks = {{TEXT("Descend"), TEXT("lower"), TEXT("DescentRequest")}, {TEXT("Descend"), TEXT("shaft"), TEXT("Open")},
                               {TEXT("OtherCall"), TEXT("platform"), TEXT("From Elevator call 0")}};
    FSCInteractionPoint Point;
    Point.Radius = 6;
    Point.ViewAngleLimit = 110.f;
    Point.bHasHelperTransform = true;
    Point.HelperTransform.SetOrigin(FVector(0, 0, 0.1));
    FSCPointInteraction Call;
    Call.Name = TEXT("Descend");
    Call.DisplayName = TEXT("Call Elevator");
    FSCPointInteraction Spare; // sends nothing
    Spare.Name = TEXT("Spare");
    FSCPointInteraction OtherCall;
    OtherCall.Name = TEXT("OtherCall");
    Point.Interactions = {Spare, Call, OtherCall};
    Button.InteractionPoints = {Point};
    Interior.Entities.Add(Button);
    // Buttons with a mesh and a point of no helper of its own: an outside one (the Starlancer's), and one that asks
    // the upper stop, which has a landing door.
    auto Placed = [&](const TCHAR* Id, const TCHAR* Stop) {
        FSCSceneInstance& P = Interior.Placements.AddDefaulted_GetRef();
        P.EntityId = Id;
        P.InteractionLinks = {{TEXT("Descend"), Stop, TEXT("AscentRequest")}};
        FSCInteractionPoint& At = P.InteractionPoints.Add_GetRef(Point);
        At.Radius = 1.6f;
        At.bHasHelperTransform = false;
    };
    Placed(TEXT("outside"), TEXT("lower"));
    Placed(TEXT("landing"), TEXT("upper"));
    FSCSceneInstance& Landing = Interior.Placements.AddDefaulted_GetRef();
    Landing.EntityId = TEXT("landing_door");
    Landing.Door.bValid = Landing.Door.bSpeedKnown = true;
    Landing.Door.AnimationSpeed = 1;
    Landing.Door.TransitionTag = TEXT("Open");
    FSCLiftRecord& Record = Interior.Lifts.AddDefaulted_GetRef();
    Record.EntityId = TEXT("platform");
    Record.RestNodeId = TEXT("upper");
    Record.MaxSpeed = 3.5f;
    Record.EasingDistance = 2.f;
    for (const TCHAR* Node : {TEXT("lower"), TEXT("upper")})
    {
        FSCLiftStopRecord& Stop = Record.Stops.AddDefaulted_GetRef();
        Stop.Index = Record.Stops.Num() - 1;
        Stop.NodeEntityId = Node;
        Stop.Kind = TEXT("stop");
        Stop.Position = FVector(0, 0, Stop.Index ? 10 : 0);
        if (Stop.Index) Stop.LandingDoorIds.Add(TEXT("landing_door"));
    }
    USceneComponent* Container = Component(V->GetRootComponent(), FVector::ZeroVector);
    TMap<FString, FSCLiftBuildPart> Parts;
    Parts.Add(TEXT("platform"), {Component(Container, FVector(0, 0, 1000)), nullptr});
    Block(Parts[TEXT("platform")].Anchor, FVector(0, 0, -10), FVector(150, 150, 10));
    USCRigComponent* LandingDoor = AddRig(V, TEXT("Landing_Door"));
    AddClip(V, LandingDoor, TEXT("landing_open"), TEXT("Open"), {0, 10, 20});
    LandingDoor->AttachToComponent(Container, FAttachmentTransformRules::KeepRelativeTransform);
    Parts.Add(TEXT("landing_door"), {LandingDoor, LandingDoor});
    Parts.Add(TEXT("outside"), {Component(Container, FVector(0, -600, 150)), nullptr});
    Parts.Add(TEXT("landing"), {Component(Container, FVector(0, 600, 1150)), nullptr});
    SCVehicleLifts::BuildInteriorLifts(V, 0, Interior, Container, false, Parts);
    if (!TestTrue(TEXT("the lift and its button"), V->Lifts.Num() == 1 && V->LiftPanels.Num() == 2 && V->LiftPoints.Num() == 2)) return false;
    const FSCLiftPoint *Outside = &V->LiftPoints[0], &P = V->LiftPoints[1];
    TestTrue(TEXT("the outside button is a place too, that of the landing is not"),
             Outside->Panel.EntityId == TEXT("outside") && Outside->Local.Equals(FVector(0, -600, 150), 0.1) && Outside->RadiusCm == 160);
    TestTrue(TEXT("where it is"), P.Local.Equals(FVector(0, 0, 510), 0.1) && P.RadiusCm == 600 && P.ViewAngleLimit == 110);
    TestTrue(TEXT("what it offers"), V->LiftPanelOffers(P.Panel).Num() == 2 && V->LiftPanelOffers(P.Panel)[0].Name == TEXT("Descend"));

    const FVector Ship = V->GetActorLocation(), Eye = Ship + FVector(0, 0, 170), Up = FVector::UpVector;
    auto Found = [&](const FVector& From, const FVector& View) { return V->FindLiftPoint(From, View, 300, nullptr) == &P; };
    auto Tilted = [](double Degrees) { return FVector(-FMath::Sin(FMath::DegreesToRadians(Degrees)), 0, FMath::Cos(FMath::DegreesToRadians(Degrees))); };
    TestTrue(TEXT("from the ground, through the door it opens"), Found(Eye, Up));
    TArray<FSCPointInteraction> SeenThroughDoor;
    V->FindLiftPoint(Eye, Up, 300, nullptr, nullptr, &SeenThroughDoor);
    TestTrue(TEXT("only the call that opens the door is seen through it"), SeenThroughDoor.Num() == 1 && SeenThroughDoor[0].Name == TEXT("Descend"));
    TestTrue(TEXT("within half its angle of the view"), Found(Eye, Tilted(50)));
    TestFalse(TEXT("not beyond"), Found(Eye, Tilted(60)));
    TestFalse(TEXT("nor beyond its radius"), Found(Eye - FVector(0, 0, 300), Up));
    const FVector ByDoor = Ship + FVector(400, 0, 300), ByPad = Ship + FVector(0, 400, 250), ButtonAt = Ship + P.Local;
    TestFalse(TEXT("another door under the crosshair comes first"), Found(ByDoor, FVector(-1, 0, 0.1)));
    TestTrue(TEXT("over that door: the button"), Found(ByDoor, ButtonAt - ByDoor));
    TestFalse(TEXT("so does a pad"), Found(ByPad, FVector(0, -1, 0.1)));
    TestTrue(TEXT("over the pad: the button"), Found(ByPad, ButtonAt - ByPad));
    UBoxComponent* Hull = Block(V->GetRootComponent(), FVector(0, 0, 400), FVector(300, 300, 5));
    TestFalse(TEXT("not through the hull"), Found(Eye, Up));
    Hull->SetRelativeLocation(FVector(0, 0, 507.5));
    Hull->SetBoxExtent(FVector(300, 300, 1));
    TestFalse(TEXT("nor through a deck behind the door it opens"), Found(Eye, Up));
    Hull->DestroyComponent();
    // In the shaft, over the closed door: seen from there, and offered only as long as the ship has no room there.
    const FVector InShaft = Ship + FVector(0, -180, 700);
    TestFalse(TEXT("the closed gateway still separates the outside call from the shaft"), Found(InShaft, ButtonAt - InShaft));
    FSCLightArea& Rooms = V->LightAreas.AddDefaulted_GetRef();
    Rooms.Anchor = V->GetRootComponent();
    Rooms.AnchorToContainer = FMatrix(FPlane(0.01, 0, 0, 0), FPlane(0, 0.01, 0, 0), FPlane(0, 0, 0.01, 0), FPlane(0, 0, 0, 1));
    FSCRoomVolume& Room = Rooms.Volumes.AddDefaulted_GetRef(); // from the closed door up, metres
    Room.Min = FVector(-2, -2, 5.05);
    Room.Max = FVector(2, 2, 12);
    TestFalse(TEXT("not to somebody inside the ship"), Found(InShaft, ButtonAt - InShaft));
    TestTrue(TEXT("still from the ground"), Found(Eye, Up));
    V->LightAreas.Reset();

    // The player can see both rows of an exterior call button without looking through the hatch.
    FSCLiftPoint& Exterior = V->LiftPoints[0];
    const FSCLiftPoint SavedExterior = Exterior;
    FSCInteractionEndpoint& ExteriorEndpoint = V->Interactions.At(0, Exterior.Panel.EntityId);
    ExteriorEndpoint.Links.Add({TEXT("Upper"), TEXT("platform"), TEXT("From Elevator call 1")});
    Exterior.Panel.Choices.AddDefaulted_GetRef().Name = TEXT("Upper");
    Exterior.RadiusCm = 800;
    auto OffersFrom = [&](const FVector& From) {
        TArray<FSCPointInteraction> Seen;
        V->FindLiftPoint(From, Ship + Exterior.Local - From, 300, nullptr, nullptr, &Seen);
        return Seen;
    };
    const FVector UnderHatch = Ship + FVector(0, -100, 170);
    TestEqual(TEXT("the outside button offers the upper floor below a shut belly hatch"), OffersFrom(UnderHatch).Num(), 2);
    FSCLiftStop& Lower = V->Lifts[0]->Stops[0];
    const FVector SavedLower = Lower.Local;
    Lower.Local.Z = 600;
    TestEqual(TEXT("the ground call works below a belly hatch and an elevated stop"), OffersFrom(UnderHatch).Num(), 2);
    Lower.Local = SavedLower;
    Belly->SetRelativeLocation(FVector(0, 0, 1020));
    Exterior.Local.Z = 1160;
    TestEqual(TEXT("standing outside over the shut roof hatch allows the calls"), OffersFrom(Ship + FVector(0, -100, 1170)).Num(), 2);

    // The 600i's belly hatch is just past the shaft midpoint, with two stops above it.
    Exterior.Local.Z = SavedExterior.Local.Z;
    const FVector ShaftSide = Ship + FVector(0, -180, 800);
    const auto OnlyUpperFromShaft = [&] {
        const auto Rows = OffersFrom(ShaftSide);
        return Rows.Num() == 1 && Rows[0].Name == TEXT("Upper");
    };
    TArray<FSCLiftStop>& Stops = V->Lifts[0]->Stops;
    FSCLiftStop Middle;
    Middle.Index = 1;
    Middle.Local = FVector(0, 0, 646);
    Middle.S = 6.46;
    Stops.Insert(Middle, 1);
    ExteriorEndpoint.Links.Last().TargetSlot = TEXT("From Elevator call 2");
    Belly->SetRelativeLocation(FVector(0, 0, 527));
    TestTrue(TEXT("the three-stop belly hatch hides the ground row from the shaft"), OnlyUpperFromShaft());
    TestEqual(TEXT("both rows appear from below the three-stop belly hatch"), OffersFrom(UnderHatch).Num(), 2);
    Stops.RemoveAt(1);
    ExteriorEndpoint.Links.Last().TargetSlot = TEXT("From Elevator call 1");
    Belly->SetRelativeLocation(FVector(0, 0, 700));
    TestTrue(TEXT("the two-stop hatch at 70 percent hides the ground row from the shaft"), OnlyUpperFromShaft());
    TestEqual(TEXT("both rows appear from below the two-stop belly hatch"), OffersFrom(UnderHatch).Num(), 2);

    Belly->SetRelativeLocation(FVector(0, 0, 500));
    Exterior = SavedExterior;
    ExteriorEndpoint.Links.Pop();

    // The outside button, looked at from 1.3 m and 30 cm over it.
    const FVector Before = Ship + FVector(0, -730, 180);
    auto Seen = [&](const FVector& View) { return V->FindLiftPoint(Before, View, 300, nullptr) == Outside; };
    TestTrue(TEXT("the outside button's place"), Seen(FVector::YAxisVector));
    Block(Parts[TEXT("outside")].Anchor, FVector(0, -3, 0), FVector(10, 4, 10));
    TestTrue(TEXT("its housing does not hide the outside button's place"), Seen(FVector::YAxisVector));
    TestFalse(TEXT("looking away it is not"), Seen(-FVector::YAxisVector));
    Block(V->GetRootComponent(), FVector(0, -650, 150), FVector(100, 5, 100));
    TestFalse(TEXT("nor through the hull"), Seen(FVector::YAxisVector));

    TestEqual(TEXT("a press reaches the lift and the door"), V->SendInteractionIn(P.Panel.Interior, P.Panel.EntityId, TEXT("Descend")), 2);
    TestTrue(TEXT("the door opens"), V->IsDoorOpen(BellyDoor));
    const FSCLift& Lift = *V->Lifts[0];
    for (int32 I = 0; I < 2400 && Lift.CurrentStop != 0; ++I) V->Tick(1.f / 60);
    TestEqual(TEXT("the lift comes down"), Lift.CurrentStop, 0);
    const FVector Beside = Ship + FVector(0, -250, 170);
    TestTrue(TEXT("beside the lift on the ground"), Found(Beside, ButtonAt - Beside));
    TestFalse(TEXT("not on it: its rider has the floor buttons"), Found(Eye, Up));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlacedDoorSwitchTest, "SCBridge.Panels.PlacedDoorSwitch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlacedDoorSwitchTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    ASCVehicle* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* DoorRig = AddRig(V, TEXT("Hatch"));
    AddClip(V, DoorRig, TEXT("hatch_open"), TEXT("Open"), {0, 25, 50});
    AddClip(V, DoorRig, TEXT("hatch_close"), TEXT("Close"), {50, 25, 0});
    V->PortRigs.Add(TEXT("port_hatch"), DoorRig);

    USceneComponent* Switch = NewObject<USceneComponent>(V);
    Switch->SetupAttachment(V->GetRootComponent());
    Switch->RegisterComponent();
    FSCInterior Interior;
    FSCSceneInstance& Placement = Interior.Placements.AddDefaulted_GetRef();
    Placement.EntityId = TEXT("switch");
    Placement.SocEntityName = TEXT("Hatch switch");
    Placement.ItemPortLinks = {{TEXT("Raise"), TEXT("port_hatch"), TEXT("Open")},
                               {TEXT("Raise"), TEXT("port_hatch"), TEXT("OpenSelf")},
                               {TEXT("Lower"), TEXT("port_hatch"), TEXT("Close")},
                               {TEXT("Raise"), TEXT("port_hatch"), TEXT("OpenRequest")}};
    Placement.InteractionPoints.AddDefaulted_GetRef().Interactions = {
        {TEXT("Raise"), TEXT("Raise hatch"), true}, {TEXT("Lower"), TEXT("Lower hatch"), false},
        {TEXT("Other"), TEXT("Other"), false}};
    TMap<FString, FSCLiftBuildPart> Parts;
    Parts.Add(Placement.EntityId, {Switch, nullptr});
    FSCInteriorEntity& Broken = Interior.Entities.AddDefaulted_GetRef();
    Broken.EntityId = TEXT("broken-switch");
    Broken.ItemPortLinks = {{TEXT("Raise"), TEXT("missing"), TEXT("Open")}, {TEXT("Lower"), TEXT("missing"), TEXT("Close")}};
    FSCInteractionPoint& Point = Broken.InteractionPoints.AddDefaulted_GetRef();
    Point.Radius = 2.f;
    Point.Interactions = {{TEXT("Raise"), TEXT("Raise hatch"), true}};
    FSCInteriorEntity& Relay = Interior.Entities.AddDefaulted_GetRef();
    Relay.EntityId = TEXT("broken-relay");
    Relay.ItemPortLinks = {{TEXT("Raise"), TEXT("missing"), TEXT("Open")}};
    AddExpectedError(TEXT("SWITCH_PORT source=broken-"), EAutomationExpectedErrorFlags::Contains, 1);
    SCVehicleLifts::BuildInteriorLifts(V, 0, Interior, V->GetRootComponent(), false, Parts);
    V->BuildExploration();

    if (!TestTrue(TEXT("switch is registered without a lift"), V->LiftPanels.Contains(Switch))) return false;
    const auto Offers = V->LiftPanelOffers(V->LiftPanels.FindChecked(Switch));
    if (TestEqual(TEXT("both linked choices are offered"), Offers.Num(), 2))
    {
        TestEqual(TEXT("first authored command"), Offers[0].Name, FName(TEXT("Raise")));
        TestEqual(TEXT("second authored command"), Offers[1].Name, FName(TEXT("Lower")));
    }
    const int32 Door = V->DoorForRig(DoorRig);
    if (!TestTrue(TEXT("hull port has a door"), Door != INDEX_NONE)) return false;
    const TOptional<FVector> PlayerUse(FVector::ZeroVector);
    V->SetDoorLocked(Door, true);
    TestEqual(TEXT("the switch gives a locked door's refusal"), V->LiftOfferRefusal(0, TEXT("switch"), TEXT("Raise"), PlayerUse), FString(TEXT("Locked")));
    TestEqual(TEXT("a player's press cannot open the locked hull door"), V->SendInteractionIn(0, TEXT("switch"), TEXT("Raise"), PlayerUse), 0);
    V->Interactions.At(0, TEXT("relay-switch")).Links = {{TEXT("Raise"), TEXT("switch"), TEXT("Raise")}};
    TestEqual(TEXT("a relayed switch shows the same lock refusal"), V->LiftOfferRefusal(0, TEXT("relay-switch"), TEXT("Raise"), PlayerUse), FString(TEXT("Locked")));
    TestEqual(TEXT("the relayed press cannot open the locked door"), V->SendInteractionIn(0, TEXT("relay-switch"), TEXT("Raise"), PlayerUse), 0);
    FSCFloorPanel& Drawn = V->FloorPanels.AddDefaulted_GetRef();
    Drawn.Interior = 0;
    Drawn.EntityId = TEXT("switch");
    Drawn.Layout.Options.Add({0, TEXT("Raise"), TEXT("Raise hatch")});
    TestEqual(TEXT("a drawn row also refuses the player's port order"), V->PressFloorPanel(0, 0, PlayerUse), 0);
    V->FloorPanels.Reset();
    V->SetDoorLocked(Door, false);
    TestTrue(TEXT("the unlocked relayed switch offers the press"), V->LiftOfferRefusal(0, TEXT("relay-switch"), TEXT("Raise"), PlayerUse).IsEmpty());
    TestEqual(TEXT("relayed raise is delivered once"), V->SendInteractionIn(0, TEXT("relay-switch"), TEXT("Raise"), PlayerUse), 1);
    TestTrue(TEXT("raised door target"), V->IsDoorOpen(Door));
    TestEqual(TEXT("unlinked choice delivers nothing"), V->SendInteractionIn(0, TEXT("switch"), TEXT("Other")), 0);
    TestEqual(TEXT("lower is delivered once"), V->SendInteractionIn(0, TEXT("switch"), TEXT("Lower")), 1);
    TestFalse(TEXT("lowered door target"), V->IsDoorOpen(Door));
    V->bLiftsOmitted = true;
    V->RestoreLifts();
    TestTrue(TEXT("a switch of a ship saved without lifts still works"), V->LiftPanels.Contains(Switch) &&
             V->SendInteractionIn(0, TEXT("switch"), TEXT("Raise"), PlayerUse) == 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCReaderC2FixesTest, "SCBridge.Reader.C2FixesFields", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCReaderC2FixesTest::RunTest(const FString&)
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
    Source.Text = TEXT(R"({"version":2,"export_kind":"Decomposed","root_entity":{"entity_name":"Ship","entrances":[
        {"name_key":"@synthetic_ramp","name":"Back Ramp","joint":"joint_b","offset":[1,2,0.5],"ship_state":"Both"},
        {"name_key":"@synthetic_ladder","name":null,"joint":"joint_a","offset":[0,0,0],"ship_state":"Grounded"},
        {"name_key":"@synthetic_dock","name":"Dock","joint":"joint_c","offset":[0,0,0],"ship_state":"Flying"},
        {"name_key":"@synthetic_broken","name":"Broken","joint":null,"offset":[0,0,0],"ship_state":"Both"}]},
      "children":[{"entity_name":"Hatch","source_transform_basis":"gltf_y_up","local_transform_sc":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],
        "door":{"animation_params":"SCItemDoorSingleProceduralParams","animation_speed":1.5,"is_opened":false,"is_locked":true,"transition_tag":"Open","open_tag":null,"close_tag":null},
        "item_port_links":[{"source_slot":"Open","target_port":"hardpoint_front_ramp","target_slot":"Open"}]},
        {"entity_name":"hangar_door_a","source_transform_basis":"gltf_y_up","local_transform_sc":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],
         "door":{"is_opened":false,"open_tag":"Open","close_tag":"Close"},
         "placement":{"interior":0,"entity_id":"door1","entity_class_guid":"ABC","links":["sensor1"],"entity_name":"Door_Hangar_1",
           "door":{"is_opened":false,"open_tag":"Open","close_tag":"Close"},"transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[2,3,4,1]]}}],
      "interiors":[{"name":"hold","container_transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],
        "placements":[{"cgf_path":"screen.cgf","entity_id":"p","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],"links":["lg"],
          "item_port_links":[{"source_slot":"Raise","target_port":"port_hatch","target_slot":"Open"}],
          "sendable_interactions":[{"name":"LightsAlarm","linking_tag":"/Interaction/LightGroup/SetEmergency"}],
          "ui_bindings":[{"binding_kind":"physical","generated_image_path":"Data/UI/a.png","image_size_px":[720,1280],"interaction_distance":15.0,
            "buttons":[{"node":"EmergencyLightsButton","interaction":"LightsAlarm","rect_px":[89,850,541,313]}],
            "state_types":[{"name":"LightSwitchState","default_state":"LightSwitchOn","states":["LightSwitchOn","LightSwitchAlarm"],
              "transitions":[{"interaction":"LightsAlarm","state":"LightSwitchAlarm"},{"from":"LightSwitchAlarm","interaction":"Toggle","state":"LightSwitchOn"},{"from":"LightSwitchOn","interaction":"Toggle","state":"LightSwitchAlarm"}],"linked":[{"tag":"/State/LightSwitch/Emergency","state":"LightSwitchAlarm"}]}],
            "state_images":[{"state_type":"LightState","state":"LightsAlarm","generated_image_path":"Data/UI/b.png"},
              {"states":[{"state_type":"LightSwitchState","state":"LightSwitchAlarm"},{"state_type":"LightState","state":"LightsAlarm"}],"generated_image_path":"Data/UI/c.png"}]}]}],
        "entities":[{"entity_id":"lg","entity_name":"LG_Hold","entity_class":"LightGroup","kind":"light_group","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]],
          "links":["chip"],"light_group":{"interactions":[{"name":"Emergency Override","linking_tag":"/Interaction/LightGroup/SetEmergency","light_state":"Emergency"}]}},
          {"entity_id":"shaft","entity_name":"Shaft","entity_class":"ShaftDoor","kind":"door","transform":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,-5,1]],"links":[],
           "door":{"is_opened":false},"item_port_links":[{"source_slot":"OpenTrigger","target_port":"hardpoint_belly","target_slot":"Open"}]}]}]})");
    FSCSceneManifest M;
    FString Error;
    if (!TestTrue(TEXT("reads: ") + Error, FSCPackageReader::Read(Source, M, Error))) return false;
    if (!TestEqual(TEXT("children"), M.Children.Num(), 2) || !TestEqual(TEXT("interior"), M.Interiors.Num(), 1)) return false;
    // WP-A1: a promoted placement (a hangar door exported as a child for its clips) is an identity record in its container.
    const FSCSceneInstance* Promoted = M.Interiors[0].Placements.FindByPredicate([](const FSCSceneInstance& X) { return X.PromotedChild != INDEX_NONE; });
    if (TestNotNull(TEXT("promoted placement in its container"), Promoted))
    {
        TestEqual(TEXT("points at its child"), Promoted->PromotedChild, 1);
        TestTrue(TEXT("its ids and class"), Promoted->EntityId == TEXT("door1") && Promoted->EntityClassGuid == TEXT("abc") && Promoted->Links == TArray<FString>{TEXT("sensor1")});
        TestTrue(TEXT("its door"), Promoted->Door.bValid && Promoted->Door.OpenTag == FName(TEXT("Open")));
        TestTrue(TEXT("no geometry of its own"), Promoted->MeshAsset.IsEmpty());
        TestTrue(TEXT("its container frame"), Promoted->LocalMatrix.GetOrigin().Equals(FVector(2, 3, 4)));
        TestEqual(TEXT("named as its child"), Promoted->EntityName, FString(TEXT("hangar_door_a")));
        // The child acts as the container's entity: its ids, links and interior (button faces, usables).
        const FSCSceneInstance& Child = M.Children[1];
        TestTrue(TEXT("the child carries the entity's ids"), Child.EntityId == TEXT("door1") && Child.Links == TArray<FString>{TEXT("sensor1")} &&
                                                                 Child.SocEntityName == TEXT("Door_Hangar_1"));
        TestEqual(TEXT("the child's interior"), Child.PromotedInterior, 0);
    }
    TestEqual(TEXT("the ordinary placement stays first"), M.Interiors[0].Placements[0].EntityId, FString(TEXT("p")));
    const FSCDoorTiming& D = M.Children[0].Door;
    TestTrue(TEXT("child door"), D.bValid && D.bIsOpened.IsSet() && !D.bIsOpened.GetValue() && D.TransitionTag == FName(TEXT("Open")) &&
                                     D.OpenTag.IsNone() && FMath::IsNearlyEqual(D.AnimationSpeed, 1.5f) && D.AnimationParams == TEXT("SCItemDoorSingleProceduralParams"));
    TestTrue(TEXT("authored lock state"), D.bIsLocked.Get(false));
    if (TestEqual(TEXT("entrances with a joint, in their order"), M.Entrances.Num(), 3))
    {
        const FSCEntrance& Ramp = M.Entrances[0];
        TestTrue(TEXT("an entrance"), Ramp.Name == TEXT("Back Ramp") && Ramp.Joint == TEXT("joint_b") && Ramp.bGrounded);
        // The ship's root node, where a joint has the ship's own axes: 1 m right, 2 m forward, 0.5 m up of it.
        TestTrue(TEXT("its offset at a joint with the ship's axes"),
            FVector(FSCMeshes::Transform(FSCMeshes::CryToGltf()).TransformPosition(Ramp.Offset)).Equals(FVector(200, 100, 50), .01));
        TestTrue(TEXT("an entrance without a localised name keeps its key"), M.Entrances[1].Name == TEXT("@synthetic_ladder") && M.Entrances[1].bGrounded);
        TestFalse(TEXT("an entrance offered in flight only"), M.Entrances[2].bGrounded);
    }
    TestTrue(TEXT("item port link"), M.Children[0].ItemPortLinks.Num() == 1 && M.Children[0].ItemPortLinks[0].TargetPort == TEXT("hardpoint_front_ramp"));
    const auto& SwitchLinks = M.Interiors[0].Placements[0].ItemPortLinks;
    if (TestEqual(TEXT("placed switch link count"), SwitchLinks.Num(), 1))
    {
        TestEqual(TEXT("placed switch source slot"), SwitchLinks[0].SourceSlot, FName(TEXT("Raise")));
        TestEqual(TEXT("placed switch target port"), SwitchLinks[0].TargetPort, FString(TEXT("port_hatch")));
        TestEqual(TEXT("placed switch target slot"), SwitchLinks[0].TargetSlot, FName(TEXT("Open")));
    }
    const FSCSceneInstance& P = M.Interiors[0].Placements[0];
    TestTrue(TEXT("sendable"), P.SendableInteractions.Num() == 1 && P.SendableInteractions[0].LinkingTag == TEXT("/Interaction/LightGroup/SetEmergency"));
    if (TestEqual(TEXT("binding"), P.UiBindings.Num(), 1))
    {
        const FSCUiBinding& B = P.UiBindings[0];
        TestTrue(TEXT("button"), B.Buttons.Num() == 1 && B.Buttons[0].Interaction == FName(TEXT("LightsAlarm")) &&
                                     B.Buttons[0].RectPx.Max.Equals(FVector2D(630, 1163)) && B.ImageSizePx.Equals(FVector2D(720, 1280)));
        TestTrue(TEXT("state type"), B.StateTypes.Num() == 1 && B.StateTypes[0].Next(TEXT("LightsAlarm"), TEXT("LightSwitchOn")) && *B.StateTypes[0].Next(TEXT("LightsAlarm"), TEXT("LightSwitchOn")) == TEXT("LightSwitchAlarm") &&
                                         B.StateTypes[0].Linked.Num() == 1);
        TestTrue(TEXT("a transition from the current state"), B.StateTypes[0].Next(TEXT("Toggle"), TEXT("LightSwitchOn")) &&
                                                               *B.StateTypes[0].Next(TEXT("Toggle"), TEXT("LightSwitchOn")) == TEXT("LightSwitchAlarm") &&
                                                               *B.StateTypes[0].Next(TEXT("Toggle"), TEXT("LightSwitchAlarm")) == TEXT("LightSwitchOn"));
        TestEqual(TEXT("single and combined images"), B.StateImages.Num(), 2);
        TestEqual(TEXT("cache format 40: the screen's operating distance (m)"), B.InteractionDistance, 15.f);
        if (B.StateImages.Num() == 2)
        {
            TestEqual(TEXT("single key"), B.StateImages[0].Key(), FString(TEXT("LightState.LightsAlarm")));
            TestEqual(TEXT("combined key, sorted"), B.StateImages[1].Key(), FString(TEXT("LightState.LightsAlarm+LightSwitchState.LightSwitchAlarm")));
        }
    }
    const FSCInteriorEntity* G = M.Interiors[0].Entities.FindByPredicate([](const FSCInteriorEntity& E) { return E.Kind == TEXT("light_group"); });
    const FSCInteriorEntity* Shaft = M.Interiors[0].Entities.FindByPredicate([](const FSCInteriorEntity& E) { return E.Kind == TEXT("door"); });
    TestTrue(TEXT("a door without a mesh and the port it opens"), Shaft && Shaft->IsDoor() && Shaft->ItemPortLinks.Num() == 1 &&
                                                                       Shaft->ItemPortLinks[0].TargetPort == TEXT("hardpoint_belly") &&
                                                                       Shaft->ItemPortLinks[0].TargetSlot == FName(TEXT("Open")));
    TestTrue(TEXT("light group"), G && G->LightGroupInteractions.Num() == 1 && G->LightGroupInteractions[0].LightState == TEXT("Emergency") && G->Links.Num() == 1);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCExteriorPanelReachTest, "SCBridge.Doors.ExteriorPanelReach", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCExteriorPanelReachTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    // A closed open/close door (its joint at the vehicle origin) and its exterior pad 4 m up on it: the pad's anchor rides
    // the door's rig (a loadout child on the door's IP_Exterior), its collidable face a small box.
    USCRigComponent* Rig = AddRig(V, TEXT("Hatch"));
    AddClip(V, Rig, TEXT("hatch_open"), TEXT("Open"), {0, 25, 50});
    AddClip(V, Rig, TEXT("hatch_close"), TEXT("Close"), {50, 25, 0});
    FSCDoorRecord R;
    R.Door.bValid = true;
    R.Door.OpenTag = TEXT("Open");
    R.Door.CloseTag = TEXT("Close");
    R.Door.bIsOpened = false;
    V->DoorRecords.Add(Rig, R);
    auto* Pad = NewObject<USceneComponent>(V);
    V->AddInstanceComponent(Pad);
    Pad->SetupAttachment(Rig);
    Pad->SetRelativeLocation(FVector(0, 0, 400));
    Pad->RegisterComponent();
    auto AddBox = [&](USceneComponent* Parent, const FVector& At, const FVector& Extent) {
        auto* Box = NewObject<UBoxComponent>(V);
        V->AddInstanceComponent(Box);
        Box->SetBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetupAttachment(Parent);
        Box->SetRelativeLocation(At);
        Box->RegisterComponent();
        return Box;
    };
    AddBox(Pad, FVector::ZeroVector, FVector(2, 10, 10));
    // A part of the door that is not a panel, at the same height beside it.
    AddBox(Rig, FVector(0, 300, 400), FVector(2, 10, 10));
    V->DoorControls.Add(Pad, Rig);
    V->BuildExploration();
    const int32 Door = V->DoorForRig(Rig);
    if (!TestTrue(TEXT("the door"), Door != INDEX_NONE)) return false;
    const FVector Eye(-360, 0, 400), Along = FVector::ForwardVector;
    FSCInteractionPick Pick;
    TestEqual(TEXT("without its operating distance the pad is out of the 3 m reach"), V->FindInteraction(Eye, Along, 300, nullptr, &Pick), int32(INDEX_NONE));
    V->SetPanelReach(Pad, 15.f); // its UI's interactionDistance (m)
    TestEqual(TEXT("a pad is operated from as far as its UI allows"), V->FindInteraction(Eye, Along, 300, nullptr, &Pick), Door);
    TestTrue(TEXT("found as the panel, its own reach"), Pick.Via == TEXT("panel") && FMath::IsNearlyEqual(Pick.Reach, 1500.0) && Pick.Distance > 300);
    TestEqual(TEXT("from inside the 3 m reach as before"), V->FindInteraction(FVector(-100, 0, 400), Along, 300), Door);
    TestEqual(TEXT("not beyond its operating distance"), V->FindInteraction(FVector(-1600, 0, 400), Along, 300), int32(INDEX_NONE));
    TestEqual(TEXT("a part that is not a panel keeps the 3 m reach"), V->FindInteraction(FVector(-360, 300, 400), Along, 300), int32(INDEX_NONE));
    AActor* Wall = World->SpawnActor<AActor>();
    auto* WallBox = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(WallBox);
    WallBox->SetBoxExtent(FVector(5, 50, 50));
    WallBox->SetCollisionProfileName(TEXT("BlockAll"));
    WallBox->SetWorldLocation(FVector(-200, 0, 400));
    WallBox->RegisterComponent();
    TestEqual(TEXT("not through an occluder"), V->FindInteraction(Eye, Along, 300), int32(INDEX_NONE));
    Wall->Destroy();
    // E on the exterior pad plays the door's own press (its clip from the current pose, its state), like the interior pad.
    TestTrue(TEXT("the press opens the door"), V->ToggleDoor(V->FindInteraction(Eye, Along, 300)) && V->IsDoorOpen(Door) && Playing(V, Rig));
    V->Tick(1.f);
    TestNearlyEqual(TEXT("open at its open fragment's end"), BoneX(Rig), 50.0, 1e-3);
    TestTrue(TEXT("and closes again"), V->ToggleDoor(V->FindInteraction(Eye, Along, 300)) && !V->IsDoorOpen(Door));
    V->Tick(1.f);
    TestTrue(TEXT("lock applies without moving the door"), V->SetDoorLocked(Door, true) && !V->IsDoorPlaying(Door));
    TestFalse(TEXT("E on the locked pad refuses an unpaired actor"), V->ToggleDoor(V->FindInteraction(Eye, Along, 300)));
    TestEqual(TEXT("refused order exposes the reason"), V->OrderShipDoor(Door, ESCShipDoorAction::Open, TEXT("visitor"), Eye), FString(TEXT("Locked")));
    FSCDoorSensor& Sensor = V->DoorSensors.AddDefaulted_GetRef();
    Sensor.Anchor = Pad;
    Sensor.Box = FBox(FVector(-1000), FVector(1000));
    Sensor.Doors.Add(Rig);
    V->UpdateDoorSensors(Eye, 1.0);
    TestTrue(TEXT("a sensor cannot open the locked door"), !V->IsDoorOpen(Door) && !V->IsDoorPlaying(Door));
    TestTrue(TEXT("unlock applies without moving the door"), V->SetDoorLocked(Door, false) && !V->IsDoorPlaying(Door));
    V->UpdateDoorSensors(Eye, 2.0);
    TestTrue(TEXT("sensor can open the unlocked door"), V->IsDoorOpen(Door));
    return !HasAnyErrors();
}

// SCBridge.Doors.MotionEvents (WP-A1 door effects): a door's moves and their ends as ASCVehicle::OnDoorMotion reports them:
// an order moves it and it arrives when its playback ends; turned around mid-stroke the new move replaces the old (no arrival
// for the first); ResetPose, a snap, a raw clip, a fragment command and its rig destroyed stop a move (door effects come
// from door orders); two doors move and arrive on their own; a move stopped short otherwise leaves its state unknown; a lock
// change is reported.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlatformDoorsTest, "SCBridge.Platform.Doors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlatformDoorsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    const FTestPlatform P(World, 50);
    ASCVehicle* V = P.V;
    USCRigComponent* Pad = P.Pad;
    const int32 DPad = P.DPad, DGate = P.DGate;
    if (!TestTrue(TEXT("two doors"), DPad != INDEX_NONE && DGate != INDEX_NONE)) return false;
    // A pad of each door, with a render of every state.
    for (USCRigComponent* Rig : {P.Pad, P.Gate})
    {
        auto* Panel = NewObject<USceneComponent>(V);
        V->DoorControls.Add(Panel, Rig);
        FSCScreenFace& Face = V->ScreenFaces.AddDefaulted_GetRef();
        Face.Component = NewObject<UStaticMeshComponent>(V);
        Face.Slot = 0;
        Face.Panel = Panel;
        Face.Default = UMaterial::GetDefaultMaterial(MD_Surface);
        for (const bool bOpen : {false, true})
            for (const bool bMoving : {false, true}) Face.States.Add(ASCVehicle::DoorOpenStateKey(bOpen, bMoving), UMaterialInstanceDynamic::Create(Face.Default, V));
    }
    auto PadsShow = [&](const TCHAR* State) {
        return V->ScreenFaces.FindByPredicate([&](const FSCScreenFace& F) { return F.Shown != FString(TEXT("DoorOpenState.")) + State; }) == nullptr;
    };
    TArray<FString> Events;
    const FDelegateHandle Handle = ASCVehicle::OnDoorMotion.AddLambda([&](ASCVehicle* Vehicle, int32 Index, bool bOpen, ASCVehicle::EDoorMotion E) {
        if (Vehicle != V || uint8(E) > 1) return;
        Events.Add(FString(Index == DPad ? TEXT("pad") : TEXT("gate")) + (bOpen ? TEXT("+") : TEXT("-")) + (uint8(E) ? TEXT("there") : TEXT("moves")));
    });
    ON_SCOPE_EXIT { ASCVehicle::OnDoorMotion.Remove(Handle); };
    auto Expect = [&](const TCHAR* What, const TCHAR* Want) {
        TestEqual(What, FString::Join(Events, TEXT(" ")), FString(Want));
        Events.Reset();
    };
    const FString& Light = V->LightGroups[0].LightState;
    TestTrue(TEXT("an open order is met only with the gate open too"), !V->IsDoorOrderMet(DPad, true) && !V->IsDoorOrderMet(DPad, false));
    TestTrue(TEXT("both are one door to the registrar"), V->OrderedDoor(DGate) == DPad && V->OrderedDoor(DPad) == DPad);
    V->DoorRecords.FindChecked(P.Gate).Door.bIsLocked = true;
    V->BuildShipDoors();
    TestTrue(TEXT("a gate's authored lock belongs to its platform"), V->ShipDoors[DPad].bLocked && !V->ShipDoors[DGate].bLocked && V->IsDoorLocked(DGate));
    V->SetDoorLocked(DGate, false);
    V->ShipDoors[DPad].Group = V->ShipDoors[DGate].Group = ESCShipDoorGroup::Exterior;
    TestEqual(TEXT("secure visits the platform once for both exterior parts"), V->SecureShip(NAME_None).Num(), 1);
    V->LiftDrivenRigs.Add(P.Gate);
    TestTrue(TEXT("a lift-driven gate excludes the entire platform from secure"), V->SecureShip(NAME_None).IsEmpty());
    V->LiftDrivenRigs.Remove(P.Gate);

    TestTrue(TEXT("opened by its gate"), V->PlayDoor(DGate, true));
    V->Tick(1.f);
    Expect(TEXT("only the gate was missing"), TEXT("gate+moves gate+there"));
    TestTrue(TEXT("and it is met"), V->IsDoorOrderMet(DPad, true) && V->IsDoorOrderMet(DGate, true));

    TestTrue(TEXT("the pad goes down"), V->PlayDoor(DPad, false));
    Expect(TEXT("after its gate"), TEXT("gate-moves"));
    TestTrue(TEXT("both pads show a door that closes, the waiting one too"), PadsShow(TEXT("DoorClosing")));
    TestTrue(TEXT("the order counts from its start"), !V->IsDoorOpen(DPad) && V->IsDoorPlaying(DPad) && Light == TEXT("Emergency"));
    V->Tick(1.f);
    Expect(TEXT("the pad follows in the tick of the gate's arrival"), TEXT("gate-there pad-moves"));
    TestEqual(TEXT("in transit"), Light, FString(TEXT("Emergency")));
    V->Tick(1.f);
    Expect(TEXT("and is down"), TEXT("pad-there"));
    TestTrue(TEXT("then both show it closed"), PadsShow(TEXT("DoorClosed")));
    TestTrue(TEXT("at rest"), !V->IsDoorPlaying(DPad) && Light == TEXT("Default") && FMath::IsNearlyZero(BoneX(Pad), 1e-3));

    TestTrue(TEXT("up"), V->PlayDoor(DPad, true));
    V->Tick(0.1f);
    TestTrue(TEXT("and down again on the way"), V->PlayDoor(DGate, false));
    V->Tick(1.f);
    Expect(TEXT("the gate stays closed"), TEXT("pad+moves pad-moves pad-there"));

    TestTrue(TEXT("up"), V->PlayDoor(DPad, true));
    V->Tick(0.1f);
    V->ResetPose();
    Events.Reset();
    V->Tick(1.f);
    Expect(TEXT("a reset ends the order"), TEXT(""));
    TestTrue(TEXT("as it was loaded"), V->IsDoorOpen(DPad) && !V->IsDoorOpen(DGate) && !V->IsDoorPlaying(DPad) && Light != TEXT("Emergency"));
    IConsoleManager::Get().ProcessUserConsoleInput(TEXT("sc.Doors.Play a toggle"), *GLog, World);
    P.Settle();
    TestTrue(TEXT("a batch toggle orders the platform once from its own state"), P.Stands(false, false));
    TestTrue(TEXT("starts a fresh order"), V->PlayDoor(DPad, true));
    V->Playback.Reset(); // another caller stops the part before it arrives
    V->Tick(0.1f);
    TestTrue(TEXT("an interrupted order restores the idle light"), !V->LoadingPlatforms[0].bMoving && Light != TEXT("Emergency"));
    FSCEnvironment::BakeRigsStatic(V);
    TestTrue(TEXT("a static bake drops loading platforms"), V->LoadingPlatforms.IsEmpty());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlatformRegistrarTest, "SCBridge.Platform.Registrar", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlatformRegistrarTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FTestRegistrar Registrar;
    const TFunction<ISCArbiter*(const UObject*)> Saved = SCGrants::GetProvider();
    SCGrants::SetProvider([&Registrar, World, Saved](const UObject* Context) -> ISCArbiter* {
        if (Context && Context->GetWorld() == World) return &Registrar;
        return Saved ? Saved(Context) : nullptr;
    });
    ON_SCOPE_EXIT
    {
        SCGrants::SetProvider(Saved);
        World->DestroyWorld(false);
    };
    // Each stands for one client's instance of the same hangar.
    auto Client = [World] {
        FTestPlatform P(World, 50);
        P.V->GrantShipId = SCGrants::Id(TEXT("ship"), TEXT("test:platform"));
        P.V->bGrantLocal = false;
        return P;
    };
    const FTestPlatform A = Client(), B = Client();
    if (!TestTrue(TEXT("on the registrar"), SCGrants::For(A.V).IsShared() && A.DGate != INDEX_NONE && A.DPad != INDEX_NONE)) return false;
    TestTrue(TEXT("one id for the gate and the platform, in both"), SCGrants::DoorId(*A.V, A.DGate) == SCGrants::DoorId(*A.V, A.DPad) &&
                 SCGrants::DoorId(*A.V, A.DGate) == SCGrants::DoorId(*B.V, B.DPad));
    const FName Visitor = TEXT("visitor");
    auto Both = [&](TFunctionRef<bool(const FTestPlatform&)> Is) { return Is(A) && Is(B); };
    auto EachDoor = [](const FTestPlatform& P, TFunctionRef<bool(int32)> Is) { return Is(P.DPad) && Is(P.DGate); };

    // Locked by its gate before anybody ordered it: every read of that state presents it, and nothing moves.
    A.V->RequestDoorGrant(A.DGate, ESCShipDoorAction::Lock, NAME_None, {}, {}, false);
    B.V->PresentGrantedDoors();
    TestTrue(TEXT("one lock for both doors, in both"), Both([&](const FTestPlatform& P) { return EachDoor(P, [&](int32 D) { return P.V->IsDoorLocked(D); }); }));
    TestTrue(TEXT("a visitor is refused at each door, by the prompt and by the order"), Both([&](const FTestPlatform& P) {
        return EachDoor(P, [&](int32 D) {
            return P.V->DoorOrderRefusal(D, ESCShipDoorAction::Open, Visitor) == TEXT("Locked") && P.V->OrderShipDoor(D, ESCShipDoorAction::Open, Visitor) == TEXT("Locked");
        });
    }));
    B.V->RequestDoorGrant(B.DPad, ESCShipDoorAction::Unlock, NAME_None, {}, {}, false);
    A.V->PresentGrantedDoors();
    TestTrue(TEXT("unlocked by the other door"), Both([&](const FTestPlatform& P) { return EachDoor(P, [&](int32 D) { return !P.V->IsDoorLocked(D); }); }));
    A.Settle(), B.Settle();
    TestTrue(TEXT("the platform is up and its gate shut as they loaded"), Both([](const FTestPlatform& P) { return P.Stands(true, false); }));

    // Opened by one: only the gate has to move, and it does for everybody.
    TestEqual(TEXT("opened"), A.V->OrderShipDoor(A.DGate, ESCShipDoorAction::Open, Visitor), FString());
    A.Settle();
    TestEqual(TEXT("the other presents it"), B.V->PresentGrantedDoors(), 1);
    B.Settle();
    const FTestPlatform Joined = Client();
    Joined.V->PresentGrantedDoors();
    Joined.Settle();
    TestTrue(TEXT("open in both"), Both([](const FTestPlatform& P) { return P.Stands(true, true); }));
    TestTrue(TEXT("and in one that joins later"), Joined.Stands(true, true));
    B.V->ResetPose();
    TestTrue(TEXT("a reset shuts the gate"), B.Stands(true, false));
    B.V->PresentGrantedDoors();
    B.Settle();
    TestTrue(TEXT("until the registrar's state is presented again"), B.Stands(true, true));
    TestEqual(TEXT("then nothing is left to present"), B.V->PresentGrantedDoors(), 0);

    // What holds the gate holds the platform.
    ASCVehicle::AddDoorUseQuery(TEXT("PlatformTest"), [&A](const ASCVehicle& Ship, int32 Door) { return FString(&Ship == A.V && Door == A.DGate ? TEXT("in use") : TEXT("")); });
    TestTrue(TEXT("the gate in use: neither closes"), EachDoor(A, [&](int32 D) { return A.V->OrderShipDoor(D, ESCShipDoorAction::Close, Visitor) == TEXT("in use"); }));
    ASCVehicle::RemoveDoorUseQuery(TEXT("PlatformTest"));
    A.V->LiftDrivenRigs.Add(A.Gate);
    TestTrue(TEXT("a lift drives the gate: neither takes an order or a lock"), EachDoor(A, [&](int32 D) {
        return A.V->OrderShipDoor(D, ESCShipDoorAction::Close, Visitor) == TEXT("Lift-controlled door") && !A.V->SetDoorLocked(D, true);
    }));
    TestFalse(TEXT("nor does the platform move"), A.V->PlayDoor(A.DPad, false));
    TestTrue(TEXT("the lift moves its gate"), A.V->PlayDoor(A.DGate, false));
    A.Settle();
    TestTrue(TEXT("alone"), A.Stands(true, false));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCLiftGrantSessionTest, "SCBridge.Lift.GrantSession", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCLiftGrantSessionTest::RunTest(const FString&)
{
    auto WithLift = [](FRegistrarWorld& W) {
        int32 Door = INDEX_NONE;
        ASCVehicle* V = W.Ship(Door);
        FSCLiftRecord Record;
        Record.EntityId = TEXT("carriage");
        Record.MaxSpeed = 1.f;
        Record.EasingDistance = 0.1f;
        for (int32 I = 0; I < 4; ++I) Record.Stops.AddDefaulted_GetRef().Position = FVector(0, 0, 3 * I);
        const TSharedRef<FSCLift> Lift = MakeShared<FSCLift>();
        Lift->Id = 0;
        Lift->Init(Record, [](const FVector& Metres) { return Metres * 100; });
        V->Lifts.Add(Lift);
        return V;
    };
    auto Call = [](ASCVehicle* V, int32 Stop) {
        return V->LiftInput(0, [V, Stop] { return V->Lifts[0]->RequestStop(Stop, TEXT("test"), NAME_None); }, TEXT("test"), Stop);
    };
    auto NextSession = [](FRegistrarWorld& W, ASCVehicle* V) { return W.NextSession(V); };
    auto Deliver = [](const TArray<TFunction<void()>>& Answers) { for (const TFunction<void()>& A : Answers) A(); };
    auto Run = [](FSCLift& L) { for (int32 I = 0; I < 600; ++I) L.Tick(0.05); };
    FSCGrantOutcome Granted;
    Granted.bGranted = true;
    {
        FRegistrarWorld W(true);
        W.Registrar.Claimed = Granted;
        ASCVehicle* V = WithLift(W);
        V->StampGrantRegistration(11, W.Registrar.Generation, {});
        V->Interactions.At(0, TEXT("carriage")).Lift = 0;
        V->Interactions.At(0, TEXT("panel")).Links = {{TEXT("Next"), TEXT("carriage"), TEXT("From Elevator call 1")},
                                                        {TEXT("Bad"), TEXT("carriage"), TEXT("Unsupported")}};
        FSCFloorPanel& Panel = V->FloorPanels.AddDefaulted_GetRef();
        Panel.Interior = 0;
        Panel.EntityId = TEXT("panel");
        Panel.Layout.Options = {{1, TEXT("Next"), TEXT("Next")}, {1, TEXT("Bad"), TEXT("Bad")}};
        TestEqual(TEXT("an inline grant still reports the lift's refusal"), V->PressFloorPanel(0, 1), 0);
        TestEqual(TEXT("a held lift takes a real press"), V->PressFloorPanel(0, 0), 1);
        W.Registrar.bFailing = true;
        TestEqual(TEXT("a held lift with unknown authority refuses the panel press"), V->PressFloorPanel(0, 0), 0);
    }
    {
        // What nobody decided is no hold: the input is refused.
        FRegistrarWorld W(false);
        ASCVehicle* V = WithLift(W);
        FSCGrantOutcome Unknown;
        Unknown.bUnknown = true;
        W.Registrar.Claimed = Unknown;
        TestFalse(TEXT("the call is refused"), Call(V, 1));
        TestTrue(TEXT("nothing asked of the lift, no control of it"), V->Lifts[0]->Queue.IsEmpty() && !V->LiftGrantOf(0));
    }
    {
        // I2: the stops a lift still has to serve end with the session they were ordered in; a leg under way arrives.
        FRegistrarWorld W(false);
        W.Registrar.Claimed = Granted;
        ASCVehicle* V = WithLift(W);
        FSCLift& L = *V->Lifts[0];
        TestTrue(TEXT("called to two stops"), Call(V, 1) && Call(V, 2) && L.Queue.Num() == 2);
        for (int32 I = 0; I < 40 && L.State != ESCLiftState::Moving; ++I) L.Tick(0.05);
        TestTrue(TEXT("on its way to the first"), L.State == ESCLiftState::Moving && L.TargetStop == 1);
        const TArray<TFunction<void()>> Answers = NextSession(W, V);
        TestEqual(TEXT("nothing outside is told before the delivery"), L.Queue.Num(), 2);
        Deliver(Answers);
        Run(L);
        TestTrue(TEXT("it arrives, and does not go on to the second"), L.IsIdle() && L.CurrentStop == 1);

        // A follower's stops, taken from another holder's state, likewise.
        FSCLiftIntent Theirs;
        Theirs.At = 1;
        Theirs.Target = 3;
        FSCGrantView View;
        View.Holder = 9;
        View.Epoch = 4;
        View.Value = SCGrants::LiftValue(Theirs);
        TestTrue(TEXT("follows the other holder"), V->ReconcileLift(0, View) && L.Queue.Num() == 1);
        Deliver(NextSession(W, V));
        Run(L);
        TestTrue(TEXT("their call ended with the session"), L.IsIdle() && L.CurrentStop == 1);

        // Lost, and not yet reconciled when the session ends.
        Call(V, 2);
        V->EndLiftControl(0, TEXT("lost"));
        Deliver(NextSession(W, V));
        TestTrue(TEXT("a lost lift's stops too"), L.Queue.IsEmpty());

        // Taken in the next session before the old one's answers are delivered: that session's call stands.
        Call(V, 2);
        const TArray<TFunction<void()>> Late = NextSession(W, V);
        Call(V, 3);
        Deliver(Late);
        TestTrue(TEXT("the new session's call stands"), L.Queue.ContainsByPredicate([](const FSCLiftRequest& R) { return R.Stop == 3; }));
    }
    {
        // I3: an input that waited for its claim ends the session: the inputs behind it are dropped with it.
        FRegistrarWorld W(false);
        W.Registrar.Claimed = Granted;
        W.Registrar.bHold = true;
        ASCVehicle* V = WithLift(W);
        int32 Applied = 0;
        V->LiftInput(0, [&] { ++Applied; Deliver(NextSession(W, V)); return true; }, TEXT("test"), 1);
        V->LiftInput(0, [&] { ++Applied; return true; }, TEXT("test"), 2);
        W.Registrar.Decide();
        TestTrue(TEXT("only the first ran"), Applied == 1 && !V->LiftGrantOf(0));
    }
    {
        // I3: whoever is told of a call ends the session: the call ends with it, the actor's own and a follower's first.
        FRegistrarWorld W(false);
        W.Registrar.Claimed = Granted;
        ASCVehicle* V = WithLift(W);
        FSCLift& L = *V->Lifts[0];
        bool bEnd = true;
        L.OnRequested.AddLambda([&](int32, const FString&, FName) {
            if (bEnd) W.EndSession(V);
            bEnd = false;
        });
        Call(V, 1);
        TestTrue(TEXT("no stop is left of an own call"), !bEnd && L.Queue.IsEmpty());
        FSCLiftIntent Theirs;
        Theirs.At = 0;
        Theirs.Target = 1;
        Theirs.Queue = {3};
        FSCGrantView View;
        View.Holder = 9;
        View.Epoch = 4;
        View.Value = SCGrants::LiftValue(Theirs);
        bEnd = true;
        TestFalse(TEXT("the follow ends"), V->ReconcileLift(0, View));
        TestTrue(TEXT("and leaves no stop"), !bEnd && L.Queue.IsEmpty());
    }
    {
        // The lift of a bundle world's environment is local: no session's end touches it.
        FRegistrarWorld W(true);
        ASCVehicle* V = WithLift(W);
        TestTrue(TEXT("called"), Call(V, 2));
        Deliver(NextSession(W, V));
        TestEqual(TEXT("its stop stays"), V->Lifts[0]->Queue.Num(), 1);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlatformSessionTest, "SCBridge.Platform.Session", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlatformSessionTest::RunTest(const FString&)
{
    const FName Visitor = TEXT("visitor");
    FRegistrarWorld W(true);
    const FTestPlatform P(W.World, 50);
    FRegistrarWorld::Identify(P.V);
    const uint64 Id = SCGrants::DoorKey(*P.V, P.DPad).Id;
    // Loaded raised with its gate shut: a press on either door lowers it, whether nobody ever wrote it or only its lock was.
    for (const FTestRegistrar::FState& Rest : {FTestRegistrar::FState(), FTestRegistrar::FState{SCGrants::DoorRestValue(false), 3}})
        for (const int32 Door : {P.DPad, P.DGate})
        {
            W.Registrar.States.Add(Id, Rest);
            ++W.Registrar.Generation;
            TestEqual(TEXT("pressed"), P.V->ToggleShipDoor(Door, false, Visitor), FString());
            TestEqual(TEXT("the platform goes down, by either door"), W.Registrar.States[Id].Value, SCGrants::DoorValue(false, false));
            P.V->ResetPose();
        }

    // Raised and open; then ordered down: the gate shuts, the platform goes down. The session ends while the gate moves.
    W.Registrar.States.Reset();
    TestEqual(TEXT("ordered open"), P.V->OrderShipDoor(P.DPad, ESCShipDoorAction::Open, Visitor), FString());
    P.Settle();
    TestTrue(TEXT("open"), P.Stands(true, true));
    TestEqual(TEXT("ordered down"), P.V->OrderShipDoor(P.DPad, ESCShipDoorAction::Close, Visitor), FString());
    P.V->Tick(0.05f);
    ++W.Registrar.Generation;
    P.Settle();
    TestTrue(TEXT("the gate has shut and the platform stays: the order ended with its session"), P.Stands(true, false));
    TestTrue(TEXT("its light rests"), P.V->LightGroups[0].LightState != TEXT("Emergency"));
    P.V->PresentGrantedDoors();
    P.Settle();
    TestTrue(TEXT("the next session presents the registrar's state"), P.Stands(false, false));

    // On its way up when the session ends, and ordered up in the next one before it stopped: it goes on under that order.
    TestEqual(TEXT("ordered up"), P.V->OrderShipDoor(P.DPad, ESCShipDoorAction::Open, Visitor), FString());
    P.V->Tick(0.05f);
    ++W.Registrar.Generation;
    TestEqual(TEXT("ordered up again"), P.V->OrderShipDoor(P.DGate, ESCShipDoorAction::Open, Visitor), FString());
    P.Settle();
    TestTrue(TEXT("up and open"), P.Stands(true, true));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCPlatformCargoAccessTest, "SCBridge.Platform.CargoAccess", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCPlatformCargoAccessTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    const FTestPlatform P(World, 200);
    // Raised, the platform is the container's floor; closed, the gate stands in front of it.
    auto Part = [&](USCRigComponent* Rig, const FVector& Extent, const FVector& At) {
        auto* Box = NewObject<UBoxComponent>(P.V);
        Box->SetBoxExtent(Extent);
        Box->SetCollisionProfileName(TEXT("BlockAll"));
        Box->SetupAttachment(Rig, TEXT("Bone"));
        Box->SetRelativeLocation(At);
        Box->RegisterComponent();
    };
    Part(P.Pad, FVector(50, 50, 10), FVector(-150, 50, -10));
    Part(P.Gate, FVector(10, 40, 40), FVector(150, 50, 50));
    TestTrue(TEXT("opens"), P.V->PlayDoor(P.DPad, true));
    P.Settle();
    TestTrue(TEXT("open"), P.Stands(true, true));
    TestTrue(TEXT("ordered closed"), P.V->PlayDoor(P.DPad, false));
    P.V->Tick(0.05f);
    const FSCAccessResult Access = FSCEnvironmentAccess::Open(P.V, TEXT("container"), FTransform::Identity, FBox(FVector::ZeroVector, FVector(100)), 100, 1, 1);
    FSCEnvironmentAccess::Release(P.V, TEXT("container"));
    TestEqual(TEXT("the container depends on the platform and on its gate"), Access.Moves.Num(), 2);
    TestTrue(TEXT("both are on their way open again"), P.V->IsDoorOpen(P.DPad) && P.V->IsDoorOpen(P.DGate));
    P.Settle();
    TestTrue(TEXT("and open"), P.Stands(true, true));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorMotionEventsTest, "SCBridge.Doors.MotionEvents", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorMotionEventsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* A = AddRig(V, TEXT("Hatch"));
    AddClip(V, A, TEXT("hatch_open"), TEXT("Open"), {0, 25, 50});
    AddClip(V, A, TEXT("hatch_close"), TEXT("Close"), {50, 25, 0});
    FSCDoorRecord R;
    R.Door.bValid = true;
    R.Door.OpenTag = TEXT("Open");
    R.Door.CloseTag = TEXT("Close");
    R.Door.bIsOpened = false;
    V->DoorRecords.Add(A, R);
    USCRigComponent* B = AddRig(V, TEXT("Leaf"));
    AddClip(V, B, TEXT("leaf_open"), TEXT("Open"), {0, 30});
    AddClip(V, B, TEXT("leaf_close"), TEXT("Close"), {30, 0});
    V->DoorRecords.Add(B, R);
    // A bed: one clip, played forwards to close and backwards to open (SCItem_Bed_Anims_Reverse_Close): its first frame is open.
    USCRigComponent* Bed = AddRig(V, TEXT("Bed"));
    AddClip(V, Bed, TEXT("bed_close"), TEXT("Close"), {50, 0});
    {
        FSCImportedClip& BedClip = V->ClipCatalog->Clips.Last();
        FSCClipFragment Open = BedClip.Fragments[0];
        Open.FragmentTags = {TEXT("Open")};
        Open.Speed = -1;
        BedClip.Fragments.Add(Open);
        // Before it, an alias entry (metadata naming another clip, played forwards): not what plays this clip.
        FSCClipFragment Alias = Open;
        Alias.Speed = 1;
        Alias.AnimationNames = {TEXT("hatch_open")};
        Alias.OptionId = TEXT("hatch_open");
        BedClip.Fragments.Insert(Alias, 0);
    }
    V->DoorRecords.Add(Bed, R);
    // A ramp: one open transition, closed by playing it backwards (single-procedural).
    USCRigComponent* Ramp = AddRig(V, TEXT("Ramp"));
    AddClip(V, Ramp, TEXT("ramp_open"), TEXT("Open"), {0, 40});
    FSCDoorRecord RRamp;
    RRamp.Door.bValid = true;
    RRamp.Door.TransitionTag = TEXT("Open");
    V->DoorRecords.Add(Ramp, RRamp);
    V->BuildExploration();
    const int32 DA = V->DoorForRig(A), DB = V->DoorForRig(B), DBed = V->DoorForRig(Bed), DRamp = V->DoorForRig(Ramp);
    if (!TestTrue(TEXT("two doors"), DA != INDEX_NONE && DB != INDEX_NONE)) return false;
    TArray<FString> Events;
    const FDelegateHandle Handle = ASCVehicle::OnDoorMotion.AddLambda([&](ASCVehicle* Vehicle, int32 Door, bool bOpen, ASCVehicle::EDoorMotion E) {
        if (Vehicle != V) return;
        static const TCHAR* Names[] = {TEXT("moved"), TEXT("arrived"), TEXT("cancelled"), TEXT("locked"), TEXT("unlocked")};
        Events.Add(FString::Printf(TEXT("%s:%d:%s"), Door == DA ? TEXT("A") : TEXT("B"), bOpen, Names[uint8(E)]));
    });
    ON_SCOPE_EXIT { ASCVehicle::OnDoorMotion.Remove(Handle); };
    auto Expect = [&](const TCHAR* What, std::initializer_list<const TCHAR*> Want) {
        TArray<FString> W;
        for (const TCHAR* S : Want) W.Add(S);
        TestEqual(What, FString::Join(Events, TEXT(" ")), FString::Join(W, TEXT(" ")));
        Events.Reset();
    };
    Events.Reset(); // the rest poses do not move a door

    // An order: it moves, and arrives when its playback ends.
    TestTrue(TEXT("A opens"), V->PlayDoor(DA, true));
    Expect(TEXT("moved"), {TEXT("A:1:moved")});
    V->Tick(0.1f);
    Expect(TEXT("still moving"), {});
    V->Tick(1.f);
    Expect(TEXT("arrived open"), {TEXT("A:1:arrived")});

    // Turned around mid-stroke: the new move replaces the old; only the second arrives.
    TestTrue(TEXT("A closes"), V->PlayDoor(DA, false));
    V->Tick(0.1f);
    TestTrue(TEXT("A turned around"), V->PlayDoor(DA, true));
    V->Tick(1.f);
    Expect(TEXT("two moves, one arrival"), {TEXT("A:0:moved"), TEXT("A:1:moved"), TEXT("A:1:arrived")});

    // The same order again mid-stroke (a lift re-ordering a closing door): one move, one arrival.
    TestTrue(TEXT("A closes"), V->PlayDoor(DA, false));
    V->Tick(0.05f);
    V->PlayDoor(DA, false);
    V->Tick(1.f);
    Expect(TEXT("a repeated order is one move"), {TEXT("A:0:moved"), TEXT("A:0:arrived")});
    TestTrue(TEXT("A opens"), V->PlayDoor(DA, true));
    V->Tick(1.f);
    Events.Reset();

    // Two doors (here two rigs) move and arrive on their own.
    TestTrue(TEXT("A closes again"), V->PlayDoor(DA, false));
    TestTrue(TEXT("B opens"), V->PlayDoor(DB, true));
    V->Tick(0.15f); // B's 1-frame clip ends; A's 2-frame clip does not
    V->Tick(1.f);
    Expect(TEXT("each arrives"), {TEXT("A:0:moved"), TEXT("B:1:moved"), TEXT("B:1:arrived"), TEXT("A:0:arrived")});

    // Ordered open and turned back before it moved: the close starts at its end (the pose it shows), so no closing stroke
    // (no close / closed effects): the open move is cancelled.
    TestTrue(TEXT("A opens"), V->PlayDoor(DA, true));
    TestTrue(TEXT("and at once closes"), V->PlayDoor(DA, false));
    V->Tick(1.f);
    Expect(TEXT("a reversal with no travel"), {TEXT("A:1:moved"), TEXT("A:0:cancelled")});
    TestTrue(TEXT("A closed"), V->IsDoorStateKnown(DA) && !V->IsDoorOpen(DA) && FMath::IsNearlyEqual(BoneX(A), 0.0, 1e-3));
    // Ordered closed again at rest closed: nothing moves and its rest (held closed loops) goes on: no event.
    TestTrue(TEXT("A closes again"), V->PlayDoor(DA, false));
    V->Tick(1.f);
    Expect(TEXT("an order at rest at its end"), {});

    // ResetPose cancels a move (and every door's rest: each door reports a cancel), with no arrival.
    TestTrue(TEXT("A opens"), V->PlayDoor(DA, true));
    V->ResetPose();
    V->Tick(1.f);
    TestTrue(TEXT("reset cancels A's move"), Events.Num() >= 2 && Events[0] == TEXT("A:1:moved") && Events[1] == TEXT("A:1:cancelled"));
    TestFalse(TEXT("no arrival after a reset"), Events.ContainsByPredicate([](const FString& E) { return E.EndsWith(TEXT("arrived")); }));
    TestTrue(TEXT("B's rest ends too"), Events.Contains(TEXT("B:0:cancelled")));
    Events.Reset();

    // Door effects come from door orders: a fragment command taking a moving door over stops its move (no arrival).
    TestTrue(TEXT("A opens (from the rest the reset left)"), V->PlayDoor(DA, true));
    TestTrue(TEXT("fragment"), V->PlayFragmentAt(TEXT("SCItemDoor"), TEXT("Open"), A));
    V->Tick(1.f);
    Expect(TEXT("a fragment stops the move"), {TEXT("A:1:moved"), TEXT("A:1:cancelled")});

    // So does a raw clip on its channels, and a snap.
    const int32 Open = V->ClipCatalog->Clips.IndexOfByPredicate([](const FSCImportedClip& C) { return C.Id == FName(TEXT("hatch_open")); });
    const int32 Close = V->ClipCatalog->Clips.IndexOfByPredicate([](const FSCImportedClip& C) { return C.Id == FName(TEXT("hatch_close")); });
    TestTrue(TEXT("A closes"), V->PlayDoor(DA, false));
    TestTrue(TEXT("raw open clip"), V->PlayClipAt(Open, A, 1.f));
    V->Tick(1.f);
    Expect(TEXT("a raw clip stops the move"), {TEXT("A:0:moved"), TEXT("A:0:cancelled")});
    TestTrue(TEXT("A closes"), V->PlayDoor(DA, false));
    V->Tick(0.05f);
    TestTrue(TEXT("snapped"), V->SnapClipAt(Close, A, true));
    V->Tick(1.f);
    Expect(TEXT("a snap stops the move"), {TEXT("A:0:moved"), TEXT("A:0:cancelled")});

    // A door on another rig is not touched by them.
    TestTrue(TEXT("B moves"), V->PlayDoor(DB, !V->IsDoorOpen(DB)));
    TestTrue(TEXT("A's raw clip"), V->PlayClipAt(Open, A, 1.f));
    V->Tick(1.f);
    TestTrue(TEXT("B arrives undisturbed"), Events.Num() >= 2 && Events[0].EndsWith(TEXT("moved")) && Events.Last().StartsWith(TEXT("B:")) &&
                                             Events.Last().EndsWith(TEXT("arrived")));
    Events.Reset();

    // Its rig destroyed while moving: cancelled, no arrival.
    TestTrue(TEXT("B moves"), V->PlayDoor(DB, !V->IsDoorOpen(DB)));
    const bool bBOpen = V->IsDoorOpen(DB);
    B->DestroyComponent();
    V->Tick(1.f);
    Expect(TEXT("rig gone cancels"), {bBOpen ? TEXT("B:1:moved") : TEXT("B:0:moved"), bBOpen ? TEXT("B:1:cancelled") : TEXT("B:0:cancelled")});

    // Its playback stopped short by something that does not drive its channels (a Mannequin scope preempting it): cancelled,
    // and the door shows neither end: unsettled (sc.Doors.Play does not skip it), its target kept (the next order, a Ship
    // Link close, goes the other way and settles it).
    TestTrue(TEXT("A moves"), V->PlayDoor(DA, !V->IsDoorOpen(DA)));
    const bool bAOpen = V->IsDoorOpen(DA);
    V->Tick(0.05f);
    V->Playback.RemoveAll([&](const FSCClipPlayback& P) { return P.TargetRig.Get() == A; });
    V->Tick(0.05f);
    Expect(TEXT("preempted cancels"), {bAOpen ? TEXT("A:1:moved") : TEXT("A:0:moved"), bAOpen ? TEXT("A:1:cancelled") : TEXT("A:0:cancelled")});
    TestFalse(TEXT("its state unsettled"), V->IsDoorStateKnown(DA));
    TestEqual(TEXT("its target kept"), V->IsDoorOpen(DA), bAOpen);
    TestTrue(TEXT("the next order goes the other way"), V->PlayDoor(DA, !bAOpen));
    V->Tick(1.f);
    TestTrue(TEXT("and settles it at that end"), V->IsDoorStateKnown(DA) && V->IsDoorOpen(DA) == !bAOpen &&
                                                    FMath::IsNearlyEqual(BoneX(A), bAOpen ? 0.0 : 50.0, 1e-3));
    Events.Reset();

    // A raw clip on the door's channels records its end; a fragment on other bones of the rig preempting it through a shared
    // scope freezes it short of that end: unsettled too.
    AddClip(V, A, TEXT("hatch_wave"), TEXT("Wave"), {0, 5});
    {
        FSCImportedClip& Wave = V->ClipCatalog->Clips.Last();
        Wave.Bindings[0].Tracks[0].Bone = 0;
        Wave.Fragments[0].Fragment = TEXT("Wave");
    }
    TestTrue(TEXT("raw clip"), V->PlayClipAt(V->IsDoorOpen(DA) ? Close : Open, A, 1.f));
    TestTrue(TEXT("its end recorded"), V->IsDoorStateKnown(DA));
    V->Tick(0.05f);
    TestTrue(TEXT("a fragment on other bones"), V->PlayFragmentAt(TEXT("Wave"), TEXT("Wave"), A));
    TestFalse(TEXT("the frozen door is unsettled"), V->IsDoorStateKnown(DA));
    V->Tick(1.f);
    // A clip with no travel left (the close of an open-then-close before a tick: it starts at its end) preempted: the door
    // stays settled closed.
    TestTrue(TEXT("A closes"), V->PlayDoor(DA, false));
    V->Tick(1.f);
    TestTrue(TEXT("A opens"), V->PlayDoor(DA, true));
    TestTrue(TEXT("and at once closes"), V->PlayDoor(DA, false));
    TestTrue(TEXT("the other fragment"), V->PlayFragmentAt(TEXT("Wave"), TEXT("Wave"), A));
    TestTrue(TEXT("still settled closed"), V->IsDoorStateKnown(DA) && !V->IsDoorOpen(DA));
    V->Tick(1.f);
    Events.Reset();

    // A raw clip's recorded state follows the end its fragment plays it to: the bed's clip held at speed zero shows its
    // first frame, open; played forwards it ends closed.
    const int32 BedIndex = V->ClipCatalog->Clips.IndexOfByPredicate([](const FSCImportedClip& C) { return C.Id == FName(TEXT("bed_close")); });
    TestTrue(TEXT("bed held at its first frame"), V->PlayClipAt(BedIndex, Bed, 0.f));
    TestTrue(TEXT("recorded open"), V->IsDoorStateKnown(DBed) && V->IsDoorOpen(DBed));
    TestTrue(TEXT("bed played forwards"), V->PlayClipAt(BedIndex, Bed, 1.f));
    V->Tick(1.f);
    TestTrue(TEXT("recorded closed"), V->IsDoorStateKnown(DBed) && !V->IsDoorOpen(DBed));
    Events.Reset();

    // The ramp, closed backwards, ordered closed again at rest closed: nothing moves, its rest goes on (no event).
    TestTrue(TEXT("ramp is a reverse-close door"), V->Doors.IsValidIndex(DRamp) && V->Doors[DRamp].bReverseClose);
    TestTrue(TEXT("ramp opens"), V->PlayDoor(DRamp, true));
    V->Tick(1.f);
    TestTrue(TEXT("ramp closes"), V->PlayDoor(DRamp, false));
    V->Tick(1.f);
    TestTrue(TEXT("ramp closed"), V->IsDoorStateKnown(DRamp) && !V->IsDoorOpen(DRamp));
    Events.Reset();
    TestTrue(TEXT("ramp closes again"), V->PlayDoor(DRamp, false));
    V->Tick(1.f);
    Expect(TEXT("a reverse-close door re-ordered at rest"), {});

    // A lock change is reported.
    TestTrue(TEXT("locks"), V->SetDoorLocked(DA, true));
    Expect(TEXT("locked"), {TEXT("A:0:locked")});
    return !HasAnyErrors();
}

// SCBridge.Doors.PresentedState (WP-A1 follow-ups): an environment presented open (FSCEnvironment::SetState snaps each owner's
// opened clip: a state clip, not the door's own move) records its doors open, so a toggle closes them (a hangar's top doors
// presented open: the first order was an open on an open door).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCDoorPresentedStateTest, "SCBridge.Doors.PresentedState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCDoorPresentedStateTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* A = AddRig(V, TEXT("HangarDoor"));
    AddClip(V, A, TEXT("HangarDoor__door_open"), TEXT("Open"), {0, 25, 50});
    AddClip(V, A, TEXT("HangarDoor__door_close"), TEXT("Close"), {50, 25, 0});
    AddClip(V, A, TEXT("HangarDoor__door_opened"), TEXT("Opened"), {50}); // the open state: one frame, no Mannequin fragment
    V->ClipCatalog->Clips.Last().Fragments.Reset();
    // A second door on the same rig (a latch on another bone, its own fragment): the presented clip does not move it.
    for (const TCHAR* Latch : {TEXT("latch_open"), TEXT("latch_close")})
    {
        AddClip(V, A, Latch, FString(Latch).EndsWith(TEXT("open")) ? FName(TEXT("Open")) : FName(TEXT("Close")),
                FString(Latch).EndsWith(TEXT("open")) ? std::initializer_list<double>{0, 9} : std::initializer_list<double>{9, 0});
        FSCImportedClip& Clip = V->ClipCatalog->Clips.Last();
        Clip.Bindings[0].Tracks[0].Bone = 0;
        Clip.Fragments[0].Fragment = TEXT("Latch");
    }
    FSCDoorRecord R;
    R.Door.bValid = true;
    R.Door.OpenTag = TEXT("Open");
    R.Door.CloseTag = TEXT("Close");
    R.Door.bIsOpened = false;
    V->DoorRecords.Add(A, R);
    V->BuildExploration();
    const int32 D = V->DoorForRig(A);
    if (!TestTrue(TEXT("a door"), D != INDEX_NONE)) return false;
    TestTrue(TEXT("closed at rest"), V->IsDoorStateKnown(D) && !V->IsDoorOpen(D));
    const int32 LatchDoor = V->Doors.IndexOfByPredicate([&](const FSCDoorInteraction& X) { return X.Rig == A && X.Fragment == FName(TEXT("Latch")); });
    TestTrue(TEXT("presented open"), FSCEnvironment::SetState(V, TEXT("open")) > 0);
    TestTrue(TEXT("its state is the presented pose"), V->IsDoorStateKnown(D) && V->IsDoorOpen(D) && FMath::IsNearlyEqual(BoneX(A), 50.0, 1e-3));
    if (TestTrue(TEXT("the latch is a door of its own"), V->Doors.IsValidIndex(LatchDoor) && LatchDoor != D))
        TestFalse(TEXT("a door the presented clip does not move is not recorded open"), V->IsDoorOpen(LatchDoor));
    TestTrue(TEXT("a toggle closes it"), V->ToggleDoor(D));
    V->Tick(1.f);
    TestTrue(TEXT("closed"), !V->IsDoorOpen(D) && FMath::IsNearlyEqual(BoneX(A), 0.0, 1e-3));
    TestTrue(TEXT("presented closed"), FSCEnvironment::SetState(V, TEXT("closed")) >= 0 && V->IsDoorStateKnown(D) && !V->IsDoorOpen(D));
    return !HasAnyErrors();
}

namespace
{
/** A silent mono media of Frames frames at 48 kHz (synthetic: the hold runtime needs a voice that ends, not a sound). */
class FSilentSource final : public FSCAudioSource
{
public:
    explicit FSilentSource(uint64 InFrames)
    {
        Channels = 1;
        Rate = 48000;
        Frames = LoopEnd = DecodedEnd = InFrames;
    }
    TUniquePtr<ISCAudioDecoder> NewDecoder() const override
    {
        struct FDecoder final : ISCAudioDecoder
        {
            uint64 At = 0, End = 0;
            bool Seek(uint64 Frame) override { At = Frame; return Frame <= End; }
            int32 Read(float* Out, int32 N) override
            {
                const int32 Count = int32(FMath::Min<uint64>(N, End - FMath::Min(At, End)));
                FMemory::Memzero(Out, Count * sizeof(float));
                At += Count;
                return Count;
            }
        };
        auto D = MakeUnique<FDecoder>();
        D->End = Frames;
        return D;
    }
    const TCHAR* Kind() const override { return TEXT("silent"); }
};
}

// SCBridge.Audio.DoorHoldRuntime (WP-A1 follow-ups): a door's looped sound is held for its move: posted again when it ends;
// an authored stop reached between two repetitions ends the hold's repeats; StopAll does too. Synthetic manifest: one
// half-second silent sound, a door class whose opening group holds it looped, a global stop trigger targeting it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCAudioDoorHoldRuntimeTest, "SCBridge.Audio.DoorHoldRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCAudioDoorHoldRuntimeTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USCAudioSubsystem* Audio = World->GetSubsystem<USCAudioSubsystem>();
    if (!TestNotNull(TEXT("audio subsystem"), Audio)) return false;
    auto* V = World->SpawnActor<ASCVehicle>();
    V->ClipCatalog = NewObject<USCClipCatalog>(V);
    USCRigComponent* A = AddRig(V, TEXT("Hatch"));
    AddClip(V, A, TEXT("hatch_open"), TEXT("Open"), {0, 25, 50});
    AddClip(V, A, TEXT("hatch_close"), TEXT("Close"), {50, 25, 0});
    FSCDoorRecord R;
    R.Door.bValid = true;
    R.Door.OpenTag = TEXT("Open");
    R.Door.CloseTag = TEXT("Close");
    R.Door.bIsOpened = false;
    V->DoorRecords.Add(A, R);
    V->BuildExploration();
    const int32 Door = V->DoorForRig(A);
    if (!TestTrue(TEXT("a door"), Door != INDEX_NONE)) return false;

    const TSharedRef<FSCAudioScene> Scene = MakeShared<FSCAudioScene>();
    Scene->Vehicle = V;
    Scene->Name = TEXT("synthetic");
    FSCAudioNode& Sound = Scene->Manifest.Nodes.AddDefaulted_GetRef();
    Sound.Id = 100;
    Sound.Media = 7;
    Scene->Manifest.Media.Add(7, {TEXT("silent.ogg"), TEXT("vorbis"), FString(), 1, 48000, 0.5f});
    Scene->Sources.Add(7, MakeShared<FSilentSource, ESPMode::ThreadSafe>(24000));
    FSCAudioTrigger& Play = Scene->Manifest.Triggers.Add(TEXT("Play_Loop"));
    Play.Status = TEXT("playable");
    Play.Play.Add({0});
    FSCAudioTrigger& StopIt = Scene->Manifest.Triggers.Add(TEXT("Stop_Loop"));
    StopIt.Status = TEXT("stop_only");
    StopIt.Other.Add({0x0100, 100, 0.f, 0.f}); // a stop (high byte 1), global (even low byte), of the sound's node
    FSCAudioClass& Class = Scene->Manifest.Classes.Add(TEXT("cls"));
    Class.Name = TEXT("EntityClassDefinition.SyntheticDoor");
    Class.DoorEvents.Add(TEXT("opening"), {TEXT("OpeningGroup"), FString(), FString()});
    Class.DoorSounds.Add({TEXT("OpeningGroup"), TEXT("Play_Loop"), FString(), FVector::ZeroVector, true});
    Scene->Entities.Add(TEXT("0/door1"), {TEXT("cls"), A, A, 0});
    Audio->AddScene(Scene);

    // The order: its move holds the looped sound; when a repetition ends the hold posts it again.
    TestTrue(TEXT("the door moves"), V->PlayDoor(Door, true));
    TestEqual(TEXT("the move holds its looped sound"), Audio->NumDoorHolds(V, Door), 1);
    for (int32 Step = 0; Step < 8; ++Step) Audio->Tick(0.2f); // 1.6 s: three repetitions of a 0.5 s sound
    TestEqual(TEXT("still held after it ended (posted again)"), Audio->NumDoorHolds(V, Door), 1);

    // An authored stop of its node ends the repeats: once the repetition playing ends, nothing is posted again.
    FSCAudioPlace Anywhere;
    Anywhere.Label = TEXT("stopper");
    Audio->Post(*Scene, TEXT("Stop_Loop"), Anywhere);
    for (int32 Step = 0; Step < 6; ++Step) Audio->Tick(0.2f);
    TestEqual(TEXT("an authored stop ends the hold's repeats"), Audio->NumDoorHolds(V, Door), 0);

    // StopAll ends a new move's hold too.
    TestTrue(TEXT("the door turns around"), V->PlayDoor(Door, false));
    TestEqual(TEXT("the new move holds its sound"), Audio->NumDoorHolds(V, Door), 0); // closing plays no group here
    TestTrue(TEXT("and back"), V->PlayDoor(Door, true));
    TestEqual(TEXT("held again"), Audio->NumDoorHolds(V, Door), 1);
    Audio->StopAll();
    for (int32 Step = 0; Step < 6; ++Step) Audio->Tick(0.2f);
    TestEqual(TEXT("StopAll ends the repeats"), Audio->NumDoorHolds(V, Door), 0);
    return !HasAnyErrors();
}

// SCBridge.Audio.TriggerRateRuntime (WP-A1-3): a weapon's burst is a container of up to hundreds of shots at the interval the
// weapon gives. Its shots start one by one as they come due, a stop ends it, and what a hitch made late is left out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCAudioTriggerRateRuntimeTest, "SCBridge.Audio.TriggerRateRuntime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCAudioTriggerRateRuntimeTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    USCAudioSubsystem* Audio = World->GetSubsystem<USCAudioSubsystem>();
    if (!TestNotNull(TEXT("audio subsystem"), Audio)) return false;
    auto* Kit = World->SpawnActor<ASCVehicle>();
    const TSharedRef<FSCAudioScene> Scene = MakeShared<FSCAudioScene>();
    Scene->Vehicle = Kit;
    Scene->Name = TEXT("synthetic");
    FSCAudioManifest& M = Scene->Manifest;
    FSCAudioNode& Burst = M.Nodes.AddDefaulted_GetRef();
    Burst.Id = 100;
    Burst.Kind = ESCAudioNodeKind::Random;
    Burst.Children = {1};
    Burst.bContinuous = true;
    Burst.LoopCount = 170;
    Burst.Transition = TEXT("trigger_rate");
    FSCAudioRtpcCurve& Interval = Burst.Props.Rtpc.AddDefaulted_GetRef();
    Interval.Rtpc = TEXT("Shot_Interval");
    Interval.Param = TEXT("transition_time");
    Interval.Accum = 2;
    Interval.Curve.Points = {{0.01f, 0.01f, 4}, {60.f, 60.f, 4}};
    FSCAudioNode& Shot = M.Nodes.AddDefaulted_GetRef();
    Shot.Id = 101;
    Shot.Media = 7; // longer than the test: the voices playing are the shots started
    M.RtpcDefaults.Add(TEXT("Shot_Interval"), 0.15f);
    M.Media.Add(7, {TEXT("silent.ogg"), TEXT("vorbis"), FString(), 1, 48000, 20.f});
    Scene->Sources.Add(7, MakeShared<FSilentSource, ESPMode::ThreadSafe>(960000));
    FSCAudioTrigger& Play = M.Triggers.Add(TEXT("Play_Burst"));
    Play.Status = TEXT("playable");
    Play.Play.Add({0});
    FSCAudioTrigger& StopIt = M.Triggers.Add(TEXT("Stop_Burst"));
    StopIt.Status = TEXT("stop_only");
    StopIt.Other.Add({0x0100, 100, 0.f, 0.f});
    FSCAudioTrigger& BreakIt = M.Triggers.Add(TEXT("Break_Burst"));
    BreakIt.Status = TEXT("stop_only");
    BreakIt.Other.Add({0x1A03, 100, 0.f, 0.f}); // on its own emitter
    FSCAudioClass& Class = M.Classes.Add(TEXT("cls"));
    Class.Name = TEXT("EntityClassDefinition.SyntheticGun");
    Class.Actions.Add({TEXT("Components[Gun].fireActions[Rapid].start"), TEXT("Play_Burst")});
    Class.Actions.Add({TEXT("Components[Gun].fireActions[Rapid].stop"), TEXT("Stop_Burst")});
    Class.Actions.Add({TEXT("Components[Gun].fireActions[Rapid].release"), TEXT("Break_Burst")});
    Audio->AddScene(Scene);
    auto Fire = [&](const TCHAR* Field, const TMap<FString, float>& Parameters) {
        return Audio->PlayItemAction(Kit, TEXT("SyntheticGun"), Field, Kit->GetRootComponent(), TEXT("fireActions[Rapid]"), false, Parameters);
    };
    auto Ticks = [&](int32 Count, float Seconds) {
        for (int32 K = 0; K < Count; ++K) Audio->Tick(Seconds);
        return Audio->VoiceCount();
    };

    // Items are started a frame ahead (at most 0.1 s), so that each sounds in its place.
    TestTrue(TEXT("the burst plays"), Fire(TEXT("start"), {{TEXT("Shot_Interval"), 0.08f}}) != INDEX_NONE);
    TestEqual(TEXT("one shot at first, not the whole burst"), Audio->VoiceCount(), 1);
    TestEqual(TEXT("a shot every 0.08 s"), Ticks(5, 0.05f), 4); // 0 to 0.24, of 0.25 s and the next frame
    Fire(TEXT("stop"), {});
    TestEqual(TEXT("the stop ends the burst"), Ticks(20, 0.05f), 0);

    Fire(TEXT("start"), {});
    TestEqual(TEXT("the parameter's default when the item gives none"), Ticks(7, 0.05f), 3); // 0, 0.15 and 0.3 of 0.35 s
    Fire(TEXT("stop"), {});
    Ticks(20, 0.05f);

    Fire(TEXT("start"), {{TEXT("Shot_Interval"), 0.03f}});
    TestEqual(TEXT("a rate faster than the frames: the first frame's shots"), Audio->VoiceCount(), 2); // 0 and 0.03
    TestEqual(TEXT("and the next one's"), Ticks(1, 0.05f), 4);                                         // 0.06 and 0.09
    TestEqual(TEXT("a hitch does not play what it made late"), Ticks(1, 1.f), 9); // 1.02 to 1.14; 0.12 to 0.99 are left out
    TestEqual(TEXT("the burst ends after its shots"), Ticks(100, 0.05f), 170 - 30);
    Fire(TEXT("stop"), {});
    Ticks(20, 0.05f);

    // The trigger let go: no further shot, and those that sound play out (20 s; a looping one ends with its pass).
    M.Nodes[1].LoopCount = 0;
    Fire(TEXT("start"), {{TEXT("Shot_Interval"), 0.08f}});
    TestEqual(TEXT("four shots, and one that is started ahead"), Ticks(6, 0.05f), 5); // 0.32, of 0.3 s
    Fire(TEXT("release"), {});
    TestEqual(TEXT("a break starts no more and cuts nothing"), Ticks(20, 0.5f), 4);
    TestEqual(TEXT("and all of it ends"), Ticks(30, 0.5f), 0);
    Ticks(1, 0.05f);

    // A break with a delay reaches what plays when it is due, also a burst that began in between.
    M.Triggers[TEXT("Break_Burst")].Other[0].DelayS = 0.5f;
    Fire(TEXT("start"), {{TEXT("Shot_Interval"), 0.08f}});
    Fire(TEXT("release"), {});
    Ticks(3, 0.05f);
    Fire(TEXT("start"), {{TEXT("Shot_Interval"), 0.08f}});
    TestEqual(TEXT("both play until the break is due"), Ticks(5, 0.05f), 6 + 4); // 0 to 0.4; 0.15 to 0.39
    TestEqual(TEXT("it ends both"), Ticks(3, 0.05f), 7 + 5);                     // 0.48; 0.47
    TestEqual(TEXT("nothing follows"), Ticks(10, 0.05f), 12);
    Ticks(60, 0.5f);

    // A looping sound with a stop ahead: a break ends it with its pass, before the stop.
    M.Triggers[TEXT("Break_Burst")].Other[0].DelayS = 0.f;
    M.Triggers[TEXT("Stop_Burst")].Other[0].DelayS = 100.f;
    Fire(TEXT("start"), {{TEXT("Shot_Interval"), 0.5f}});
    Fire(TEXT("stop"), {});
    TestEqual(TEXT("it plays on until its stop"), Ticks(50, 0.5f), 1);
    Fire(TEXT("release"), {});
    TestEqual(TEXT("a break ends it with its pass"), Ticks(41, 0.5f), 0); // 20 s

    // A run that is scheduled whole: the item whose start and break passed in one hitch has not played, and does not.
    M.Nodes[0].Transition = TEXT("delay");
    M.Nodes[0].LoopCount = 3;
    M.Nodes[1].LoopCount = 1;
    M.Triggers[TEXT("Break_Burst")].Other[0].DelayS = 21.f;
    Fire(TEXT("start"), {{TEXT("Shot_Interval"), 0.1f}});
    TestEqual(TEXT("three items, one after the other"), Audio->VoiceCount(), 3);
    Fire(TEXT("release"), {});
    Ticks(1, 0.05f);
    TestEqual(TEXT("no item starts after its break"), Ticks(1, 25.f), 0);
    return !HasAnyErrors();
}

#endif
