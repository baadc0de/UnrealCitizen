// Automation tests of the box library's prepared path (SCBridge.Cargo.BoxLibrary.*, GAME-2), in both orders: together
// (-SCParallelStart: prepared box levels are all requested as soon as they are queued and stream beside each other) and
// one at a time (the default). Each is adopted when its own level is visible, and one that fails fails alone. The levels are fixtures written under a mount point of the test's own (Saved/, removed
// afterwards): an ASCVehicle with a synthetic root occupancy, not game data.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cargo/SCCargoBoxLibrary.h"
#include "Cargo/SCCargoFx.h"
#include "Cargo/SCCargoState.h"
#include "Cargo/SCCargoTestArchive.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SCVehicle.h"
#include "SCViewerSubsystem.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
constexpr EAutomationTestFlags BoxLibraryTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
const TCHAR* Mount = TEXT("/UCBoxLibraryTest/");
FString MountDir() { return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Tests/UCBoxLibrary/")); }

/** A fixture level holding one box (SCU > 0: its root occupancy; 0: a vehicle with no occupancy; < 0: no vehicle). */
bool SaveBoxLevel(const FString& PackageName, int32 SCU)
{
    UPackage* Package = CreatePackage(*PackageName);
    UWorld* World = UWorld::CreateWorld(EWorldType::None, false, *FPackageName::GetShortName(PackageName), Package);
    World->SetFlags(RF_Public | RF_Standalone);
    if (SCU >= 0)
    {
        ASCVehicle* Box = World->SpawnActor<ASCVehicle>();
        if (!Box) return false;
        Box->Manifest.RootOccupancy.bValid = SCU > 0;
        Box->Manifest.RootOccupancy.StandardCargoUnits = SCU;
        Box->Manifest.RootOccupancy.Dimensions = FVector(1, 1, 1);
        Box->Manifest.RootOccupancy.SurfaceGroup = FString::Printf(TEXT("surface_%d"), SCU);
    }
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    Args.SaveFlags = SAVE_NoError;
    const FString File = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetMapPackageExtension());
    const bool bSaved = UPackage::Save(Package, World, *File, Args).Result == ESavePackageResult::Success;
    // The saved world leaves memory: the library streams instances of the file.
    World->ClearFlags(RF_Public | RF_Standalone);
    World->DestroyWorld(false);
    // LoadLevelInstance finds a level through the asset registry.
    if (bSaved) IAssetRegistry::GetChecked().ScanFilesSynchronous({File}, /*bForceRescan=*/true);
    return bSaved;
}

