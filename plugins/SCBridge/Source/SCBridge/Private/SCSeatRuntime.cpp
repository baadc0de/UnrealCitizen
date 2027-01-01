// The cockpit route uses the exact access port, interaction helper, socket and Mannequin states in the ship package.
#include "SCSeatRuntime.h"
#include "Cargo/SCCargoRecords.h"
#include "SCFirstPersonCharacter.h"
#include "SCInteractionPrompt.h"
#include "SCPlayerBody.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCSeat, Log, All);

namespace
{
const FName SeatState(TEXT("SeatState"));
const FName Enter(TEXT("Enter")), Retract(TEXT("Retract")), Select(TEXT("Select")), Idle(TEXT("Idle"));
const FName Deselect(TEXT("Deselect")), Deploy(TEXT("Deploy")), Exit(TEXT("Exit"));

// DataCore SeatSkipStates applies separately to the entry and exit sequences.
bool SkipsDeploy(FName State)
{
    return State == TEXT("SkipDeploy") || State == TEXT("SkipBoth");
}

bool SkipsRetract(FName State)
{
    return State == TEXT("SkipRetract") || State == TEXT("SkipBoth");
}

bool KnownSkipState(FName State)
{
    return State.IsNone() || SkipsDeploy(State) || SkipsRetract(State);
}

bool DescendsFrom(const USceneComponent* Component, const USceneComponent* Ancestor)
{
    for (; Component; Component = Component->GetAttachParent()) if (Component == Ancestor) return true;
    return false;
}
}

bool FSCSeatRuntime::FRoute::IsValid() const
{
    return Access.IsValid() && SeatAnchor.IsValid() && (bStaticSocket ? SocketAnchor.IsValid() : SocketRig.IsValid()) &&
        (!bAnimateSeat || SeatRig.IsValid()) &&
        (!bAnimateDash || DashRig.IsValid());
}

FTransform FSCSeatRuntime::FRoute::Socket() const
{
    FTransform World = bStaticSocket ? StaticSocket * SocketAnchor->GetComponentTransform()
        : SocketRig->GetSocketTransform(Definition.Attachment);
    World.SetScale3D(FVector::OneVector);
    return World;
}

void FSCSeatRuntime::Setup(ASCVehicle& Vehicle)
{
    Host = &Vehicle;
    Routes.Reset();
    // What the vehicle offers and why an entrance makes no route (SEAT_ROUTES): the seat records are the manifest's.
    int32 Accesses = 0, Entrances = 0, Seats = 0, Unsupported = 0, NoSeat = 0;
    for (const FSCSceneInstance& I : Vehicle.Manifest.Children) Seats += I.Seat.IsSet();
    for (const FSCSceneInstance& Access : Vehicle.Manifest.Children)
    {
        Accesses += !Access.SeatEntrances.IsEmpty();
        Entrances += Access.SeatEntrances.Num();
        if (Access.SeatEntrances.IsEmpty()) continue;
        USceneComponent* Anchor = Vehicle.PortAnchors.FindRef(SCCargoRecords::PortKey(Access.PortPath));
        if (!Anchor)
        {
            UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE owner=%ls reason=missing_access_anchor", *Access.EntityName);
            continue;
        }
        for (const FSCSeatEntrance& Entrance : Access.SeatEntrances)
        {
            if (Entrance.bUnsupportedSequence || Entrance.Enter.Interaction.IsNone() || Entrance.Exit.Interaction.IsNone())
            {
                ++Unsupported;
                continue;
            }
            if (!KnownSkipState(Entrance.Enter.SkipState) || !KnownSkipState(Entrance.Exit.SkipState))
            {
                UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE route=%ls reason=skip_state enter=%ls exit=%ls",
                    *Entrance.Name, *Entrance.Enter.SkipState.ToString(), *Entrance.Exit.SkipState.ToString());
                ++Unsupported;
                continue;
            }
            const FString Key = SCCargoRecords::PortKey(Entrance.SeatPortPath);
            const FSCSceneInstance* Child = Vehicle.Manifest.Children.FindByPredicate([&](const FSCSceneInstance& I) {
                return I.Seat.IsSet() && I.PortPath == Entrance.SeatPortPath;
            });
            USceneComponent* SeatAnchor = Vehicle.PortAnchors.FindRef(Key);
            USCRigComponent* Rig = Vehicle.PortRigs.FindRef(Key).Get();
            NoSeat += !Child || !SeatAnchor;
            if (!Child || !SeatAnchor) continue;
            const FName SocketName = Child->Seat->Attachment;
            const FName SocketType = Child->Seat->AttachmentType.IsNone() ? FName(TEXT("Seat")) : Child->Seat->AttachmentType;
            auto MatchesSocket = [&](const FSCSeatTransition& Step) {
                return (Step.Attachment.IsNone() || Step.Attachment == SocketName) &&
                    (Step.AttachmentType.IsNone() || Step.AttachmentType == SocketType);
            };
            if (SocketName.IsNone() || (SocketType != TEXT("Host") && SocketType != TEXT("Seat")) ||
                !MatchesSocket(Entrance.Enter) || !MatchesSocket(Entrance.Exit))
            {
                UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE route=%ls reason=unsupported_attachment", *Entrance.Name);
                continue;
            }

            FRoute Route;
            Route.Access = Anchor;
            Route.SeatAnchor = SeatAnchor;
            Route.SeatRig = Rig;
            const FSCInstanceHelpers* SeatHelpers = Child->Id.IsEmpty() ? Vehicle.AttachmentHelpers.Find(SeatAnchor)
                : Vehicle.InstanceHelpers.Find(Child->Id);
            Route.SeatFeet.Bind(*Child, SeatAnchor, Rig, SeatHelpers);
            // StarCitizen.exe 4.10.201.48085 sub_146031b50 resolves Host on the seat's owner.
            USceneComponent* SocketAnchor = SeatAnchor;
            USCRigComponent* SocketRig = Rig;
            FString SocketItemId = Child->Id;
            if (SocketType == TEXT("Host"))
            {
                TArray<FString> OwnerPort = Entrance.SeatPortPath;
                OwnerPort.Pop();
                if (OwnerPort.IsEmpty())
                {
                    SocketAnchor = Vehicle.RootItemAnchor;
                    SocketRig = nullptr;
                    if (SocketAnchor)
                        if (const auto* RootRig = Vehicle.Rigs.FindByPredicate([&](const USCRigComponent* R) {
                            return R && R->GetAttachParent() == SocketAnchor;
                        })) SocketRig = *RootRig;
                    SocketItemId = Vehicle.Manifest.Root.Id;
                }
                else
                {
                    const FString OwnerKey = SCCargoRecords::PortKey(OwnerPort);
                    SocketAnchor = Vehicle.PortAnchors.FindRef(OwnerKey);
                    SocketRig = Vehicle.PortRigs.FindRef(OwnerKey).Get();
                    const auto* Owner = Vehicle.Manifest.Children.FindByPredicate([&](const FSCSceneInstance& I) { return I.PortPath == OwnerPort; });
                    SocketItemId = Owner ? Owner->Id : FString();
                }
            }
            Route.SocketRig = SocketRig;
            Route.SocketAnchor = SocketAnchor;
            if (!SocketRig || !SocketRig->DoesSocketExist(SocketName))
            {
                const FSCInstanceHelpers* Helpers = SocketItemId.IsEmpty() ? Vehicle.AttachmentHelpers.Find(SocketAnchor)
                    : Vehicle.InstanceHelpers.Find(SocketItemId);
                const FTransform* Socket = Helpers ? Helpers->Frames.Find(SocketName.ToString()) : nullptr;
                if (!SocketAnchor || !Socket)
                {
                    UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE route=%ls reason=missing_socket type=%ls socket=%ls",
                        *Entrance.Name, *SocketType.ToString(), *SocketName.ToString());
                    continue;
                }
                Route.StaticSocket = *Socket;
                Route.bStaticSocket = true;
            }
            Route.Definition = Child->Seat.GetValue();
            Route.PoseId = SCGrants::SeatPoseId(Vehicle, int32(Child - Vehicle.Manifest.Children.GetData()));
            Route.Entrance = Entrance;
            if (!Entrance.DashboardPort.IsEmpty()) Route.Definition.DashboardPort = Entrance.DashboardPort;
            if (!Route.Definition.DashboardPort.IsEmpty())
            {
                TArray<FString> DashPath = Entrance.SeatPortPath;
                DashPath.Last() = Route.Definition.DashboardPort;
                const FString DashKey = SCCargoRecords::PortKey(DashPath);
                Route.DashRig = Vehicle.PortRigs.FindRef(DashKey);
                if (const FSCSceneInstance* Dash = Vehicle.Manifest.Children.FindByPredicate([&](const FSCSceneInstance& I) {
                        return SCCargoRecords::PortKey(I.PortPath) == DashKey;
                    }))
                {
                    USceneComponent* DashAnchor = Vehicle.PortAnchors.FindRef(DashKey);
                    const FSCInstanceHelpers* DashHelpers = Dash->Id.IsEmpty() ? Vehicle.AttachmentHelpers.Find(DashAnchor)
                        : Vehicle.InstanceHelpers.Find(Dash->Id);
                    Route.DashFeet.Bind(*Dash, DashAnchor, Route.DashRig.Get(), DashHelpers);
                }
            }
            auto HasSeatAnimation = [&](const USCRigComponent* Target) {
                if (!Target || !Vehicle.ClipCatalog) return false;
                return Vehicle.ClipCatalog->Clips.ContainsByPredicate([&](const FSCImportedClip& Clip) {
                    return Clip.Owner.Equals(Target->OwnerEntity, ESearchCase::IgnoreCase) &&
                        Clip.BindingFor(Target) &&
                        Clip.Fragments.ContainsByPredicate([](const FSCClipFragment& Fragment) {
                            return Fragment.Fragment == SeatState;
                        });
                });
            };
            Route.bAnimateSeat = HasSeatAnimation(Rig);
            Route.bAnimateDash = HasSeatAnimation(Route.DashRig.Get());
            for (const FSCSeatGateway& Gateway : Entrance.Gateways)
            {
                const int32 Door = Vehicle.Doors.IndexOfByPredicate([&](const FSCDoorInteraction& Candidate) {
                    return Candidate.Fragment == Gateway.Fragment && Candidate.OpenTag == Gateway.OpenTag &&
                        Candidate.CloseTag == Gateway.CloseTag && Candidate.Rig;
                });
                if (Door == INDEX_NONE)
                {
                    UE_LOGF(LogSCSeat, Warning, "SEAT_GATEWAY_UNAVAILABLE route=%ls fragment=%ls",
                        *Entrance.Name, *Gateway.Fragment.ToString());
                    break;
                }
                Route.GatewayDoors.Add(Door);
            }
            if (Route.GatewayDoors.Num() != Entrance.Gateways.Num()) continue;
            if (!Route.IsValid() || Route.Definition.Role == ESCSeatRole::Unknown)
            {
                UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE route=%ls reason=missing_rig_or_role", *Entrance.Name);
                continue;
            }
            if (!RouteActions(Route.Definition, Entrance, Route.Actions))
            {
                UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE route=%ls reason=missing_actions transition=%ls control=%ls",
                    *Entrance.Name, *Route.Definition.TransitionTemplate, *Route.Definition.ControlTemplate);
                continue;
            }
            bool bHasPoint = false;
            for (const FSCInteractionPoint& Point : Access.InteractionPoints)
            {
                const auto* Press = Point.Interactions.FindByPredicate([&](const FSCPointInteraction& I) { return I.Name == Entrance.Enter.Interaction; });
                if (!Press || !Point.bHasHelperTransform || Point.Radius <= 0) continue;
                bHasPoint = true;
                Route.Point = Point;
                Route.Press = *Press;
                const FSCInstanceHelpers* Helpers = Access.Id.IsEmpty() ? Vehicle.AttachmentHelpers.Find(Anchor)
                    : Vehicle.InstanceHelpers.Find(Access.Id);
                const FTransform* Resolved = Helpers ? Helpers->Frames.Find(Point.HelperName) : nullptr;
                if (!Resolved)
                {
                    UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE route=%ls reason=missing_helper helper=%ls", *Entrance.Name, *Point.HelperName);
                    continue;
                }
                Route.PointFrame = *Resolved;
                const FName Skip = Entrance.Enter.SkipState;
                if ((SkipsDeploy(Skip) && SkipsRetract(Skip)) || PlayRigs(Route, Vehicle, SkipsDeploy(Skip) ? Deploy : Retract, true))
                {
                    const FVector Local = Vehicle.GetActorTransform().InverseTransformPosition(
                        (Route.PointFrame * Anchor->GetComponentTransform()).GetLocation());
                    UE_LOGF(LogSCSeat, Display, "SEAT_POINT route=%ls port=%ls relative=%ls label=\"%ls\"",
                        *Entrance.Name, *Key, *Local.ToCompactString(), *Route.Press.DisplayName);
                    Route.SeatId = SCGrants::SeatId(SCGrants::ShipId(Vehicle), Key); // WP-N5b: by its port path on the ship
                    Routes.Add(MoveTemp(Route));
                }
                break;
            }
            if (!bHasPoint)
                UE_LOGF(LogSCSeat, Warning, "SEAT_ROUTE_UNAVAILABLE route=%ls reason=missing_interaction_point interaction=%ls",
                    *Entrance.Name, *Entrance.Enter.Interaction.ToString());
        }
    }
    UE_LOGF(LogSCSeat, Display, "SEAT_ROUTES ready=%d seats=%d accesses=%d entrances=%d unsupported=%d no_seat_or_anchor=%d", Routes.Num(), Seats,
           Accesses, Entrances, Unsupported, NoSeat);
    // WP-N5b: the seat catalog of this ship (the driver role is the pilot's: its grant carries flight control).
    // Review r4 #6: a ship of the identity ledger (registered, or its registration pending or its teardown under way) keys
    // its seats under its handle (the registration's rows): it publishes no legacy seat mapping.
    if (Vehicle.RegisteredHandle() || Vehicle.GrantGate != ESCGrantGate::Open)
    {
        UE_LOGF(LogSCSeat, Display, "SEAT_CATALOG strict: no legacy seat mapping published (the seats are the handle's rows, handle=%llu)", (unsigned long long)Vehicle.RegisteredHandle());
        return;
    }
    TArray<FSCGrantSeat> Catalog;
    const uint64 Ship = SCGrants::ShipId(Vehicle);
    for (const FRoute& R : Routes)
        if (!Catalog.ContainsByPredicate([&](const FSCGrantSeat& S) { return S.Seat == R.SeatId; }))
            Catalog.Add({R.SeatId, Ship, R.Definition.Role == ESCSeatRole::Driver});
    SCGrants::For(&Vehicle).RegisterSeats(Catalog);
}

