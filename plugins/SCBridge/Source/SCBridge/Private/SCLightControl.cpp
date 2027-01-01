// C2 fixes: light groups and the panels that switch them: the light-control panels (ControlPanel_Screen_LightControl) and
// the light buttons on door pads (WP-I1).
//
// Data chain (LIVE 4.10.2, cache format 39): a panel's row (`ui_bindings[].buttons[]`: the canvas node's onLeftClick names
// the panel interaction, LightsOn / LightsLow / LightsAlarm) -> the panel's Sendable interaction and its LinkingTag
// (`sendable_interactions[]`, /Interaction/LightGroup/SetDefault / SetAuxiliary / SetEmergency) -> the light groups the
// panel drives (its EntityLinks name the group, or an entity the group links too: the chipset both name) -> the group's
// interaction with that tag and the light state it ends in (`light_group.interactions[]`: Default / Auxiliary / Emergency)
// -> that state on every light of the group (`attachment.group_entity_id`; the light record's `<state>State` block).
// The panel's own state machine takes the interaction (`state_types[].transitions`: LightSwitchState) and follows the
// group (`state_types[].linked`: LightState from the group's state tag); its face shows the render of that state.
// A door pad has the same chain: `DoorPanelLocks` keeps its links and states, its face is a screen face
// (RefreshPanelScreens). A pad with light buttons but without a link to a group switches nothing, in the game too (the
// outside pad of the C2's front hatch: its links name the hatch only).
#include "SCVehicle.h"
#include "SCGrants.h"
#include "SCViewerSubsystem.h"
#include "SCLights.h"
#include "SCRigComponent.h"
#include "SCClipCatalog.h"
#include "Components/LightComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCLightControl, Log, All);

namespace
{
/** The light record's block of a light group state: EntityComponentLight's state fields are the state's name in lower
 *  camel case with "State" (Default -> defaultState, Emergency -> emergencyState): the game's own vocabulary on both sides. */
FName LightStateKey(const FString& LightState)
{
    if (LightState.IsEmpty()) return NAME_None;
    return FName(*(LightState.Left(1).ToLower() + LightState.Mid(1) + TEXT("State")));
}
/** "/Interaction/LightGroup/SetEmergency" -> "LightGroup": the tag family a linking tag belongs to. */
FString TagFamily(const FString& Tag)
{
    TArray<FString> Parts;
    Tag.ParseIntoArray(Parts, TEXT("/"));
    return Parts.Num() >= 2 ? Parts[1] : FString();
}
}

bool FSCFloorPanel::SwitchesLights(FName Interaction) const
{
    const FSCSendableInteraction* Send = Sendables.FindByPredicate([&](const FSCSendableInteraction& S) { return S.Name == Interaction; });
    if (Send) return TagFamily(Send->LinkingTag) == TEXT("LightGroup");
    // Not listed for a loadout item (the pad outside a hatch): there the button is known by the state of the pad's own that it sets.
    return StateTypes.ContainsByPredicate([&](const FSCUiStateType& T) {
        const FString* State = T.Next(Interaction, T.DefaultState);
        return State && T.Linked.ContainsByPredicate([&](const FSCUiLinkedState& L) { return L.Value == *State && TagFamily(L.Key) == TEXT("LightSwitch"); });
    });
}

TArray<int32> ASCVehicle::LightGroupsLinkedBy(int32 Interior, const TArray<FString>& Links) const
{
    TArray<int32> Out;
    for (int32 G = 0; G < LightGroups.Num(); ++G)
    {
        const FSCLightGroup& Group = LightGroups[G];
        if (Group.Interior != Interior) continue; // entity ids are unique within one container
        if (Links.Contains(Group.EntityId) || Group.Links.ContainsByPredicate([&](const FString& L) { return Links.Contains(L); })) Out.Add(G);
    }
    return Out;
}

