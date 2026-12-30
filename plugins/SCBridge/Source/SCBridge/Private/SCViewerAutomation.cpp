// FSCViewerAutomation: drives LoadEntity from the command line / console; never names an entity itself.
#include "SCViewerAutomation.h"
#include "SCPathTracerProbe.h"
#include "Interfaces/IPluginManager.h"
#include "SCViewerSubsystem.h"
#include "SCViewerShell.h"
#include "SCViewOptions.h"
#include "SCViewerPawn.h"
#include "SCVehicle.h"
#include "SCFirstPersonCharacter.h"
#include "SCRigComponent.h"
#include "SCPlayerBody.h"
#include "SCLights.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/CollisionProfile.h"
#include "UObject/UObjectIterator.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "InputCoreTypes.h"
#include "RenderTimer.h"
#include "Slate/SceneViewport.h"
#include "DynamicRHI.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCViewerAutomation, Log, All);

namespace
{
/** The viewport this viewer is seen in: not the editor's, nor another play session's. */
const FRenderTarget* ViewportOf(const USCViewerSubsystem& S)
{
    const UGameInstance* Game = S.GetGameInstance();
    const UGameViewportClient* Client = Game ? Game->GetGameViewportClient() : nullptr;
    return Client ? Client->Viewport : nullptr;
}
} // namespace

FSCViewerAutomation::FSCViewerAutomation(USCViewerSubsystem& InOwner) : Owner(&InOwner)
{
    const TCHAR* Cmd = FCommandLine::Get();
    FString List;
    if (FParse::Value(Cmd, TEXT("SCLoad="), List, false)) List.ParseIntoArray(Queue, TEXT(","), true);
    bQueued = !Queue.IsEmpty();
    FParse::Value(Cmd, TEXT("SCCamera="), Camera);
    FParse::Value(Cmd, TEXT("SCFlyView="), FlyView, false);
    FParse::Value(Cmd, TEXT("SCHold="), Hold);
    bQuit = FParse::Param(Cmd, TEXT("SCQuitAfterLoad"));
    USCViewOptions* Options = InOwner.GetOptions();
    if (FParse::Param(Cmd, TEXT("SCDefaults"))) Options->ResetToDefaults();
    FParse::Value(Cmd, TEXT("SCLod="), Options->Lod);
    FParse::Value(Cmd, TEXT("SCMip="), Options->Mip);
    FParse::Value(Cmd, TEXT("SCPlayerWeapon="), PlayerWeapon);
    FParse::Value(Cmd, TEXT("SCPlayerView="), PlayerView);
    FString ScriptFile, DemoEntity;
    if (FParse::Param(Cmd, TEXT("SCPlayerDemo")) || FParse::Value(Cmd, TEXT("SCPlayerDemo="), DemoEntity))
    {
        // Built-in demo route, shipped with the shared plugin (both apps; staged with a packaged build); the route itself
        // names no ship (spawn kinds and relative moves only).
        if (!FParse::Value(Cmd, TEXT("SCScript="), ScriptFile))
            if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("SCBridge")))
                ScriptFile = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Resources/Routes/player-demo.txt"));
        if (!DemoEntity.IsEmpty() && Queue.IsEmpty())
        {
            Queue.Add(DemoEntity);
            bQueued = true;
        }
        if (Camera.IsEmpty()) Camera = TEXT("first");
    }
    if (!ScriptFile.IsEmpty() || FParse::Value(Cmd, TEXT("SCScript="), ScriptFile))
    {
        TArray<FString> Lines;
        if (!FFileHelper::LoadFileToStringArray(Lines, *ScriptFile))
            UE_LOG(LogSCViewerAutomation, Error, TEXT("SCRIPT cannot read %s"), *ScriptFile);
        for (FString Line : Lines)
        {
            Line.TrimStartAndEndInline();
            if (Line.IsEmpty() || Line.StartsWith(TEXT("#"))) continue;
            FString Delay, Command;
            if (!Line.Split(TEXT(" "), &Delay, &Command) || !Delay.IsNumeric())
            {
                UE_LOG(LogSCViewerAutomation, Error, TEXT("SCRIPT bad line \"%s\": expected <delay seconds> <command>"), *Line);
                continue;
            }
            Script.Add({FCString::Atod(*Delay), Command.TrimStartAndEnd()});
        }
        UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT loaded file=%s steps=%d"), *ScriptFile, Script.Num());
        // A route that waits for a full count must not count samples drawn without their materials (until the route's end).
        if (Script.ContainsByPredicate([](const FStep& Step) { return Step.Command.StartsWith(TEXT("waitpt")); })) PipelinesFirst = FSCPipelinesFirst::Hold();
    }
    if (IsRunningCommandlet()) return; // headless hosts call the subsystem directly; one console registration
    // The sc.* commands are process-wide (WP-N1b review): registered by the first automation instance, kept while any lives,
    // and resolved at each invocation to the instance of the world the console ran them in (FSCAutomationTarget). Two PIE
    // clients each drive their own viewer, and the first one ending leaves them to the second.
    bCommandUser = true;
    if (SCViewerAutomationCommands::Acquire(InOwner)) return;
    const FSCAutomationTarget Weak;
    AddCommand(TEXT("sc.Load"), TEXT("sc.Load <entity>: load with the current view options"), [Weak](const TArray<FString>& Args) {
        if (Weak.IsValid() && !Args.IsEmpty()) Weak->LoadEntity(Args[0], nullptr);
    });
    AddCommand(TEXT("sc.Unload"), TEXT("sc.Unload: destroy the loaded entity and collect garbage"), [Weak](const TArray<FString>&) {
        if (Weak.IsValid()) Weak->Unload();
    });
    AddCommand(TEXT("sc.Cancel"), TEXT("sc.Cancel: cancel the running load"), [Weak](const TArray<FString>&) {
        if (Weak.IsValid()) Weak->CancelLoad();
    });
    AddCommand(TEXT("sc.Camera"), TEXT("sc.Camera orbit|fly|first"), [Weak](const TArray<FString>& Args) {
        if (!Weak.IsValid() || Args.IsEmpty()) return;
        const FString& M = Args[0];
        Weak->SetCameraMode(M.Equals(TEXT("fly"), ESearchCase::IgnoreCase)     ? ESCCameraMode::Fly
                            : M.Equals(TEXT("first"), ESearchCase::IgnoreCase) ? ESCCameraMode::FirstPerson
                                                                              : ESCCameraMode::Orbit);
    });
    AddCommand(TEXT("sc.Fragment"), TEXT("sc.Fragment <fragment> [tag]: play a Mannequin fragment of the loaded vehicle"), [Weak](const TArray<FString>& Args) {
        ASCVehicle* V = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
        if (!V || Args.IsEmpty()) return;
        const FName Tag = Args.IsValidIndex(1) ? FName(*Args[1]) : NAME_None;
        UE_LOG(LogSCViewerAutomation, Display, TEXT("FRAGMENT_CMD fragment=%s tag=%s ok=%d"), *Args[0], *Tag.ToString(), V->PlayFragment(FName(*Args[0]), Tag));
    });
    RegisterFirstPersonCommands();
    RegisterPlayerCommands();
    RegisterLiftCommands();
}

FSCViewerAutomation::~FSCViewerAutomation()
{
    if (bCommandUser) SCViewerAutomationCommands::Release(Owner.Get());
}

namespace
{
/** The live automation users of the process-wide sc.* commands, newest last, and the world of the running command. */
struct FCommandRegistry
{
    TArray<TUniquePtr<FAutoConsoleCommand>> Commands;
    TArray<TWeakObjectPtr<USCViewerSubsystem>> Users;
    int32 Count = 0;
};
FCommandRegistry& Registry()
{
    static FCommandRegistry R;
    return R;
}
UWorld* GInvokeWorld = nullptr;
USCViewerSubsystem* ViewerOf(const UWorld* World)
{
    const UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
    return GI ? GI->GetSubsystem<USCViewerSubsystem>() : nullptr;
}
} // namespace

namespace SCViewerAutomationCommands
{
bool Acquire(USCViewerSubsystem& Owner)
{
    FCommandRegistry& R = Registry();
    R.Users.Add(&Owner);
    return R.Count++ > 0;
}
void Release(USCViewerSubsystem* Owner)
{
    FCommandRegistry& R = Registry();
    R.Users.RemoveAll([Owner](const TWeakObjectPtr<USCViewerSubsystem>& U) { return !U.IsValid() || U.Get() == Owner; });
    if (--R.Count <= 0)
    {
        R.Count = 0;
        R.Commands.Reset(); // unregisters them: the last user is gone
    }
}
int32 Users() { return Registry().Count; }
USCViewerSubsystem* Resolve(UWorld* World)
{
    if (USCViewerSubsystem* S = ViewerOf(World)) return S;
    if (USCViewerSubsystem* S = ViewerOf(SCViewerShell::ViewerWorld())) return S;
    const TArray<TWeakObjectPtr<USCViewerSubsystem>>& U = Registry().Users;
    for (int32 I = U.Num() - 1; I >= 0; --I)
        if (U[I].IsValid()) return U[I].Get();
    return nullptr;
}
} // namespace SCViewerAutomationCommands

