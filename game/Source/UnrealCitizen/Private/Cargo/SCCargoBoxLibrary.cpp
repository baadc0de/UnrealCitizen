// FSCCargoBoxLibrary: export -> tar parse -> import of cargo-box packages into hidden, shared template actors.
#include "SCCargoBoxLibrary.h"
#include "SCImport.h"
#include "SCPackageSource.h"
#include "SCPlayerKit.h"
#include "SCVehicle.h"
#include "SCViewOptions.h"
#include "SCViewerSubsystem.h"
#include "UCSettings.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCCargoBoxes, Log, All);

namespace
{
constexpr double ImportBudgetSeconds = 0.010; // per frame: boxes are small, the frame belongs to the scene
}

void FSCCargoBoxLibrary::Request(const FString& Entity)
{
    if (Entity.IsEmpty() || Entries.Contains(Entity)) return;
    Entries.Add(Entity);
    Order.Add(Entity);
}

bool FSCCargoBoxLibrary::IsSettled() const
{
    for (const auto& Pair : Entries)
        if (Pair.Value.State != EState::Ready && Pair.Value.State != EState::Failed) return false;
    return true;
}

void FSCCargoBoxLibrary::Reset()
{
    if (Progress) Progress->RequestCancel();
    if (Export.IsValid()) Export.Wait();
    if (Parse.IsValid()) Parse.Wait();
    if (Job) Job->Cancel();
    for (auto& Pair : Entries)
    {
        if (Pair.Value.Template && IsValid(Pair.Value.Template)) Pair.Value.Template->Destroy();
        Unload(Pair.Value.Level); // a prepared box goes with its level
    }
    Entries.Reset();
    Order.Reset();
    Running.Reset();
    Export = {};
    Parse = {};
    Source.Reset();
    Job.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS
void FSCCargoBoxLibrary::TestStartArchiveExport(const FString& Entity)
{
    FEntry* E = Entries.Find(Entity);
    if (!E || E->State != EState::Queued || !Running.IsEmpty()) return;
    Running = Entity;
    E->State = EState::Exporting;
    E->Started = FPlatformTime::Seconds();
}

void FSCCargoBoxLibrary::TestFailArchiveExport()
{
    if (!Running.IsEmpty()) Fail(Running, TEXT("the test ended the export"));
}
#endif

void FSCCargoBoxLibrary::Unload(ULevelStreamingDynamic* Level)
{
    if (!Level) return;
    if (Level->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad)
    {
        if (UWorld* World = Level->GetWorld()) World->RemoveStreamingLevel(Level); // past the states a removal request is handled in
        return;
    }
    Level->SetShouldBeLoaded(false);
    Level->SetShouldBeVisible(false);
    Level->SetIsRequestingUnloadAndRemoval(true);
    Released.Add(Level); // a load still in flight that fails stops where a removal request is no longer handled
}

void FSCCargoBoxLibrary::SweepReleased(UWorld* World)
{
    Released.RemoveAll([World](const TObjectPtr<ULevelStreamingDynamic>& Level) {
        if (!Level || !World || !World->GetStreamingLevels().Contains(Level)) return true; // the world removed it
        if (Level->GetLevelStreamingState() != ELevelStreamingState::FailedToLoad) return false;
        World->RemoveStreamingLevel(Level);
        return true;
    });
}

void FSCCargoBoxLibrary::Fail(const FString& Entity, const FString& Error)
{
    if (FEntry* E = Entries.Find(Entity))
    {
        E->State = EState::Failed;
        E->Error = Error;
        Unload(E->Level);
        E->Level = nullptr;
    }
    UE_LOG(LogSCCargoBoxes, Warning, TEXT("CARGO_BOX_PACKAGE entity=%s ok=0 error=\"%s\""), *Entity, *Error);
    if (Entity != Running) return; // a prepared box: the archive export in flight is another entity's
    Running.Reset();
    Source.Reset();
    Job.Reset();
}

bool FSCCargoBoxLibrary::AnyStreaming() const
{
    for (const auto& Pair : Entries)
        if (Pair.Value.State == EState::Streaming) return true;
    return false;
}

const FString* FSCCargoBoxLibrary::FirstQueued() const
{
    return Order.FindByPredicate([this](const FString& E) { return Entries[E].State == EState::Queued; });
}

bool FSCCargoBoxLibrary::StepPrepared(UWorld* World, const TMap<FString, FString>& Levels, bool bSerial, bool bSceneIdle)
{
    // bSerial (the default): one box at a time, prepared or exported, in the order they were requested (main's single
    // slot): a prepared one starts when it is the first queued entity, nothing streams, no archive export runs, and the
    // scene's loads are done (bSceneIdle); a box settled (adopted or failed) ends the tick's queue work, as main's slot did,
    // so the scenario sees a failure before another load starts. Otherwise (-SCParallelStart) they stream beside each other
    // and beside the ship's, the hangar's and the body's levels (no archive, no import budget to share): every queued one is
    // requested at once. Either way each is adopted when its own level is visible, and one that fails fails alone.
    for (const FString& Entity : Order)
    {
        FEntry& E = Entries[Entity];
        if (E.State == EState::Queued)
        {
            const FString* Prepared = Levels.Find(Entity);
            if (!Prepared) continue; // an archive export (Tick)
            if (bSerial && (!bSceneIdle || AnyStreaming() || !Running.IsEmpty() || FirstQueued() != &Entity)) continue;
            E.Started = FPlatformTime::Seconds();
            bool bOK = false;
            E.Level = ULevelStreamingDynamic::LoadLevelInstance(World, *Prepared, FVector::ZeroVector, FRotator::ZeroRotator, bOK);
            if (!bOK || !E.Level)
            {
                E.Level = nullptr;
                Fail(Entity, TEXT("cannot stream the prepared box level ") + *Prepared);
                if (bSerial) return true;
                continue;
            }
            E.State = EState::Streaming;
            continue;
        }
        if (E.State != EState::Streaming) continue;
        if (E.Level->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad)
        {
            Fail(Entity, TEXT("the prepared box level did not load: ") + E.Level->GetWorldAssetPackageName());
            if (bSerial) return true;
            continue;
        }
        ULevel* Level = E.Level->GetLoadedLevel();
        if (!Level || !E.Level->IsLevelVisible()) continue;
        ASCVehicle* Template = nullptr;
        for (AActor* Actor : Level->Actors)
            if ((Template = Cast<ASCVehicle>(Actor)) != nullptr) break;
        if (!Template) Fail(Entity, TEXT("the prepared box level holds no box"));
        else Adopt(Entity, Template, TEXT("prepared"));
        if (bSerial) return true;
    }
    return false;
}

void FSCCargoBoxLibrary::Tick(USCViewerSubsystem* Viewer, UWorld* World, const TMap<FString, FString>* PreparedLevels, TOptional<bool> Together)
{
    if (!World) return;
    SweepReleased(World);
    const TMap<FString, FString>& Levels = PreparedLevels ? *PreparedLevels : UUCSettings::Get()->ScenarioCargoLevels;
    const bool bSerial = !Together.Get(USCViewerSubsystem::StreamsPreparedTogether());
    // No viewer (a test): no scene loads to wait for.
    const bool bSettled = StepPrepared(World, Levels, bSerial, /*bSceneIdle=*/!Viewer || !Viewer->IsBusy());
    if (Viewer && (AnyStreaming() || !Running.IsEmpty())) Viewer->NoteLoading();
    if (!Viewer || bSettled) return; // bSettled: a prepared box settled in the default order, nothing else starts this tick
    if (Running.IsEmpty())
    {
        // Archive exports: one at a time, the next queued entity once the archive is open and the ship / environment loads
        // are done (they share the archive client and the import budget). Only entities with no prepared level: a prepared
        // box still queued is waiting its turn in StepPrepared. In the default order the archive path shares the prepared
        // path's one slot and queue order: it starts only the first queued entity, and only while no prepared box streams.
        const FString* Next = bSerial ? FirstQueued()
                                      : Order.FindByPredicate([&](const FString& E) { return Entries[E].State == EState::Queued && !Levels.Contains(E); });
        if (!Next || Levels.Contains(*Next) || (bSerial && AnyStreaming()) || Viewer->IsBusy()) return;
        // No archive reader in this build (a packaged game) fails too: the archive never opens, waiting would hold the queue.
        if (Viewer->GetArchiveState() == ESCArchiveState::Failed || !Viewer->GetClient())
        {
            Fail(*Next, Viewer->CanReadArchive() ? TEXT("the archive is not available (box packages are exported from Data.p4k)")
                                                 : TEXT("the box is not prepared and this build reads no archive"));
            return;
        }
        if (Viewer->GetArchiveState() != ESCArchiveState::Ready) return;
        Running = *Next;
        FEntry& E = Entries[Running];
        E.State = EState::Exporting;
        E.Started = FPlatformTime::Seconds();
        FSCExportOptions Ffi;
        if (Viewer->GetOptions()) Viewer->GetOptions()->ToExportOptions(Ffi);
        Progress = MakeShared<FSCExportProgress, ESPMode::ThreadSafe>();
        Export = Viewer->GetClient()->ExportDecomposed(Running, Ffi, Progress.ToSharedRef());
        return;
    }
    FEntry& E = Entries[Running];
    if (E.State == EState::Exporting)
    {
        if (!Export.IsCompleted()) return;
        FSCExportResult Result = MoveTemp(Export.GetResult());
        Export = {};
        if (!Result.bOK) { Fail(Running, Result.Error.ToString()); return; }
        Parse = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Tar = MoveTemp(Result.Tar)]() mutable {
            return TSharedPtr<FSCTarPackageSource>(MakeShared<FSCTarPackageSource>(MoveTemp(Tar)));
        });
        E.State = EState::Parsing;
        return;
    }
    if (E.State == EState::Parsing)
    {
        if (!Parse.IsCompleted()) return;
        Source = Parse.GetResult();
        Parse = {};
        if (!Source || !Source->IsValid()) { Fail(Running, Source ? Source->GetError() : FString(TEXT("cannot read the package"))); return; }
        const FString Scene = FSCPlayerKit::FindRootScene(*Source);
        if (Scene.IsEmpty()) { Fail(Running, TEXT("the package has no single root scene.json")); return; }
        FSCImportOptions Options;
        Options.World = World;
        Options.ScenePath = Scene;
        Options.bBuildCollision = false; // the box body collides, not the mesh
        Options.bPublish = false;
        Options.bReplacePrevious = false;
        Options.bImportClips = false;
        ISCImporting* const Importer = ISCImporting::Get();
        if (!Importer) { Fail(Running, TEXT("this build has no importer (the SCBridgeImport plugin)")); return; }
        Job = Importer->NewJob(*Source, Options, Source);
        E.State = EState::Importing;
        return;
    }
    if (E.State == EState::Importing)
    {
        if (!Job->Tick(false, ImportBudgetSeconds)) return;
        ASCVehicle* Template = Job->GetStage() == ESCImportStage::Succeeded ? Job->GetResult().Vehicle.Get() : nullptr;
        if (!Template) { Fail(Running, Job->GetResult().Error); return; }
        Adopt(Running, Template, TEXT("archive"));
    }
}