struct FBoxFixture
{
    UWorld* World = nullptr;
    FBoxFixture()
    {
        IFileManager::Get().DeleteDirectory(*MountDir(), false, true);
        IFileManager::Get().MakeDirectory(*MountDir(), true);
        FPackageName::RegisterMountPoint(Mount, MountDir());
        // A game world the engine knows (streaming needs its context), ticked by hand.
        World = UWorld::CreateWorld(EWorldType::Game, true);
        FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
        Context.SetCurrentWorld(World);
    }
    ~FBoxFixture()
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(true);
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *MountDir(), TEXT("*.umap"), true, false);
        IFileManager::Get().DeleteDirectory(*MountDir(), false, true);
        IAssetRegistry::GetChecked().ScanModifiedAssetFiles(Files); // the registry forgets the fixtures
        FPackageName::UnRegisterMountPoint(Mount, MountDir());
    }
    FString Level(const TCHAR* Name) const { return FString(Mount) + Name; }
    /** Streams what was requested to the end (no world tick runs in a test). */
    void Stream() const { World->FlushLevelStreaming(EFlushLevelStreamingType::Full); }
};
using EState = FSCCargoBoxLibrary::EState;
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoBoxLibraryParallelTest, "SCBridge.Cargo.BoxLibrary.PreparedInParallel", BoxLibraryTestFlags)
bool FSCCargoBoxLibraryParallelTest::RunTest(const FString&)
{
    FBoxFixture Fixture;
    TMap<FString, FString> Levels;
    int32 SCU = 1;
    for (const TCHAR* Entity : {TEXT("BoxA"), TEXT("BoxB"), TEXT("BoxC")})
    {
        Levels.Add(Entity, Fixture.Level(Entity));
        if (!TestTrue(FString(TEXT("fixture level saved: ")) + Entity, SaveBoxLevel(Levels[Entity], SCU))) return false;
        SCU *= 2;
    }
    FSCCargoBoxLibrary Library;
    for (const auto& [Entity, Level] : Levels) Library.Request(Entity);
    // One tick, no viewer (nothing of the archive path is needed): every prepared box is streaming, none waits its turn.
    Library.Tick(nullptr, Fixture.World, &Levels, true);
    for (const auto& [Entity, Level] : Levels)
    {
        const FSCCargoBoxLibrary::FEntry* E = Library.Find(Entity);
        TestTrue(Entity + TEXT(" is streaming after the first tick"), E && E->State == EState::Streaming && E->Level != nullptr);
    }
    TestEqual(TEXT("three streaming levels in the world"), Fixture.World->GetStreamingLevels().Num(), 3);
    TestFalse(TEXT("not settled while they stream"), Library.IsSettled());
    Fixture.Stream();
    // One more tick adopts all three: none waited for another to be adopted first.
    Library.Tick(nullptr, Fixture.World, &Levels, true);
    SCU = 1;
    for (const TCHAR* Entity : {TEXT("BoxA"), TEXT("BoxB"), TEXT("BoxC")})
    {
        const FSCCargoBoxLibrary::FEntry* E = Library.Find(Entity);
        TestTrue(FString(Entity) + TEXT(" is ready after one tick with its level in"), E && E->State == EState::Ready && E->Template != nullptr);
        if (E && E->State == EState::Ready)
        {
            TestEqual(FString(Entity) + TEXT(": its own occupancy"), E->Occupancy.StandardCargoUnits, SCU);
            TestEqual(FString(Entity) + TEXT(": ... with what it is made of, as saved"), E->Occupancy.SurfaceGroup, FString::Printf(TEXT("surface_%d"), SCU));
            TestTrue(FString(Entity) + TEXT(": the template is hidden"), E->Template->IsHidden());
        }
        SCU *= 2;
    }
    TestTrue(TEXT("settled"), Library.IsSettled());
    // An entity with no prepared level is the archive path's: without a viewer it stays queued (not streamed, not failed).
    Library.Request(TEXT("Unprepared"));
    Library.Tick(nullptr, Fixture.World, &Levels, true);
    TestTrue(TEXT("an unprepared entity waits for the archive path"), Library.Find(TEXT("Unprepared"))->State == EState::Queued);
    Library.Reset();
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoBoxLibraryFailureTest, "SCBridge.Cargo.BoxLibrary.PreparedFailsAlone", BoxLibraryTestFlags)
bool FSCCargoBoxLibraryFailureTest::RunTest(const FString&)
{
    // The two failures are logged as warnings (CARGO_BOX_PACKAGE ... ok=0).
    AddExpectedError(TEXT("CARGO_BOX_PACKAGE entity=(Empty|NoUnits) ok=0"), EAutomationExpectedErrorFlags::Contains, 2);
    FBoxFixture Fixture;
    TMap<FString, FString> Levels;
    const TPair<const TCHAR*, int32> Boxes[] = {{TEXT("Good1"), 4}, {TEXT("Empty"), -1}, {TEXT("NoUnits"), 0}, {TEXT("Good2"), 8}};
    for (const auto& [Entity, SCU] : Boxes)
    {
        Levels.Add(Entity, Fixture.Level(Entity));
        if (!TestTrue(FString(TEXT("fixture level saved: ")) + Entity, SaveBoxLevel(Levels[Entity], SCU))) return false;
    }
    FSCCargoBoxLibrary Library;
    for (const auto& [Entity, SCU] : Boxes) Library.Request(Entity);
    Library.Tick(nullptr, Fixture.World, &Levels, true);
    Fixture.Stream();
    Library.Tick(nullptr, Fixture.World, &Levels, true);
    const FSCCargoBoxLibrary::FEntry* Empty = Library.Find(TEXT("Empty"));
    const FSCCargoBoxLibrary::FEntry* NoUnits = Library.Find(TEXT("NoUnits"));
    TestTrue(TEXT("a level with no box fails"), Empty && Empty->State == EState::Failed && Empty->Error.Contains(TEXT("holds no box")));
    TestTrue(TEXT("... and its level is released"), Empty && Empty->Level == nullptr);
    TestTrue(TEXT("a box that is no cargo unit item fails"), NoUnits && NoUnits->State == EState::Failed && NoUnits->Error.Contains(TEXT("standard cargo unit")));
    for (const TCHAR* Entity : {TEXT("Good1"), TEXT("Good2")})
    {
        const FSCCargoBoxLibrary::FEntry* E = Library.Find(Entity);
        TestTrue(FString(Entity) + TEXT(" is ready beside the failures (before and after them in the queue)"), E && E->State == EState::Ready);
    }
    TestTrue(TEXT("settled: every entry ready or failed"), Library.IsSettled());
    Library.Reset();
    return !HasAnyErrors();
}