FSCGrantKey FSCSeatRuntime::KeyOf(const FRoute& Route) const
{
    if (const ASCVehicle* V = Host.Get(); V && V->RegisteredHandle()) // review r10 #5: the current session's registration only
        if (const uint32* Local = V->RegisteredSeatLocal(Route.PoseId.ToLower()))
            return {ESCGrantKind::ShipSeat, (V->RegisteredHandle() << 24) | uint64(*Local)};
    return {ESCGrantKind::Seat, Route.SeatId};
}

bool FSCSeatRuntime::RouteActions(const FSCSeatDefinition& Seat, const FSCSeatEntrance& Entrance, TMap<FName, FSCSeatAction>& Out)
{
    Out.Reset();
    if (!KnownSkipState(Entrance.Enter.SkipState) || !KnownSkipState(Entrance.Exit.SkipState)) return false;
    const bool bTemplateFree = Seat.bAnimationBasedTransition && Seat.TransitionTemplate.IsEmpty() && Seat.ControlTemplate.IsEmpty();
    const bool bDeploy = !SkipsDeploy(Entrance.Exit.SkipState);
    const bool bRetract = !SkipsRetract(Entrance.Enter.SkipState) || bDeploy; // also used to undo a blocked exit's Deploy
    for (const FSCSeatAction& Action : Seat.Actions)
    {
        if ((Action.State == Deploy && !bDeploy) || (Action.State == Retract && !bRetract)) continue;
        const FString* Path = Action.State == Enter ? &Entrance.Enter.FragmentTags : Action.State == Exit ? &Entrance.Exit.FragmentTags : nullptr;
        if (Path)
        {
            TArray<FString> Tags;
            Path->ParseIntoArray(Tags, TEXT("+"), true);
            if (Action.QueryTags.Num() != Tags.Num() + (bTemplateFree ? 1 : 2) ||
                Tags.ContainsByPredicate([&](const FString& Tag) { return !Action.QueryTags.Contains(FName(*Tag)); }))
                continue;
        }
        const bool bMayBeEmpty = Action.State == Select || Action.State == Deselect ||
            (bTemplateFree && (Action.State == Deploy || Action.State == Retract));
        if (Action.PlaysNothing() ? !bMayBeEmpty : !FMath::IsFinite(Action.Speed) || Action.Speed <= 0.f) continue;
        const FSCSeatAction* Have = Out.Find(Action.State);
        if (!Have || (Have->PlaysNothing() && !Action.PlaysNothing())) Out.Add(Action.State, Action);
    }
    // A template-free seat can author just Enter, Idle and Exit. Deploy and Retract still move its rig.
    if (bTemplateFree)
        for (const FName State : {Select, Deselect, Deploy, Retract})
            if ((State != Deploy || bDeploy) && (State != Retract || bRetract) &&
                !Seat.Actions.ContainsByPredicate([&](const FSCSeatAction& Action) { return Action.State == State; }))
                Out.FindOrAdd(State).State = State;
    for (const FName State : {Enter, Select, Deselect, Exit})
        if (!Out.Contains(State)) return false;
    if ((bDeploy && !Out.Contains(Deploy)) || (bRetract && !Out.Contains(Retract))) return false;
    return Out.Contains(Idle) || (Seat.bLookOnlyIdle && !Out.FindChecked(Select).PlaysNothing());
}

