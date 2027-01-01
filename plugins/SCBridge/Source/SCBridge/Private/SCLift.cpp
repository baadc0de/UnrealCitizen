// FSCLift: carriage motion, request queue and door handshake (WP-P5); FSCInteractionNetwork: link routing.
#include "SCLift.h"
#include "SCRigComponent.h"
#include "Components/SceneComponent.h"
#include <cmath>

DEFINE_LOG_CATEGORY_STATIC(LogSCLift, Log, All);

const TCHAR* LexToString(ESCLiftState State)
{
    switch (State)
    {
    case ESCLiftState::PoweredDown: return TEXT("PoweredDown");
    case ESCLiftState::Idle: return TEXT("Idle");
    case ESCLiftState::Closing: return TEXT("Closing");
    case ESCLiftState::WaitingForGateway: return TEXT("WaitingForGateway");
    case ESCLiftState::Moving: return TEXT("Moving");
    case ESCLiftState::Opening: return TEXT("Opening");
    case ESCLiftState::Open: return TEXT("Open");
    }
    return TEXT("?");
}
const TCHAR* LexToString(ESCLiftSpeedPhase Phase)
{
    switch (Phase)
    {
    case ESCLiftSpeedPhase::None: return TEXT("None");
    case ESCLiftSpeedPhase::RampUp: return TEXT("RampUp");
    case ESCLiftSpeedPhase::FullSpeed: return TEXT("FullSpeed");
    case ESCLiftSpeedPhase::RampDown: return TEXT("RampDown");
    }
    return TEXT("?");
}
const TCHAR* LexToString(ESCLiftDoorState State)
{
    switch (State)
    {
    case ESCLiftDoorState::Closed: return TEXT("Closed");
    case ESCLiftDoorState::Opening: return TEXT("Opening");
    case ESCLiftDoorState::Open: return TEXT("Open");
    case ESCLiftDoorState::Closing: return TEXT("Closing");
    }
    return TEXT("?");
}

// ------------------------------------------------------------------------------------------------------------- profile
FSCLiftProfile::FRamp FSCLiftProfile::FRamp::Make(double Segment, double Speed, double Ease, double Available)
{
    FRamp Ramp;
    const double Length = FMath::Min(FMath::Max(Ease, 0.1), Segment);
    Ramp.Base = 0.01 * Segment;
    Ramp.Slope = (Speed - Ramp.Base) / Length;
    Ramp.Travel = FMath::Min(Length, Available);
    // The integral of 1 / (Base + Slope * distance), from the end of the leg to the cruise.
    Ramp.Time = Ramp.Slope == 0 ? Ramp.Travel / Ramp.Base : std::log1p(Ramp.Slope * Ramp.Travel / Ramp.Base) / Ramp.Slope;
    return Ramp;
}

double FSCLiftProfile::FRamp::PositionAt(double T) const
{
    return Slope == 0 ? Base * T : Base * std::expm1(Slope * T) / Slope;
}

double FSCLiftProfile::FRamp::VelocityAt(double T) const
{
    return Base + Slope * PositionAt(T);
}

FSCLiftProfile FSCLiftProfile::Make(double Distance, double MaxSpeed, double EasingDistance, double FirstSegment, double LastSegment)
{
    FSCLiftProfile P;
    P.Distance = FMath::Max(0.0, Distance);
    if (P.Distance <= 0 || MaxSpeed <= 0) return P;
    // StarCitizen.exe 4.10.201.48085 sub_143e5cfa0, sub_143e68b30 and sub_143e76860.
    // On a single short segment the start ramp takes precedence where the ramps overlap.
    FirstSegment = FirstSegment > 0 ? FirstSegment : Distance;
    LastSegment = LastSegment > 0 ? LastSegment : Distance;
    P.Up = FRamp::Make(FirstSegment, MaxSpeed, EasingDistance, Distance);
    P.Down = FRamp::Make(LastSegment, MaxSpeed, EasingDistance, Distance - P.Up.Travel);
    P.CruiseSpeed = MaxSpeed;
    P.CruiseEnd = P.Up.Time + ((Distance - P.Up.Travel) - P.Down.Travel) / MaxSpeed;
    P.PeakSpeed = FMath::Max3(MaxSpeed, P.Up.Base, P.Down.Base);
    return P;
}

double FSCLiftProfile::PositionAt(double T) const
{
    if (T <= 0) return 0;
    if (T >= Duration()) return Distance;
    if (T < Up.Time) return FMath::Min(Up.Travel, Up.PositionAt(T));
    if (T < CruiseEnd) return Up.Travel + CruiseSpeed * (T - Up.Time);
    return Distance - FMath::Min(Down.Travel, Down.PositionAt(Duration() - T));
}

double FSCLiftProfile::VelocityAt(double T) const
{
    if (T <= 0 || T >= Duration()) return 0;
    if (T < Up.Time) return Up.VelocityAt(T);
    if (T < CruiseEnd) return CruiseSpeed;
    return Down.VelocityAt(Duration() - T);
}

ESCLiftSpeedPhase FSCLiftProfile::PhaseAt(double T) const
{
    if (T < 0 || T >= Duration()) return ESCLiftSpeedPhase::None;
    if (T < Up.Time) return ESCLiftSpeedPhase::RampUp;
    if (T < CruiseEnd) return ESCLiftSpeedPhase::FullSpeed;
    return ESCLiftSpeedPhase::RampDown;
}