USCViewerSubsystem* FSCAutomationTarget::Get() const { return SCViewerAutomationCommands::Resolve(GInvokeWorld); }

void FSCViewerAutomation::AddCommand(const TCHAR* Name, const TCHAR* Help, TFunction<void(const TArray<FString>&)> Body)
{
    Registry().Commands.Add(MakeUnique<FAutoConsoleCommand>(Name, Help,
        FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([Body](const TArray<FString>& Args, UWorld* World, FOutputDevice&) {
            UWorld* const Previous = GInvokeWorld;
            GInvokeWorld = World;
            Body(Args);
            GInvokeWorld = Previous;
        })));
}

namespace
{
ASCFirstPersonCharacter* FirstPerson(const FSCAutomationTarget& Weak)
{
    ASCFirstPersonCharacter* C = Weak.IsValid() ? Weak->GetFirstPerson() : nullptr;
    if (!C) UE_LOG(LogSCViewerAutomation, Warning, TEXT("FP_CMD ignored: not in first person (sc.FP.Spawn enters it)"));
    return C;
}
bool Flag(const TArray<FString>& Args, int32 Index, bool bDefault)
{
    return Args.IsValidIndex(Index) ? FCString::Atoi(*Args[Index]) != 0 : bDefault;
}
FString Where(USCViewerSubsystem& S)
{
    ASCVehicle* V = S.GetVehicle();
    if (ASCFirstPersonCharacter* C = S.GetFirstPerson())
    {
        const FRotator View = C->GetVehicleRelativeView();
        return FString::Printf(TEXT("mode=first pos=%s yaw=%.1f pitch=%.1f speed=%.0f floor=%d crouched=%d noclip=%d stuck=%d recover=%d"),
            *C->GetVehicleRelativeLocation().ToCompactString(), View.Yaw, View.Pitch, C->GetVelocity().Size(),
            C->GetCharacterMovement()->IsMovingOnGround(), C->bIsCrouched, C->bNoclip, C->bStuck, C->RecoveryCount);
    }
    ASCViewerPawn* Pawn = S.GetViewerPawn();
    const FVector P = Pawn ? Pawn->Camera->GetComponentLocation() : FVector::ZeroVector;
    return FString::Printf(TEXT("mode=%d pos=%s"), int32(S.GetCameraMode()),
        *(V ? V->GetActorTransform().InverseTransformPosition(P) : P).ToCompactString());
}
} // namespace