TArray<uint64> FSCSeatRuntime::SeatIds() const
{
    TArray<uint64> Out;
    for (const FRoute& R : Routes) Out.Add(R.SeatId);
    return Out;
}

uint64 FSCSeatRuntime::FocusedSeat(const ASCFirstPersonCharacter& Character) const
{
    // Review r4 #15: the key a claim of it uses (ShipSeat under the handle for a registered ship), not the legacy id.
    const int32 Index = Focus(Character);
    return Routes.IsValidIndex(Index) ? KeyOf(Routes[Index]).Id : 0;
}

void FSCSeatRuntime::RequestSeat(ASCFirstPersonCharacter& Character)
{
    Phase = EPhase::Claim;
    SeatGrant = MakeShared<FPendingGrant>();
    ++GrantInfo.Claims;
    const TWeakPtr<FPendingGrant> Weak = SeatGrant;
    const FRoute& Route = Routes[Active];
    const FSCGrantKey Key = KeyOf(Route);
    SeatGrant->Key = Key;
    UE_LOGF(LogSCSeat, Display, "SEAT_CLAIM route=%ls %ls=%016llx pilot=%d", *Route.Entrance.Name, SCGrants::KindName(Key.Kind), (unsigned long long)Key.Id,
           Route.Definition.Role == ESCSeatRole::Driver);
    // The ship's arbiter: its world's, or the immediate one for a local ship (no persistent identity); the denying one while
    // its placement is not registered yet or is being torn down (review r4 #4, #5).
    ISCArbiter& Arbiter = SCGrants::ForNew(Host.Get());
    SeatShip = Host;
    // The cleanup handle outlives the vehicle and the character: whatever goes first, a grant this runtime no longer wants
    // goes back through the arbiter that made it, which keeps its fence until the release's terminal.
    Cleanup = Arbiter.Releaser();
    const FSCGrantReleaser Release = Cleanup;
    Arbiter.Claim(Key,
        [Weak, Key, Release](const FSCGrantOutcome& O) {
            if (const TSharedPtr<FPendingGrant> G = Weak.Pin())
            {
                G->bDone = true;
                G->bGranted = O.bGranted;
                G->Outcome = O;
            }
            else if (O.bGranted && Release)
                Release(Key, {}); // abandoned while in flight (the entry stopped, the vehicle or the character went)
        },
        [Weak] {
            if (const TSharedPtr<FPendingGrant> G = Weak.Pin()) G->bLost = true;
        });
    ConsumeClaim(Character); // the immediate arbiter has decided already: entry starts in this call, as before
}

bool FSCSeatRuntime::ConsumeClaim(ASCFirstPersonCharacter& Character)
{
    if (Phase != EPhase::Claim || !SeatGrant || !SeatGrant->bDone) return false;
    const FRoute& Route = Routes[Active];
    const FSCGrantOutcome& O = SeatGrant->Outcome;
    const FSCGrantKey Key = SeatGrant->Key;
    if (!O.IsDecided())
    {
        // I4: nobody decided: no denial, and no holder is known.
        ++GrantInfo.Refusals;
        GrantInfo.Denied = O.UndecidedReason();
        UE_LOGF(LogSCSeat, Display, "SEAT_REFUSED route=%ls %ls=%016llx: %ls (unknown=%d admission=%u local=%d)", *Route.Entrance.Name,
               SCGrants::KindName(Key.Kind), (unsigned long long)Key.Id, *GrantInfo.Denied, O.bUnknown, O.AdmissionCode, O.bRefusedLocally);
        Stop(Character); // (with the claim's key: whatever this actor still holds of the seat goes back)
        return true;
    }
    if (!SeatGrant->bGranted)
    {
        ++GrantInfo.Denials;
        GrantInfo.Denied = FString::Printf(TEXT("%s %016llx held (holder %llu)"), SCGrants::KindName(Key.Kind), (unsigned long long)Key.Id, (unsigned long long)O.Holder);
        UE_LOGF(LogSCSeat, Display, "SEAT_DENIED route=%ls %ls=%016llx holder=%llu epoch=%llu tick=%llu", *Route.Entrance.Name, SCGrants::KindName(Key.Kind),
               (unsigned long long)Key.Id, (unsigned long long)O.Holder, (unsigned long long)O.Epoch, (unsigned long long)O.Tick);
        Stop(Character);
        return true;
    }
    // Membership, seated mode and the new pose epoch were installed together at the grant's tick; the character takes
    // its movement from CMC in this frame (Begin).
    GrantInfo.bHeld = true;
    GrantInfo.Seat = Key.Id;
    GrantInfo.SeatKind = Key.Kind;
    GrantInfo.bPilot = Route.Definition.Role == ESCSeatRole::Driver;
    GrantInfo.PoseEpoch = O.PoseEpoch;
    GrantInfo.FlightShip = O.FlightShip;
    GrantInfo.FlightEpoch = O.FlightEpoch;
    GrantInfo.Tick = O.Tick;
    GrantInfo.Denied.Reset();
    if (!O.bImmediate)
        UE_LOGF(LogSCSeat, Display, "SEAT_GRANTED route=%ls seat=%016llx epoch=%llu tick=%llu pose_epoch=%llu flight_ship=%016llx flight_epoch=%llu",
               *Route.Entrance.Name, (unsigned long long)GrantInfo.Seat, (unsigned long long)O.Epoch, (unsigned long long)O.Tick,
               (unsigned long long)O.PoseEpoch, (unsigned long long)O.FlightShip, (unsigned long long)O.FlightEpoch);
    Begin(Character);
    return true;
}

void FSCSeatRuntime::ReleaseOnTeardown()
{
    // Teardown (the vehicle or the character going, the session closed): released (or a claim in flight abandoned)
    // through the cleanup handle, whose arbiter keeps the fence through the terminal; nobody waits for it.
    const FSCGrantKey Seat = GrantInfo.bHeld ? FSCGrantKey{GrantInfo.SeatKind, GrantInfo.Seat}
        : Phase == EPhase::Claim && SeatGrant ? SeatGrant->Key : FSCGrantKey{ESCGrantKind::Seat, 0};
    if (Seat.Id && Cleanup)
    {
        if (!GrantInfo.bHeld && SeatGrant && !SeatGrant->bDone) ++GrantInfo.Abandoned;
        Cleanup(Seat, {});
    }
    GrantInfo.bHeld = false;
    SeatGrant.Reset();
}

void FSCSeatRuntime::SubmitRelease()
{
    // The held seat goes back through the cleanup handle: the arbiter that granted it, with its fence (the cached grant,
    // else the registrar's when it still shows this actor holding it; never a success for "nothing held").
    const FSCGrantKey Key{GrantInfo.SeatKind, GrantInfo.Seat};
    SeatGrant = MakeShared<FPendingGrant>();
    ReleaseSubmittedAt = FPlatformTime::Seconds();
    NextBaselineCheck = 0;
    if (!Cleanup)
    {
        SeatGrant->bDone = true;
        SeatGrant->Outcome.bUnknown = true;
        return;
    }
    const TWeakPtr<FPendingGrant> Weak = SeatGrant;
    ReleaseRequest = Cleanup(Key, [Weak, Key](const FSCGrantOutcome& O) {
        if (!O.bImmediate)
            UE_LOGF(LogSCSeat, Display, "SEAT_RELEASED seat=%016llx granted=%d seated=%d unknown=%d epoch=%llu tick=%llu pose_epoch=%llu",
                   (unsigned long long)Key.Id, O.bGranted, O.bSeated, O.bUnknown, (unsigned long long)O.Epoch, (unsigned long long)O.Tick,
                   (unsigned long long)O.PoseEpoch);
        if (const TSharedPtr<FPendingGrant> G = Weak.Pin())
        {
            G->bDone = true;
            G->bGranted = O.bGranted;
            G->Outcome = O;
        }
    });
}

bool FSCSeatRuntime::AdoptWalkingBaseline()
{
    ISCArbiter& Arbiter = SCGrants::For(SeatShip.Get());
    FSCGrantView View;
    if (!SeatShip.IsValid() || !Arbiter.IsShared() || !Arbiter.Read({GrantInfo.SeatKind, GrantInfo.Seat}, View) || !View.bPoseKnown ||
        View.Holder == Arbiter.Actor() || View.bSeated)
        return false;
    UE_LOGF(LogSCSeat, Warning, "SEAT_RELEASE_BASELINE seat=%016llx holder=%llu pose_epoch=%llu: walking (the release itself was not decided)",
           (unsigned long long)GrantInfo.Seat, (unsigned long long)View.Holder, (unsigned long long)View.PoseEpoch);
    ++GrantInfo.ReleaseBaselines;
    // The old release is retired: never sent if it is still queued, and its callback never runs if it is decided late,
    // so it can never act on a later claim of this seat (the arbiter never retries a refused release either).
    if (ReleaseRequest) Arbiter.Abandon(ReleaseRequest);
    ReleaseRequest = 0;
    SeatGrant.Reset();
    GrantInfo.bHeld = false;
    GrantInfo.PoseEpoch = View.PoseEpoch;
    return true;
}

