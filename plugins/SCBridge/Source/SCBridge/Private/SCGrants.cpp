// WP-N5b: the arbiter registry, the immediate and denying arbiters and the persistent resource ids (SCGrants.h).
#include "SCGrants.h"
#include "Cargo/SCCargoRecords.h"
#include "SCLift.h"
#include "SCRigComponent.h"
#include "SCShipLinkSubsystem.h"
#include "SCVehicle.h"
#include "SCVehicleInstances.h"
#include "SCViewerSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCGrants, Log, All);

namespace
{
/** Grants everything inside the call: the viewer, commandlets and explicit opt-outs (-UCNoGrants). */
class FImmediateArbiter final : public ISCArbiter
{
public:
    bool IsShared() const override { return false; }
    uint64 Actor() const override { return 0; }
    uint64 Claim(const FSCGrantKey& Key, FSCGrantDone Done, FSCGrantLost) override
    {
        Held.Add(Key);
        return Finish(Done);
    }
    uint64 Release(const FSCGrantKey& Key, FSCGrantDone Done) override
    {
        Held.Remove(Key);
        return Finish(Done);
    }
    uint64 Use(const FSCGrantKey&, int64 Value, FSCGrantDone Done) override { return Finish(Done, Value); }
    uint64 Write(const FSCGrantKey&, int64 Value, FSCGrantDone Done) override { return Finish(Done, Value); }
    uint64 WriteAt(const FSCGrantKey&, int64 Value, uint64, FSCGrantDone Done) override { return Finish(Done, Value); }
    bool Holds(const FSCGrantKey& Key) const override { return Held.Contains(Key); }
    bool Verify(const FSCGrantKey& Key) const override { return Held.Contains(Key); }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override
    {
        return [](const FSCGrantKey& Key, FSCGrantDone Done) { return SCGrants::Immediate().Release(Key, MoveTemp(Done)); };
    }
    bool Read(const FSCGrantKey&, FSCGrantView&) const override { return false; }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}

private:
    static uint64 Finish(const FSCGrantDone& Done, int64 Value = 0)
    {
        FSCGrantOutcome O;
        O.bGranted = O.bImmediate = true;
        O.Value = Value;
        if (Done) Done(O);
        return 0;
    }
    TSet<FSCGrantKey> Held;
};

/** Refuses everything inside the call: shared grants are configured but their session is not open (fail closed); or, the
 *  gate (review r4 #4, #5), a ship whose placement is not registered yet or is being torn down takes no new claim. */
class FDenyingArbiter final : public ISCArbiter
{
public:
    explicit FDenyingArbiter(bool bInGate = false) : bGate(bInGate) {}
    bool IsShared() const override { return true; }
    uint64 Actor() const override { return 0; }
    uint64 Claim(const FSCGrantKey& Key, FSCGrantDone Done, FSCGrantLost) override { return Refuse(Key, Done); }
    uint64 Release(const FSCGrantKey& Key, FSCGrantDone Done) override { return Refuse(Key, Done); }
    uint64 Use(const FSCGrantKey& Key, int64, FSCGrantDone Done) override { return Refuse(Key, Done); }
    uint64 Write(const FSCGrantKey& Key, int64, FSCGrantDone Done) override { return Refuse(Key, Done); }
    uint64 WriteAt(const FSCGrantKey& Key, int64, uint64, FSCGrantDone Done) override { return Refuse(Key, Done); }
    bool Holds(const FSCGrantKey&) const override { return false; }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override
    {
        return [this](const FSCGrantKey& Key, FSCGrantDone Done) { return Release(Key, MoveTemp(Done)); }; // a static instance
    }
    bool Read(const FSCGrantKey&, FSCGrantView&) const override { return false; }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}