// What a box plays is resolved once its package is here, before one is placed: one that is put down right above a ship plays
// from its first hit. What does not depend on the box is read when the effects start.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoBoxEffectsAheadTest, "SCBridge.Cargo.BoxLibrary.EffectsAhead", BoxLibraryTestFlags)
bool FSCCargoBoxEffectsAheadTest::RunTest(const FString&)
{
    FBoxFixture Fixture;
    TMap<FString, FString> Levels;
    const TPair<const TCHAR*, int32> Boxes[] = {{TEXT("AheadA"), 1}, {TEXT("AheadB"), 2}}; // of surface_1 and surface_2
    for (const auto& [Entity, SCU] : Boxes)
    {
        Levels.Add(Entity, Fixture.Level(Entity));
        if (!TestTrue(FString(TEXT("fixture level saved: ")) + Entity, SaveBoxLevel(Levels[Entity], SCU))) return false;
    }
    const TSharedRef<FSCCargoTestArchive, ESPMode::ThreadSafe> Archive = MakeShared<FSCCargoTestArchive, ESPMode::ThreadSafe>();
    const FString Xml = TEXT("Data/Libs/MaterialEffects/MaterialEffects.xml"), ShipRecord = TEXT("EntityClassDefinition.Ship");
    Archive->Xml.Add(Xml, TEXT("<MaterialEffects><CustomEffects><Effect name=\"Ship_Hit\"><SurfaceTypeGroup name=\"surface_1\" fx=\"lib:one\"/>")
                          TEXT("<SurfaceTypeGroup name=\"surface_2\" fx=\"lib:two\"/></Effect></CustomEffects></MaterialEffects>"));
    Archive->Entries.Add(TEXT("lib:one"), TEXT("{\"particles\": [{\"attributes\": {\"minscale\": \"3\", \"maxscale\": \"3\"}}]}"));
    Archive->Entries.Add(TEXT("lib:two"), TEXT("{\"particles\": [{\"attributes\": {\"minscale\": \"2\", \"maxscale\": \"2\"}}]}"));
    Archive->Records.Add(ShipRecord, TEXT("{\"Components\": [{\"__type\": \"CollisionMFXEntityParams\", \"customEffect\": \"Ship_Hit\"}]}"));
    auto Asked = [&](const FString& Key) { return Archive->Asked.FilterByPredicate([&](const FString& A) { return A == Key; }).Num(); };

    FSCCargoState State;
    State.Scenario.Ship = TEXT("Ship");
    State.Fx = MakeShared<FSCCargoFx>();
    State.Fx->Start(Archive, State.Scenario.Drone);
    State.Fx->Expect(State.Scenario.Ship);
    State.WantBoxEffects();
    TestTrue(TEXT("at the start: the ship's record and the table of effects"), Asked(ShipRecord) == 1 && Asked(Xml) == 1);
    TestEqual(TEXT("... and no entry: no box is known"), Archive->Asked.Num(), 2);

    auto Bring = [&](const TCHAR* Entity) {
        State.Library.Request(Entity);
        State.Library.Tick(nullptr, Fixture.World, &Levels, true);
        State.WantBoxEffects();
        TestEqual(FString(TEXT("nothing is asked while it streams: ")) + Entity, Asked(TEXT("lib:one")) + Asked(TEXT("lib:two")), State.Library.ReadyCount());
        Fixture.Stream();
        State.Library.Tick(nullptr, Fixture.World, &Levels, true);
        State.WantBoxEffects();
    };
    float Min = 0, Max = 0;
    Bring(TEXT("AheadA"));
    TestTrue(TEXT("its package is here, no box is placed: its own entry is read"), Asked(TEXT("lib:one")) == 1 && Asked(TEXT("lib:two")) == 0 && State.Boxes.IsEmpty());
    State.Fx->Contact(TEXT("Ship"), TEXT("surface_1"), Min, Max);
    TestEqual(TEXT("... and known at the first hit"), Min, 3.f);
    Bring(TEXT("AheadB"));
    State.Fx->Contact(TEXT("Ship"), TEXT("surface_2"), Min, Max);
    TestEqual(TEXT("another surface, its own entry"), Min, 2.f);
    State.WantBoxEffects();
    TestEqual(TEXT("everything is read once"), Archive->Asked.Num(), 4);
    State.Library.Reset();
    return !HasAnyErrors();
}