int32 ASCVehicle::DeliverLightGroupTag(int32 Group, const FString& LinkingTag, FString* OutState)
{
    if (OutState) OutState->Reset();
    if (!LightGroups.IsValidIndex(Group) || LinkingTag.IsEmpty()) return 0;
    FSCLightGroup& G = LightGroups[Group];
    const FSCLightGroupInteraction* I = G.Interactions.FindByPredicate([&](const FSCLightGroupInteraction& X) { return X.LinkingTag == LinkingTag; });
    if (!I)
    {
        UE_LOGF(LogSCLightControl, Display, "LIGHT_GROUP_STATE group=%ls tag=%ls handled=0 (the group receives no such tag)", *G.Name, *LinkingTag);
        return 0;
    }
    if (OutState) *OutState = I->LightState;
    const FName Key = LightStateKey(I->LightState);
    int32 Changed = 0, Unauthored = 0, Members = 0;
    double Candela = 0;
    for (int32 L = 0; L < LightStates.Num(); ++L)
    {
        if (LightStates[L].GroupEntityId != G.EntityId || LightStates[L].Interior != G.Interior) continue; // ids are per container
        ++Members;
        if (FSCLights::ApplyState(this, L, Key)) ++Changed;
        else ++Unauthored; // a state the light does not author (DisableOverride: the group keeps what it shows)
        if (LightStates[L].bEnabled) Candela += LightStates[L].BaseCandela;
    }
    G.LightState = I->LightState;
    UE_LOGF(LogSCLightControl, Display, "LIGHT_GROUP_STATE group=%ls entity=%ls tag=%ls interaction=\"%ls\" state=%ls key=%ls lights=%d changed=%d unauthored=%d candela_sum=%.1f",
           *G.Name, *G.EntityId, *LinkingTag, *I->Name.ToString(), *I->LightState, *Key.ToString(), Members, Changed, Unauthored, Candela);
    // Every panel driving the group follows it: a linked state tag of the group's family naming its new state
    // (/State/LightGroup/Emergency -> LightState.LightsAlarm). A reading of the tag tree: the group's own state tags are not
    // exported, the panels' `linked` tags are.
    const FString Linked = FString::Printf(TEXT("/State/%s/%s"), *TagFamily(LinkingTag), *I->LightState);
    for (TArray<FSCFloorPanel>* Panels : {&FloorPanels, &DoorPanelLocks})
        for (FSCFloorPanel& P : *Panels)
            if (P.Kind == ESCPanelKind::Buttons && LightGroupsLinkedBy(P.Interior, P.Links).Contains(Group))
                for (const FSCUiStateType& T : P.StateTypes)
                    for (const FSCUiLinkedState& L : T.Linked)
                        if (L.Key == Linked) P.UiState.Add(T.Name, L.Value);
    RefreshFloorPanels();
    RefreshPanelScreens();
    return Changed;
}

int32 ASCVehicle::PressButtonPanel(int32 Panel, int32 Option)
{
    if (!FloorPanels.IsValidIndex(Panel) || !FloorPanels[Panel].Layout.Options.IsValidIndex(Option)) return 0;
    return PressPanelInteraction(FloorPanels[Panel], FloorPanels[Panel].Layout.Options[Option].Interaction);
}

int32 ASCVehicle::PressDoorPadButton(int32 Pad, FName Interaction)
{
    FString Refusal;
    DoorPadButtonLabel(Pad, Interaction, Refusal); // greyed in the prompt
    if (Refusal.IsEmpty()) return PressPanelInteraction(DoorPanelLocks[Pad], Interaction);
    UE_LOGF(LogSCLightControl, Display, "LIGHT_PANEL_PRESS pad=%d interaction=\"%ls\" refused=\"%ls\"", Pad, *Interaction.ToString(), *Refusal);
    return 0;
}