private:
    uint64 Refuse(const FSCGrantKey& Key, const FSCGrantDone& Done)
    {
        if (bGate)
        {
            UE_LOG(LogSCGrants, Display, TEXT("GRANTS_GATED %s %016llx refused: the ship's placement is not registered yet or is being torn down"),
                   SCGrants::KindName(Key.Kind), (unsigned long long)Key.Id);
        }
        else if (++Refusals <= 8 || Refusals % 100 == 0)
        {
            UE_LOG(LogSCGrants, Error, TEXT("GRANTS_UNAVAILABLE %s %016llx refused (refusals=%d): the grant session is not open"),
                   SCGrants::KindName(Key.Kind), (unsigned long long)Key.Id, Refusals);
        }
        // Review r10 #8 (I4): the gate's refusal is a known local refusal, never "unknown" (no session's is unknown).
        FSCGrantOutcome O;
        O.bImmediate = true;
        O.bRefusedLocally = bGate;
        O.bUnknown = !bGate;
        if (Done) Done(O);
        return 0;
    }
    int32 Refusals = 0;
    bool bGate = false;
};

FImmediateArbiter& ImmediateArbiter()
{
    static FImmediateArbiter A;
    return A;
}
FDenyingArbiter& DenyingArbiter()
{
    static FDenyingArbiter A;
    return A;
}
FDenyingArbiter& GateArbiter()
{
    static FDenyingArbiter A(/*bGate=*/true);
    return A;
}
TFunction<ISCArbiter*(const UObject*)>& Provider()
{
    static TFunction<ISCArbiter*(const UObject*)> P;
    return P;
}
} // namespace

namespace SCGrants
{
ISCArbiter& Immediate() { return ImmediateArbiter(); }
ISCArbiter& Denying() { return DenyingArbiter(); }

ISCArbiter& For(const UObject* WorldContext)
{
    if (Provider())
        if (ISCArbiter* A = Provider()(WorldContext)) return *A;
    return ImmediateArbiter();
}

ISCArbiter& For(const ASCVehicle* Ship)
{
    if (Ship && IsLocal(*Ship)) return ImmediateArbiter();
    return For(static_cast<const UObject*>(Ship));
}

TFunction<bool(const UObject*)>& StrictQuery()
{
    static TFunction<bool(const UObject*)> Q;
    return Q;
}
bool IsBundleWorld(const UObject* WorldContext) { return StrictQuery() && WorldContext && StrictQuery()(WorldContext); }
void SetStrictQuery(TFunction<bool(const UObject*)> Query) { StrictQuery() = MoveTemp(Query); }
void ClearStrictQuery() { StrictQuery() = nullptr; }
TFunction<bool(const UObject*)> GetStrictQuery() { return StrictQuery(); }
TFunction<bool(const UObject*, uint64)>& AdmissionQuery()
{
    static TFunction<bool(const UObject*, uint64)> Query;
    return Query;
}
void SetAdmissionQuery(TFunction<bool(const UObject*, uint64)> Query) { AdmissionQuery() = MoveTemp(Query); }
void ClearAdmissionQuery() { AdmissionQuery() = nullptr; }
TFunction<bool(const UObject*, TFunction<void()>&)>& AnswerSink()
{
    static TFunction<bool(const UObject*, TFunction<void()>&)> Sink;
    return Sink;
}
void SetAnswerSink(TFunction<bool(const UObject*, TFunction<void()>&)> Sink) { AnswerSink() = MoveTemp(Sink); }
void ClearAnswerSink() { AnswerSink() = nullptr; }
void PostAnswer(const UObject* WorldContext, TFunction<void()> Answer)
{
    if (!Answer) return;
    if (AnswerSink() && AnswerSink()(WorldContext, Answer)) return;
    Answer(); // no owner with a delivery point (a world without the game's session): answered now
}

FSCGrantKey DoorKey(const ASCVehicle& Ship, int32 Door)
{
    Door = Ship.OrderedDoor(Door); // a loading platform is one door, its platform's (as DoorId)
    if (const uint64 H = Ship.RegisteredHandle(); H && Door >= 0) return {ESCGrantKind::ShipDoor, (H << 24) | uint64(uint32(Door))}; // r10 #5
    return {ESCGrantKind::Door, DoorId(Ship, Door)};
}
FSCGrantKey LiftKey(const ASCVehicle& Ship, int32 Lift)
{
    if (const uint64 H = Ship.RegisteredHandle(); H && Lift >= 0) return {ESCGrantKind::ShipLift, (H << 24) | uint64(uint32(Lift))}; // r10 #5
    return {ESCGrantKind::Lift, LiftId(Ship, Lift)};
}
FString SeatPoseId(const ASCVehicle& Ship, int32 Child)
{
    if (!Ship.Manifest.Children.IsValidIndex(Child) || !Ship.Manifest.Children[Child].Seat.IsSet()) return FString();
    const FSCSceneInstance& I = Ship.Manifest.Children[Child];
    return FString::Printf(TEXT("child/%d:%s/%s"), Child, *I.EntityName, *I.Seat->Attachment.ToString());
}

#if WITH_DEV_AUTOMATION_TESTS
TFunction<bool(const ASCVehicle&)>& EnvironmentForTests()
{
    static TFunction<bool(const ASCVehicle&)> Hook;
    return Hook;
}
#endif

bool IsEnvironment(const ASCVehicle& Ship)
{
#if WITH_DEV_AUTOMATION_TESTS
    if (EnvironmentForTests() && EnvironmentForTests()(Ship)) return true;
#endif
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&Ship);
    return Viewer && Viewer->GetEnvironment() == &Ship;
}