void FSCViewerAutomation::RegisterFirstPersonCommands()
{
    const FSCAutomationTarget Weak;
    auto Add = [](const TCHAR* Name, const TCHAR* Help, TFunction<void(const TArray<FString>&)> Body) { AddCommand(Name, Help, MoveTemp(Body)); };
    Add(TEXT("sc.Ladder.State"), TEXT("sc.Ladder.State: log the current ladder action"), [Weak](const TArray<FString>&) {
        if (const ASCFirstPersonCharacter* Character = Weak.IsValid() ? Weak->GetFirstPerson() : nullptr)
            UE_LOG(LogSCViewerAutomation, Display, TEXT("%s"), *Character->LadderStatus());
    });
    Add(TEXT("sc.Usable.State"), TEXT("sc.Usable.State: log the use of a sofa or a bed that the player is in"), [Weak](const TArray<FString>&) {
        if (const ASCFirstPersonCharacter* Character = Weak.IsValid() ? Weak->GetFirstPerson() : nullptr)
            UE_LOG(LogSCViewerAutomation, Display, TEXT("%s"), *Character->UsableStatus());
    });
    Add(TEXT("sc.Usable.Use"), TEXT("sc.Usable.Use <interaction>: start it at the usable under the crosshair (Sit, LieDown), or get up without a name"), [Weak](const TArray<FString>& Args) {
        ASCFirstPersonCharacter* Character = Weak.IsValid() ? Weak->GetFirstPerson() : nullptr;
        UE_LOG(LogSCViewerAutomation, Display, TEXT("USABLE_USE started=%d"), Character && Character->UseUsable(Args.IsEmpty() ? NAME_None : FName(*Args[0])));
    });
    Add(TEXT("sc.Ladder.List"), TEXT("sc.Ladder.List: log the loaded ladder endpoints"), [Weak](const TArray<FString>&) {
        const ASCVehicle* Vehicle = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
        if (!Vehicle) return;
        for (const FSCLadderAnchor& Ladder : Vehicle->LadderAnchors)
            if (const USceneComponent* Anchor = Ladder.Anchor.Get())
                UE_LOG(LogSCViewerAutomation, Display, TEXT("LADDER_LIST id=%s base=%s facing=%s height_cm=%.2f exits=%d,%d,%d rung_pitch_cm=%.3f rung_top_offset_cm=%.3f"),
                    *Ladder.EntityId, *Vehicle->GetActorTransform().InverseTransformPosition(Anchor->GetComponentLocation()).ToCompactString(),
                    *Vehicle->GetActorTransform().InverseTransformVectorNoScale(Anchor->GetForwardVector()).ToCompactString(),
                    Ladder.Data.Height * 100.f, Ladder.Data.TopExits.X, Ladder.Data.TopExits.Y, Ladder.Data.TopExits.Z,
                    Ladder.Rungs.Pitch, Ladder.Rungs.TopOffset);
    });
    Add(TEXT("sc.Seat.State"), TEXT("sc.Seat.State: log the currently occupied cockpit role"), [Weak](const TArray<FString>&) {
        const ASCFirstPersonCharacter* Character = Weak.IsValid() ? Weak->GetFirstPerson() : nullptr;
        const ESCSeatRole Role = Character ? Character->GetOccupiedSeatRole() : ESCSeatRole::Unknown;
        UE_LOG(LogSCViewerAutomation, Display, TEXT("SEAT_OCCUPANCY role=%s"),
            Role == ESCSeatRole::Driver ? TEXT("driver") : Role == ESCSeatRole::Crew ? TEXT("crew") : TEXT("none"));
    });
    Add(TEXT("sc.Seat.Feet"), TEXT("sc.Seat.Feet: log seated heel or ankle contact distances"), [Weak](const TArray<FString>&) {
        const ASCFirstPersonCharacter* Character = Weak.IsValid() ? Weak->GetFirstPerson() : nullptr;
        TArray<FString> Lines;
        if (Character) Character->DescribeSeatFeet().ParseIntoArrayLines(Lines);
        if (Lines.IsEmpty()) UE_LOG(LogSCViewerAutomation, Display, TEXT("SEAT_FEET none"));
        for (const FString& Line : Lines) UE_LOG(LogSCViewerAutomation, Display, TEXT("%s"), *Line);
    });
    Add(TEXT("sc.Seat.List"), TEXT("sc.Seat.List: inspect authored seat roles, access paths and action clips in the active vehicle"),
        [Weak](const TArray<FString>&)
        {
            const ASCVehicle* Vehicle = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
            if (!Vehicle) return;
            for (const FSCSceneInstance& Child : Vehicle->Manifest.Children)
            {
                if (const FSCSeatDefinition* Seat = Child.Seat.GetPtrOrNull())
                {
                    const TCHAR* Role = Seat->Role == ESCSeatRole::Driver ? TEXT("driver") : Seat->Role == ESCSeatRole::Crew ? TEXT("crew") : TEXT("unknown");
                    UE_LOG(LogSCViewerAutomation, Display, TEXT("SEAT_LIST child=%s port=%s role=%s class_tag=%s trans=%s ctrl=%s bone=%s dashboard=%s fragments=%d"),
                        *Child.EntityName, *FString::Join(Child.PortPath, TEXT("/")), Role, *Seat->ClassTag, *Seat->TransitionTemplate,
                        *Seat->ControlTemplate, *Seat->Attachment.ToString(), *Seat->DashboardPort, Seat->Actions.Num());
                }
                for (const FSCSeatEntrance& Entrance : Child.SeatEntrances)
                    UE_LOG(LogSCViewerAutomation, Display, TEXT("SEAT_ENTRANCE child=%s name=%s seat=%s enter=%s path=%s skip=%s exit=%s"),
                        *Child.EntityName, *Entrance.Name, *FString::Join(Entrance.SeatPortPath, TEXT("/")),
                        *Entrance.Enter.Interaction.ToString(), *Entrance.Enter.FragmentTags, *Entrance.Enter.SkipState.ToString(),
                        *Entrance.Exit.Interaction.ToString());
            }
        });
    Add(TEXT("sc.FP.Spawns"), TEXT("sc.FP.Spawns: log the spawn list (index, kind, label, vehicle-relative location; then the hangar's places, kind Hangar)"),
        [Weak](const TArray<FString>&) {
        ASCVehicle* V = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
        for (int32 I = 0; V && I < V->SpawnPoints.Num(); ++I)
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_SPAWN_LIST index=%d kind=%s pos=%s label=\"%s\""), I,
                   *V->SpawnPoints[I].Kind.ToString(), *V->SpawnPoints[I].Transform.GetLocation().ToCompactString(), *V->SpawnPoints[I].DisplayName);
        // The hangar's standing places (first person: those a capsule fits on), numbered after the ship's spawns; pos is
        // relative to the hangar, world= where it is.
        if (ASCFirstPersonCharacter* C = Weak.IsValid() ? Weak->GetFirstPerson() : nullptr; V && C && C->GetHangar())
        {
            C->InvalidateHangarSpots(); // checked now, where the ship and cargo stand
            const TArray<FSCSpawnPoint>& Spots = C->GetHangarSpots();
            for (int32 I = 0; I < Spots.Num(); ++I)
                UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_SPAWN_LIST index=%d kind=%s hangar=%d source=%s pos=%s world=%s label=\"%s\""),
                       V->SpawnPoints.Num() + I, *Spots[I].Kind.ToString(), I, *Spots[I].Source.ToString(), *Spots[I].Transform.GetLocation().ToCompactString(),
                       *C->GetHangar()->GetActorTransform().TransformPosition(Spots[I].Transform.GetLocation()).ToCompactString(), *Spots[I].DisplayName);
        }
        else if (const ASCVehicle* Env = Weak.IsValid() ? Weak->GetEnvironment() : nullptr)
            for (int32 I = 0; I < Env->Waypoints.Num(); ++I) // not in first person: the hangar's waypoints, unchecked
                UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_HANGAR_WAYPOINT index=%d source=%s pos=%s label=\"%s\""), I,
                       *Env->Waypoints[I].Source.ToString(), *Env->Waypoints[I].Transform.GetLocation().ToCompactString(), *Env->Waypoints[I].DisplayName);
        for (int32 I = 0; V && I < V->Doors.Num(); ++I)
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_DOOR_LIST index=%d fragment=%s open=%d label=\"%s\""), I,
                   *V->Doors[I].Fragment.ToString(), V->IsDoorOpen(I), *V->Doors[I].DisplayName);
    });
    Add(TEXT("sc.FP.Spawn"), TEXT("sc.FP.Spawn <index|kind[:n]|hangar:n>: enter first person if needed and teleport to a spawn or a hangar place"),
        [Weak](const TArray<FString>& Args) {
        USCViewerSubsystem* S = Weak.Get();
        ASCVehicle* V = S ? S->GetVehicle() : nullptr;
        if (!V || Args.IsEmpty()) return;
        if (!S->GetFirstPerson() && !S->SetCameraMode(ESCCameraMode::FirstPerson))
        {
            UE_LOG(LogSCViewerAutomation, Warning, TEXT("FP_CMD spawn ok=0 reason=first_person_refused"));
            return;
        }
        ASCFirstPersonCharacter* C = S->GetFirstPerson();
        int32 Index = INDEX_NONE, Hangar = INDEX_NONE;
        FString Kind = Args[0], Nth = TEXT("0");
        Args[0].Split(TEXT(":"), &Kind, &Nth);
        if (Args[0].IsNumeric())
        {
            // One numbering: the ship's spawns, then the hangar's places (as sc.FP.Spawns lists them).
            Index = FCString::Atoi(*Args[0]);
            if (Index >= V->SpawnPoints.Num()) { Hangar = Index - V->SpawnPoints.Num(); Index = INDEX_NONE; }
        }
        else if (Kind.Equals(FSCSpawnKind::Hangar.ToString(), ESearchCase::IgnoreCase))
            Hangar = FCString::Atoi(*Nth);
        else
        {
            TArray<int32> Matches;
            for (int32 I = 0; I < V->SpawnPoints.Num(); ++I)
                if (V->SpawnPoints[I].Kind.ToString().Equals(Kind, ESearchCase::IgnoreCase)) Matches.Add(I);
            if (Matches.IsValidIndex(FCString::Atoi(*Nth))) Index = Matches[FCString::Atoi(*Nth)];
        }
        const bool OK = Hangar != INDEX_NONE ? C->TeleportToHangar(Hangar) : C->TeleportToSpawn(Index);
        UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD spawn arg=%s index=%d hangar=%d ok=%d pos=%s"), *Args[0], Index, Hangar, OK,
               *C->GetVehicleRelativeLocation().ToCompactString());
    });
    Add(TEXT("sc.FP.Look"), TEXT("sc.FP.Look <yaw> <pitch>: absolute view relative to the vehicle (degrees)"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak); C && Args.Num() >= 2)
        {
            C->ClearViewHold(); // a held aim (sc.Lift.PanelAim) ends
            C->SetVehicleRelativeView(FCString::Atof(*Args[0]), FCString::Atof(*Args[1]));
        }
    });
    Add(TEXT("sc.FP.Move"), TEXT("sc.FP.Move <forward> <right> <seconds> [run 0|1] [up]: hold movement input (-1..1) for a duration"),
        [Weak](const TArray<FString>& Args) {
            if (auto* C = FirstPerson(Weak); C && Args.Num() >= 3)
                C->HoldMoveInput(FVector(FCString::Atof(*Args[0]), FCString::Atof(*Args[1]), Args.IsValidIndex(4) ? FCString::Atof(*Args[4]) : 0.f),
                                 FCString::Atof(*Args[2]), Flag(Args, 3, false));
        });
    Add(TEXT("sc.FP.Interact"), TEXT("sc.FP.Interact: E on the nearest interaction"), [Weak](const TArray<FString>&) {
        if (auto* C = FirstPerson(Weak))
        {
            const int32 Door = C->FocusedInteraction();
            const bool OK = C->Interact();
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD interact door=%d ok=%d open=%d label=\"%s\""), Door, OK,
                   C->Vehicle && C->Vehicle->IsDoorOpen(Door), Door == INDEX_NONE ? TEXT("") : *C->Vehicle->Doors[Door].DisplayName);
        }
    });
    // WP-I1-4: what the popout shows now (the wheel is sc.FP.Key MouseScrollDown / MouseScrollUp).
    Add(TEXT("sc.FP.Prompt"), TEXT("sc.FP.Prompt: log what E does now (the popout's actions, the selected one marked >)"), [Weak](const TArray<FString>&) {
        if (auto* C = FirstPerson(Weak))
        {
            C->UpdatePrompt();
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_PROMPT_NOW %s"), *C->GetPrompt().Describe());
        }
    });
    // WP-I1-4 verification: where the hover faces and the usables are (vehicle-relative cm), to aim at them (sc.FP.AimAt).
    Add(TEXT("sc.Panels.Hover"), TEXT("sc.Panels.Hover: list the panel faces with hover renders (PANEL_AIM) and the usables (USABLE)"),
        [Weak](const TArray<FString>&) {
            ASCVehicle* V = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
            if (!V) return;
            const FTransform Ship = V->GetActorTransform();
            for (int32 I = 0; I < V->PanelAims.Num(); ++I)
            {
                const FSCPanelAim& A = V->PanelAims[I];
                const FTransform T = A.Frame();
                const FVector Centre = Ship.InverseTransformPosition(T.TransformPosition(A.Geometry.PointAt(FVector2D(0.5, 0.5))));
                const FVector Normal = Ship.InverseTransformVectorNoScale(T.TransformVectorNoScale(A.Geometry.Normal));
                TArray<FString> Buttons;
                for (const FSCUiButton& B : A.ButtonsOf(V->ScreenFaces.IsValidIndex(A.Face) ? V->ScreenFaces[A.Face].Shown : FString()))
                {
                    FVector At = FVector::ZeroVector;
                    V->PanelButtonWorldPoint(I, B.Node, At);
                    At = Ship.InverseTransformPosition(At);
                    Buttons.Add(FString::Printf(TEXT("%s:%s@%.1f/%.1f/%.1f"), *B.Node, *B.Interaction.ToString(), At.X, At.Y, At.Z));
                }
                UE_LOG(LogSCViewerAutomation, Display, TEXT("PANEL_AIM index=%d face=%d centre=%s normal=%s reach_cm=%.0f fallback=%s hovered=%s buttons=%s"), I, A.Face,
                       *Centre.ToCompactString(), *Normal.ToCompactString(), A.Reach, A.Fallback.IsEmpty() ? TEXT("-") : *A.Fallback,
                       V->ScreenFaces.IsValidIndex(A.Face) && !V->ScreenFaces[A.Face].Hovered.IsEmpty() ? *V->ScreenFaces[A.Face].Hovered : TEXT("-"),
                       *FString::Join(Buttons, TEXT(",")));
            }
            for (const auto& [Anchor, U] : V->UsableTargets)
            {
                const USceneComponent* A = Anchor.Get();
                TArray<FString> Options; // per point: helper[located]=its options
                for (const FSCUsablePoint& Pt : U.Points)
                {
                    TArray<FString> Names;
                    for (const FSCPointInteraction& O : Pt.Options) Names.Add(O.DisplayName.IsEmpty() ? O.Name.ToString() : O.DisplayName);
                    Options.Add(FString::Printf(TEXT("%s%s=%s"), *Pt.Helper, Pt.bLocated ? TEXT("") : TEXT("(unlocated)"), *FString::Join(Names, TEXT("/"))));
                }
                // The centre of what it draws (the anchor is the entity's origin, often on the floor).
                FBox Bounds(ForceInit);
                TArray<USceneComponent*> Parts;
                if (A) A->GetChildrenComponents(true, Parts);
                for (const USceneComponent* P : Parts)
                    if (const auto* Prim = Cast<UPrimitiveComponent>(P); Prim && Prim->IsVisible()) Bounds += Prim->Bounds.GetBox();
                UE_LOG(LogSCViewerAutomation, Display, TEXT("USABLE entity=%s label=\"%s\" at=%s centre=%s options=%s"), *U.EntityId, *U.Label,
                       A ? *Ship.InverseTransformPosition(A->GetComponentLocation()).ToCompactString() : TEXT("-"),
                       Bounds.IsValid ? *Ship.InverseTransformPosition(Bounds.GetCenter()).ToCompactString() : TEXT("-"), *FString::Join(Options, TEXT(";")));
                for (const FSCUsableSlot& Slot : U.Slots)
                {
                    const FTransform Place = A ? (Slot.Anchor * A->GetComponentTransform()).GetRelativeTransform(Ship) : FTransform::Identity;
                    TArray<FString> Uses; // per use: interaction=its ways in/poses/ways out
                    for (const FSCUsableUse& Use : Slot.Uses)
                        Uses.Add(FString::Printf(TEXT("%s=%d/%d/%d"), *Use.Interaction.ToString(), Use.Enter.Num(), Use.Idle.Num(), Use.Exit.Num()));
                    UE_LOG(LogSCViewerAutomation, Display, TEXT("USABLE_PLACE entity=%s helper=%s located=%d at=%s yaw=%.1f uses=%s"), *U.EntityId, *Slot.Helper,
                           Slot.bLocated, *Place.GetLocation().ToCompactString(), Place.Rotator().Yaw, *FString::Join(Uses, TEXT(";")));
                }
            }
        });
    Add(TEXT("sc.FP.Door"), TEXT("sc.FP.Door <index>: toggle an interaction by index (sc.FP.Spawns lists them)"), [Weak](const TArray<FString>& Args) {
        ASCVehicle* V = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
        if (V && !Args.IsEmpty()) V->ToggleDoor(FCString::Atoi(*Args[0]));
    });
    Add(TEXT("sc.FP.Key"), TEXT("sc.FP.Key <key> 0|1: press/release a key of the first-person key table (e.g. W, LeftShift, D)"),
        [Weak](const TArray<FString>& Args) {
            if (auto* C = FirstPerson(Weak); C && !Args.IsEmpty())
                UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD key=%s down=%d handled=%d"), *Args[0], Flag(Args, 1, true),
                       C->HandleKey(FKey(FName(*Args[0])), Flag(Args, 1, true)));
        });
    Add(TEXT("sc.FP.Crouch"), TEXT("sc.FP.Crouch 0|1"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak)) C->SetCrouching(Flag(Args, 0, true));
    });
    Add(TEXT("sc.FP.Jump"), TEXT("sc.FP.Jump: one jump"), [Weak](const TArray<FString>&) {
        if (auto* C = FirstPerson(Weak)) C->Jump();
    });
    Add(TEXT("sc.FP.Torch"), TEXT("sc.FP.Torch 0|1"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak)) C->SetTorch(Flag(Args, 0, true));
    });
    Add(TEXT("sc.FP.TorchLight"), TEXT("sc.FP.TorchLight 1|0: the torch is the kit's game flashlight (1) or the viewer's fallback beam (0), for A/B"),
        [Weak](const TArray<FString>& Args) {
            if (auto* C = FirstPerson(Weak))
            {
                C->Body->ApplyTorchLight(Flag(Args, 0, true));
                UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD torch_light source=%s"), *C->GetTorchSource());
            }
        });
    Add(TEXT("sc.FP.Aim"), TEXT("sc.FP.Aim 0|1: hold / release aim down sights (the right mouse button)"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak))
        {
            const bool OK = C->HandleAction(ESCFirstPersonAction::Aim, Flag(Args, 0, true));
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD aim on=%d ok=%d %s"), Flag(Args, 0, true), OK, *C->Body->Describe());
        }
    });
    Add(TEXT("sc.FP.Fire"), TEXT("sc.FP.Fire 0|1: hold / release the trigger of the drawn weapon (the left mouse button)"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak))
        {
            const bool OK = C->HandleAction(ESCFirstPersonAction::Fire, Flag(Args, 0, true));
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD fire on=%d ok=%d shots=%d"), Flag(Args, 0, true), OK, C->Body->GetShots());
        }
    });
    Add(TEXT("sc.FP.Noclip"), TEXT("sc.FP.Noclip 0|1 (an exit inside geometry is refused)"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak))
        {
            const bool OK = C->SetNoclip(Flag(Args, 0, true));
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD noclip want=%d ok=%d"), Flag(Args, 0, true), OK);
        }
    });
    Add(TEXT("sc.FP.Menu"), TEXT("sc.FP.Menu 0|1: show the teleport menu"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak)) C->SetTeleportMenuOpen(Flag(Args, 0, true));
    });
    Add(TEXT("sc.FP.Tap"), TEXT("sc.FP.Tap <key name>: press and release a key of the first-person key table (Up, Down, Enter, T, ...) and log the menu"),
        [Weak](const TArray<FString>& Args) {
            auto* C = FirstPerson(Weak);
            if (!C || Args.IsEmpty()) return;
            const FKey Key{FName(*Args[0])};
            const bool bHandled = C->HandleKey(Key, true);
            C->HandleKey(Key, false);
            const TArray<FSCTeleportRow> Rows = C->TeleportRows();
            const int32 Sel = C->TeleportSelectionRow();
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_KEY key=%s handled=%d menu=%d selection=%d row=%s:%d"), *Key.ToString(), bHandled,
                   C->bTeleportMenuOpen, Sel, Rows.IsValidIndex(Sel) ? (Rows[Sel].Type == FSCTeleportRow::EType::Ship ? TEXT("ship") : Rows[Sel].Type ==
                   FSCTeleportRow::EType::Hangar ? TEXT("hangar") : TEXT("heading")) : TEXT("-"), Rows.IsValidIndex(Sel) ? Rows[Sel].Index : -1);
        });
    Add(TEXT("sc.FP.AimAt"), TEXT("sc.FP.AimAt <x> <y> <z>: keep the first-person view on a vehicle-relative point (cm; mouse look ends it)"),
        [Weak](const TArray<FString>& Args) {
            if (auto* C = FirstPerson(Weak); C && C->Vehicle && Args.Num() >= 3)
                C->HoldViewOn(C->Vehicle->GetRootComponent(), FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2])));
        });
    Add(TEXT("sc.FP.Teleport"), TEXT("sc.FP.Teleport <x> <y> <z>: vehicle-relative floor hint (cm)"), [Weak](const TArray<FString>& Args) {
        if (auto* C = FirstPerson(Weak); C && C->Vehicle && Args.Num() >= 3)
        {
            const FVector Local(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
            const bool OK = C->TeleportToFloor(C->Vehicle->GetActorTransform().TransformPosition(Local));
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD teleport ok=%d"), OK);
        }
    });
    Add(TEXT("sc.FP.Place"), TEXT("sc.FP.Place <x> <y> <z>: put the capsule centre at a vehicle-relative point without checks (noclip tests)"),
        [Weak](const TArray<FString>& Args) {
            if (auto* C = FirstPerson(Weak); C && C->Vehicle && Args.Num() >= 3)
                C->SetActorLocation(C->Vehicle->GetActorTransform().TransformPosition(
                    FVector(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]))), false, nullptr, ETeleportType::TeleportPhysics);
        });
    Add(TEXT("sc.FP.Embed"), TEXT("sc.FP.Embed [depth cm]: noclip, then put the capsule centre this far beyond the surface under the crosshair (noclip-exit test)"),
        [Weak](const TArray<FString>& Args) {
            auto* C = FirstPerson(Weak);
            if (!C) return;
            const FVector Eye = C->Camera->GetComponentLocation(), Dir = C->GetViewRotation().Vector();
            FHitResult Hit;
            FCollisionQueryParams Q(SCENE_QUERY_STAT(SCEmbed), true, C);
            if (!C->GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + Dir * 1000, ECC_Pawn, Q))
            {
                UE_LOG(LogSCViewerAutomation, Warning, TEXT("FP_CMD embed ok=0 reason=no_surface_within_10m"));
                return;
            }
            C->SetNoclip(true);
            const double Depth = Args.IsEmpty() ? C->GetProfile().CapsuleRadius : FCString::Atod(*Args[0]);
            C->SetActorLocation(Hit.ImpactPoint + Dir * Depth, false, nullptr, ETeleportType::TeleportPhysics);
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD embed ok=1 pos=%s"), *C->GetVehicleRelativeLocation().ToCompactString());
        });
    Add(TEXT("sc.FP.ShowCollision"), TEXT("sc.FP.ShowCollision 0|1: draw the game's own colliders the pawn walks on (WP-P3)"),
        [Weak](const TArray<FString>& Args) {
            auto* C = FirstPerson(Weak);
            if (!C) return;
            const bool bShow = Flag(Args, 0, true);
            int32 Count = 0;
            for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
                if (It->GetWorld() == C->GetWorld() && It->ComponentHasTag(TEXT("SCGameCollision")))
                {
                    It->SetVisibility(bShow);
                    It->SetHiddenInGame(!bShow);
                    ++Count;
                }
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD show_collision=%d components=%d"), bShow, Count);
        });
    Add(TEXT("sc.FP.Blocker"), TEXT("sc.FP.Blocker [cm]: sweep the pawn capsule ahead along the view yaw and log what blocks it"),
        [Weak](const TArray<FString>& Args) {
            auto* C = FirstPerson(Weak);
            if (!C) return;
            const double Reach = Args.IsEmpty() ? 100 : FCString::Atod(*Args[0]);
            const FVector From = C->GetActorLocation(), Ahead = FRotator(0, C->GetViewRotation().Yaw, 0).Vector();
            FHitResult Hit;
            FCollisionQueryParams Q(SCENE_QUERY_STAT(SCBlocker), true, C);
            Q.AddIgnoredComponents(C->GetCapsuleComponent()->GetMoveIgnoreComponents()); // as movement sees it (WP-P3 grid)
            const bool bHit = C->GetWorld()->SweepSingleByChannel(Hit, From, From + Ahead * Reach, FQuat::Identity, ECC_Pawn,
                C->GetCapsuleComponent()->GetCollisionShape(), Q);
            const UPrimitiveComponent* P = Hit.GetComponent();
            FString Tags;
            if (P) for (const FName& T : P->ComponentTags) Tags += T.ToString() + TEXT(" ");
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_BLOCKER hit=%d dist=%.1f component=%s parent=%s socket=%s tags=%s point=%s normal=%s"), bHit,
                bHit ? Hit.Distance : 0.0, P ? *P->GetName() : TEXT("-"), P && P->GetAttachParent() ? *P->GetAttachParent()->GetName() : TEXT("-"),
                P ? *P->GetAttachSocketName().ToString() : TEXT("-"), *Tags, *Hit.ImpactPoint.ToCompactString(), *Hit.ImpactNormal.ToCompactString());
        });
    Add(TEXT("sc.FP.Where"), TEXT("sc.FP.Where: log mode, vehicle-relative position and movement state"), [Weak](const TArray<FString>&) {
        if (Weak.IsValid()) UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_WHERE %s"), *Where(*Weak.Get()));
    });
    Add(TEXT("sc.FP.ShipOffset"), TEXT("sc.FP.ShipOffset <x> <y> <z>: shift the boarded ship by a world offset in cm"),
        [Weak](const TArray<FString>& Args) {
            if (auto* C = FirstPerson(Weak); C && C->Vehicle && Args.Num() == 3)
            {
                const FVector Offset(FCString::Atod(*Args[0]), FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
                if (!Offset.ContainsNaN()) C->Vehicle->AddActorWorldOffset(Offset);
            }
        });
    Add(TEXT("sc.FP.Pads"), TEXT("sc.FP.Pads [negative]: aim at every door panel from 80 cm in front (four sides); a pad passes when the view ray's ")
        TEXT("first hit is the pad itself and E then resolves to its door. negative: the same with each pad's collision off (must all fail)"),
        [Weak](const TArray<FString>& Args) {
            ASCVehicle* V = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
            if (!V) return;
            const bool bNegative = !Args.IsEmpty() && Args[0].Equals(TEXT("negative"), ESearchCase::IgnoreCase);
            const AActor* Ignore = Weak->GetFirstPerson();
            // hittable: the first visibility hit is a component under the pad's anchor; resolved: and FindInteraction
            // from that ray returns the pad's door; fallback_only: the door came back only from a ray that missed the
            // pad (FindInteraction's NearestDoor fallback or the door itself), which proves nothing about the pad.
            int32 Total = 0, Resolved = 0, Hittable = 0, NoDoor = 0, FallbackOnly = 0, Unmeasured = 0;
            for (const auto& [Panel, Rig] : V->DoorControls)
            {
                const USceneComponent* Anchor = Panel.Get();
                const int32 Expected = V->DoorForRig(Rig.Get());
                if (!Anchor) continue;
                ++Total;
                if (Expected == INDEX_NONE) { ++NoDoor; continue; }
                FBox Box(ForceInit);
                TArray<USceneComponent*> Parts;
                Anchor->GetChildrenComponents(true, Parts);
                // The full collision state, restored after the negative fixture (disabling collision turns a named profile
                // into Custom, which instancing compares).
                struct FSaved { UPrimitiveComponent* P; FName Profile; ECollisionEnabled::Type Mode; FCollisionResponseContainer Responses; };
                TArray<FSaved> Collision;
                for (USceneComponent* Part : Parts)
                    if (auto* P = Cast<UPrimitiveComponent>(Part); P && P->IsVisible())
                    {
                        Box += P->Bounds.GetBox();
                        Collision.Add({P, P->GetCollisionProfileName(), P->GetCollisionEnabled(), P->GetCollisionResponseToChannels()});
                    }
                if (!Box.IsValid) { ++Unmeasured; continue; }
                // Negative fixture: the pad cannot be hit, while its door stays where the old any-ray check found it.
                if (bNegative) for (const FSaved& S : Collision) S.P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                bool bHit = false, bOK = false, bFallback = false;
                FString FirstHit = TEXT("-");
                for (const FVector& D : {FVector::ForwardVector, FVector::BackwardVector, FVector::RightVector, FVector::LeftVector})
                {
                    const FVector Eye = Box.GetCenter() + D * (Box.GetExtent().GetMax() + 80);
                    FHitResult Hit;
                    FCollisionQueryParams Q(SCENE_QUERY_STAT(SCPads), true, Ignore);
                    bool bOwn = false;
                    if (V->GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye - D * 300, ECC_Visibility, Q))
                    {
                        for (const USceneComponent* C = Hit.GetComponent(); C && !bOwn; C = C->GetAttachParent()) bOwn = C == Anchor;
                        if (FirstHit == TEXT("-") || bOwn)
                        {
                            const auto* SM = Cast<UStaticMeshComponent>(Hit.GetComponent());
                            FirstHit = FString::Printf(TEXT("%s mesh=%s dist=%.1f"), *GetNameSafe(Hit.GetComponent()),
                                                       SM ? *GetNameSafe(SM->GetStaticMesh()) : TEXT("-"), Hit.Distance);
                        }
                    }
                    const bool bDoor = V->FindInteraction(Eye, -D, 300, Ignore) == Expected;
                    bHit |= bOwn;
                    bOK |= bOwn && bDoor;
                    bFallback |= !bOwn && bDoor;
                }
                if (bNegative)
                    for (const FSaved& S : Collision)
                    {
                        if (S.Profile != UCollisionProfile::CustomCollisionProfileName) { S.P->SetCollisionProfileName(S.Profile); continue; }
                        S.P->SetCollisionEnabled(S.Mode);
                        S.P->SetCollisionResponseToChannels(S.Responses);
                    }
                Hittable += bHit;
                Resolved += bOK;
                FallbackOnly += !bOK && bFallback;
                if (!bOK) UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_PAD_UNRESOLVED panel=%s door=\"%s\" hittable=%d fallback=%d first_hit=%s at=%s"),
                                 *Anchor->GetName(), *V->Doors[Expected].DisplayName, bHit, bFallback, *FirstHit, *Box.GetCenter().ToCompactString());
            }
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_PADS%s total=%d resolved=%d hittable=%d no_door=%d fallback_only=%d unmeasured=%d"),
                   bNegative ? TEXT("_NEGATIVE") : TEXT(""), Total, Resolved, Hittable, NoDoor, FallbackOnly, Unmeasured);
            // The fixture is meaningful only when the door still comes back through the fallback (it was in range): then the
            // old any-ray check would have passed those pads, and the strict check must not.
            if (bNegative)
                UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_PADS_NEGATIVE ok=%d (no pad passes without its collision; %d doors still in fallback range)"),
                       Resolved == 0 && Hittable == 0 && FallbackOnly > 0, FallbackOnly);
        });
    Add(TEXT("sc.FP.Probe"), TEXT("sc.FP.Probe [reach cm]: log what the view ray hits (component chain, rig, socket) and the focused interaction"),
        [Weak](const TArray<FString>& Args) {
            auto* C = FirstPerson(Weak);
            if (!C) return;
            const double Reach = Args.IsEmpty() ? 1000 : FCString::Atod(*Args[0]);
            const FVector Eye = C->Camera->GetComponentLocation();
            FHitResult Hit;
            FCollisionQueryParams Q(SCENE_QUERY_STAT(SCProbe), true, C);
            const bool bHit = C->GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + C->GetViewRotation().Vector() * Reach, ECC_Visibility, Q);
            FString Chain;
            for (const USceneComponent* P = bHit ? Hit.GetComponent() : nullptr; P; P = P->GetAttachParent())
            {
                const auto* Rig = Cast<USCRigComponent>(P);
                Chain += FString::Printf(TEXT(" > %s%s%s"), *P->GetName(), Rig ? *(TEXT("[rig ") + Rig->OwnerEntity + TEXT("]")) : TEXT(""),
                                         P->GetAttachSocketName().IsNone() ? TEXT("") : *(TEXT("@") + P->GetAttachSocketName().ToString()));
                if (Rig) break;
            }
            // WP-P5: the lift panel E would press (its entity and the wheel's pick), when one is focused.
            FString PanelId;
            FName Choice;
            const bool bPanel = C->FocusedPanel(PanelId, Choice);
            UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_PROBE hit=%d dist=%.0f point=%s focus=%d panel=%s choice=%s chain=%s"), bHit, Hit.Distance,
                   C->Vehicle ? *C->Vehicle->GetActorTransform().InverseTransformPosition(Hit.ImpactPoint).ToCompactString() : TEXT("-"),
                   C->FocusedInteraction(), bPanel ? *PanelId : TEXT("-"), bPanel ? *Choice.ToString() : TEXT("-"), *Chain);
        });
    Add(TEXT("sc.SpawnWhereLooking"), TEXT("sc.SpawnWhereLooking: orbit/fly camera ray -> first person on that surface"), [Weak](const TArray<FString>&) {
        if (Weak.IsValid()) UE_LOG(LogSCViewerAutomation, Display, TEXT("FP_CMD spawn_where_looking ok=%d"), Weak->SpawnWhereLooking());
    });
}