FString ASCVehicle::DoorPadButtonLabel(int32 Pad, FName Interaction, FString& OutWhy) const
{
    OutWhy = TEXT("Not connected");
    if (!DoorPanelLocks.IsValidIndex(Pad)) return Interaction.ToString();
    const FSCFloorPanel& P = DoorPanelLocks[Pad];
    FString Label = Interaction.ToString();
    if (const FSCSendableInteraction* Send = P.Sendables.FindByPredicate([&](const FSCSendableInteraction& S) { return S.Name == Interaction; }); Send && !Send->LinkingTag.IsEmpty())
        for (const int32 G : LightGroupsLinkedBy(P.Interior, P.Links))
            if (const FSCLightGroupInteraction* I = LightGroups[G].Interactions.FindByPredicate([&](const FSCLightGroupInteraction& X) { return X.LinkingTag == Send->LinkingTag; }))
            {
                OutWhy.Reset();
                Label = I->LightState;
                break;
            }
    // A pad's light button is a glyph without a caption: the ship's light panels have one for the same interaction.
    for (const FSCFloorPanel& Panel : FloorPanels)
        if (Panel.Kind == ESCPanelKind::Buttons)
            if (const FSCFloorPanelOption* O = Panel.Layout.Options.FindByPredicate([&](const FSCFloorPanelOption& X) { return X.Interaction == Interaction; })) return O->Label;
    return Label;
}

int32 ASCVehicle::PressPanelInteraction(FSCFloorPanel& P, FName Interaction)
{
    // 1. The panel's own state machine takes its interaction (LightsAlarm -> LightSwitchState.LightSwitchAlarm).
    bool bOwnState = false;
    for (const FSCUiStateType& T : P.StateTypes)
        if (const FString* S = T.Next(Interaction, P.UiState.FindRef(T.Name))) { P.UiState.Add(T.Name, *S); bOwnState = true; }
    // 2. Its linking tag goes to the light groups it drives.
    const FSCSendableInteraction* Send = P.Sendables.FindByPredicate([&](const FSCSendableInteraction& S) { return S.Name == Interaction; });
    const FString Tag = Send ? Send->LinkingTag : FString();
    int32 Changed = 0;
    TArray<FString> Groups, States;
    for (const int32 G : LightGroupsLinkedBy(P.Interior, P.Links))
    {
        FString State;
        Changed += DeliverLightGroupTag(G, Tag, &State);
        Groups.Add(LightGroups[G].Name);
        if (!State.IsEmpty()) States.AddUnique(State);
    }
    // 3. The panel (and every other panel of the group) follows the group: DeliverLightGroupTag.
    TArray<FString> Shown;
    for (const auto& [Type, State] : P.UiState) Shown.Add(Type + TEXT(".") + State);
    Shown.Sort();
    RefreshFloorPanels();
    // A pad's face is a screen face: the state it shows.
    const FString Image = ScreenFaces.IsValidIndex(P.Face) && P.DefaultImage.IsEmpty() ? ScreenFaces[P.Face].Shown : FPaths::GetBaseFilename(P.ImageForState());
    UE_LOGF(LogSCLightControl, Display, "LIGHT_PANEL_PRESS entity=%ls interaction=\"%ls\" tag=%ls groups=%ls group_state=%ls lights_changed=%d panel_state=%ls image=%ls",
           *P.EntityId, *Interaction.ToString(), Tag.IsEmpty() ? TEXT("-") : *Tag, Groups.IsEmpty() ? TEXT("-") : *FString::Join(Groups, TEXT(",")),
           States.IsEmpty() ? TEXT("-") : *FString::Join(States, TEXT(",")), Changed, *FString::Join(Shown, TEXT(",")), *Image);
    return Changed > 0 ? Changed : int32(bOwnState);
}