void FSCCargoBoxLibrary::Adopt(const FString& Entity, ASCVehicle* Template, const TCHAR* From)
{
    FEntry& E = Entries[Entity];
    Template->SetActorHiddenInGame(true);
    Template->SetActorEnableCollision(false);
    E.Template = Template;
    E.Occupancy = Template->Manifest.RootOccupancy;
    if (!E.Occupancy.bValid || E.Occupancy.StandardCargoUnits <= 0)
    {
        Fail(Entity, TEXT("the package's root is not a standard cargo unit item (root_entity.inventory_occupancy / standard_cargo_units)"));
        return;
    }
    E.State = EState::Ready;
    ++Adopted;
    UE_LOG(LogSCCargoBoxes, Display, TEXT("CARGO_BOX_PACKAGE entity=%s ok=1 source=%s seconds=%.2f size_m=%s scu=%d mass=%.0f surface=%s meshes=%d"), *Entity, From,
           FPlatformTime::Seconds() - E.Started, *E.Occupancy.Dimensions.ToString(), E.Occupancy.StandardCargoUnits, E.Occupancy.Mass,
           *E.Occupancy.SurfaceGroup, Template->Meshes.Num());
    if (E.Occupancy.SurfaceGroup.IsEmpty())
        UE_LOG(LogSCCargoBoxes, Warning, TEXT("CARGO_BOX_PACKAGE entity=%s names no surface: beams and knocks on it play no effect"), *Entity);
    if (Entity != Running) return; // a prepared box: the archive export in flight is another entity's
    Running.Reset();
    Source.Reset();
    Job.Reset();
}

void FSCCargoBoxLibrary::AddReferencedObjects(FReferenceCollector& Collector)
{
    for (auto& Pair : Entries)
    {
        Collector.AddReferencedObject(Pair.Value.Template);
        Collector.AddReferencedObject(Pair.Value.Level);
    }
    Collector.AddReferencedObjects(Released);
}