FSCSeatRuntime::EReleased FSCSeatRuntime::ResolveRelease()
{
    if (!SeatGrant)
    {
        // A retry waits its turn, then goes through the arbiter again.
        if (FPlatformTime::Seconds() < RetryAt) return EReleased::Waiting;
        SubmitRelease();
    }
    if (!SeatGrant->bDone)
    {
        // A release that stays undecided (a stalled queue or session) is reconciled against the registrar: one successful
        // read showing the seat no longer this actor's and the actor walking is a walking baseline. Anything else waits.
        const double Now = FPlatformTime::Seconds();
        if (Now - ReleaseSubmittedAt < 2.0 || Now < NextBaselineCheck) return EReleased::Waiting;
        NextBaselineCheck = Now + 0.5;
        return AdoptWalkingBaseline() ? EReleased::Walking : EReleased::Waiting;
    }
    const FSCGrantOutcome O = SeatGrant->Outcome;
    SeatGrant.Reset();
    // No decision will come (the session closed): the teardown path.
    if (O.bUnknown)
    {
        UE_LOGF(LogSCSeat, Warning, "SEAT_RELEASE_UNKNOWN seat=%016llx: standing up (teardown)", (unsigned long long)GrantInfo.Seat);
        GrantInfo.bHeld = false;
        return EReleased::Teardown;
    }
    // I4: rejected before admission, or refused here: its pose is no word of the registrar's. A read of it decides, or the
    // release goes again below.
    if (!O.IsDecided())
    {
        ReleaseRequest = 0;
        if (AdoptWalkingBaseline()) return EReleased::Walking;
    }
    // A confirmed release, or a refused one whose authoritative pose is already walking (the lease had gone: expiry
    // installs walking): walking resumes on that baseline.
    else if (O.bGranted || !O.bSeated)
    {
        GrantInfo.bHeld = false;
        GrantInfo.PoseEpoch = O.PoseEpoch;
        return EReleased::Walking;
    }
    // Still seated under the registrar (a release under an outdated fence, or none decided): the seated pose is kept and the release goes
    // again through the arbiter, which releases under the registrar's fence while this actor holds the seat. The lease
    // runs out at worst, and expiry is a walking baseline.
    ++GrantInfo.ReleaseRetries;
    RetryAt = FPlatformTime::Seconds() + 0.5;
    UE_LOGF(LogSCSeat, Warning, "SEAT_RELEASE_DENIED seat=%016llx still seated pose_epoch=%llu retries=%d: releasing again",
           (unsigned long long)GrantInfo.Seat, (unsigned long long)O.PoseEpoch, GrantInfo.ReleaseRetries);
    return EReleased::Waiting;
}

FSCSeatRuntime::FAccessOptions FSCSeatRuntime::FocusOptions(const ASCFirstPersonCharacter& Character) const
{
    FAccessOptions Options;
    if (!Host.IsValid() || Character.Vehicle != Host.Get() || !Host->bCollisionReady ||
        !Character.Body->HasBody() || Character.bNoclip || Character.bIsCrouched ||
        !Character.GetCharacterMovement()->IsMovingOnGround() || !Character.GetWorld())
        return Options;
    const FVector Eye = Character.InteractionOrigin();
    const FVector View = Character.GetViewRotation().Vector();
    int32 Best = INDEX_NONE;
    double BestAngle = -1, BestDistance = 0;
    for (int32 Index = 0; Index < Routes.Num(); ++Index)
    {
        const FRoute& Route = Routes[Index];
        if (!Route.IsValid() || !CanUse(Route, Character)) continue;
        const FTransform Point = Route.PointFrame * Route.Access->GetComponentTransform();
        const FVector Offset = Point.GetLocation() - Eye;
        const double Distance = Offset.Size();
        if (Distance > 100. * Route.Point.Radius) continue;
        const FVector Direction = Offset.GetSafeNormal();
        const double Aim = Distance > UE_KINDA_SMALL_NUMBER ? FVector::DotProduct(View, Direction) : 1.;
        const auto Passes = [](double Cosine, const TOptional<float>& Limit) {
            return !Limit.IsSet() || Limit.GetValue() >= 180.f || Cosine >= FMath::Cos(FMath::DegreesToRadians(Limit.GetValue() / 2.));
        };
        // The local Cry +Y of this helper maps to its UE +Z before the asset's wrapper is applied.
        if (!Passes(Aim, Route.Point.ViewAngleLimit) ||
            !Passes(FVector::DotProduct(Point.GetUnitAxis(EAxis::Z), -Direction), Route.Point.AngleRange)) continue;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(SCSeatPoint), true, &Character);
        Params.AddIgnoredActor(Character.Body->GetKit());
        FHitResult Hit;
        if (Character.GetWorld()->LineTraceSingleByChannel(Hit, Eye, Point.GetLocation(), ECC_Visibility, Params) &&
            !DescendsFrom(Hit.GetComponent(), Route.Access.Get()) && !DescendsFrom(Hit.GetComponent(), Route.SeatAnchor.Get()) &&
            // The rig, or a mesh on its joints. A fighter's canopy and ladder are parts of the hull's rig, and its point lies
            // in the hull (the Gladius's by the ladder, 6 cm under the skin).
            !Route.GatewayDoors.ContainsByPredicate([&](int32 Index) {
                return Host->Doors.IsValidIndex(Index) && DescendsFrom(Hit.GetComponent(), Host->Doors[Index].Rig.Get());
            }))
            continue;
        Options.Add(Index);
        if (Best == INDEX_NONE || Aim > BestAngle || (FMath::IsNearlyEqual(Aim, BestAngle) && Distance < BestDistance))
        {
            Best = Index;
            BestAngle = Aim;
            BestDistance = Distance;
        }
    }
    if (Best != INDEX_NONE) KeepPointOptions(Best, Options);
    return Options;
}

void FSCSeatRuntime::KeepPointOptions(int32 Best, FAccessOptions& Options) const
{
    const FRoute& Focus = Routes[Best];
    Options.RemoveAll([&](int32 Index) {
        const FRoute& Candidate = Routes[Index];
        return Candidate.Access != Focus.Access || Candidate.Point.Index != Focus.Point.Index;
    });
    if (Options.Num() < 2) return;
    auto Order = [&](int32 Index) {
        return Focus.Point.Interactions.IndexOfByPredicate([&](const FSCPointInteraction& I) { return I.Name == Routes[Index].Press.Name; });
    };
    Options.StableSort([&](int32 A, int32 B) { return Order(A) < Order(B); });
}

FString FSCSeatRuntime::AccessPromptKey(const FAccessOptions& Options)
{
    FString Key(TEXT("seat"));
    for (int32 Index : Options) Key += FString::Printf(TEXT(":%d"), Index);
    return Key;
}

int32 FSCSeatRuntime::Focus(const ASCFirstPersonCharacter& Character) const
{
    const FAccessOptions Options = FocusOptions(Character);
    if (Options.IsEmpty()) return INDEX_NONE;
    const FSCInteractionPrompt& Prompt = Character.GetPrompt();
    const int32 Selected = Prompt.Key == AccessPromptKey(Options) ? Prompt.Selected : 0;
    return Options.IsValidIndex(Selected) ? Options[Selected] : INDEX_NONE;
}

bool FSCSeatRuntime::BuildAccessPrompt(const ASCFirstPersonCharacter& Character, FSCInteractionPrompt& Out) const
{
    const FAccessOptions Options = FocusOptions(Character);
    if (Options.IsEmpty()) return false;
    Out.Key = AccessPromptKey(Options);
    for (int32 Index : Options)
    {
        const FRoute& Route = Routes[Index];
        FString Label = Route.Press.DisplayName.IsEmpty() ? Route.Press.Name.ToString() : Route.Press.DisplayName;
        // E still asks the arbiter for a taken seat, like an access with just one route.
        FSCGrantView Grant;
        const bool bTaken = SCGrants::For(Host.Get()).Read(KeyOf(Route), Grant) && Grant.Holder && !Grant.bMine;
        if (bTaken) Label += TEXT(" (Seat occupied)");
        Out.Options.Add({MoveTemp(Label), !bTaken});
    }
    return true;
}

FString FSCSeatRuntime::Prompt() const
{
    if (Phase == EPhase::Seated) return TEXT("E: Exit seat");
    if (Phase == EPhase::LoadClips) return TEXT("Loading seat animations…");
    if (Phase == EPhase::Claim) return TEXT("Requesting seat…");
    return FString();
}

ESCSeatRole FSCSeatRuntime::OccupiedRole() const
{
    return Phase == EPhase::Seated && Host.IsValid() && Routes.IsValidIndex(Active) && Routes[Active].IsValid()
        ? Routes[Active].Definition.Role : ESCSeatRole::Unknown;
}