void FSCViewerAutomation::RegisterPlayerCommands()
{
    const FSCAutomationTarget Weak;
    auto Add = [](const TCHAR* Name, const TCHAR* Help, TFunction<void(const TArray<FString>&)> Body) { AddCommand(Name, Help, MoveTemp(Body)); };
    auto BodyOf = [](const FSCAutomationTarget& W) -> USCPlayerBodyComponent* {
        ASCFirstPersonCharacter* C = FirstPerson(W);
        if (C && !C->Body->HasBody()) UE_LOG(LogSCViewerAutomation, Warning, TEXT("PLAYER_CMD ignored: no player body (%s)"), *W->GetPlayerKitStatus());
        return C && C->Body->HasBody() ? C->Body.Get() : nullptr;
    };
    Add(TEXT("sc.Paint.Set"), TEXT("sc.Paint.Set <index|own>: put a paint on the vehicle (its Manifest.Paints index; own: its own)"),
        [Weak](const TArray<FString>& Args) {
            if (!Weak.IsValid() || Args.IsEmpty()) return;
            const bool OK = Weak->SetPaint(Args[0].Equals(TEXT("own"), ESearchCase::IgnoreCase) ? INDEX_NONE : FCString::Atoi(*Args[0]));
            UE_LOG(LogSCViewerAutomation, Display, TEXT("PAINT_CMD set arg=%s ok=%d"), *Args[0], OK);
        });
    Add(TEXT("sc.Paint.Color"), TEXT("sc.Paint.Color <channel> <#RRGGBB> | reset: a custom colour of the active paint (primary, secondary, tertiary, glass, decal_red, decal_green, decal_blue)"),
        [Weak](const TArray<FString>& Args) {
            ASCVehicle* V = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
            if (!V || Args.IsEmpty()) return;
            TMap<FString, FLinearColor> Overrides = V->GetPaintColorOverrides();
            FLinearColor C;
            if (Args[0].Equals(TEXT("reset"), ESearchCase::IgnoreCase)) Overrides.Reset();
            else if (Args.Num() >= 2 && ASCVehicle::PaintChannels().Contains(Args[0].ToLower()) && USCViewerSubsystem::FromHex(Args[1], C)) Overrides.Add(Args[0].ToLower(), C);
            else { UE_LOG(LogSCViewerAutomation, Warning, TEXT("PAINT_CMD color: <channel> <#RRGGBB> | reset")); return; }
            const bool OK = Weak->SetPaintColors(Overrides, true);
            UE_LOG(LogSCViewerAutomation, Display, TEXT("PAINT_CMD color ok=%d overrides=%d file=%s"), OK, Overrides.Num(), *USCViewerSubsystem::PaintColorsFile());
        });
    Add(TEXT("sc.Paint.Check"), TEXT("sc.Paint.Check: how many paint slots show a custom-colour instance now"), [Weak](const TArray<FString>&) {
        ASCVehicle* V = Weak.IsValid() ? Weak->GetVehicle() : nullptr;
        if (!V) return;
        int32 Custom = 0, Other = 0, Visible = 0;
        for (const FSCPaintSlot& E : V->PaintSlots)
            if (UMeshComponent* C = E.Component.Get())
            {
                const bool bCustom = V->CustomPaintMaterials.Contains(Cast<UMaterialInstanceDynamic>(C->GetMaterial(E.Slot)));
                (bCustom ? Custom : Other)++;
                Visible += bCustom && C->IsVisible() && C->IsRegistered();
            }
        UE_LOG(LogSCViewerAutomation, Display, TEXT("PAINT_CHECK custom=%d other=%d custom_visible=%d instances=%d"), Custom, Other, Visible, V->CustomPaintMaterials.Num());
    });
    Add(TEXT("sc.Player.Load"), TEXT("sc.Player.Load: start (or retry) the player-body export/import"), [Weak](const TArray<FString>&) {
        if (Weak.IsValid()) UE_LOG(LogSCViewerAutomation, Display, TEXT("PLAYER_CMD load ok=%d"), Weak->RequestPlayerKit());
    });
    Add(TEXT("sc.Player.Weapon"), TEXT("sc.Player.Weapon <slot 1..n|none>: draw the weapon on that key (its own slot or none holsters)"),
        [Weak, BodyOf](const TArray<FString>& Args) {
            USCPlayerBodyComponent* Body = BodyOf(Weak);
            if (!Body || Args.IsEmpty()) return;
            const int32 Slot = Args[0].IsNumeric() ? FCString::Atoi(*Args[0]) - 1 : INDEX_NONE;
            const bool OK = Body->RequestSlot(Slot);
            UE_LOG(LogSCViewerAutomation, Display, TEXT("PLAYER_CMD weapon arg=%s ok=%d %s"), *Args[0], OK, *Body->Describe());
        });
    Add(TEXT("sc.Player.View"), TEXT("sc.Player.View fp|tp [orbit yaw deg] [distance cm] [focus height cm] [focus ahead cm]: first / third person body view"),
        [Weak, BodyOf](const TArray<FString>& Args) {
            USCPlayerBodyComponent* Body = BodyOf(Weak);
            if (!Body || Args.IsEmpty()) return;
            Body->SetThirdPerson(Args[0].Equals(TEXT("tp"), ESearchCase::IgnoreCase), Args.IsValidIndex(1) ? FCString::Atof(*Args[1]) : 0.f,
                                 Args.IsValidIndex(2) ? FCString::Atof(*Args[2]) : -1.f,
                                 Args.IsValidIndex(3) ? FCString::Atof(*Args[3]) : 0.f,
                                 Args.IsValidIndex(4) ? FCString::Atof(*Args[4]) : 0.f);
        });
    Add(TEXT("sc.Player.Body"), TEXT("sc.Player.Body 0|1: detach (capsule only) / re-attach the player body (frame-time A/B)"),
        [Weak](const TArray<FString>& Args) {
            ASCFirstPersonCharacter* C = FirstPerson(Weak);
            if (!C) return;
            if (Flag(Args, 0, true)) Weak->AttachPlayerKit();
            else { C->Body->Detach(); C->BodyStatus = TEXT("Player body off"); }
            UE_LOG(LogSCViewerAutomation, Display, TEXT("PLAYER_CMD body attached=%d"), C->Body->HasBody());
        });
    Add(TEXT("sc.Player.State"), TEXT("sc.Player.State: log the body, weapon and animator state (PLAYER_STATE)"), [Weak](const TArray<FString>&) {
        ASCFirstPersonCharacter* C = FirstPerson(Weak);
        if (C) UE_LOG(LogSCViewerAutomation, Display, TEXT("PLAYER_STATE kit=\"%s\" walk=%.0f run=%.0f %s"), *Weak->GetPlayerKitStatus(),
                      C->GetProfile().WalkSpeed, C->GetProfile().RunSpeed, *C->Body->Describe());
    });
    Add(TEXT("sc.Player.Joints"), TEXT("sc.Player.Joints <bone...>: log live positions in vehicle coordinates (cm)"),
        [Weak](const TArray<FString>& Args) {
            const ASCFirstPersonCharacter* C = FirstPerson(Weak);
            const USCRigComponent* Leader = C ? C->Body->GetLeader() : nullptr;
            if (!Leader || !C->Vehicle) return;
            UE_LOG(LogSCViewerAutomation, Display, TEXT("%s"), *C->LadderStatus());
            const FTransform Frame = C->Vehicle->GetActorTransform();
            for (const FString& Name : Args)
                if (const FName Bone(*Name); Leader->DoesSocketExist(Bone))
                    UE_LOG(LogSCViewerAutomation, Display, TEXT("PLAYER_JOINT name=%s pos=%s"), *Name,
                        *Frame.InverseTransformPosition(Leader->GetSocketLocation(Bone)).ToCompactString());
        });
    Add(TEXT("sc.Player.Parts"), TEXT("sc.Player.Parts: log every primitive of the player kit (PLAYER_PART: visibility, bounds, leader, first-person type)"),
        [Weak, BodyOf](const TArray<FString>&) {
            USCPlayerBodyComponent* Body = BodyOf(Weak);
            AActor* Kit = Body ? Body->GetKit() : nullptr;
            if (!Kit) return;
            TArray<UPrimitiveComponent*> Parts;
            Kit->GetComponents<UPrimitiveComponent>(Parts);
            const FVector Origin = Body->GetOwner()->GetActorLocation();
            for (const UPrimitiveComponent* P : Parts)
            {
                const USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(P);
                const USkinnedMeshComponent* Leader = Skinned ? Skinned->LeaderPoseComponent.Get() : nullptr;
                UE_LOG(LogSCViewerAutomation, Display, TEXT("PLAYER_PART name=%s hidden=%d visible=%d rendered=%d owner_no_see=%d fp=%d leader=%s parent=%s socket=%s centre=%s extent=%s"),
                    *P->GetName(), P->bHiddenInGame, P->IsVisible(), P->WasRecentlyRendered(0.2f), P->bOwnerNoSee, int32(P->FirstPersonPrimitiveType),
                    Leader ? *Leader->GetName() : TEXT("-"), P->GetAttachParent() ? *P->GetAttachParent()->GetName() : TEXT("-"),
                    *P->GetAttachSocketName().ToString(), *(P->Bounds.Origin - Origin).ToCompactString(), *P->Bounds.BoxExtent.ToCompactString());
            }
        });
}