FSCLiftLegPlan FSCLiftLegPlan::Make(double StartS, double StopS, TOptional<double> ContactTravel, double MaxSpeed, double EasingDistance,
                                   TConstArrayView<FSCLiftStop> Stops)
{
    FSCLiftLegPlan P;
    P.StartS = StartS;
    P.EndS = StopS;
    P.AuthoredDistance = P.Distance = FMath::Abs(StopS - StartS);
    // A contact counts when it lies inside the leg: from where the carriage stands up to (not at) the authored stop.
    constexpr double Tolerance = 1e-4; // metres
    if (ContactTravel.IsSet() && *ContactTravel >= 0 && *ContactTravel < P.AuthoredDistance - Tolerance)
    {
        P.bContact = true;
        P.Distance = *ContactTravel;
        P.EndS = StartS + (StopS >= StartS ? 1.0 : -1.0) * P.Distance;
    }
    double FirstSegment = P.Distance, LastSegment = P.Distance;
    const double Sign = P.EndS >= StartS ? 1.0 : -1.0;
    for (const FSCLiftStop& Stop : Stops)
    {
        const double FromStart = (Stop.S - StartS) * Sign;
        const double FromEnd = (P.EndS - Stop.S) * Sign;
        if (FromStart > 0 && FromEnd > 0)
        {
            FirstSegment = FMath::Min(FirstSegment, FromStart);
            LastSegment = FMath::Min(LastSegment, FromEnd);
        }
    }
    P.Profile = FSCLiftProfile::Make(P.Distance, MaxSpeed, EasingDistance, FirstSegment, LastSegment);
    return P;
}

// ---------------------------------------------------------------------------------------------------------------- lift
FName FSCLift::PhaseName(ESCLiftSpeedPhase Phase) { return FName(LexToString(Phase)); }

