// UnrealCitizen.Grants.CargoAccess: what a cargo request makes of a shared access door. Its lock is the registrar's, never the
// one that is drawn, and a transfer is told of a door that is refused after its request returned, whoever asked meanwhile.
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
#include "../../UnrealCitizen/Private/Cargo/SCCargoState.h" // the transfers, which nothing else reaches

namespace
{
/** A registrar of one door: View is what it shows, a write waits for Decide. */
class FOneDoorArbiter final : public ISCArbiter
{
public:
    FSCGrantView View;
    TArray<FSCGrantDone> Writes;
    void Decide(const FSCGrantOutcome& O)
    {
        const TArray<FSCGrantDone> Now = MoveTemp(Writes);
        Writes.Reset();
        for (const FSCGrantDone& Done : Now) Done(O);
    }
    bool IsShared() const override { return true; }
    uint64 Actor() const override { return 7; }
    uint64 Claim(const FSCGrantKey&, FSCGrantDone, FSCGrantLost) override { return 0; }
    uint64 Release(const FSCGrantKey&, FSCGrantDone) override { return 0; }
    uint64 Use(const FSCGrantKey&, int64, FSCGrantDone) override { return 0; }
    uint64 Write(const FSCGrantKey& Key, int64 Value, FSCGrantDone Done) override { return WriteAt(Key, Value, View.Epoch, MoveTemp(Done)); }
    uint64 WriteAt(const FSCGrantKey&, int64, uint64, FSCGrantDone Done) override { return Writes.Add(MoveTemp(Done)) + 1; }
    bool Holds(const FSCGrantKey&) const override { return false; }
    bool Verify(const FSCGrantKey&) const override { return false; }
    bool IsPending(const FSCGrantKey&) const override { return false; }
    void Abandon(uint64) override {}
    FSCGrantReleaser Releaser() override { return [](const FSCGrantKey&, FSCGrantDone) { return uint64(0); }; }
    bool Read(const FSCGrantKey&, FSCGrantView& Out) const override { Out = View; return true; }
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

    // The door is decided after the request returned: the transfer that ordered it is told, and nobody else.
    Grid->Kind = ESCCargoGridKind::Environment;
    TArray<FSCCargoJob>& Jobs = Cargo->State->Jobs;
    Cargo->State->Grids.Add(Grid->GridId, Grid);
    auto Plan = [&](double Created) {
        FSCCargoJob& J = Jobs.AddDefaulted_GetRef();
        J.Id = Jobs.Num();
        J.Created = Created;
        FSCCargoMove& Move = J.Moves.AddDefaulted_GetRef();
        Move.Plan.FromGrid = Move.Plan.ToGrid = Grid->GridId;
    };
    auto Refuse = [&] {
        ++Arbiter.View.Epoch; // somebody else was first
        Arbiter.Decide(FSCGrantOutcome());
        Cargo->UpdateAccess(Grid, 0); // as the tick does, before the transfers
    };
    Plan(2);
    Cargo->TickJobs(0.f);
    TestTrue(TEXT("the transfer orders the door, and waits"), Jobs[0].State == ESCCargoJobState::OpeningGrids && Grid->bAccessOpened &&
                                                                  Grid->Access == ESCCargoGridAccess::Opening && Arbiter.Writes.Num() == 1);
    Refuse();
    TestFalse(TEXT("the grid does not count as opened"), Grid->bAccessOpened);
    FText Told;
    TestTrue(TEXT("the player asks for the grid"), Cargo->RequestGridAccess(Grid->GridId, true, Told) && Told.IsEmpty() && Arbiter.Writes.Num() == 1);
    Plan(1); // its turn comes first
    Cargo->TickJobs(0.f);
    TestTrue(TEXT("the first transfer ends with its refusal"), Jobs[0].State == ESCCargoJobState::ClosingGrids && Jobs[0].Failure.ToString() == TEXT("Door in use"));
    TestTrue(TEXT("the other one waits"), Jobs[1].State == ESCCargoJobState::OpeningGrids && Jobs[1].Failure.IsEmpty());
    Refuse(); // the player's
    Cargo->TickJobs(0.f);
    TestTrue(TEXT("it orders the door itself"), Jobs[1].State == ESCCargoJobState::OpeningGrids && Arbiter.Writes.Num() == 1);
    Refuse();
    Cargo->TickJobs(0.f);
    TestTrue(TEXT("and ends with its own refusal"), Jobs[1].State == ESCCargoJobState::ClosingGrids && Jobs[1].Failure.ToString() == TEXT("Door in use"));
    Jobs.Reset();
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
    return !HasAnyErrors();
}
#endif // WITH_DEV_AUTOMATION_TESTS
