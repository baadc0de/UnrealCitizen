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
    bool Holds(const FSCGrantKey& Key) const override { return Held.Contains(Key); }
    bool Verify(const FSCGrantKey& Key) const override { return Held.Contains(Key); }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override
    {
        return [](const FSCGrantKey& Key) { SCGrants::Immediate().Release(Key); };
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

/** Refuses everything inside the call: shared grants are configured but their session is not open (fail closed). */
class FDenyingArbiter final : public ISCArbiter
{
public:
    bool IsShared() const override { return true; }
    uint64 Actor() const override { return 0; }
    uint64 Claim(const FSCGrantKey& Key, FSCGrantDone Done, FSCGrantLost) override { return Refuse(Key, Done); }
    uint64 Release(const FSCGrantKey& Key, FSCGrantDone Done) override { return Refuse(Key, Done); }
    uint64 Use(const FSCGrantKey& Key, int64, FSCGrantDone Done) override { return Refuse(Key, Done); }
    uint64 Write(const FSCGrantKey& Key, int64, FSCGrantDone Done) override { return Refuse(Key, Done); }
    bool Holds(const FSCGrantKey&) const override { return false; }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override
    {
        return [](const FSCGrantKey&) {};
    }
    bool Read(const FSCGrantKey&, FSCGrantView&) const override { return false; }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}

private:
    uint64 Refuse(const FSCGrantKey& Key, const FSCGrantDone& Done)
    {
        if (++Refusals <= 8 || Refusals % 100 == 0)
            UE_LOG(LogSCGrants, Error, TEXT("GRANTS_UNAVAILABLE %s %016llx refused (refusals=%d): the grant session is not open"),
                   SCGrants::KindName(Key.Kind), (unsigned long long)Key.Id, Refusals);
        FSCGrantOutcome O;
        O.bImmediate = O.bUnknown = true;
        if (Done) Done(O);
        return 0;
    }
    int32 Refusals = 0;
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

void SetProvider(TFunction<ISCArbiter*(const UObject* WorldContext)> InProvider) { Provider() = MoveTemp(InProvider); }
void ClearProvider() { Provider() = nullptr; }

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
        if (Mine && (Assigned = Viewer->GetPlacementShipId(Mine->Id))) Source = FString::Printf(TEXT("placement:%d"), Mine->Id);
        else if (Mine)
        {
            // No placer gave it one (an ad-hoc spawn): its entity and ordinal now. Local to this game instance's history.
            const FString Entity = USCViewerSubsystem::EntityName(Mine->Entity);
            int32 Ordinal = 0;
            for (const FSCVehicleInstanceInfo& I : Instances)
                Ordinal += I.Id < Mine->Id && USCViewerSubsystem::EntityName(I.Entity).Equals(Entity, ESearchCase::IgnoreCase);
            Assigned = Id(TEXT("ship"), FString::Printf(TEXT("local:%s:%d"), *Entity, Ordinal));
            Source = TEXT("local");
        }
    }
    if (!Assigned)
    {
        Assigned = Id(TEXT("ship"), TEXT("local:") + Ship.Manifest.Root.EntityName + TEXT(":") + Ship.GetName());
        Source = TEXT("actor");
    }
    const_cast<ASCVehicle&>(Ship).GrantShipId = Assigned;
    UE_LOG(LogSCGrants, Display, TEXT("GRANT_SHIP_ID ship=%016llx source=%s entity=%s"), (unsigned long long)Assigned, *Source, *Ship.Manifest.Root.EntityName);
    return Assigned;
}

uint64 SeatId(uint64 Ship, const FString& SeatPortKey) { return Id(TEXT("seat"), FString::Printf(TEXT("%016llx:%s"), (unsigned long long)Ship, *SeatPortKey)); }

uint64 DoorId(const ASCVehicle& Ship, int32 Door, uint64 ShipIdHint)
{
    if (!Ship.Doors.IsValidIndex(Door)) return 0;
    const FSCDoorInteraction& D = Ship.Doors[Door];
    FString Where;
    for (const auto& [Port, Rig] : Ship.PortRigs)
        if (D.Rig && Rig.Get() == D.Rig.Get() && (Where.IsEmpty() || Port < Where)) Where = Port;
    if (Where.IsEmpty()) Where = D.Rig ? D.Rig->OwnerEntity : FString::Printf(TEXT("#%d"), Door);
    return Id(TEXT("door"), FString::Printf(TEXT("%016llx:%s:%s:%s"), (unsigned long long)(ShipIdHint ? ShipIdHint : ShipId(Ship)), *Where, *D.Fragment.ToString(), *D.Joint.ToString()));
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

const TCHAR* KindName(ESCGrantKind Kind)
{
    switch (Kind)
    {
    case ESCGrantKind::Seat: return TEXT("seat");
    case ESCGrantKind::Door: return TEXT("door");
    case ESCGrantKind::Pad: return TEXT("pad");
    case ESCGrantKind::Garage: return TEXT("garage");
    case ESCGrantKind::Lift: return TEXT("lift");
    }
    return TEXT("unknown");
}
} // namespace SCGrants
