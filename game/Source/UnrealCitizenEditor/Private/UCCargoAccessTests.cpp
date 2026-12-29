// UnrealCitizen.Grants.CargoAccess: the lock of a hold's shared access door is the registrar's for a cargo request, never the one
// that is drawn. A door refused later is ordered again by the next request, one order for each answer.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Cargo/SCCargoGridComponent.h"
#include "Cargo/SCCargoSubsystem.h"
#include "Components/BoxComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "SCClipCatalog.h"
#include "SCEnvironmentAccess.h"
#include "SCGrants.h"
#include "SCRigComponent.h"
#include "SCSkeletonBuilder.h"
#include "SCVehicle.h"

namespace
{
/** A registrar of one door in a live session: View is what it shows; its writes wait for the test's answer. */
class FOneDoorArbiter final : public ISCArbiter
{
public:
    FSCGrantView View;
    bool bReads = true;
    int32 Writes = 0;
    TArray<FSCGrantDone> Waiting;
    void Answer(const FSCGrantOutcome& O)
    {
        const TArray<FSCGrantDone> Now = MoveTemp(Waiting);
        Waiting.Reset();
        for (const FSCGrantDone& Done : Now)
            if (Done) Done(O);
    }
    bool IsShared() const override { return true; }
    uint64 SessionGeneration() const override { return 1; }
    uint64 Actor() const override { return 7; }
    uint64 Claim(const FSCGrantKey&, FSCGrantDone, FSCGrantLost) override { return 0; }
    uint64 Release(const FSCGrantKey&, FSCGrantDone) override { return 0; }
    uint64 Use(const FSCGrantKey&, int64, FSCGrantDone) override { return 0; }
    uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) override { return WriteAt(Key, Value, View.Epoch, MoveTemp(Done)); }
    uint64 WriteAt(const FSCGrantKey&, int64, uint64, FSCGrantDone Done) override
    {
        Waiting.Add(MoveTemp(Done));
        return ++Writes;
    }
    bool Holds(const FSCGrantKey&) const override { return false; }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override { return [](const FSCGrantKey&, FSCGrantDone) { return uint64(0); }; }
    bool Read(const FSCGrantKey&, FSCGrantView& Out) const override { Out = View; return bReads; }
    void RegisterSeats(TConstArrayView<FSCGrantSeat>) override {}
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUCCargoSharedAccessTest, "UnrealCitizen.Grants.CargoAccess", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUCCargoSharedAccessTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    FOneDoorArbiter Arbiter;
    const TFunction<ISCArbiter*(const UObject*)> Saved = SCGrants::GetProvider();
    SCGrants::SetProvider([&Arbiter, World, Saved](const UObject* Context) -> ISCArbiter* {
        if (Context && Context->GetWorld() == World) return &Arbiter;
        return Saved ? Saved(Context) : nullptr;
    });
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        SCGrants::SetProvider(Saved);
    };
    USCCargoSubsystem* Cargo = World->GetSubsystem<USCCargoSubsystem>();
    if (!TestNotNull(TEXT("cargo subsystem"), Cargo)) return false;
    ASCVehicle* Ship = World->SpawnActor<ASCVehicle>();
    Ship->GrantShipId = SCGrants::Id(TEXT("ship"), TEXT("test:cargo"));
    Ship->bGrantLocal = false;

    // One door of one bone, which carries a leaf from X 0 (closed, in the grid's end) to 50 (open, out of it).
    FSCDerivedMesh Data;
    FSCRigNode Node;
    Node.SourceName = TEXT("Bone");
    Data.RigNodes.Add(Node);
    USkeleton* Skeleton = nullptr;
    USkeletalMesh* Mesh = FSCSkeletonBuilder::Build(Data, Ship, Skeleton);
    FString Error;
    FSCSkeletalMeshImporter::Build(Data, Mesh, Error);
    USCRigComponent* Rig = NewObject<USCRigComponent>(Ship);
    Rig->SetSkeletalMesh(Mesh);
    Rig->RegisterComponent();
    Rig->ResetPose();
    Ship->Rigs.Add(Rig);
    Ship->SkeletalMeshes.Add(Mesh);
    Ship->ClipCatalog = NewObject<USCClipCatalog>(Ship);
    FSCImportedClip& Clip = Ship->ClipCatalog->Clips.AddDefaulted_GetRef();
    Clip.Id = TEXT("open");
    Clip.Fps = 10;
    Clip.LastFrame = 1;
    FSCClipBinding& Binding = Clip.Bindings.AddDefaulted_GetRef();
    Binding.Mesh = Mesh;
    FSCBoneTrack& Track = Binding.Tracks.AddDefaulted_GetRef();
    Track.Bone = 1;
    Track.bPosition = true;
    Track.Fps = 10;
    Track.Keys = {FTransform::Identity, FTransform(FVector(50, 0, 0))};
    FSCClipFragment& Fragment = Clip.Fragments.AddDefaulted_GetRef();
    Fragment.Fragment = TEXT("SCItemDoor");
    Fragment.FragmentTags = {TEXT("Open")};
    Fragment.Speed = Fragment.OptionWeight = 1;
    Fragment.AnimationNames = {Clip.Id};
    FSCDoorInteraction& Door = Ship->Doors.AddDefaulted_GetRef();
    Door.Rig = Rig;
    Door.Fragment = TEXT("SCItemDoor");
    Door.Joint = TEXT("Bone");
    Ship->BuildShipDoors();
    auto* Leaf = NewObject<UBoxComponent>(Ship);
    Leaf->SetBoxExtent(FVector(10, 40, 40));
    Leaf->SetCollisionProfileName(TEXT("BlockAll"));
    Leaf->SetupAttachment(Rig, TEXT("Bone"));
    Leaf->SetRelativeLocation(FVector(95, 0, 50));
    Leaf->RegisterComponent();

    auto* Grid = NewObject<USCCargoGridComponent>(Ship);
    Grid->GridId = 5;
    Grid->OwnerVehicle = Ship;
    Grid->bAccessRule = true;
    Grid->Lattice.InteriorM = FVector(2, 1, 1);
    Grid->Lattice.CellM = FVector(0.1);
    Grid->Lattice.MaxItemM = FVector(0.01);
    Grid->Record.Container.GridCellSize = 0;
    ON_SCOPE_EXIT { FSCEnvironmentAccess::Release(Ship, FSCEnvironmentAccess::GridKey(Grid)); };

    FString Refusal;

    // A guest and the lock of a ship's hold, whose door an earlier request opened.
    Grid->Kind = ESCCargoGridKind::Vehicle;
    const FName Guest = TEXT("guest");
    auto Ask = [&](bool bLockedThere, bool bOpened) {
        ++Arbiter.View.Epoch;
        Arbiter.View.Value = SCGrants::DoorValue(true, bLockedThere);
        Ship->SetDoorLocked(0, !bLockedThere); // drawn the other way round
        Grid->AccessDoors = {0};
        Grid->bAccessOpened = bOpened;
        Refusal.Reset();
        Cargo->RequestAccess(Grid, true, 0, Guest, &Refusal);
        return Refusal;
    };
    for (const bool bOpened : {true, false})
    {
        TestEqual(TEXT("locked in the registrar"), Ask(true, bOpened), FString(TEXT("Hold locked by owner")));
        TestEqual(TEXT("unlocked in the registrar"), Ask(false, bOpened), FString());
    }

    // The door's order is decided after the request: a transfer asks every frame until the hold is open.
    Arbiter.Answer({});
    ++Arbiter.View.Epoch;
    Arbiter.View.Value = SCGrants::DoorValue(false, false);
    Ship->Doors[0].bReverseClose = true;
    Ship->ApplyGrantedDoorState(0, false, false);
    Ship->Tick(1); // it stands shut; one that still plays is waited for
    Grid->bAccessOpened = false;
    const int32 Before = Arbiter.Writes;
    auto Frames = [&] {
        Refusal.Reset();
        for (int32 I = 0; I < 5 && Refusal.IsEmpty(); ++I) Cargo->RequestAccess(Grid, true, 0, Guest, &Refusal);
        return Arbiter.Writes - Before;
    };
    TestEqual(TEXT("ordered once, then waited for"), Frames(), 1);
    ++Arbiter.View.Epoch; // another actor's write came first
    Arbiter.Answer({});
    TestEqual(TEXT("refused later: ordered again, once"), Frames(), 2);
    TestEqual(TEXT("and no refusal of the transfer"), Refusal, FString());
    // The session fails: the answer is unknown, and the registrar does not read any more.
    Arbiter.bReads = false;
    FSCGrantOutcome Unknown;
    Unknown.bUnknown = true;
    Arbiter.Answer(Unknown);
    TestEqual(TEXT("nothing more is ordered"), Frames(), 2);
    TestEqual(TEXT("the transfer ends with a reason"), Refusal, FString(TEXT("Grant service unavailable")));
    return !HasAnyErrors();
}
#endif // WITH_DEV_AUTOMATION_TESTS