ISCArbiter& For(const ASCVehicle& Ship, ESCGrantKind Kind)
{
    if (Kind == ESCGrantKind::Pad || Kind == ESCGrantKind::Garage) return For(static_cast<const UObject*>(&Ship));
    // A registered canonical incarnation (WP-F9 §4): its seats, doors and lifts are its handle's, the world's arbiter.
    if (Ship.RegisteredHandle()) return For(static_cast<const UObject*>(&Ship));
    if (IsBundleWorld(&Ship))
    {
        // An environment's doors stay shared (request-path keys, WP-N5), its lifts are local until WP-F8 Part B's
        // canonical lifts (§4.3: a strict actor cannot key UC_LIFT).
        if (IsEnvironment(Ship)) return Kind == ESCGrantKind::Lift ? ImmediateArbiter() : For(static_cast<const UObject*>(&Ship));
        // Ships Unreal places have no canonical incarnation in PR 1 (§3.7): local for their seats, doors and lifts.
        return ImmediateArbiter();
    }
    return For(&Ship);
}

bool RefusesNew(const ASCVehicle& Ship)
{
    // Review r8 (I5): registering (no handle yet) or leaving refuses; a registered ship asks the application's predicate.
    if (Ship.GrantGate != ESCGrantGate::Open) return true;
    const uint64 Handle = Ship.RegisteredHandle();
    return Handle && AdmissionQuery() && !AdmissionQuery()(&Ship, Handle);
}
ISCArbiter& ForNew(const ASCVehicle* Ship) { return Ship && RefusesNew(*Ship) ? GateArbiter() : For(Ship); }
ISCArbiter& ForNew(const ASCVehicle& Ship, ESCGrantKind Kind) { return RefusesNew(Ship) ? GateArbiter() : For(Ship, Kind); }

bool IsLocal(const ASCVehicle& Ship)
{
    ShipId(Ship); // assigns the id (and whether it is persistent) once
    if (Ship.RegisteredHandle()) return false; // a registered canonical incarnation (WP-F9 §4) of the current session
    if (!Ship.GrantShipId || Ship.bGrantLocal) return true; // not assigned yet (an instance still being placed): local for now
    // WP-F9 §3.7: in a bundle world an Unreal-placed ship is local (the environment's doors stay shared: For(Ship, Kind)).
    return IsBundleWorld(&Ship) && !IsEnvironment(Ship);
}


void SetProvider(TFunction<ISCArbiter*(const UObject* WorldContext)> InProvider) { Provider() = MoveTemp(InProvider); }
void ClearProvider() { Provider() = nullptr; }
TFunction<ISCArbiter*(const UObject*)> GetProvider() { return Provider(); }

uint64 Id(const TCHAR* Kind, const FString& Key)
{
    const FTCHARToUTF8 Utf8(*(FString(Kind) + TEXT(":") + Key).ToLower());
    uint64 H = 14695981039346656037ull;
    for (int32 I = 0; I < Utf8.Length(); ++I)
    {
        H ^= uint8(Utf8.Get()[I]);
        H *= 1099511628211ull;
    }
    return H ? H : 1;
}