bool FSCSeatRuntime::OwnsMovement() const
{
    return Phase != EPhase::Walk && Phase != EPhase::LoadClips && Phase != EPhase::Holster && Phase != EPhase::Claim;
}

bool FSCSeatRuntime::Interact(ASCFirstPersonCharacter& Character)
{
    if (Phase == EPhase::Seated)
    {
        StartAction(EPhase::Deselect, Deselect);
        return true;
    }
    if (Phase != EPhase::Walk) return true;
    Active = Focus(Character);
    if (Active == INDEX_NONE) return false;
    if (RequestClips(Character)) return true;
    UE_LOGF(LogSCSeat, Warning, "SEAT_CLIPS archive unavailable");
    Active = INDEX_NONE;
    return false;
}

bool FSCSeatRuntime::RequestClips(ASCFirstPersonCharacter& Character)
{
    TArray<FString> Names;
    for (const auto& [State, Action] : Routes[Active].Actions)
        if (!Action.PlaysNothing()) Names.AddUnique(Action.Animation.ToString());
    if (!Request.Start(*Character.Body, USCViewerSubsystem::Get(&Character), MoveTemp(Names), TEXT("SCSeatClipsPackage="))) return false;
    PlayerKit = Character.Body->GetKit();
    Phase = EPhase::LoadClips;
    return true;
}

void FSCSeatRuntime::Begin(ASCFirstPersonCharacter& Character)
{
    const FSCPlayerAnimator& Animator = Character.Body->GetAnimator();
    const FRoute& Route = Routes[Active];
    const FSCPlayerClip& EnterClip = *Clips.FindChecked(Route.Actions.FindChecked(Enter).Animation);
    const FSCPlayerClip& ExitClip = *Clips.FindChecked(Route.Actions.FindChecked(Exit).Animation);
    if (Animator.ActionRootDelta(EnterClip, EnterClip.Duration).Equals(FTransform::Identity) ||
        Animator.ActionRootDelta(ExitClip, ExitClip.Duration).Equals(FTransform::Identity))
    {
        UE_LOGF(LogSCSeat, Warning, "SEAT_CLIPS missing entry or exit root motion");
        Stop(Character);
        return;
    }
    Feet.Begin(Route.Entrance.Name, Route.SeatFeet, Route.DashFeet);
    Character.ClearViewHold();
    Character.ClearInput();
    Character.SetBase(static_cast<FMovementBaseInterfaceData*>(nullptr));
    Character.GetCharacterMovement()->StopMovementImmediately();
    Character.GetCharacterMovement()->DisableMovement();
    SavedCollision = Character.GetCapsuleComponent()->GetCollisionEnabled();
    Character.GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    StartInShip = Character.GetActorTransform().GetRelativeTransform(Host->GetActorTransform());
    BodyInActor = Character.Body->BodyFrame().GetRelativeTransform(Character.GetActorTransform());
    BodyInActor.SetScale3D(FVector::OneVector);
    Character.Body->SetAiming(false);
    Character.Body->SetTrigger(false);
    bSavedControllerYaw = Character.bUseControllerRotationYaw;
    Character.bUseControllerRotationYaw = false;
    RelativeView = (Character.GetActorQuat().Inverse() * Character.GetViewRotation().Quaternion()).Rotator();
    if (Route.GatewayDoors.IsEmpty() && SkipsDeploy(Route.Entrance.Enter.SkipState))
    {
        StartAction(EPhase::Enter, Enter);
        return;
    }
    StartGateways(EPhase::OpenForEnter);
    if (!SkipsDeploy(Route.Entrance.Enter.SkipState) && !PlayRigs(Route, *Host, Deploy)) Stop(Character);
}

void FSCSeatRuntime::ApplyFeet(const ASCFirstPersonCharacter& Character, USCRigComponent& Body,
    const FSCPoseRig& Definition, const FVector& Forward, float DeltaSeconds)
{
    if (Feet.IsEmpty() || !Routes.IsValidIndex(Active)) return;
    const bool bPlant = Phase == EPhase::Select || Phase == EPhase::Seated;
    const FRoute& Route = Routes[Active];
    const float AuthoredBlend = Route.Actions.FindChecked(bPlant ? Select : Deselect).BlendIn;
    // A seat with an instantaneous IK record and action still needs a short visual crossfade.
    constexpr float MinimumVisualBlend = 0.15f;
    using A = ESCFirstPersonAction;
    auto Axis = [&](A Positive, A Negative) { return double(Character.Held.Contains(Positive)) - double(Character.Held.Contains(Negative)); };
    const FVector Input = HasFootControls() && !Character.bMenuOpen && !Character.bTeleportMenuOpen
        ? FVector(Axis(A::Forward, A::Back), Axis(A::Right, A::Left), Axis(A::Up, A::Down)) : FVector::ZeroVector;
    Feet.Apply(Body, Definition, Forward, Input, bPlant, AuthoredBlend > 0.f ? AuthoredBlend : MinimumVisualBlend, DeltaSeconds);
}

void FSCSeatRuntime::StartAction(EPhase NewPhase, FName State)
{
    Phase = NewPhase;
    ActionState = State;
    ActionClock = 0.f;
    UE_LOGF(LogSCSeat, Display, "SEAT_STATE name=\"%ls\" state=%ls action=%ls",
        *Routes[Active].Entrance.Name, *(NewPhase == EPhase::Seated ? Idle : State).ToString(),
        *Routes[Active].Actions.FindChecked(State).Animation.ToString());
}

bool FSCSeatRuntime::PlayRigs(const FRoute& Route, ASCVehicle& Vehicle, FName Tag, bool bHold)
{
    const auto Start = bHold ? ESCFragmentStart::HoldLast : ESCFragmentStart::Begin;
    auto Play = [&](USCRigComponent* Rig, bool bAnimate) {
        if (bAnimate) return Vehicle.PlayFragmentAt(SeatState, Tag, Rig, 1.f, Start);
        if (Vehicle.HasSoundOnlyFragmentAt(SeatState, Tag, Rig)) Vehicle.PlayFragmentAt(SeatState, Tag, Rig, 1.f, Start);
        return true;
    };
    const bool bSeat = Play(Route.SeatRig.Get(), Route.bAnimateSeat);
    const bool bDash = Play(Route.DashRig.Get(), Route.bAnimateDash);
    UE_LOGF(LogSCSeat, Display, "SEAT_RIG route=%ls state=%ls seat=%d dashboard=%d hold=%d",
        *Route.Entrance.Name, *Tag.ToString(), bSeat, bDash, bHold);
    return bSeat && bDash;
}

bool FSCSeatRuntime::CanUse(const FRoute& Route, const ASCFirstPersonCharacter& Character) const
{
    if (!Host.IsValid()) return false;
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&Character);
    const bool bSpace = Viewer && Viewer->IsSpace(), bIdle = Host->GetVelocity().IsNearlyZero();
    return ConditionsHold(Route.Entrance.Conditions, bIdle, bSpace) &&
        !Route.Entrance.Gateways.ContainsByPredicate([&](const FSCSeatGateway& Gate) { return !ConditionsHold(Gate.Conditions, bIdle, bSpace); });
}

bool FSCSeatRuntime::ConditionsHold(const TMap<FName, FName>& Conditions, bool bIdle, bool bSpace)
{
    for (const auto& [Key, Expected] : Conditions)
    {
        TOptional<bool> Actual;
        if (Key == TEXT("idle")) Actual = bIdle;
        if (Key == TEXT("zero_g")) Actual = bSpace;
        if (Key == TEXT("landed")) Actual = bIdle && !bSpace;
        if (Key == TEXT("in_quantum") || Key == TEXT("docked")) Actual = false;
        if (!Actual.IsSet() || Expected != (Actual.GetValue() ? TEXT("True") : TEXT("False"))) return false;
    }
    return true;
}

void FSCSeatRuntime::StartGateways(EPhase NewPhase)
{
    Phase = NewPhase;
    ActionClock = 0.f;
    GatewayIssued.Init(false, Routes[Active].GatewayDoors.Num());
    // A new array: an outcome of an earlier phase's order cannot land in this one.
    GatewayErrors = MakeShared<TArray<FString>>();
    GatewayErrors->SetNum(Routes[Active].GatewayDoors.Num());
    if (NewPhase != EPhase::OpenForEnter && NewPhase != EPhase::OpenForExit) return; // a close follows the opens before it
    GatewayOpens = MakeShared<TArray<FGatewayOpen>>();
    GatewayOpens->SetNum(Routes[Active].GatewayDoors.Num());
}