void FSCLift::Init(const FSCLiftRecord& Record, TFunctionRef<FVector(const FVector&)> StopLocal)
{
    EntityId = Record.EntityId;
    EntityName = Record.EntityName;
    ClassName = Record.EntityClass;
    PanelStyle = Record.PanelStyle;
    MaxSpeed = Record.MaxSpeed;
    EasingDistance = FMath::Max(0.f, Record.EasingDistance);
    OpenWaitTime = FMath::Max(0.f, Record.OpenWaitTime);
    QueueWaitTime = FMath::Max(0.f, Record.QueueWaitTime);
    IdlingPeriod = Record.IdlingPeriod;
    OpenInnerDoor = Record.OpenInnerDoorInteraction;
    OpenInnerDoorFinished = Record.OpenInnerDoorFinishedInteraction;
    CloseAllDoors = Record.CloseAllDoorsInteraction;
    CloseInnerDoorFinished = Record.CloseInnerDoorFinishedInteraction;
    Riders = Record.Riders;
    Stops.Reset();
    double Along = 0;
    for (int32 I = 0; I < Record.Stops.Num(); ++I)
    {
        const FSCLiftStopRecord& R = Record.Stops[I];
        if (I > 0) Along += FVector::Dist(Record.Stops[I - 1].Position, R.Position);
        FSCLiftStop& Stop = Stops.AddDefaulted_GetRef();
        Stop.Index = I;
        Stop.NodeId = R.NodeEntityId;
        Stop.NodeName = R.NodeEntityName;
        Stop.Name = FString::FromInt(I);
        Stop.Local = StopLocal(R.Position);
        Stop.S = Along;
        Stop.ZCm = R.Position.Z * 100.0;
    }
    RestStop = FMath::Max(0, StopOfNode(Record.RestNodeId));
    CurrentStop = RestStop;
    S = Stops.IsValidIndex(RestStop) ? Stops[RestStop].S : 0;
    State = ESCLiftState::Idle;
    UE_LOGF(LogSCLift, Display, "LIFT_PROFILE lift=%d reading=distance_ramp max_speed=%.3f easing_m=%.3f", Id, MaxSpeed, EasingDistance);
}
int32 FSCLift::StopOfNode(const FString& NodeId) const
{
    return Stops.IndexOfByPredicate([&](const FSCLiftStop& S) { return S.NodeId == NodeId; });
}
FVector FSCLift::LocalAt(double Metres) const
{
    if (Stops.IsEmpty()) return FVector::ZeroVector;
    if (Metres <= Stops[0].S) return Stops[0].Local;
    for (int32 I = 1; I < Stops.Num(); ++I)
        if (Metres <= Stops[I].S)
        {
            const double Span = Stops[I].S - Stops[I - 1].S;
            return FMath::Lerp(Stops[I - 1].Local, Stops[I].Local, Span > 0 ? (Metres - Stops[I - 1].S) / Span : 1.0);
        }
    return Stops.Last().Local;
}
double FSCLift::ZAt(double Metres) const
{
    if (Stops.IsEmpty()) return 0;
    if (Metres <= Stops[0].S) return Stops[0].ZCm;
    for (int32 I = 1; I < Stops.Num(); ++I)
        if (Metres <= Stops[I].S)
        {
            const double Span = Stops[I].S - Stops[I - 1].S;
            return FMath::Lerp(Stops[I - 1].ZCm, Stops[I].ZCm, Span > 0 ? (Metres - Stops[I - 1].S) / Span : 1.0);
        }
    return Stops.Last().ZCm;
}
void FSCLift::MoveTo(double Metres)
{
    S = Metres;
    if (USceneComponent* A = Anchor.Get(); A && Stops.IsValidIndex(RestStop))
        A->SetRelativeLocation(AnchorBase + LocalAt(Metres) - Stops[RestStop].Local, false, nullptr, ETeleportType::None);
}
void FSCLift::SetState(ESCLiftState To)
{
    if (State == To) return;
    UE_LOGF(LogSCLift, Display, "LIFT_STATE lift=%d from=%ls to=%ls stop=%d target=%d t=%.3f", Id, LexToString(State), LexToString(To),
           CurrentStop, TargetStop, Clock);
    State = To;
    StateTime = 0;
}
void FSCLift::Phase(FName Name)
{
    UE_LOGF(LogSCLift, Display, "LIFT_PHASE lift=%d phase=%ls t=%.3f s_m=%.3f v=%.3f", Id, *Name.ToString(), Clock, S, V);
    OnPhase.Broadcast(Name);
}
void FSCLift::Enqueue(int32 Stop, const FString& Source, FName Interaction)
{
    UE_LOGF(LogSCLift, Display, "LIFT_REQUESTED lift=%d stop=%d name=\"%ls\" source=%ls interaction=\"%ls\" state=%ls at=%d t=%.3f", Id, Stop,
           *Stops[Stop].Name, *Source, *Interaction.ToString(), LexToString(State), CurrentStop, Clock);
    if (!Queue.ContainsByPredicate([&](const FSCLiftRequest& R) { return R.Stop == Stop; }))
        Queue.Add({Stop, Source, Interaction, Clock});
    IdleSince = Clock;
    OnRequested.Broadcast(Stop, Source, Interaction); // last: a listener may end the session, and the stop with it
}
bool FSCLift::RequestStop(int32 Stop, const FString& Source, FName Interaction)
{
    if (!Stops.IsValidIndex(Stop)) return false;
    // WP-N5b: at most MaxQueuedStops requests wait (the lift's published state carries that many): another one is refused,
    // visibly, rather than dropped from what other instances see.
    if (Queue.Num() >= MaxQueuedStops && !Queue.ContainsByPredicate([&](const FSCLiftRequest& R) { return R.Stop == Stop; }))
    {
        UE_LOGF(LogSCLift, Warning, "LIFT_QUEUE_FULL lift=%d stop=%d queued=%d source=%ls: refused", Id, Stop, Queue.Num(), *Source);
        return false;
    }
    Enqueue(Stop, Source, Interaction);
    return true;
}
bool FSCLift::Call(int32 Stop, int32 InDirection, const FString& Source, FName Interaction)
{
    // The direction of a call is recorded by the source interaction; the queue serves stops (WP-P5 §5 step 1).
    return RequestStop(Stop, Source, Interaction);
}
bool FSCLift::CancelStop(int32 Stop)
{
    const int32 Removed = Queue.RemoveAll([&](const FSCLiftRequest& R) { return R.Stop == Stop; });
    if (Removed) OnRequestCleared.Broadcast(Stop);
    // A leg chosen for the cancelled stop and not yet started is not travelled (the doors are closed: Idle serves the rest).
    if (Stop == TargetStop && State == ESCLiftState::WaitingForGateway)
    {
        TargetStop = INDEX_NONE;
        SetState(ESCLiftState::Idle);
    }
    return Removed > 0;
}
bool FSCLift::DoorKnown(const USCRigComponent* Rig) const
{
    return !Host.IsDoorKnown || Host.IsDoorKnown(Rig);
}
bool FSCLift::DoorsAt(int32 Stop, bool bOpen, bool bRetry)
{
    if (!Stops.IsValidIndex(Stop)) return false;
    bool bAny = false;
    auto Drive = [&](const FSCLiftDoor& Door, const TCHAR* Role) {
        USCRigComponent* Rig = Door.Rig.Get();
        if (!Rig) return;
        const bool bKnown = DoorKnown(Rig);
        const bool bMoving = Host.IsDoorMoving && Host.IsDoorMoving(Rig);
        // Retry an interrupted order without restarting a door that is already moving to an endpoint.
        if (bRetry && (Inert.Contains(Rig) || bMoving || (bKnown && !Host.IsDoorOpen))) return;
        if (bKnown && !bMoving && Host.IsDoorOpen && Host.IsDoorOpen(Rig) == bOpen) return;
        const bool bPlayed = Host.PlayDoor && Host.PlayDoor(Rig, bOpen, Door.Speed);
        bAny |= bPlayed;
        if (bPlayed) Inert.Remove(Rig); else Inert.Add(Rig);
        UE_LOGF(LogSCLift, Display, "LIFT_DOOR lift=%d stop=%d door=%ls role=%ls %ls done=0 played=%d speed=%.2f t=%.3f", Id, Stop, *Door.EntityId, Role,
               bOpen ? TEXT("open") : TEXT("close"), bPlayed, Door.Speed, Clock);
    };
    for (const FSCLiftDoor& Door : Gate) Drive(Door, TEXT("gate"));
    for (const FSCLiftDoor& Door : Stops[Stop].LandingDoors) Drive(Door, TEXT("landing"));
    return bAny;
}
bool FSCLift::DoorsSettled(int32 Stop, bool bOpen) const
{
    if (!Stops.IsValidIndex(Stop)) return true;
    auto Settled = [&](const FSCLiftDoor& Door) {
        const USCRigComponent* Rig = Door.Rig.Get();
        if (!Rig || Inert.Contains(Rig)) return true; // a door without the clip never moves (logged played=0)
        if (Host.IsDoorMoving && Host.IsDoorMoving(Rig)) return false;
        return !Host.IsDoorOpen || Host.IsDoorOpen(Rig) == bOpen || !Host.PlayDoor;
    };
    for (const FSCLiftDoor& Door : Gate) if (!Settled(Door)) return false;
    for (const FSCLiftDoor& Door : Stops[Stop].LandingDoors) if (!Settled(Door)) return false;
    return true;
}
ESCLiftDoorState FSCLift::DoorState(int32 Stop) const
{
    if (Stop != CurrentStop) return ESCLiftDoorState::Closed;
    switch (State)
    {
    case ESCLiftState::Opening: return ESCLiftDoorState::Opening;
    case ESCLiftState::Open: return ESCLiftDoorState::Open;
    case ESCLiftState::Closing: return ESCLiftDoorState::Closing;
    default: return ESCLiftDoorState::Closed;
    }
}
bool FSCLift::OpenDoors()
{
    // Nothing opens between stops, nor while the doors close: a door clip started anew plays from its far end (the
    // closing door would jump open). A request at this stop waits in the queue and is served once they have closed.
    if (!Stops.IsValidIndex(CurrentStop) || State == ESCLiftState::Opening || State == ESCLiftState::Moving ||
        State == ESCLiftState::WaitingForGateway || State == ESCLiftState::Closing)
        return false;
    if (!DoorsAt(CurrentStop, true) && State == ESCLiftState::Open) return false;
    SetState(ESCLiftState::Opening);
    OnDoors.Broadcast(CurrentStop, ESCLiftDoorState::Opening);
    if (Host.Emit)
    {
        if (!OpenInnerDoor.IsNone()) Host.Emit(EntityId, OpenInnerDoor);
        Host.Emit(Stops[CurrentStop].NodeId, TEXT("DoorOpen"));
    }
    return true;
}
void FSCLift::ReopenDoorsAfterReset()
{
    if ((State != ESCLiftState::Opening && State != ESCLiftState::Open) || !Stops.IsValidIndex(CurrentStop)) return;
    const bool bAny = DoorsAt(CurrentStop, true); // the doors at rest closed are started; open ones are left
    UE_LOGF(LogSCLift, Display, "LIFT_DOORS_AFTER_RESET lift=%d stop=%d state=%ls started=%d", Id, CurrentStop, LexToString(State), bAny);
}
void FSCLift::InterruptOpening(USCRigComponent* Rig)
{
    if (State != ESCLiftState::Opening || !Stops.IsValidIndex(CurrentStop)) return;
    auto Matches = [Rig](const FSCLiftDoor& Door) { return Door.Rig.Get() == Rig; };
    if (Gate.ContainsByPredicate(Matches) || Stops[CurrentStop].LandingDoors.ContainsByPredicate(Matches))
        SetState(ESCLiftState::Idle);
}
bool FSCLift::CloseDoors()
{
    const bool bParkedClosed = State == ESCLiftState::Idle || State == ESCLiftState::PoweredDown;
    if (!Stops.IsValidIndex(CurrentStop) || (State != ESCLiftState::Open && State != ESCLiftState::Opening && !bParkedClosed)) return false;
    if (!DoorsAt(CurrentStop, false) && bParkedClosed) return false;
    SetState(ESCLiftState::Closing);
    OnDoors.Broadcast(CurrentStop, ESCLiftDoorState::Closing);
    if (Host.Emit)
    {
        if (!CloseAllDoors.IsNone()) Host.Emit(EntityId, CloseAllDoors);
        Host.Emit(Stops[CurrentStop].NodeId, TEXT("DoorClose"));
    }
    return true;
}
int32 FSCLift::ChooseTarget() const
{
    // The nearest requested stop in the direction of travel, else the nearest one (WP-P5 §5 step 1, a reading).
    const double From = S;
    int32 Best = INDEX_NONE, BestAhead = INDEX_NONE;
    double BestD = TNumericLimits<double>::Max(), BestAheadD = BestD;
    for (const FSCLiftRequest& R : Queue)
    {
        if (R.Stop == CurrentStop) continue;
        const double D = Stops[R.Stop].S - From;
        if (FMath::Abs(D) < BestD) { BestD = FMath::Abs(D); Best = R.Stop; }
        if (Direction != 0 && D * Direction > 0 && FMath::Abs(D) < BestAheadD) { BestAheadD = FMath::Abs(D); BestAhead = R.Stop; }
    }
    return BestAhead != INDEX_NONE ? BestAhead : Best;
}
void FSCLift::BeginLeg(int32 To)
{
    GatewayRetry = INDEX_NONE;
    FromStop = CurrentStop;
    TargetStop = To;
    // The leg starts where the carriage stands (short of its stop when it rests on a surface it met) and ends at the stop,
    // or on the first blocking surface under the carriage on the way (WP-P5 ground stop).
    TOptional<double> Contact;
    FString ContactBy;
    if (double Travel = 0; Host.GroundContact && Host.GroundContact(To, Travel, ContactBy)) Contact = Travel;
    const FSCLiftLegPlan Plan = FSCLiftLegPlan::Make(S, Stops[To].S, Contact, MaxSpeed, EasingDistance, Stops);
    Direction = Stops[To].S > S ? 1 : -1;
    Leg = Plan.Profile;
    LegStartS = Plan.StartS;
    LegEndS = Plan.EndS;
    bLegContact = Plan.bContact;
    bAtContact = false;
    LegTime = 0;
    NextPass = FromStop + Direction;
    LegStartedAt = Clock;
    const double Distance = Plan.Distance;
    UE_LOGF(LogSCLift, Display, "LIFT_DEPARTED lift=%d from=%d to=%d dist_m=%.3f predicted_s=%.3f peak_v=%.3f t=%.3f", Id, FromStop, To, Distance,
           Leg.Duration(), Leg.PeakSpeed, Clock);
    if (Plan.bContact)
        UE_LOGF(LogSCLift, Display,
               "LIFT_GROUND_CONTACT lift=%d stop=%d authored_z=%.1f contact_z=%.1f authored_dist_m=%.3f dist_m=%.3f authored_s=%.3f predicted_s=%.3f by=%ls t=%.3f",
               Id, To, Stops[To].ZCm, ZAt(Plan.EndS), Plan.AuthoredDistance, Plan.Distance,
               FSCLiftLegPlan::Make(Plan.StartS, Stops[To].S, {}, MaxSpeed, EasingDistance, Stops).Profile.Duration(), Leg.Duration(), *ContactBy, Clock);
    OnDeparted.Broadcast(FromStop);
    CurrentStop = INDEX_NONE;
    SetState(ESCLiftState::Moving);
    Phase(TEXT("Start"));
}
void FSCLift::Arrive()
{
    const double Distance = Leg.Distance;
    CurrentStop = TargetStop;
    TargetStop = INDEX_NONE;
    MoveTo(LegEndS); // the stop, or the surface the leg met (arrival all the same: doors, events, logs)
    bAtContact = bLegContact;
    V = 0;
    SpeedPhase = ESCLiftSpeedPhase::None;
    UE_LOGF(LogSCLift, Display, "LIFT_ARRIVED lift=%d stop=%d name=\"%ls\" t_leg=%.3f predicted_s=%.3f dist_m=%.3f z_cm=%.1f contact=%d t=%.3f", Id,
           CurrentStop, *Stops[CurrentStop].Name, LegTime, Leg.Duration(), Distance, ZAt(S), bAtContact, Clock);
    Phase(TEXT("Stop"));
    SetState(ESCLiftState::Idle);
    OnArrived.Broadcast(CurrentStop);
    if (Host.Emit) Host.Emit(EntityId, FName(*FString::Printf(TEXT("Arrived at %d"), CurrentStop)));
    CancelStop(CurrentStop);
    IdleSince = Clock;
    OpenDoors();
}
void FSCLift::Tick(double DeltaSeconds)
{
    if (DeltaSeconds <= 0 || Stops.Num() < 2) return;
    Clock += DeltaSeconds;
    StateTime += DeltaSeconds;
    switch (State)
    {
    case ESCLiftState::PoweredDown:
    case ESCLiftState::Idle:
    case ESCLiftState::Open:
    {
        if (!Queue.IsEmpty() && !bPoweredUp) { bPoweredUp = true; Phase(TEXT("PowerUp")); }
        if (Queue.ContainsByPredicate([&](const FSCLiftRequest& R) { return R.Stop == CurrentStop; }))
        {
            // Called where it stands: only the doors open (cleared at once when they already are).
            CancelStop(CurrentStop);
            OpenDoors();
            break;
        }
        if (Queue.IsEmpty())
        {
            if (bPoweredUp && IdlingPeriod > 0 && Clock - IdleSince >= IdlingPeriod)
            {
                bPoweredUp = false; // an event only: the doors stay as they are
                Phase(TEXT("PowerDown"));
                if (State == ESCLiftState::Idle) SetState(ESCLiftState::PoweredDown);
            }
            break;
        }
        if (State == ESCLiftState::Open)
        {
            // Doors open: the dwell (OpenWaitTime since they opened) and the batching wait (QueueWaitTime since the first
            // request) both pass before the doors close (WP-P5 Q2, a reading).
            if (Clock - OpenedAt < OpenWaitTime || Clock - Queue[0].Time < QueueWaitTime) break;
            CloseDoors();
            break;
        }
        TargetStop = ChooseTarget();
        if (TargetStop != INDEX_NONE) SetState(ESCLiftState::WaitingForGateway);
        break;
    }
    case ESCLiftState::Closing:
    {
        if (DoorsAt(CurrentStop, false, /*bRetry=*/true) || !DoorsSettled(CurrentStop, false)) break;
        // Never leave with a door open: one that stayed open (no Close clip) blocks the leg, and the lift stands open.
        FString StuckOpen;
        auto Check = [&](const FSCLiftDoor& Door) {
            if (const USCRigComponent* Rig = Door.Rig.Get(); Rig && DoorKnown(Rig) && Host.IsDoorOpen && Host.IsDoorOpen(Rig)) StuckOpen = Door.EntityId;
        };
        for (const FSCLiftDoor& Door : Gate) Check(Door);
        for (const FSCLiftDoor& Door : Stops[CurrentStop].LandingDoors) Check(Door);
        if (!StuckOpen.IsEmpty())
        {
            UE_LOGF(LogSCLift, Display, "LIFT_BLOCKED lift=%d by=%ls reason=door_did_not_close stop=%d t=%.3f", Id, *StuckOpen, CurrentStop, Clock);
            while (!Queue.IsEmpty()) CancelStop(Queue.Last().Stop);
            OpenedAt = Clock;
            SetState(ESCLiftState::Open);
            break;
        }
        UE_LOGF(LogSCLift, Display, "LIFT_DOOR lift=%d stop=%d close done=1 t=%.3f", Id, CurrentStop, Clock);
        OnDoors.Broadcast(CurrentStop, ESCLiftDoorState::Closed);
        if (Host.Emit && !CloseInnerDoorFinished.IsNone()) Host.Emit(EntityId, CloseInnerDoorFinished);
        TargetStop = ChooseTarget();
        SetState(TargetStop == INDEX_NONE ? ESCLiftState::Idle : ESCLiftState::WaitingForGateway);
        break;
    }
    case ESCLiftState::WaitingForGateway:
    {
        if (!Stops.IsValidIndex(TargetStop)) { SetState(ESCLiftState::Idle); break; }
        auto Block = [&](const FString& By, const TCHAR* Reason) {
            UE_LOGF(LogSCLift, Display, "LIFT_BLOCKED lift=%d by=%ls reason=%ls from=%d to=%d t=%.3f", Id, *By, Reason, CurrentStop, TargetStop, Clock);
            const int32 Blocked = TargetStop;
            TargetStop = INDEX_NONE;
            CancelStop(Blocked);
            SetState(ESCLiftState::Idle);
        };
        // Never leave with the gate or the stop's landing door open (a door opened apart from the lift's own handshake).
        FString StuckOpen;
        if (DoorsOpenAt(CurrentStop, StuckOpen))
        {
            if (!StuckOpen.IsEmpty()) { Block(StuckOpen, TEXT("door_did_not_close")); break; }
            DoorsAt(CurrentStop, false, /*bRetry=*/StateTime > DeltaSeconds + UE_SMALL_NUMBER);
            break;
        }
        // What stands in the leg: the carriage's collision swept along it (the host), else the gateway doors in its span
        // (WP-P5 section 5 step 3). A door on the way that is moving is waited for; a closed one is reopened once by the
        // links of the requests for the target (the ground call opened the hatch, `Arrived at 2` closed it since); anything
        // else blocks the leg.
        FString By;
        FSCLiftHost::ELeg Way = FSCLiftHost::ELeg::Clear;
        if (Host.SweepLeg)
            Way = Host.SweepLeg(CurrentStop, TargetStop, By);
        else
        {
            const double Lo = FMath::Min(Stops[CurrentStop].ZCm, Stops[TargetStop].ZCm), Hi = FMath::Max(Stops[CurrentStop].ZCm, Stops[TargetStop].ZCm);
            for (const FSCLiftDoor& Door : GatewayDoors)
            {
                const USCRigComponent* Rig = Door.Rig.Get();
                if (!Rig || Door.ZCm <= Lo || Door.ZCm >= Hi) continue;
                if (Host.IsDoorMoving && Host.IsDoorMoving(Rig)) { Way = FSCLiftHost::ELeg::Wait; continue; }
                if (!DoorKnown(Rig) || (Host.IsDoorOpen && !Host.IsDoorOpen(Rig))) { Way = FSCLiftHost::ELeg::Blocked; By = Door.EntityId; break; }
            }
        }
        if (Way == FSCLiftHost::ELeg::Wait) break;
        if (Way == FSCLiftHost::ELeg::Blocked)
        {
            int32 Reopened = 0;
            if (GatewayRetry != TargetStop && Host.RedeliverDoors)
                for (const FSCLiftRequest& R : Queue)
                    if (R.Stop == TargetStop) Reopened += Host.RedeliverDoors(R.Source, R.Interaction);
            GatewayRetry = TargetStop;
            if (Reopened)
            {
                UE_LOGF(LogSCLift, Display, "LIFT_GATEWAY lift=%d reopened=%d by_request_links=1 blocked_by=%ls to=%d t=%.3f", Id, Reopened, *By,
                       TargetStop, Clock);
                break;
            }
            Block(By, TEXT("in_the_way"));
            break;
        }
        BeginLeg(TargetStop);
        break;
    }
    case ESCLiftState::Moving:
    {
        LegTime += DeltaSeconds;
        const double T = FMath::Min(LegTime, Leg.Duration());
        V = Direction * Leg.VelocityAt(T);
        const ESCLiftSpeedPhase P = Leg.PhaseAt(T);
        if (P != SpeedPhase && P != ESCLiftSpeedPhase::None)
        {
            SpeedPhase = P;
            Phase(PhaseName(P));
        }
        MoveTo(LegStartS + Direction * Leg.PositionAt(T));
        while (Stops.IsValidIndex(NextPass) && NextPass != TargetStop && (S - Stops[NextPass].S) * Direction >= 0)
        {
            UE_LOGF(LogSCLift, Display, "LIFT_PASSED lift=%d stop=%d t=%.3f", Id, NextPass, Clock);
            OnPassed.Broadcast(NextPass);
            NextPass += Direction;
        }
        if (LegTime >= Leg.Duration()) Arrive();
        break;
    }
    case ESCLiftState::Opening:
        if (DoorsAt(CurrentStop, true, /*bRetry=*/true) || !DoorsSettled(CurrentStop, true)) break;
        UE_LOGF(LogSCLift, Display, "LIFT_DOOR lift=%d stop=%d open done=1 t=%.3f", Id, CurrentStop, Clock);
        OnDoors.Broadcast(CurrentStop, ESCLiftDoorState::Open);
        if (Host.Emit && !OpenInnerDoorFinished.IsNone()) Host.Emit(EntityId, OpenInnerDoorFinished);
        OpenedAt = Clock;
        IdleSince = Clock;
        SetState(ESCLiftState::Open);
        break;
    }
}
bool FSCLift::IsIdle() const
{
    const bool bRest = State == ESCLiftState::Idle || State == ESCLiftState::Open || State == ESCLiftState::PoweredDown;
    if (!bRest || !Queue.IsEmpty()) return false;
    // At rest the doors may hold a preview pose. Movement, including that of a gateway, still keeps the lift busy.
    auto Moving = [&](const FSCLiftDoor& Door) {
        const USCRigComponent* Rig = Door.Rig.Get();
        return Rig && Host.IsDoorMoving && Host.IsDoorMoving(Rig);
    };
    return !Gate.ContainsByPredicate(Moving) && !GatewayDoors.ContainsByPredicate(Moving) &&
        (!Stops.IsValidIndex(CurrentStop) || !Stops[CurrentStop].LandingDoors.ContainsByPredicate(Moving));
}
bool FSCLift::DoorsOpenAt(int32 Stop, FString& OutStuck) const
{
    // Departure needs closed doors. A door without a playable order can only block when known open.
    OutStuck.Reset();
    bool bAny = false;
    auto Check = [&](const FSCLiftDoor& Door) {
        const USCRigComponent* Rig = Door.Rig.Get();
        if (!Rig) return;
        const bool bMoving = Host.IsDoorMoving && Host.IsDoorMoving(Rig);
        const bool bOpen = Host.IsDoorOpen && Host.IsDoorOpen(Rig);
        const bool bKnown = DoorKnown(Rig);
        const bool bInert = Inert.Contains(Rig);
        bAny |= bKnown ? bMoving || bOpen : !bInert;
        if (bKnown && bOpen && !bMoving && bInert) OutStuck = Door.EntityId;
    };
    if (!Stops.IsValidIndex(Stop)) return false;
    for (const FSCLiftDoor& Door : Gate) Check(Door);
    for (const FSCLiftDoor& Door : Stops[Stop].LandingDoors) Check(Door);
    return bAny;
}
bool FSCLift::NeedsTick() const
{
    return !IsIdle() || (bPoweredUp && IdlingPeriod > 0);
}
bool FSCLift::ReceiveCarriage(FName Slot, const FString& Source, FName SourceSlot)
{
    int32 Stop, Dir;
    if (FSCInteractionNetwork::StopSlot(Slot, Stop, Dir)) return Dir == 0 ? RequestStop(Stop, Source, SourceSlot) : Call(Stop, Dir, Source, SourceSlot);
    if (Slot == OpenInnerDoor) return OpenDoors();
    if (Slot == CloseAllDoors) return CloseDoors();
    return false;
}
bool FSCLift::ReceiveNode(int32 Stop, FName Slot, const FString& Source, FName SourceSlot)
{
    if (!Stops.IsValidIndex(Stop)) return false;
    static const FName Ascent(TEXT("AscentRequest")), Descent(TEXT("DescentRequest")), Open(TEXT("DoorOpen")), Close(TEXT("DoorClose")), Cancel(TEXT("CancelStop"));
    if (Slot == Ascent || Slot == Descent) return Call(Stop, Slot == Ascent ? 1 : -1, Source, SourceSlot);
    if (Slot == Open || Slot == Close)
    {
        // The landing door at a stop opens and closes with the carriage there (WP-P5 §6); elsewhere the input is ignored.
        if (Stop != CurrentStop)
        {
            UE_LOGF(LogSCLift, Display, "LIFT_IGNORED lift=%d stop=%d slot=%ls source=%ls reason=carriage_at_%d", Id, Stop, *Slot.ToString(), *Source,
                   CurrentStop);
            return false;
        }
        return Slot == Open ? OpenDoors() : CloseDoors();
    }
    if (Slot == Cancel) return CancelStop(Stop);
    return false;
}
FString FSCLift::Describe() const
{
    TArray<FString> Q;
    for (const FSCLiftRequest& R : Queue) Q.Add(FString::FromInt(R.Stop));
    return FString::Printf(TEXT("lift=%d s_m=%.3f z_cm=%.1f v=%.3f state=%s phase=%s at=%d target=%d queue=[%s] contact=%d"), Id, S, ZAt(S), V,
                           LexToString(State), LexToString(SpeedPhase), CurrentStop, TargetStop, *FString::Join(Q, TEXT(",")), bAtContact);
}