// sc.Doors.Pose [door index] [ship]: each door's (or one door's) driven joint in the vehicle frame (cm), its recorded state and the
// clip playing on it with its frame (DOOR_POSE): polled through a toggle, a snap shows as a jump of the joint.
static FAutoConsoleCommandWithWorldAndArgs GSCDoorsPose(
    TEXT("sc.Doors.Pose"), TEXT("sc.Doors.Pose [door index] [ship]: log doors' joint positions, state and playing clip (DOOR_POSE); ship: not the environment's"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        // "ship": the vehicles only, not the environment (its doors share indices with the ship's).
        const bool bShipOnly = Args.Num() >= 2 && Args[1].Equals(TEXT("ship"), ESearchCase::IgnoreCase);
        const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(World);
        for (TActorIterator<ASCVehicle> It(World); It; ++It)
        {
            ASCVehicle* V = *It;
            if (bShipOnly && Viewer && Viewer->GetEnvironment() == V) continue;
            for (int32 D = 0; D < V->Doors.Num(); ++D)
            {
                if (Args.Num() >= 1 && FCString::Atoi(*Args[0]) != D) continue;
                const FSCDoorInteraction& Door = V->Doors[D];
                if (!Door.Rig) continue;
                const FVector Joint = V->GetActorTransform().InverseTransformPosition(Door.Rig->GetSocketLocation(Door.Joint));
                // A point 3 m out along every axis of the joint's frame: it moves when the joint only turns (a hinge).
                const FVector Tip = V->GetActorTransform().InverseTransformPosition(Door.Rig->GetSocketTransform(Door.Joint).TransformPosition(FVector(300)));
                const FSCClipPlayback* P = V->Playback.FindByPredicate([&](const FSCClipPlayback& X) { return X.TargetRig.Get() == Door.Rig; });
                UE_LOGF(LogSCLightControl, Display, "DOOR_POSE index=%d owner=%ls rig=%ls joint=%ls pos=%.2f,%.2f,%.2f tip=%.2f,%.2f,%.2f open=%d starts_open=%d reverse_close=%d clip=%ls frame=%.2f speed=%.2f t=%.3f",
                       D, *Door.Rig->OwnerEntity, *Door.Rig->GetName(), *Door.Joint.ToString(), Joint.X, Joint.Y, Joint.Z, Tip.X, Tip.Y, Tip.Z, V->IsDoorOpen(D), Door.bStartsOpen, Door.bReverseClose,
                       P && V->ClipCatalog ? *V->ClipCatalog->Clips[P->Clip].Id.ToString() : TEXT("-"), P ? P->Frame : -1.0, P ? P->Speed : 0.f,
                       World->GetTimeSeconds());
            }
        }
    }));

// sc.Doors.Play <owner substring> <open|close|toggle>: order the doors whose owner entity contains the substring (every
// vehicle in the world, the environment included) as a door order does (ASCVehicle::PlayDoor: clips, links, audio).
static FAutoConsoleCommandWithWorldAndArgs GSCDoorsPlay(
    TEXT("sc.Doors.Play"), TEXT("sc.Doors.Play <owner substring> <open|close|toggle>: move matching doors as an order does (DOOR_PLAY)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        const FString Verb = Args.Num() >= 2 ? Args[1].ToLower() : FString();
        if (Verb != TEXT("open") && Verb != TEXT("close") && Verb != TEXT("toggle"))
        {
            UE_LOGF(LogSCLightControl, Warning, "DOOR_PLAY usage: sc.Doors.Play <owner substring> <open|close|toggle>");
            return;
        }
        // Every matching door's target first (a toggle reads the state before any order), and the batch is known to the
        // doors' port links: a link neither reverses a batch door nor moves it twice.
        TArray<TTuple<ASCVehicle*, int32, bool>> Orders;
        for (TActorIterator<ASCVehicle> It(World); It; ++It)
            for (int32 D = 0; D < It->Doors.Num(); ++D)
                if (const USCRigComponent* Rig = It->Doors[D].Rig; Rig && Rig->OwnerEntity.Contains(Args[0]))
                {
                    const int32 Door = It->OrderedDoor(D);
                    if (It->DoorOrderBatch.Contains(Door)) continue;
                    const bool bOpen = Verb == TEXT("toggle") ? !It->IsDoorOpen(Door) : Verb == TEXT("open");
                    Orders.Add({*It, Door, bOpen});
                    It->DoorOrderBatch.Add(Door, bOpen);
                }
        for (const auto& [V, D, bOpen] : Orders)
        {
            // Skipped when its recorded state is the target (an unknown state, after a raw clip, closes from its pose) or a
            // port link of the batch already ordered it there.
            const bool bAtTarget = V->IsDoorOrderMet(D, bOpen) || V->DoorOrderDelivered.Contains(D);
            // WP-N5b: in a shared-grants game the debug order is the door's fenced write too (it plays when granted).
            // WP-N5b: a lift's gate and landing doors move with the lift's grant, never as a door order: refused in a shared
            // game (sc.Lift.Doors drives them through the lift).
            if (SCGrants::For(V).IsShared() && V->IsLiftControlled(D))
            {
                UE_LOGF(LogSCLightControl, Display, "DOOR_PLAY vehicle=%ls door=%d refused=lift_driven (use sc.Lift.Doors)", *V->GetName(), D);
                continue;
            }
            // Shared, the target is resolved against the registrar (a no-op included), not the recorded state.
            const bool bPlayed = SCGrants::For(V).IsShared() ? !V->DoorOrderDelivered.Contains(D) && V->FencedDoorPlay(D, bOpen)
                                                             : !bAtTarget && V->PlayDoor(D, bOpen);
            UE_LOGF(LogSCLightControl, Display, "DOOR_PLAY vehicle=%ls door=%d owner=%ls open=%d played=%d", *V->GetName(), D, *V->Doors[D].Rig->OwnerEntity, bOpen, bPlayed);
        }
        for (const auto& [V, D, bOpen] : Orders)
        {
            V->DoorOrderBatch.Reset();
            V->DoorOrderDelivered.Reset();
        }
    }));