bool FSCSeatRuntime::UpdateGateways(ASCFirstPersonCharacter& Character, const FRoute& Route, bool bEnter, bool bOpen)
{
    bool bReady = true;
    for (int32 Index = 0; Index < Route.GatewayDoors.Num(); ++Index)
    {
        const FSCSeatGateway& Gate = Route.Entrance.Gateways[Index];
        if (!bOpen && (bEnter ? Gate.bKeepOpenOnEnter : Gate.bKeepOpenOnExit)) continue;
        const int32 Door = Route.GatewayDoors[Index];
        const float Delay = bOpen ? (bEnter ? Gate.OpenEnter : Gate.OpenExit) : (bEnter ? Gate.CloseEnter : Gate.CloseExit);
        if (!GatewayIssued[Index] && ActionClock >= Delay)
        {
            // Shared, every gateway order goes to the arbiter (resolved against the registrar, a no-op included); the
            // local door decides only with the immediate arbiter, as before N5b.
            const ISCArbiter& Arbiter = SCGrants::For(Host.Get());
            const bool bShared = Arbiter.IsShared();
            const uint64 Session = Arbiter.SessionGeneration();
            // The close follows this seat's open, whether that wrote or found the door open, and is fenced on its epoch: a
            // shared door that somebody opened again since stays open, and so does one whose open went with its session.
            const FGatewayOpen Own = !bOpen && GatewayOpens->IsValidIndex(Index) ? (*GatewayOpens)[Index] : FGatewayOpen();
            if (!bOpen && (Own.Epoch.IsSet() ? Own.Session != Session : bShared)) GatewayIssued[Index] = true;
            else if (bShared || !Host->IsDoorStateKnown(Door) || Host->IsDoorOpen(Door) != bOpen)
            {
                // WP-N5b: the gateway's door grant; a refusal or a lost grant arrives here (inside the call with the
                // immediate arbiter) and is acted on below.
                const TWeakPtr<TArray<FString>> Errors = GatewayErrors;
                TFunction<void(uint64)> Opened;
                if (bOpen && bShared)
                    Opened = [Opens = GatewayOpens.ToWeakPtr(), Index, Session](uint64 Epoch) {
                        if (const TSharedPtr<TArray<FGatewayOpen>> O = Opens.Pin(); O && O->IsValidIndex(Index)) (*O)[Index] = {Session, Epoch};
                    };
                const FString Error = Host->RequestDoorGrant(Door, bOpen ? ESCShipDoorAction::Open : ESCShipDoorAction::Close,
                    Host->ShipLinkPlayer(), Character.GetActorLocation(), [Errors, Index](const FString& Result) {
                        if (const TSharedPtr<TArray<FString>> E = Errors.Pin(); E && E->IsValidIndex(Index)) (*E)[Index] = Result;
                    }, true, Own.Epoch, MoveTemp(Opened));
                UE_LOGF(LogSCSeat, Display, "SEAT_GATEWAY route=%ls fragment=%ls open=%d result=%ls pending=%d",
                    *Route.Entrance.Name, *Gate.Fragment.ToString(), bOpen, *Error, Host->IsDoorGrantPending(Door));
            }
            GatewayIssued[Index] = true;
        }
        const bool bPending = Host->IsDoorGrantPending(Door);
        const bool bAtOpen = Host->IsDoorStateKnown(Door) && Host->IsDoorOpen(Door);
        const bool bPlaying = bOpen && Host->IsDoorPlaying(Door, false, true);
        const bool bInterrupted = GatewayIssued[Index] && !bPending && !bPlaying && !bAtOpen;
        const FString Error = GatewayErrors->IsValidIndex(Index) ? (*GatewayErrors)[Index] : FString();
        if (bOpen && (!Error.IsEmpty() || bInterrupted))
        {
            UE_LOGF(LogSCSeat, Display, "SEAT_GATEWAY_FAILED route=%ls fragment=%ls result=%ls", *Route.Entrance.Name, *Gate.Fragment.ToString(),
                Error.IsEmpty() ? TEXT("Opening interrupted") : *Error);
            if (bEnter) Stop(Character);
            else ReturnToSeat(Character, Route);
            return false;
        }
        bReady &= GatewayIssued[Index] && !bPending && (!bOpen || (bAtOpen && !bPlaying));
    }
    return bReady;
}

void FSCSeatRuntime::StartExit(ASCFirstPersonCharacter& Character, const FRoute& Route)
{
    StartAction(EPhase::Exit, Exit);
    const FTransform Frame = SeatedTransform(Route);
    ExitInShip = Frame.GetRelativeTransform(Host->GetActorTransform());
    const FSCPlayerClip& ExitClip = *Clips.FindChecked(Route.Actions.FindChecked(Exit).Animation);
    const FVector End = (Motion(Character, ExitClip.Duration) * Frame).GetLocation();
    const UCapsuleComponent* Capsule = Character.GetCapsuleComponent();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCSeatExit), false, &Character);
    Character.AddGridIgnores(Params, End, Capsule->GetScaledCapsuleHalfHeight());
    const FTransform Ship = Host->GetActorTransform();
    const TOptional<FVector> Place = ExitStandingPlace(*Character.GetWorld(), Capsule->GetCollisionShape(), Params, *Host,
        End, Ship.TransformPosition(StartInShip.GetLocation()), Character.GetCharacterMovement()->MaxStepHeight,
        Character.GetCharacterMovement()->GetWalkableFloorZ(), Route.Entrance.Exit.bInterior && !Route.GatewayDoors.IsEmpty());
    ExitAdjustment = Place ? Ship.InverseTransformVector(*Place - End) : FVector::ZeroVector;
    if (!Place)
    {
        UE_LOGF(LogSCSeat, Display, "SEAT_EXIT_ENDPOINT route=%ls relative=%ls",
            *Route.Entrance.Name, *Ship.InverseTransformPosition(End).ToCompactString());
        ReturnToSeat(Character, Route);
    }
}

TOptional<FVector> FSCSeatRuntime::StandingPlace(const UWorld& World, const FCollisionShape& Capsule, const FCollisionQueryParams& Params, FVector Centre,
    float Step, float WalkableZ)
{
    const auto Clear = [&](FVector At) { return !World.OverlapBlockingTestByChannel(At, FQuat::Identity, ECC_Pawn, Capsule, Params); };
    if (Clear(Centre)) return Centre;
    // The floor is looked for with the capsule's lower end alone. The way it sweeps lies inside the capsule on any floor that
    // it finds, so what is in its way would be in the capsule's; the whole capsule, a step up, would meet a low overhang.
    const float Radius = Capsule.GetCapsuleRadius();
    const FVector ToEnd(0, 0, Capsule.GetCapsuleHalfHeight() - Radius);
    FHitResult Floor;
    if (!World.SweepSingleByChannel(Floor, Centre - ToEnd + FVector(0, 0, Step), Centre - ToEnd, FQuat::Identity, ECC_Pawn, FCollisionShape::MakeSphere(Radius),
            Params) || Floor.bStartPenetrating || Floor.ImpactNormal.Z < WalkableZ)
        return {};
    const FVector Place = Floor.Location + ToEnd + FVector(0, 0, UCharacterMovementComponent::MIN_FLOOR_DIST);
    return Clear(Place) ? TOptional<FVector>(Place) : TOptional<FVector>();
}

TOptional<FVector> FSCSeatRuntime::ExitStandingPlace(const UWorld& World, const FCollisionShape& Capsule,
    const FCollisionQueryParams& Params, const AActor& Ship, FVector Centre, FVector Approach, float Step, float WalkableZ, bool bInteriorGateway)
{
    if (const TOptional<FVector> Place = StandingPlace(World, Capsule, Params, Centre, Step, WalkableZ)) return Place;
    // The animation's end can be beside a ship rim with room for the body, but not the walking capsule.
    // Use the entry side when the capsule only overlaps this ship. A blocking object of its own still refuses the exit.
    TArray<FOverlapResult> Overlaps;
    if (!World.OverlapMultiByChannel(Overlaps, Centre, FQuat::Identity, ECC_Pawn, Capsule, Params) ||
        Overlaps.ContainsByPredicate([&](const FOverlapResult& Overlap) {
            return Overlap.bBlockingHit && Overlap.GetActor() != &Ship;
        }))
        return {};

    const FVector Towards = (Approach - Centre).GetSafeNormal2D();
    const double Distance = FVector::Dist2D(Approach, Centre), Radius = Capsule.GetCapsuleRadius();
    for (double Offset : {Radius, 2.0 * Radius})
    {
        const FVector Candidate = Centre + Towards * FMath::Min(Offset, Distance);
        FHitResult Hit;
        if (!World.LineTraceSingleByChannel(Hit, Centre, Candidate, ECC_Pawn, Params))
            if (const TOptional<FVector> Place = StandingPlace(World, Capsule, Params, Candidate, Step, WalkableZ))
                return Place;
    }
    // An interior gateway opens onto the approach the player used. A shared exit clip can end at another ship's console.
    return bInteriorGateway ? StandingPlace(World, Capsule, Params, Approach, Step, WalkableZ) : TOptional<FVector>();
}