void FSCViewerAutomation::ApplyPlayerOptions(USCViewerSubsystem& S)
{
    if (bPlayerOptionsApplied || (PlayerWeapon.IsEmpty() && PlayerView.IsEmpty())) return;
    ASCFirstPersonCharacter* C = S.GetFirstPerson();
    if (!C || !C->Body->HasBody()) return;
    bPlayerOptionsApplied = true;
    if (!PlayerView.IsEmpty())
    {
        TArray<FString> V;
        PlayerView.ParseIntoArray(V, TEXT(","));
        C->Body->SetThirdPerson(V[0].Equals(TEXT("tp"), ESearchCase::IgnoreCase), V.IsValidIndex(1) ? FCString::Atof(*V[1]) : 0.f,
                                V.IsValidIndex(2) ? FCString::Atof(*V[2]) : -1.f);
    }
    if (!PlayerWeapon.IsEmpty())
        UE_LOG(LogSCViewerAutomation, Display, TEXT("PLAYER_CMD weapon arg=%s ok=%d (command line)"), *PlayerWeapon,
               C->Body->RequestSlot(PlayerWeapon.IsNumeric() ? FCString::Atoi(*PlayerWeapon) - 1 : INDEX_NONE));
}

void FSCViewerAutomation::LogFrameSamples()
{
    auto Stats = [](TArray<float> V) {
        if (V.IsEmpty()) return FString(TEXT("n/a"));
        V.Sort();
        double Sum = 0;
        for (float X : V) Sum += X;
        return FString::Printf(TEXT("mean=%.2f p50=%.2f p95=%.2f"), Sum / V.Num(), V[V.Num() / 2], V[FMath::Min(V.Num() - 1, V.Num() * 95 / 100)]);
    };
    UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT_FRAMETIME tag=%s frames=%d frame_ms[%s] game_ms[%s] render_ms[%s] rhi_ms[%s] gpu_ms[%s]"),
           *SampleTag, FrameMs.Num(), *Stats(FrameMs), *Stats(GameMs), *Stats(RenderMs), *Stats(RhiMs), *Stats(GpuMs));
}