// sc.Doors.Trace <door index|-1>: log that door every vehicle tick while a clip plays on its rig (DOOR_TICK: recorded state,
// clip, playhead before and after, joint tip) and each audio event its clips cross (DOOR_AUDIO_EVENT); -1 stops.
static FAutoConsoleCommandWithWorldAndArgs GSCDoorsTrace(
    TEXT("sc.Doors.Trace"), TEXT("sc.Doors.Trace <door index|-1>: log a door every tick while it moves (DOOR_TICK, DOOR_AUDIO_EVENT)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        for (TActorIterator<ASCVehicle> It(World); It; ++It)
        {
            It->TraceDoor = Args.Num() >= 1 && It->Doors.IsValidIndex(FCString::Atoi(*Args[0])) ? FCString::Atoi(*Args[0]) : INDEX_NONE;
            UE_LOGF(LogSCLightControl, Display, "DOOR_TRACE vehicle=%ls door=%d", *It->GetName(), It->TraceDoor);
        }
    }));

// sc.Doors.Sensors: each proximity sensor (DOOR_SENSOR index centre half exit_delay doors), its box in the vehicle frame (cm).
static FAutoConsoleCommandWithWorldAndArgs GSCDoorsSensors(
    TEXT("sc.Doors.Sensors"), TEXT("sc.Doors.Sensors: log the door proximity sensors (DOOR_SENSOR: box in the vehicle frame, exit delay, doors)"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
        for (TActorIterator<ASCVehicle> It(World); It; ++It)
        {
            ASCVehicle* V = *It;
            for (int32 S = 0; S < V->DoorSensors.Num(); ++S)
            {
                const FSCDoorSensor& Sensor = V->DoorSensors[S];
                const USceneComponent* Anchor = Sensor.Anchor.Get();
                if (!Anchor) continue;
                const FTransform ToVehicle = Anchor->GetComponentTransform().GetRelativeTransform(V->GetActorTransform());
                const FBox Box = Sensor.Box.TransformBy(ToVehicle);
                TArray<FString> Doors;
                for (const auto& Rig : Sensor.Doors) Doors.Add(FString::FromInt(V->DoorForRig(Rig.Get())));
                UE_LOGF(LogSCLightControl, Display, "DOOR_SENSOR index=%d centre=%.1f,%.1f,%.1f half=%.1f,%.1f,%.1f exit_delay=%.2f doors=%ls", S,
                       Box.GetCenter().X, Box.GetCenter().Y, Box.GetCenter().Z, Box.GetExtent().X, Box.GetExtent().Y, Box.GetExtent().Z, Sensor.ExitDelay,
                       *FString::Join(Doors, TEXT(",")));
            }
        }
    }));