void FSCSeatRuntime::FinishExit(ASCFirstPersonCharacter& Character, const FRoute& Route)
{
    if (!StandingClear(Character, Character.GetActorLocation()))
    {
        ReturnToSeat(Character, Route);
        return;
    }
    Character.SetActorRotation(FRotator(0, Character.GetActorRotation().Yaw, 0));
    // WP-N5b: the seat is released with its fence; the seat keeps the character until the release is granted (inside this
    // call with the immediate arbiter), and walking samples then carry the pose epoch it returns.
    Phase = EPhase::Release;
    if (GrantInfo.bHeld) SubmitRelease();
    CompleteExit(Character);
}

void FSCSeatRuntime::CompleteExit(ASCFirstPersonCharacter& Character)
{
    if (Phase != EPhase::Release) return;
    if (GrantInfo.bHeld)
        switch (ResolveRelease())
        {
        case EReleased::Waiting: return;
        case EReleased::Teardown: StopNow(Character); return;
        case EReleased::Walking: break;
        }
    Restore(Character);
    Phase = EPhase::Walk;
    Active = INDEX_NONE;
    Clips.Reset();
    UE_LOGF(LogSCSeat, Display, "SEAT_STATE state=Walking");
}

FTransform FSCSeatRuntime::Motion(const ASCFirstPersonCharacter& Character, float Seconds) const
{
    const FName Name = Routes[Active].Actions.FindChecked(ActionState).Animation;
    const FTransform Root = Character.Body->GetAnimator().ActionRootDelta(*Clips.FindChecked(Name), Seconds);
    return BodyInActor.Inverse() * Root * BodyInActor;
}

FTransform FSCSeatRuntime::SeatedTransform(const FRoute& Route) const
{
    const FTransform Socket = Route.Socket();
    // The raw seat bone uses Cry +Y forward and +Z up. In the imported node's local basis these are +Z and -X.
    const FQuat Heading = FRotationMatrix::MakeFromXZ(Socket.GetUnitAxis(EAxis::Z), -Socket.GetUnitAxis(EAxis::X)).ToQuat();
    return FTransform(Heading, Socket.GetLocation() - Heading.RotateVector(BodyInActor.GetLocation()));
}

void FSCSeatRuntime::SetSeatedView(ASCFirstPersonCharacter& Character, FRotator WorldView)
{
    if (Phase != EPhase::Seated) return;
    RelativeView = (Character.GetActorQuat().Inverse() * WorldView.Quaternion()).Rotator();
    ApplyLook(Character, FVector2D::ZeroVector);
}

bool FSCSeatRuntime::ApplyLook(ASCFirstPersonCharacter& Character, FVector2D Pixels)
{
    if (!OwnsMovement()) return false;
    if (!Character.Controller || !Routes.IsValidIndex(Active)) return true;
    const FSCSeatDefinition& Seat = Routes[Active].Definition;
    RelativeView.Yaw = FMath::Clamp(FRotator::NormalizeAxis(RelativeView.Yaw + Pixels.X * .2),
        Seat.MinYaw.Get(-180.), Seat.MaxYaw.Get(180.));
    RelativeView.Pitch = FMath::Clamp(RelativeView.Pitch - Pixels.Y * .2, Seat.MinPitch.Get(-89.), Seat.MaxPitch.Get(89.));
    RelativeView.Roll = 0;
    Character.Controller->SetControlRotation((Character.GetActorQuat() * RelativeView.Quaternion()).Rotator());
    return true;
}

bool FSCSeatRuntime::StandingClear(const ASCFirstPersonCharacter& Character, FVector Centre)
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCSeatExit), false, &Character);
    Character.AddGridIgnores(Params, Centre, Character.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
    return Character.GetWorld() && !Character.GetWorld()->OverlapBlockingTestByChannel(
        Centre, FQuat::Identity, ECC_Pawn, Character.GetCapsuleComponent()->GetCollisionShape(), Params);
}

void FSCSeatRuntime::SelectSeat(ASCFirstPersonCharacter& Character, const FRoute& Route, bool bRetract)
{
    if (!bRetract) StartAction(EPhase::Select, Select);
    else if (PlayRigs(Route, *Host, Retract)) StartAction(EPhase::Retract, Retract);
    else Stop(Character);
}

void FSCSeatRuntime::OpenForExit(ASCFirstPersonCharacter& Character, const FRoute& Route)
{
    if (Route.GatewayDoors.IsEmpty()) StartExit(Character, Route);
    else StartGateways(EPhase::OpenForExit);
}

void FSCSeatRuntime::ReturnToSeat(ASCFirstPersonCharacter& Character, const FRoute& Route)
{
    UE_LOGF(LogSCSeat, Display, "SEAT_EXIT_BLOCKED route=%ls", *Route.Entrance.Name);
    Character.SetActorTransform(SeatedTransform(Route), false, nullptr, ETeleportType::TeleportPhysics);
    SelectSeat(Character, Route, !SkipsDeploy(Route.Entrance.Exit.SkipState));
}

void FSCSeatRuntime::Restore(ASCFirstPersonCharacter& Character)
{
    Feet.Clear();
    Character.Body->SetSeatAction(nullptr, 0.f, 1.f, 0.f);
    Character.bUseControllerRotationYaw = bSavedControllerYaw;
    Character.GetCapsuleComponent()->SetCollisionEnabled(SavedCollision);
    Character.GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Character.ClearInput();
}

void FSCSeatRuntime::Stop(ASCFirstPersonCharacter& Character)
{
    Request.Cancel();
    // Already waiting for its release (a second exploration, another change): the same wait goes on. Only Teardown ends it.
    if (Phase == EPhase::Leave) return;
    // WP-N5b: a seat held under a shared arbiter while the vehicle and the character live (a vehicle or kit change, an entry
    // or exit that cannot go on) is released first: the character stands up once the release is confirmed or the registrar
    // shows it walking (BeginLeave). Anything else stands up now.
    if (GrantInfo.bHeld && Host.IsValid() && !Host->IsActorBeingDestroyed() && !Character.IsActorBeingDestroyed() &&
        SCGrants::For(Host.Get()).IsShared())
    {
        BeginLeave(Character);
        return;
    }
    StopNow(Character);
}

void FSCSeatRuntime::Teardown(ASCFirstPersonCharacter& Character)
{
    // The character or its vehicle is going, or no decision will come: stand up now; the cleanup handle releases.
    Request.Cancel();
    StopNow(Character);
}

void FSCSeatRuntime::BeginLeave(ASCFirstPersonCharacter& Character)
{
    // Where the character stands up once the release is decided: at the entry's start on this ship, if it is still aboard.
    LeaveHost = Host;
    LeaveSpawn = StartInShip * Host->GetActorTransform();
    LeaveFrom = Character.GetActorLocation();
    if (Routes.IsValidIndex(Active) && Routes[Active].IsValid()) PlayRigs(Routes[Active], *Host, Deploy, true);
    const bool bReleasing = Phase == EPhase::Release; // an exit's release is already on its way
    Phase = EPhase::Leave;
    Active = INDEX_NONE;
    Feet.Clear();
    UE_LOGF(LogSCSeat, Display, "SEAT_LEAVE seat=%016llx: standing up once the release is decided", (unsigned long long)GrantInfo.Seat);
    if (!bReleasing) SubmitRelease();
    TickLeave(Character); // a release decided inside the call (an answer for a seat no longer held) completes now
}

void FSCSeatRuntime::TickLeave(ASCFirstPersonCharacter& Character)
{
    if (ResolveRelease() == EReleased::Waiting) return;
    const ASCVehicle* Ship = LeaveHost.Get();
    // Moved meanwhile (a teleport, a new exploration): it stands where it was put.
    const bool bAboard = Ship && !Ship->IsActorBeingDestroyed() && Character.Vehicle == Ship && FVector::Dist(Character.GetActorLocation(), LeaveFrom) < 100.0;
    const FTransform Spawn = bAboard ? LeaveSpawn : Character.GetActorTransform();
    LeaveHost.Reset();
    StopNow(Character, &Spawn);
}

void FSCSeatRuntime::StopNow(ASCFirstPersonCharacter& Character, const FTransform* Place)
{
    ReleaseOnTeardown(); // a seat still held goes back; a claim still in flight is released if it is granted
    if (OwnsMovement())
    {
        FTransform Spawn = Character.LastSpawn;
        if (Place) Spawn = *Place;
        else if (Host.IsValid() && !Host->IsActorBeingDestroyed())
        {
            Spawn = StartInShip * Host->GetActorTransform();
            if (Routes.IsValidIndex(Active) && Routes[Active].IsValid()) PlayRigs(Routes[Active], *Host, Deploy, true);
        }
        bool bClear = StandingClear(Character, Spawn.GetLocation());
        if (!bClear && StandingClear(Character, Character.LastSpawn.GetLocation()))
        {
            Spawn = Character.LastSpawn;
            bClear = true;
        }
        Spawn.SetRotation(FRotator(0, Spawn.Rotator().Yaw, 0).Quaternion());
        Character.SetActorTransform(Spawn, false, nullptr, ETeleportType::TeleportPhysics);
        Phase = EPhase::Walk;
        if (!bClear) Character.SetActorEnableCollision(false);
        Restore(Character);
        if (!bClear && !Character.IsActorBeingDestroyed()) Character.ToggleNoclip();
    }
    Phase = EPhase::Walk;
    Active = INDEX_NONE;
    Clips.Reset();
}