void FSCViewerAutomation::RunStep(USCViewerSubsystem& S, const FStep& Step)
{
    TArray<FString> Words;
    Step.Command.ParseIntoArrayWS(Words);
    if (Words.IsEmpty()) return;
    const double Now = FPlatformTime::Seconds();
    if (Words[0] == TEXT("shot") || Words[0] == TEXT("snap"))
    {
        // shot: hold still for an external screenshot (capture_route.sh), clearing any timed input first.
        // snap: the same marker without touching input (moving shots with sc.FP.Key held).
        if (ASCFirstPersonCharacter* C = S.GetFirstPerson(); C && Words[0] == TEXT("shot")) C->HoldMoveInput(FVector::ZeroVector, 0, false);
        UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT_SHOT tag=%s %s"), Words.IsValidIndex(1) ? *Words[1] : TEXT("shot"), *Where(S));
        // -SCShotDir=<dir>: also capture the frame in-engine as <dir>/<tag>.png (the game viewport without UI), for
        // hosts without capture_route.sh's external window grab (Win64).
        FString ShotDir;
        if (FParse::Value(FCommandLine::Get(), TEXT("SCShotDir="), ShotDir))
            FScreenshotRequest::RequestScreenshot(FPaths::Combine(ShotDir, (Words.IsValidIndex(1) ? Words[1] : FString(TEXT("shot"))) + TEXT(".png")),
                                                  /*bInShowUI=*/false, /*bAddFilenameSuffix=*/false);
        if (ASCFirstPersonCharacter* C = S.GetFirstPerson(); C && FParse::Param(FCommandLine::Get(), TEXT("SCLightProbe")))
        {
            // -SCLightProbe: which lights reach the player and the surface under the crosshair (verification only).
            FHitResult Hit;
            const FVector Eye = C->Camera->GetComponentLocation();
            FCollisionQueryParams Q(SCENE_QUERY_STAT(SCLightProbeView), true, C);
            // Receiver channels: the player's light side (WP-U3b §12), and the channels of the component that was hit.
            auto Bits = [](const FLightingChannels& L) { return uint8(L.bChannel0 | (L.bChannel1 << 1) | (L.bChannel2 << 2)); };
            struct FPoint { const TCHAR* Name; FVector At; uint8 Channels; };
            TArray<FPoint> Points{{TEXT("player"), C->GetActorLocation(), uint8(C->Vehicle && C->Vehicle->IsInsideLightArea(C->GetActorLocation()) ? 2 : 1)}};
            if (C->GetWorld()->LineTraceSingleByChannel(Hit, Eye, Eye + C->GetViewRotation().Vector() * 3000, ECC_Visibility, Q) && Hit.GetComponent())
                Points.Add({TEXT("view"), Hit.ImpactPoint + Hit.ImpactNormal * 3, Bits(Hit.GetComponent()->LightingChannels)});
            for (const FPoint& Point : Points)
                for (const FString& Line : FSCLights::Probe(C->GetWorld(), Point.At, C, 10, Point.Channels))
                    UE_LOG(LogSCViewerAutomation, Display, TEXT("LIGHT_PROBE tag=%s at=%s %s"), Words.IsValidIndex(1) ? *Words[1] : TEXT("shot"), Point.Name, *Line);
        }
        StepAt = Now + (Words.IsValidIndex(2) ? FCString::Atod(*Words[2]) : 3.0);
        return;
    }
    if (Words[0] == TEXT("waitkit"))
    {
        // Hold the route until the player body is attached (or the kit failed), at most <seconds>.
        S.RequestPlayerKit();
        WaitKitUntil = Now + (Words.IsValidIndex(1) ? FCString::Atod(*Words[1]) : 600.0);
        StepAt = Now;
        return;
    }
    if (Words[0] == TEXT("waitpt"))
    {
        // Hold the route until the path tracer has accumulated its full sample count, at most <seconds>.
        if (!PtProbe) PtProbe = FSceneViewExtensions::NewExtension<FSCPathTracerProbe>();
        if (!FSCPipelinesFirst::IsInForce())
            UE_LOG(LogSCViewerAutomation, Warning, TEXT("SCRIPT_WAITPT r.RayTracing.NonBlockingPipelineCreation was set at the console: materials that are still being compiled are drawn black, and those samples count"));
        PtProbe->Watch(ViewportOf(S));
        PtProbe->Samples = -1;
        PtFramesBefore = PtProbe->Frames;
        WaitPtStart = Now;
        WaitPtUntil = Now + (Words.IsValidIndex(1) ? FCString::Atod(*Words[1]) : 600.0);
        StepAt = Now;
        return;
    }
    if (Words[0] == TEXT("frametime"))
    {
        SampleTag = Words.IsValidIndex(2) ? Words[2] : TEXT("sample");
        FrameMs.Reset(); GameMs.Reset(); RenderMs.Reset(); RhiMs.Reset(); GpuMs.Reset();
        SampleUntil = StepAt = Now + (Words.IsValidIndex(1) ? FCString::Atod(*Words[1]) : 5.0);
        return;
    }
    UWorld* World = S.GetGameInstance() ? S.GetGameInstance()->GetWorld() : nullptr;
    if (APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr)
        PC->ConsoleCommand(Step.Command);
    else if (GEngine)
        GEngine->Exec(World, *Step.Command);
}