// sc.Lights.Groups [group state]: list the light groups (LIGHT_GROUP index name entity interior state lights candela_sum) or
// deliver a light state's tag to one (as a panel row would; the group's own interactions decide what it ends in).
static FAutoConsoleCommandWithWorldAndArgs GSCLightsGroups(
    TEXT("sc.Lights.Groups"), TEXT("sc.Lights.Groups [<group index|name> <Default|Auxiliary|Emergency|...>]: list light groups or set one's state"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        for (TActorIterator<ASCVehicle> It(World); It; ++It)
        {
            ASCVehicle* V = *It;
            for (int32 G = 0; G < V->LightGroups.Num(); ++G)
            {
                FSCLightGroup& Group = V->LightGroups[G];
                if (Args.Num() >= 2 && (Args[0] == FString::FromInt(G) || Args[0] == Group.Name))
                    if (const FSCLightGroupInteraction* I = Group.Interactions.FindByPredicate([&](const FSCLightGroupInteraction& X) { return X.LightState == Args[1]; }))
                        V->DeliverLightGroupTag(G, I->LinkingTag);
                int32 Lights = 0;
                double Candela = 0;
                for (const FSCImportedLightState& L : V->LightStates)
                    if (L.GroupEntityId == Group.EntityId && L.Interior == Group.Interior)
                    {
                        ++Lights;
                        if (L.Component) Candela += L.Component->Intensity;
                    }
                UE_LOGF(LogSCLightControl, Display, "LIGHT_GROUP index=%d name=%ls entity=%ls interior=%d state=%ls lights=%d candela_sum=%.1f", G, *Group.Name,
                       *Group.EntityId, Group.Interior, Group.LightState.IsEmpty() ? TEXT("imported") : *Group.LightState, Lights, Candela);
            }
        }
    }));

#if WITH_DEV_AUTOMATION_TESTS
// Inspect the active preset output over time. An optional state applies each
// light's authored record using the same entry point as a light group.
static FAutoConsoleCommandWithWorldAndArgs GSCLightStylesProbe(
    TEXT("sc.Lights.StyleProbe"),
    TEXT("sc.Lights.StyleProbe [Default|Emergency|Off] [index]: sample a ship light; optionally apply one state to all its lights"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
        FName Key;
        int32 RequestedIndex = INDEX_NONE;
        for (const FString& Arg : Args)
        {
            if (Arg.Equals(TEXT("Default"), ESearchCase::IgnoreCase) ||
                Arg.Equals(TEXT("Emergency"), ESearchCase::IgnoreCase) ||
                Arg.Equals(TEXT("Off"), ESearchCase::IgnoreCase))
                Key = LightStateKey(Arg);
            else if (!LexTryParseString(RequestedIndex, *Arg))
                return;
        }
        for (TActorIterator<ASCVehicle> It(World); It; ++It)
        {
            ASCVehicle* Vehicle = *It;
            if (Vehicle->Manifest.LightStyles.IsEmpty()) continue;
            int32 Changed = 0;
            if (!Key.IsNone())
                for (int32 I = 0; I < Vehicle->LightStates.Num(); ++I)
                    Changed += FSCLights::ApplyState(Vehicle, I, Key);
            const int32 Index = RequestedIndex != INDEX_NONE ? RequestedIndex
                : (Vehicle->LoopingLights.IsEmpty() ? INDEX_NONE : *Vehicle->LoopingLights.begin());
            UE_LOGF(LogSCLightControl, Display, "LIGHT_STYLES ship=%ls definitions=%d lights=%d loops=%d changed=%d",
                *Vehicle->Manifest.Root.EntityName, Vehicle->Manifest.LightStyles.Num(), Vehicle->LightStates.Num(),
                Vehicle->LoopingLights.Num(), Changed);
            if (!Vehicle->LightStates.IsValidIndex(Index)) continue;
            const FSCImportedLightState& State = Vehicle->LightStates[Index];
            if (!State.Component) continue;
            const FLinearColor Color = State.Component->GetLightColor();
            UE_LOGF(LogSCLightControl, Display,
                "LIGHT_STYLE_SAMPLE ship=%ls index=%d state=%ls style=%d speed=%.3f phase=%.3f time=%.5f cd=%.6f rgb=(%.4f,%.4f,%.4f)",
                *Vehicle->Manifest.Root.EntityName, Index, *State.ActiveState.ToString(), State.LightStyleId,
                State.AnimationSpeed, State.AnimationPhase, World->GetTimeSeconds(), State.Component->Intensity, Color.R, Color.G, Color.B);
        }
    }));
#endif