void FSCSeatRuntime::Tick(ASCFirstPersonCharacter& Character, float DeltaSeconds)
{
    if (Phase == EPhase::Walk) return;
    if (Phase == EPhase::Leave)
    {
        TickLeave(Character);
        return;
    }
    if (!Host.IsValid() || Host->IsActorBeingDestroyed())
    {
        Teardown(Character);
        return;
    }
    if (Character.Vehicle != Host.Get() || !PlayerKit.IsValid() || Character.Body->GetKit() != PlayerKit.Get() || !Routes.IsValidIndex(Active) ||
        !Routes[Active].IsValid())
    {
        Stop(Character);
        return;
    }
    if (Phase == EPhase::LoadClips)
    {
        if (!FocusOptions(Character).Contains(Active)) { Stop(Character); return; }
        auto Result = Request.Take();
        if (!Result.IsSet()) return;
        if (!Result->Error.IsEmpty())
        {
            UE_LOGF(LogSCSeat, Warning, "SEAT_CLIPS %ls", *Result->Error);
            Stop(Character);
            return;
        }
        Clips = MoveTemp(Result->Clips);
        Phase = EPhase::Holster;
    }
    if (Phase == EPhase::Holster)
    {
        if (!FocusOptions(Character).Contains(Active)) { Stop(Character); return; }
        const auto Weapon = Character.Body->GetWeaponState();
        if (Weapon == ESCWeaponState::Armed) Character.Body->RequestSlot(INDEX_NONE);
        if (Weapon == ESCWeaponState::Unarmed) RequestSeat(Character); // WP-N5b: the seat grant before entry
        return;
    }

    if (Phase == EPhase::Claim)
    {
        ConsumeClaim(Character);
        return;
    }
    if (Phase == EPhase::Release)
    {
        CompleteExit(Character);
        return;
    }
    if (GrantInfo.bHeld && SeatGrant && SeatGrant->bLost)
    {
        // The lease ran out (a renewal was denied or the arbiter expired it): another actor may take the seat now.
        ++GrantInfo.Losses;
        GrantInfo.bHeld = false;
        UE_LOGF(LogSCSeat, Warning, "SEAT_LEASE_LOST seat=%016llx", (unsigned long long)GrantInfo.Seat);
        Stop(Character);
        return;
    }

    const FRoute& Route = Routes[Active];
    ActionClock += DeltaSeconds;
    const bool bRigsDone = !Host->IsRigPlaying(Route.SeatRig.Get()) && !Host->IsRigPlaying(Route.DashRig.Get());
    switch (Phase)
    {
    case EPhase::OpenForEnter:
        Character.SetActorTransform(StartInShip * Host->GetActorTransform(), false, nullptr, ETeleportType::TeleportPhysics);
        if (UpdateGateways(Character, Route, true, true) && bRigsDone) StartAction(EPhase::Enter, Enter);
        return;
    case EPhase::OpenForExit:
        Character.SetActorTransform(SeatedTransform(Route), false, nullptr, ETeleportType::TeleportPhysics);
        if (UpdateGateways(Character, Route, false, true)) StartExit(Character, Route);
        return;
    case EPhase::CloseOnEnter:
        Character.SetActorTransform(SeatedTransform(Route), false, nullptr, ETeleportType::TeleportPhysics);
        if (UpdateGateways(Character, Route, true, false))
            SelectSeat(Character, Route, !SkipsRetract(Route.Entrance.Enter.SkipState));
        return;
    case EPhase::CloseOnExit:
        if (UpdateGateways(Character, Route, false, false))
        {
            if (!SkipsRetract(Route.Entrance.Exit.SkipState)) PlayRigs(Route, *Host, Retract);
            FinishExit(Character, Route);
        }
        return;
    default: break;
    }
    const FSCSeatAction& Action = Route.Actions.FindChecked(ActionState);
    // Without a body clip the phase keeps its pose and waits only for any rig motion.
    const FSCPlayerClip* Clip = Action.PlaysNothing() ? nullptr : Clips.FindChecked(Action.Animation).Get();
    const float Seconds = ActionClock * Action.Speed;
    // A look-only Idle has no body clip. Keep the final authored Select pose under the camera.
    const bool bHoldSelectedPose = Phase == EPhase::Seated && ActionState == Select;
    const float Sample = !Clip ? 0.f : bHoldSelectedPose ? Clip->Duration :
        Action.bLoop ? FMath::Fmod(Seconds, Clip->Duration) : FMath::Min(Seconds, Clip->Duration);
    const float Blend = !bHoldSelectedPose && Action.BlendIn > 0.f ? FMath::Clamp(ActionClock / Action.BlendIn, 0.f, 1.f) : 1.f;
    FTransform Frame = SeatedTransform(Route);
    if (Phase == EPhase::Enter)
    {
        const FTransform Start = StartInShip * Host->GetActorTransform();
        const FTransform Aligned = Motion(Character, Clip->Duration).Inverse() * Frame;
        FTransform Warped;
        Warped.Blend(Start, Aligned, Action.PositionAdjust > 0.f ? FMath::Clamp(ActionClock / Action.PositionAdjust, 0.f, 1.f) : 1.f);
        Frame = Motion(Character, Sample) * Warped;
    }
    if (Phase == EPhase::Exit)
    {
        Frame = Motion(Character, Sample) * ExitInShip * Host->GetActorTransform();
        Frame.AddToTranslation(Host->GetActorTransform().TransformVector(ExitAdjustment) * (Sample / Clip->Duration));
    }
    Character.SetActorTransform(Frame, false, nullptr, ETeleportType::TeleportPhysics);
    ApplyLook(Character, FVector2D::ZeroVector);
    if (Clip) Character.Body->SetSeatAction(Clip, Sample, Blend, float(RelativeView.Pitch));

    const bool bBodyDone = !Clip || Seconds >= Clip->Duration;
    switch (Phase)
    {
    case EPhase::Enter:
        if (bBodyDone)
        {
            const double Error = FVector::Dist(Frame.GetLocation(), SeatedTransform(Route).GetLocation());
            UE_LOGF(LogSCSeat, Display, "SEAT_ATTACH route=%ls err_cm=%.3f", *Route.Entrance.Name, Error);
            if (!Route.GatewayDoors.IsEmpty()) StartGateways(EPhase::CloseOnEnter);
            else SelectSeat(Character, Route, !SkipsRetract(Route.Entrance.Enter.SkipState));
        }
        break;
    case EPhase::Retract:
        if (bRigsDone) StartAction(EPhase::Select, Select);
        break;
    case EPhase::Select:
        if (bBodyDone) StartAction(EPhase::Seated, Route.Actions.Contains(Idle) ? Idle : Select);
        break;
    case EPhase::Deselect:
        if (bBodyDone)
        {
            if (SkipsDeploy(Route.Entrance.Exit.SkipState)) OpenForExit(Character, Route);
            else if (PlayRigs(Route, *Host, Deploy)) StartAction(EPhase::Deploy, Deploy);
            else Stop(Character);
        }
        break;
    case EPhase::Deploy:
        if (bRigsDone) OpenForExit(Character, Route);
        break;
    case EPhase::Exit:
        if (bBodyDone)
        {
            if (!Route.GatewayDoors.IsEmpty() && StandingClear(Character, Frame.GetLocation()))
                StartGateways(EPhase::CloseOnExit);
            else
            {
                if (!SkipsRetract(Route.Entrance.Exit.SkipState)) PlayRigs(Route, *Host, Retract);
                FinishExit(Character, Route);
            }
        }
        break;
    default: break;
    }
}

namespace SCGrants
{
TArray<FSCSeatRouteRole> SeatRouteRoles(const ASCVehicle& Vehicle)
{
    // WP-F9 §4.1: every entrance whose seat is a child of the manifest (the runtime's route source), with that seat's full
    // pose id and its role; the builder joins them to the content's Seat poses on the pose id.
    TArray<FSCSeatRouteRole> Out;
    for (const FSCSceneInstance& Access : Vehicle.Manifest.Children)
        for (const FSCSeatEntrance& Entrance : Access.SeatEntrances)
        {
            const int32 Child = Vehicle.Manifest.Children.IndexOfByPredicate(
                [&](const FSCSceneInstance& I) { return I.Seat.IsSet() && I.PortPath == Entrance.SeatPortPath; });
            if (Child == INDEX_NONE || Vehicle.Manifest.Children[Child].Seat->Role == ESCSeatRole::Unknown) continue;
            Out.Add({SeatPoseId(Vehicle, Child), Entrance.Name, Vehicle.Manifest.Children[Child].Seat->Role == ESCSeatRole::Driver});
        }
    return Out;
}
} // namespace SCGrants