void FSCViewerAutomation::CancelUnstartedScript()
{
    if (Script.IsEmpty() || StepIndex != INDEX_NONE) return;
    // A ship still queued (-SCLoad, -SCPlayerDemo) or loading may yet come: the route waits for it.
    if (!Queue.IsEmpty() || bWaiting) return;
    UE_LOG(LogSCViewerAutomation, Error, TEXT("SCRIPT_CANCELLED its ship is not coming (the -SCLoad queue or the scene's owner ended without one)"));
    EndScript(); // it does not run against a ship loaded later
}

void FSCViewerAutomation::EndScript()
{
    Script.Reset();
    PipelinesFirst.Reset();
}

void FSCViewerAutomation::TickScript(USCViewerSubsystem& S)
{
    if (Script.IsEmpty()) return;
    const double Now = FPlatformTime::Seconds();
    if (SampleUntil > 0)
    {
        FrameMs.Add(FApp::GetDeltaTime() * 1000);
        GameMs.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
        RenderMs.Add(FPlatformTime::ToMilliseconds(GRenderThreadTime));
        RhiMs.Add(FPlatformTime::ToMilliseconds(GRHIThreadTime));
        GpuMs.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
        if (Now < SampleUntil) return;
        SampleUntil = 0;
        LogFrameSamples();
    }
    if (StepIndex == INDEX_NONE)
    {
        // Start once a load finished (folder harness or archive), after the -SCCamera switch.
        if (!S.GetVehicle() || S.IsBusy() || S.IsAppearing() || bWaiting || !Queue.IsEmpty() || (!Camera.IsEmpty() && !bCameraApplied)) return;
        StepIndex = 0;
        StepAt = Now + Script[0].Delay;
        UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT_START steps=%d %s"), Script.Num(), *Where(S));
    }
    const double NextDelay = Script.IsValidIndex(StepIndex) ? Script[StepIndex].Delay : 0; // none after the last step, which can be a wait
    if (WaitKitUntil > 0)
    {
        ASCFirstPersonCharacter* C = S.GetFirstPerson();
        const bool bDone = (C && C->Body->HasBody()) || S.GetPlayerKitState() == USCViewerSubsystem::EPlayerKitState::Failed || Now > WaitKitUntil;
        if (!bDone) return;
        WaitKitUntil = 0;
        UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT_WAITKIT attached=%d status=\"%s\""), C && C->Body->HasBody(), *S.GetPlayerKitStatus());
        StepAt = FMath::Max(StepAt, Now + NextDelay);
    }
    if (WaitPtUntil > 0)
    {
        const bool bOtherViewport = PtProbe && PtProbe->Watch(ViewportOf(S));
        const int64 Samples = PtProbe ? PtProbe->Samples.load() : -1, Target = PtProbe ? PtProbe->Target.load() : 1;
        // A ship or hangar still on its way (sc.Load leaves the old one in the picture until it is there; one more beside it,
        // sc.Vehicle.Spawn, is hidden until it is placed; both are drawn some frames after they are there): the wait starts over.
        if (PtProbe && (bOtherViewport || S.IsBusy() || S.IsSpawningVehicles() || S.IsAppearing())) PtFramesBefore = PtProbe->Frames;
        // A count says nothing of whose image it is: the frames that were on their way when the wait began (or started over) can
        // still finish the previous one. What changed the view or the scene has restarted the count within one or two more; after
        // ten, a full count is this image's, also one that was finished before and never restarted.
        const bool bThisImage = PtProbe && PtProbe->Frames.load() - PtFramesBefore > 10;
        if (!(bThisImage && Samples >= Target) && Now <= WaitPtUntil) return;
        UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT_WAITPT samples=%lld target=%lld seconds=%.1f%s"), Samples, Target, Now - WaitPtStart,
               Now > WaitPtUntil ? TEXT(" timeout") : TEXT(""));
        WaitPtUntil = 0;
        StepAt = FMath::Max(StepAt, Now + NextDelay);
    }
    auto Done = [this, &S] {
        UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT_DONE steps=%d %s"), Script.Num(), *Where(S));
        EndScript();
    };
    if (StepIndex >= Script.Num()) return Done(); // what the last step waited for has come
    // A timed move finishes before the next step's delay starts counting.
    if (ASCFirstPersonCharacter* C = S.GetFirstPerson(); C && C->IsHoldingMove())
    {
        StepAt = FMath::Max(StepAt, Now + NextDelay);
        return;
    }
    if (Now < StepAt) return;
    const FStep Step = Script[StepIndex];
    RunStep(S, Step);
    UE_LOG(LogSCViewerAutomation, Display, TEXT("SCRIPT step=%d cmd=\"%s\" %s"), StepIndex + 1, *Step.Command, *Where(S));
    ++StepIndex;
    if (StepIndex < Script.Num())
        StepAt = FMath::Max(StepAt, Now) + Script[StepIndex].Delay;
    else if (SampleUntil <= 0 && WaitKitUntil <= 0 && WaitPtUntil <= 0)
        Done();
}

