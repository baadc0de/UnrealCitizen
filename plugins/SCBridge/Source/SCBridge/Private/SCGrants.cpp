// WP-N5b: the arbiter registry, the immediate arbiter and the persistent resource ids (SCGrants.h).
#include "SCGrants.h"
#include "Cargo/SCCargoRecords.h"
#include "SCRigComponent.h"
#include "SCShipLinkSubsystem.h"
#include "SCVehicle.h"
#include "SCVehicleInstances.h"
#include "SCViewerSubsystem.h"

namespace
{
/** Grants everything inside the call: the viewer and any world without an application arbiter. */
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
    uint64 Write(const FSCGrantKey&, int64 Value, FSCGrantDone Done) override { return Finish(Done, Value); }
    bool Holds(const FSCGrantKey& Key) const override { return Held.Contains(Key); }
    bool IsPending(const FSCGrantKey&) const override { return false; }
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

FImmediateArbiter& ImmediateArbiter()
{
    static FImmediateArbiter A;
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

uint64 ShipId(const ASCVehicle& Ship)
{
    if (Ship.GrantShipId) return Ship.GrantShipId;
    const USCViewerSubsystem* Viewer = USCViewerSubsystem::Get(&Ship);
    if (Viewer && Viewer->GetEnvironment() == &Ship) return Id(TEXT("environment"), Viewer->GetEnvironmentRequest());
    FString Owner = TEXT("none");
    if (const USCShipLinkSubsystem* Link = USCShipLinkSubsystem::Get(&Ship))
        if (const FName O = Link->GetOwner(&Ship); !O.IsNone()) Owner = O.ToString();
    FString Entity = Ship.Manifest.Root.EntityName;
    int32 Ordinal = 0;
    if (Viewer)
    {
        // The instances in id order (ids are never reused in a session; every game instance places a scenario's ships in
        // the same order): the ordinal of this one among those of its entity.
        const TArray<FSCVehicleInstanceInfo> Instances = Viewer->GetVehicleInstances();
        const FSCVehicleInstanceInfo* Mine = Instances.FindByPredicate([&](const FSCVehicleInstanceInfo& I) { return I.Actor.Get() == &Ship; });
        if (Mine)
        {
            Entity = USCViewerSubsystem::EntityName(Mine->Entity);
            for (const FSCVehicleInstanceInfo& I : Instances)
                Ordinal += I.Id < Mine->Id && USCViewerSubsystem::EntityName(I.Entity).Equals(Entity, ESearchCase::IgnoreCase);
        }
    }
    return Id(TEXT("ship"), FString::Printf(TEXT("%s:%s:%d"), *Owner, *Entity, Ordinal));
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
    }
    return TEXT("unknown");
}
} // namespace SCGrants