// ---------------------------------------------------------------------------------------------------------- network
FSCSavedLift FSCLift::Save() const
{
    FSCSavedLift Out;
    Out.EntityId = EntityId;
    Out.EntityName = EntityName;
    Out.ClassName = ClassName;
    Out.Interior = Interior;
    Out.Id = Id;
    Out.MaxSpeed = MaxSpeed;
    Out.EasingDistance = EasingDistance;
    Out.OpenWaitTime = OpenWaitTime;
    Out.QueueWaitTime = QueueWaitTime;
    Out.IdlingPeriod = IdlingPeriod;
    Out.OpenInnerDoor = OpenInnerDoor;
    Out.OpenInnerDoorFinished = OpenInnerDoorFinished;
    Out.CloseAllDoors = CloseAllDoors;
    Out.CloseInnerDoorFinished = CloseInnerDoorFinished;
    Out.Stops = Stops;
    Out.Gate = Gate;
    Out.GatewayDoors = GatewayDoors;
    Out.Riders = Riders;
    Out.RestStop = RestStop;
    Out.PanelStyle = PanelStyle;
    Out.Anchor = Anchor;
    Out.AnchorBase = AnchorBase;
    Out.CarriageAnchor = CarriageAnchor;
    Out.State = State;
    Out.CurrentStop = CurrentStop;
    Out.S = S;
    Out.bAtContact = bAtContact;
    Out.bPoweredUp = bPoweredUp;
    Out.Direction = Direction;
    Out.IdleSeconds = FMath::Max(0.0, Clock - IdleSince);
    for (const TWeakObjectPtr<const USCRigComponent>& Rig : Inert) Out.Inert.Add(const_cast<USCRigComponent*>(Rig.Get()));
    return Out;
}
void FSCLift::Restore(const FSCSavedLift& Saved)
{
    EntityId = Saved.EntityId;
    EntityName = Saved.EntityName;
    ClassName = Saved.ClassName;
    Interior = Saved.Interior;
    Id = Saved.Id;
    MaxSpeed = Saved.MaxSpeed;
    EasingDistance = Saved.EasingDistance;
    OpenWaitTime = Saved.OpenWaitTime;
    QueueWaitTime = Saved.QueueWaitTime;
    IdlingPeriod = Saved.IdlingPeriod;
    OpenInnerDoor = Saved.OpenInnerDoor;
    OpenInnerDoorFinished = Saved.OpenInnerDoorFinished;
    CloseAllDoors = Saved.CloseAllDoors;
    CloseInnerDoorFinished = Saved.CloseInnerDoorFinished;
    Stops = Saved.Stops;
    Gate = Saved.Gate;
    GatewayDoors = Saved.GatewayDoors;
    Riders = Saved.Riders;
    RestStop = Saved.RestStop;
    PanelStyle = Saved.PanelStyle;
    Anchor = Saved.Anchor;
    AnchorBase = Saved.AnchorBase;
    CarriageAnchor = Saved.CarriageAnchor;
    // At rest where it was saved (its anchor is saved in that pose): a lift saved at a stop stays there; one saved between
    // stops (in motion: no current stop) rests at the stop nearest its path position, its carriage moved there. Mid-
    // handshake states become idle; open and powered-down stay.
    S = Saved.S;
    V = 0;
    bAtContact = Saved.bAtContact;
    CurrentStop = Saved.CurrentStop;
    if (!Stops.IsValidIndex(CurrentStop))
    {
        CurrentStop = RestStop;
        for (int32 I = 0; I < Stops.Num(); ++I)
            if (FMath::Abs(Stops[I].S - S) < FMath::Abs(Stops[CurrentStop].S - S)) CurrentStop = I;
        bAtContact = false;
        if (Stops.IsValidIndex(CurrentStop)) MoveTo(Stops[CurrentStop].S);
    }
    State = Saved.State == ESCLiftState::PoweredDown || Saved.State == ESCLiftState::Open ? Saved.State : ESCLiftState::Idle;
    bPoweredUp = Saved.bPoweredUp && State != ESCLiftState::PoweredDown;
    Direction = Saved.Direction;
    Inert.Reset();
    for (const TWeakObjectPtr<USCRigComponent>& Rig : Saved.Inert) Inert.Add(Rig.Get());
    SpeedPhase = ESCLiftSpeedPhase::None;
    TargetStop = FromStop = INDEX_NONE;
    Queue.Reset();
    Clock = LegTime = StateTime = 0;
    OpenedAt = State == ESCLiftState::Open ? 0 : -1;
    IdleSince = -Saved.IdleSeconds; // Clock restarts at 0: its idle time carries on
    LegStartedAt = -1;
    LegStartS = LegEndS = S;
}
FSCInteractionNetwork::FEndpoint& FSCInteractionNetwork::At(int32 Interior, const FString& EntityId)
{
    if (!Interiors.IsValidIndex(Interior)) Interiors.SetNum(Interior + 1);
    return Interiors[Interior].Entities.FindOrAdd(EntityId);
}
const FSCInteractionNetwork::FEndpoint* FSCInteractionNetwork::Find(int32 Interior, const FString& EntityId) const
{
    return Interiors.IsValidIndex(Interior) ? Interiors[Interior].Entities.Find(EntityId) : nullptr;
}
int32 FSCInteractionNetwork::InteriorOf(const FString& EntityId) const
{
    for (int32 I = 0; I < Interiors.Num(); ++I)
        if (Interiors[I].Entities.Contains(EntityId)) return I;
    return INDEX_NONE;
}
TArray<FSCInteractionNetwork::FDelivery> FSCInteractionNetwork::Route(int32 Interior, const FString& SourceEntityId, FName Interaction,
                                                                      int32 Depth, bool* bTooDeep) const
{
    TArray<FDelivery> Out;
    if (bTooDeep) *bTooDeep = false;
    int32 Branches = 0;
    auto Visit = [&](auto&& Self, const FString& Id, FName Slot, int32 AtDepth, int32 FirstLink) -> void {
        if (AtDepth > MaxRouteDepth)
        {
            if (bTooDeep) *bTooDeep = true;
            return;
        }
        const FEndpoint* Source = Find(Interior, Id);
        if (!Source) return;
        for (const FSCInteractionLink& Link : Source->Links)
        {
            if (Link.SourceSlot != Slot) continue;
            const int32 Branch = AtDepth == Depth ? Branches++ : FirstLink;
            const FEndpoint* Target = Find(Interior, Link.TargetEntityId);
            if (Target && Target->bForwardsPortLinks && !Target->DoorRig.IsValid() && Target->Lift == INDEX_NONE && Target->LiftOfNode == INDEX_NONE)
                Self(Self, Link.TargetEntityId, Link.TargetSlot, AtDepth + 1, Branch);
            else
                Out.Add({Interior, Id, Link.TargetEntityId, Slot, Link.TargetSlot, Branch, AtDepth});
        }
    };
    Visit(Visit, SourceEntityId, Interaction, Depth, INDEX_NONE);
    return Out;
}
bool FSCInteractionNetwork::DoorVerb(FName Slot, bool& bOpen, bool& bToggle)
{
    const FString S = Slot.ToString();
    bToggle = S == TEXT("Toggle");
    bOpen = S == TEXT("Open") || S == TEXT("OpenSelf") || S == TEXT("OpenTrigger");
    return bToggle || bOpen || S == TEXT("Close") || S == TEXT("CloseSelf") || S == TEXT("CloseTrigger");
}
int32 FSCInteractionNetwork::CallOf(FName TargetSlot, int32 NodeStop)
{
    int32 Stop = INDEX_NONE, Direction = 0;
    if (NodeStop == INDEX_NONE) return StopSlot(TargetSlot, Stop, Direction) ? Stop : INDEX_NONE;
    static const FName Ascent(TEXT("AscentRequest")), Descent(TEXT("DescentRequest"));
    return TargetSlot == Ascent || TargetSlot == Descent ? NodeStop : INDEX_NONE;
}

bool FSCInteractionNetwork::StopSlot(FName Slot, int32& Stop, int32& Direction)
{
    const FString S = Slot.ToString();
    for (const auto& [Prefix, Dir] : {TPair<const TCHAR*, int32>(TEXT("From Elevator call "), 0), {TEXT("Request descent from "), -1},
                                      {TEXT("Request ascent from "), 1}})
        if (S.StartsWith(Prefix) && S.Mid(FCString::Strlen(Prefix)).IsNumeric())
        {
            Stop = FCString::Atoi(*S.Mid(FCString::Strlen(Prefix)));
            Direction = Dir;
            return true;
        }
    return false;
}