uint64 FleetShipId(FName Owner, const FString& Entity)
{
    return Id(TEXT("ship"), FString::Printf(TEXT("fleet:%s:%s"), *Owner.ToString(), *USCViewerSubsystem::EntityName(Entity)));
}

uint64 ShipId(const ASCVehicle& Ship)
{
    if (Ship.GrantShipId) return Ship.GrantShipId;
    // Assigned now and kept: later spawns, removals and owner changes leave it as it is.
    uint64 Assigned = 0;
    FString Source;
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&Ship);
    if (Viewer && Viewer->GetEnvironment() == &Ship)
    {
        Assigned = Id(TEXT("environment"), Viewer->GetEnvironmentRequest());
        Source = TEXT("environment");
    }
    else if (Viewer)
    {
        const TArray<FSCVehicleInstanceInfo> Instances = Viewer->GetVehicleInstances();
        const FSCVehicleInstanceInfo* Mine = Instances.FindByPredicate([&](const FSCVehicleInstanceInfo& I) { return I.Actor.Get() == &Ship; });
        // Not registered as an instance yet (still being imported or placed): its placer may still give it an identity.
        // Local for now, and nothing is kept.
        if (!Mine) return Id(TEXT("ship"), TEXT("local:") + Ship.Manifest.Root.EntityName + TEXT(":") + Ship.GetName());
    }
    // No placer gave it an identity (an ad-hoc spawn, a local tool): it is local. Its id (entity and actor name) names it
    // in this game instance only, and its seats, doors and lifts never go to a shared arbiter (For(Ship)): two instances
    // with different spawn histories can never meet on its keys.
    const bool bLocal = !Assigned;
    if (bLocal)
    {
        Assigned = Id(TEXT("ship"), TEXT("local:") + Ship.Manifest.Root.EntityName + TEXT(":") + Ship.GetName());
        Source = TEXT("local");
    }
    ASCVehicle& Mutable = const_cast<ASCVehicle&>(Ship);
    Mutable.GrantShipId = Assigned;
    Mutable.bGrantLocal = bLocal;
    UE_LOG(LogSCGrants, Display, TEXT("GRANT_SHIP_ID ship=%016llx source=%s local=%d entity=%s"), (unsigned long long)Assigned, *Source, bLocal,
           *Ship.Manifest.Root.EntityName);
    return Assigned;
}

uint64 SeatId(uint64 Ship, const FString& SeatPortKey) { return Id(TEXT("seat"), FString::Printf(TEXT("%016llx:%s"), (unsigned long long)Ship, *SeatPortKey)); }

namespace
{
// A door rig's place on its ship: its port path, else its owner entity (the instance's entity name).
FString DoorPlace(const ASCVehicle& Ship, int32 Door)
{
    const FSCDoorInteraction& D = Ship.Doors[Door];
    FString Where;
    for (const auto& [Port, Rig] : Ship.PortRigs)
        if (D.Rig && Rig.Get() == D.Rig.Get() && (Where.IsEmpty() || Port < Where)) Where = Port;
    if (Where.IsEmpty()) Where = D.Rig ? D.Rig->OwnerEntity : FString::Printf(TEXT("#%d"), Door);
    return Where;
}
}