void FSCViewerAutomation::Tick()
{
    USCViewerSubsystem* S = Owner.Get();
    if (!S) return;
    TickScript(*S);
    ApplyPlayerOptions(*S);
    if (S->IsBusy() || S->HasPendingLoadPicture()) return;
    // -SCCamera once a vehicle is in the scene: after the queue's load, or one brought another way (a game scenario, a
    // menu, the folder harness) when the queue has none; a camera that cannot take yet (first person before the
    // vehicle's collision) is asked again.
    auto ApplyCamera = [this, S] {
        const ESCCameraMode Mode = Camera.Equals(TEXT("fly"), ESearchCase::IgnoreCase) ? ESCCameraMode::Fly
                                   : Camera.Equals(TEXT("first"), ESearchCase::IgnoreCase) ? ESCCameraMode::FirstPerson : ESCCameraMode::Orbit;
        bCameraApplied = S->SetCameraMode(Mode);
        if (!bCameraApplied) return;
        TArray<FString> V;
        ASCViewerPawn* Pawn = S->GetViewerPawn();
        if (Pawn && S->GetVehicle() && FlyView.ParseIntoArray(V, TEXT(",")) == 5)
        {
            const FVector Centre = S->GetVehicle()->GetComponentsBoundingBox(true).GetCenter();
            Pawn->SetView(Centre + FVector(FCString::Atod(*V[0]), FCString::Atod(*V[1]), FCString::Atod(*V[2])),
                          FRotator(FCString::Atof(*V[3]), FCString::Atof(*V[4]), 0));
        }
    };
    const bool bLoaded = bWaiting; // the queue's load just finished
    if (bWaiting)
    {
        bWaiting = false;
        bAllSucceeded &= S->GetLoadPhase() == ESCLoadPhase::Succeeded;
        NextAt = FPlatformTime::Seconds() + Hold;
    }
    if (!bCameraApplied && !Camera.IsEmpty() && S->GetVehicle() && (bLoaded || Queue.IsEmpty())) ApplyCamera();
    // A cooked ship loads without the archive.
    const bool bCookedNext = !Queue.IsEmpty() && !USCViewerSubsystem::CookedShipLevel(Queue[0].TrimStartAndEnd()).IsEmpty();
    // No archive reader in this build (a packaged game): an unprepared ship cannot load; it is skipped and the queue goes on
    // (the prepared ones load).
    if (!S->GetClient() && !Queue.IsEmpty() && !bCookedNext)
    {
        UE_LOG(LogSCViewerAutomation, Error, TEXT("AUTOMATION skipped %s: this build has no archive reader and the ship is not prepared"),
               *Queue[0].TrimStartAndEnd());
        Queue.RemoveAt(0);
        bAllSucceeded = false;
        // A -SCQuitAfterLoad run has failed: it ends now, with status 1 (forced: a graceful request exits 0, and a route's
        // own quit must not end it first).
        if (bQuit) FPlatformMisc::RequestExitWithStatus(true, 1);
        return;
    }
    if (S->GetArchiveState() == ESCArchiveState::Failed && !Queue.IsEmpty() && !bCookedNext)
    {
        UE_LOG(LogSCViewerAutomation, Error, TEXT("AUTOMATION archive failed: %s"), *S->GetArchiveError());
        Queue.Empty();
        bAllSucceeded = false;
        if (bQuit) FPlatformMisc::RequestExitWithStatus(true, 1); // forced: a graceful request exits 0 from GuardedMain
        bQuit = bQueued = false;
        return;
    }
    // Only a remaining unprepared ship waits for the archive: a finished queue completes without one (failed, or no reader).
    const bool bAwaitArchive = !Queue.IsEmpty() && S->GetArchiveState() != ESCArchiveState::Ready && !bCookedNext;
    if (bAwaitArchive || FPlatformTime::Seconds() < NextAt) return;
    if (Queue.IsEmpty())
    {
        if (bQueued)
        {
            bQueued = false;
            UE_LOG(LogSCViewerAutomation, Display, TEXT("AUTOMATION_DONE all_succeeded=%d"), bAllSucceeded);
            // Without an archive reader a ship that did not load never will (with one, a retry or a later load may still
            // bring it, as before): the route does not wait for it.
            if (!bAllSucceeded && !S->GetVehicle() && !S->CanReadArchive()) CancelUnstartedScript();
            // A failure is forced: a graceful request exits 0 from GuardedMain whatever the status.
            if (bQuit) FPlatformMisc::RequestExitWithStatus(!bAllSucceeded, bAllSucceeded ? 0 : 1);
        }
        return;
    }
    const FString Entity = Queue[0].TrimStartAndEnd();
    Queue.RemoveAt(0);
    bWaiting = S->LoadEntity(Entity, nullptr);
    bAllSucceeded &= bWaiting;
}