// The archive answers some frames after the question: a box that goes down loose waits for what it plays, and an answer that
// fails, or an effect the data does not name, ends the wait too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoLooseBoxWaitsTest, "SCBridge.Cargo.BoxLibrary.LooseBoxWaitsForEffects", BoxLibraryTestFlags)
bool FSCCargoLooseBoxWaitsTest::RunTest(const FString&)
{
    const FString Xml = TEXT("Data/Libs/MaterialEffects/MaterialEffects.xml"), ShipRecord = TEXT("EntityClassDefinition.Ship"), Entry = TEXT("lib:one");
    const FString Table = TEXT("<MaterialEffects><CustomEffects><Effect name=\"Ship_Hit\"><SurfaceTypeGroup name=\"metal\" fx=\"lib:one\"/></Effect>")
                          TEXT("<Effect name=\"Box_Hit\"><SurfaceTypeGroup name=\"metal\" fx=\"lib:one\"/></Effect></CustomEffects></MaterialEffects>");
    AddExpectedError(TEXT("CARGO_FX MaterialEffects.xml: nothing named"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("CARGO_FX entry lib:one: nothing named"), EAutomationExpectedErrorFlags::Contains, 2); // the hit's and the contact's
    struct FCase
    {
        const TCHAR* What;
        bool bRecord, bTable, bEntry;
        const TCHAR* Surface;
        float MinScale; // of the contact, once known (1: none)
    };
    const FCase Cases[] = {{TEXT("all known"), true, true, true, TEXT("metal"), 3},      {TEXT("no ship record"), false, true, true, TEXT("metal"), 1},
                           {TEXT("no table of effects"), true, false, true, TEXT("metal"), 1}, {TEXT("no entry"), true, true, false, TEXT("metal"), 1},
                           {TEXT("a surface the table does not name"), true, true, true, TEXT("glass"), 1}};
    for (const FCase& C : Cases)
    {
        const TSharedRef<FSCCargoTestArchive, ESPMode::ThreadSafe> Archive = MakeShared<FSCCargoTestArchive, ESPMode::ThreadSafe>();
        Archive->bHold = true;
        if (C.bRecord) Archive->Records.Add(ShipRecord, TEXT("{\"Components\": [{\"__type\": \"CollisionMFXEntityParams\", \"customEffect\": \"Ship_Hit\"}]}"));
        if (C.bTable) Archive->Xml.Add(Xml, Table);
        if (C.bEntry) Archive->Entries.Add(Entry, TEXT("{\"particles\": [{\"attributes\": {\"minscale\": \"3\", \"maxscale\": \"3\"}}]}"));
        const FString What = FString(C.What) + TEXT(": ");
        FSCCargoState State;
        TestFalse(What + TEXT("without a setup nothing is waited for"), State.AwaitsBoxEffects(C.Surface));
        State.Scenario.Path = TEXT("synthetic");
        State.Scenario.Ship = TEXT("Ship");
        State.Scenario.Drone.HitEffectName = TEXT("Box_Hit");
        TestTrue(What + TEXT("waits for the effects to start"), State.AwaitsBoxEffects(C.Surface));
        State.Fx = MakeShared<FSCCargoFx>();
        State.Fx->Start(Archive, State.Scenario.Drone);
        // Not known before the last answer is here; then it is, and stays so.
        int32 Answers = 0;
        while (State.AwaitsBoxEffects(C.Surface) && Archive->Release()) ++Answers;
        TestFalse(What + TEXT("no answer is waited for that does not come"), State.AwaitsBoxEffects(C.Surface));
        TestFalse(What + TEXT("... and none is still to come"), Archive->Release());
        TestEqual(What + TEXT("one answer to each question"), Answers, Archive->Asked.Num());
        TestTrue(What + TEXT("the ship's record and the table were asked for"), Archive->Asked.Contains(ShipRecord) && Archive->Asked.Contains(Xml));
        float Min = 1, Max = 1;
        State.Fx->Contact(TEXT("Ship"), C.Surface, Min, Max);
        TestEqual(What + TEXT("the contact's scale at the first hit"), Min, C.MinScale);
        TestEqual(What + TEXT("... with nothing asked again"), Archive->Asked.Num(), Answers);
    }
    // Without an archive there is nothing to wait for.
    FSCCargoState State;
    State.Scenario.Path = TEXT("synthetic");
    State.Scenario.Ship = TEXT("Ship");
    State.Scenario.Drone.HitEffectName = TEXT("Box_Hit");
    State.Fx = MakeShared<FSCCargoFx>();
    State.Fx->Start(nullptr, State.Scenario.Drone);
    TestFalse(TEXT("no archive: nothing is waited for"), State.AwaitsBoxEffects(TEXT("metal")));
    return !HasAnyErrors();
}

// The default order: one prepared box at a time, the next once the one before it is adopted or has failed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoBoxLibrarySerialTest, "SCBridge.Cargo.BoxLibrary.PreparedOneAtATime", BoxLibraryTestFlags)
bool FSCCargoBoxLibrarySerialTest::RunTest(const FString&)
{
    AddExpectedError(TEXT("CARGO_BOX_PACKAGE entity=Hollow ok=0"), EAutomationExpectedErrorFlags::Contains, 1);
    FBoxFixture Fixture;
    TMap<FString, FString> Levels;
    const TPair<const TCHAR*, int32> Boxes[] = {{TEXT("First"), 2}, {TEXT("Hollow"), -1}, {TEXT("Last"), 16}};
    for (const auto& [Entity, SCU] : Boxes)
    {
        Levels.Add(Entity, Fixture.Level(Entity));
        if (!TestTrue(FString(TEXT("fixture level saved: ")) + Entity, SaveBoxLevel(Levels[Entity], SCU))) return false;
    }
    FSCCargoBoxLibrary Library;
    for (const auto& [Entity, SCU] : Boxes) Library.Request(Entity);
    auto State = [&Library](const TCHAR* Entity) { return Library.Find(Entity)->State; };
    Library.Tick(nullptr, Fixture.World, &Levels, false);
    TestTrue(TEXT("the first box streams, the others wait"), State(TEXT("First")) == EState::Streaming && State(TEXT("Hollow")) == EState::Queued && State(TEXT("Last")) == EState::Queued);
    TestEqual(TEXT("one streaming level in the world"), Fixture.World->GetStreamingLevels().Num(), 1);
    Library.Tick(nullptr, Fixture.World, &Levels, false);
    TestTrue(TEXT("nothing else starts while it streams"), State(TEXT("Hollow")) == EState::Queued && State(TEXT("Last")) == EState::Queued);
    Fixture.Stream();
    // A box settling ends the tick's queue work (main's single slot; cross-review round 3): the next starts a tick later.
    Library.Tick(nullptr, Fixture.World, &Levels, false);
    TestTrue(TEXT("the first is adopted, and nothing else starts in that tick"), State(TEXT("First")) == EState::Ready && State(TEXT("Hollow")) == EState::Queued && State(TEXT("Last")) == EState::Queued);
    Library.Tick(nullptr, Fixture.World, &Levels, false);
    TestTrue(TEXT("the second starts on the next tick"), State(TEXT("Hollow")) == EState::Streaming && State(TEXT("Last")) == EState::Queued);
    Fixture.Stream();
    Library.Tick(nullptr, Fixture.World, &Levels, false);
    TestTrue(TEXT("a box that fails: nothing else starts in that tick"), State(TEXT("Hollow")) == EState::Failed && State(TEXT("Last")) == EState::Queued);
    Library.Tick(nullptr, Fixture.World, &Levels, false);
    TestTrue(TEXT("... and it does not hold the queue"), State(TEXT("Last")) == EState::Streaming);
    TestFalse(TEXT("not settled yet"), Library.IsSettled());
    Fixture.Stream();
    Library.Tick(nullptr, Fixture.World, &Levels, false);
    TestTrue(TEXT("the last is adopted"), State(TEXT("Last")) == EState::Ready && Library.Find(TEXT("Last"))->Occupancy.StandardCargoUnits == 16);
    TestTrue(TEXT("settled"), Library.IsSettled());
    Library.Reset();
    return !HasAnyErrors();
}

// With a viewer, as in the game (cross-review round 1, P1): the archive path takes only entities without a prepared level.
// The viewer has no archive client, as in a packaged game: an entity the archive path picks fails at once ("this build
// reads no archive"), so a prepared box waiting its turn in the default order must never be picked. Both orders.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoBoxLibraryArchiveQueueTest, "SCBridge.Cargo.BoxLibrary.PreparedNeverExported", BoxLibraryTestFlags)
bool FSCCargoBoxLibraryArchiveQueueTest::RunTest(const FString&)
{
    // The unprepared entity fails once per order, as it should; a prepared box failing is an unexpected warning.
    AddExpectedError(TEXT("CARGO_BOX_PACKAGE entity=Unprepared ok=0"), EAutomationExpectedErrorFlags::Contains, 2);
    FBoxFixture Fixture;
    TMap<FString, FString> Levels;
    const TPair<const TCHAR*, int32> Boxes[] = {{TEXT("Crate32"), 32}, {TEXT("Crate24"), 24}, {TEXT("Crate16"), 16}};
    for (const auto& [Entity, SCU] : Boxes)
    {
        Levels.Add(Entity, Fixture.Level(Entity));
        if (!TestTrue(FString(TEXT("fixture level saved: ")) + Entity, SaveBoxLevel(Levels[Entity], SCU))) return false;
    }
    // Not initialized: no archive client, nothing loading (IsBusy false), as a packaged game's viewer once the scene is in.
    const TStrongObjectPtr<USCViewerSubsystem> Kept(NewObject<USCViewerSubsystem>(NewObject<UGameInstance>(GetTransientPackage())));
    USCViewerSubsystem* Viewer = Kept.Get();
    if (!TestFalse(TEXT("the viewer reads no archive"), Viewer->CanReadArchive()) || !TestFalse(TEXT("the viewer is idle"), Viewer->IsBusy()))
        return false;
    for (const bool bTogether : {false, true})
    {
        const FString Order = bTogether ? TEXT("together: ") : TEXT("one at a time: ");
        FSCCargoBoxLibrary Library;
        for (const auto& [Entity, SCU] : Boxes) Library.Request(Entity);
        Library.Request(TEXT("Unprepared"));
        for (int32 Round = 0; Round < 16 && !Library.IsSettled(); ++Round) // one at a time: a start and a settle per box
        {
            Library.Tick(Viewer, Fixture.World, &Levels, bTogether);
            for (const auto& [Entity, SCU] : Boxes)
            {
                const FSCCargoBoxLibrary::FEntry* E = Library.Find(Entity);
                if (!TestTrue(Order + Entity + TEXT(" is never handed to the archive path"),
                              E && E->State != EState::Exporting && E->State != EState::Failed))
                {
                    if (E) AddInfo(Order + Entity + TEXT(": ") + E->Error);
                    Library.Reset();
                    return false;
                }
            }
            Fixture.Stream();
        }
        for (const auto& [Entity, SCU] : Boxes)
        {
            const FSCCargoBoxLibrary::FEntry* E = Library.Find(Entity);
            TestTrue(Order + Entity + TEXT(" came from its prepared level"), E && E->State == EState::Ready && E->Occupancy.StandardCargoUnits == SCU);
        }
        const FSCCargoBoxLibrary::FEntry* Unprepared = Library.Find(TEXT("Unprepared"));
        TestTrue(Order + TEXT("the unprepared entity is the archive path's, and fails without an archive"),
                 Unprepared && Unprepared->State == EState::Failed && Unprepared->Error.Contains(TEXT("reads no archive")));
        TestTrue(Order + TEXT("settled"), Library.IsSettled());
        Library.Reset();
    }
    return !HasAnyErrors();
}

// Mixed requests (cross-review round 2, P3): in the default order prepared and archive boxes share one slot and the request
// order, as main's single slot did, so a prepared stream and an archive export never overlap; under -SCParallelStart they
// may.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCCargoBoxLibraryMixedTest, "SCBridge.Cargo.BoxLibrary.MixedOneSlot", BoxLibraryTestFlags)
bool FSCCargoBoxLibraryMixedTest::RunTest(const FString&)
{
    // Archive exports that end without an archive: two in the export-in-flight cases, one in the queue-order case.
    AddExpectedError(TEXT("CARGO_BOX_PACKAGE entity=Exported ok=0"), EAutomationExpectedErrorFlags::Contains, 2);
    AddExpectedError(TEXT("CARGO_BOX_PACKAGE entity=Unprepared ok=0"), EAutomationExpectedErrorFlags::Contains, 1);
    FBoxFixture Fixture;
    TMap<FString, FString> Levels;
    for (const TCHAR* Entity : {TEXT("Before"), TEXT("After")})
    {
        Levels.Add(Entity, Fixture.Level(Entity));
        if (!TestTrue(FString(TEXT("fixture level saved: ")) + Entity, SaveBoxLevel(Levels[Entity], 8))) return false;
    }
    auto StateOf = [](const FSCCargoBoxLibrary& L, const TCHAR* Entity) { return L.Find(Entity)->State; };

    // An archive export in flight (no viewer: the export is not advanced): a prepared box waits for it in the default order
    // and streams beside it under -SCParallelStart.
    for (const bool bTogether : {false, true})
    {
        const FString Order = bTogether ? TEXT("together: ") : TEXT("one at a time: ");
        FSCCargoBoxLibrary Library;
        Library.Request(TEXT("Exported"));
        Library.Request(TEXT("After"));
        Library.TestStartArchiveExport(TEXT("Exported"));
        Library.Tick(nullptr, Fixture.World, &Levels, bTogether);
        Library.Tick(nullptr, Fixture.World, &Levels, bTogether);
        TestTrue(Order + TEXT("the export holds the slot"), StateOf(Library, TEXT("Exported")) == EState::Exporting);
        if (bTogether)
            TestTrue(Order + TEXT("the prepared box streams beside the export"), StateOf(Library, TEXT("After")) == EState::Streaming);
        else
            TestTrue(Order + TEXT("the prepared box waits for the export"), StateOf(Library, TEXT("After")) == EState::Queued);
        Library.TestFailArchiveExport();
        Library.Tick(nullptr, Fixture.World, &Levels, bTogether);
        Fixture.Stream();
        Library.Tick(nullptr, Fixture.World, &Levels, bTogether);
        TestTrue(Order + TEXT("the prepared box comes once the slot is free"), StateOf(Library, TEXT("After")) == EState::Ready);
        Library.Reset();
        Fixture.Stream(); // the released level goes
    }

    // The queue order, with a viewer that has no archive (an archive path that starts fails at once, which shows when it
    // started): Before (prepared), Unprepared, After (prepared), one at a time in that order.
    const TStrongObjectPtr<USCViewerSubsystem> Kept(NewObject<USCViewerSubsystem>(NewObject<UGameInstance>(GetTransientPackage())));
    USCViewerSubsystem* Viewer = Kept.Get();
    FSCCargoBoxLibrary Library;
    Library.Request(TEXT("Before"));
    Library.Request(TEXT("Unprepared"));
    Library.Request(TEXT("After"));
    Library.Tick(Viewer, Fixture.World, &Levels, false);
    TestTrue(TEXT("the first prepared box streams"), StateOf(Library, TEXT("Before")) == EState::Streaming);
    TestTrue(TEXT("the archive path does not start beside a prepared stream"), StateOf(Library, TEXT("Unprepared")) == EState::Queued);
    TestTrue(TEXT("the later prepared box waits"), StateOf(Library, TEXT("After")) == EState::Queued);
    Fixture.Stream();
    Library.Tick(Viewer, Fixture.World, &Levels, false);
    TestTrue(TEXT("the first is adopted"), StateOf(Library, TEXT("Before")) == EState::Ready);
    TestTrue(TEXT("... and the archive path does not start in the tick a prepared box settled (round 3)"), StateOf(Library, TEXT("Unprepared")) == EState::Queued);
    Library.Tick(Viewer, Fixture.World, &Levels, false);
    TestTrue(TEXT("then the archive path takes the next in order (and fails: no archive)"), StateOf(Library, TEXT("Unprepared")) == EState::Failed);
    TestTrue(TEXT("the later prepared box did not jump the queue, nor start in the tick the archive box settled"), StateOf(Library, TEXT("After")) == EState::Queued);
    Library.Tick(Viewer, Fixture.World, &Levels, false);
    TestTrue(TEXT("then the later prepared box streams"), StateOf(Library, TEXT("After")) == EState::Streaming);
    Fixture.Stream();
    Library.Tick(Viewer, Fixture.World, &Levels, false);
    TestTrue(TEXT("... and is adopted"), StateOf(Library, TEXT("After")) == EState::Ready);
    TestTrue(TEXT("settled"), Library.IsSettled());
    Library.Reset();
    return !HasAnyErrors();
}
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