uint64 DoorId(const ASCVehicle& Ship, int32 Door, uint64 ShipIdHint)
{
    Door = Ship.OrderedDoor(Door);
    if (!Ship.Doors.IsValidIndex(Door)) return 0;
    const FSCDoorInteraction& D = Ship.Doors[Door];
    const FString Where = DoorPlace(Ship, Door);
    // Several instances of one door entity without a port (the C2's three corridor circle doors) share that place, fragment
    // and joint: each distinct rig among them is told apart by its order in the ship's doors (the import's, the same in
    // every game instance). Interactions of one rig keep one id; a door whose key is unique keeps the plain one.
    TArray<const USCRigComponent*, TInlineAllocator<8>> Same;
    if (D.Rig)
        for (int32 I = 0; I < Ship.Doors.Num(); ++I)
        {
            const FSCDoorInteraction& O = Ship.Doors[I];
            if (!O.Rig || Same.Contains(O.Rig.Get()) || O.Fragment != D.Fragment || O.Joint != D.Joint) continue;
            if (O.Rig.Get() != D.Rig.Get() && (O.Rig->OwnerEntity != D.Rig->OwnerEntity || DoorPlace(Ship, I) != Where)) continue;
            Same.Add(O.Rig.Get());
        }
    const int32 Nth = Same.IndexOfByKey(D.Rig.Get());
    const FString Key = FString::Printf(TEXT("%016llx:%s:%s:%s"), (unsigned long long)(ShipIdHint ? ShipIdHint : ShipId(Ship)), *Where, *D.Fragment.ToString(), *D.Joint.ToString());
    return Id(TEXT("door"), Same.Num() > 1 ? FString::Printf(TEXT("%s:%d"), *Key, Nth) : Key);
}

uint64 LiftId(const ASCVehicle& Ship, int32 Lift, uint64 ShipIdHint)
{
    if (!Ship.Lifts.IsValidIndex(Lift) || !Ship.Lifts[Lift]) return 0;
    const FSCLift& L = *Ship.Lifts[Lift];
    const FString Entity = L.EntityId.IsEmpty() ? FString::Printf(TEXT("#%d"), Lift) : L.EntityId;
    return Id(TEXT("lift"), FString::Printf(TEXT("%016llx:%d:%s"), (unsigned long long)(ShipIdHint ? ShipIdHint : ShipId(Ship)), L.Interior, *Entity));
}

uint64 PadId(const FString& Environment, const FString& Bay) { return Id(TEXT("pad"), Environment + TEXT(":") + Bay); }

uint64 FleetId(FName Owner, const FString& Entity) { return Id(TEXT("fleet"), Owner.ToString() + TEXT(":") + USCViewerSubsystem::EntityName(Entity)); }

static_assert(FSCLift::MaxQueuedStops <= LiftQueueMax, "a lift's queue must fit its published state");

int64 LiftValue(const FSCLiftIntent& Intent)
{
    auto Field = [](int32 Stop) -> uint64 { return IsEncodableLiftStop(Stop) ? uint64(Stop + 1) : 0; };
    uint64 V = Field(Intent.At) | Field(Intent.Target) << 6;
    for (int32 I = 0; I < Intent.Queue.Num() && I < LiftQueueMax; ++I) V |= Field(Intent.Queue[I]) << (12 + 6 * I);
    if (Intent.bDoorsOpen) V |= uint64(1) << 42;
    const uint64 Revision = Intent.Revision % 32767 + 1; // 1..32767: a written value is never zero
    return int64(V | Revision << 48);
}

bool DecodeLift(int64 Value, FSCLiftIntent& Out)
{
    if (Value <= 0 || !(uint64(Value) >> 48)) return false;
    const uint64 V = uint64(Value);
    Out = FSCLiftIntent();
    Out.At = int32(V & 63) - 1;
    Out.Target = int32(V >> 6 & 63) - 1;
    for (int32 I = 0; I < LiftQueueMax; ++I)
    {
        const int32 Stop = int32(V >> (12 + 6 * I) & 63) - 1;
        if (Stop < 0) break;
        Out.Queue.Add(Stop);
    }
    Out.bDoorsOpen = (V >> 42 & 1) != 0;
    Out.Revision = uint32(V >> 48 & 32767);
    return true;
}

const TCHAR* KindName(ESCGrantKind Kind)
{
    switch (Kind)
    {
    case ESCGrantKind::Seat: return TEXT("seat");
    case ESCGrantKind::Door: return TEXT("door");
    case ESCGrantKind::Pad: return TEXT("pad");
    case ESCGrantKind::Garage: return TEXT("garage");
    case ESCGrantKind::Lift: return TEXT("lift");
    case ESCGrantKind::ShipSeat: return TEXT("ship_seat");
    case ESCGrantKind::ShipDoor: return TEXT("ship_door");
    case ESCGrantKind::ShipLift: return TEXT("ship_lift");
    }
    return TEXT("unknown");
}
} // namespace SCGrants
