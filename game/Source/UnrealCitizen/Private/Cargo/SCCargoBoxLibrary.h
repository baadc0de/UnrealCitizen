// Box package library (WP-K1): one decomposed package export per cargo-box entity through the viewer's FFI client and
// FSCImportJob, imported once into a hidden template actor whose meshes every box of that entity reuses; the package's
// root occupancy (dimensions, SCU, mass) comes with it. One export at a time, after the ship and environment loads. A
// prepared scenario's box (WP-O1-4b-3, UUCSettings::ScenarioCargoLevels) streams its prepared level instead: its actor is
// the template, nothing is exported or imported; prepared boxes stream one at a time once the scene is in, or, under
// -SCParallelStart, all at once beside each other and the scene's levels.
#pragma once
#include "CoreMinimal.h"
#include "SCImport.h"
#include "SCPackageSource.h"
#include "UObject/GCObject.h"
#include "Tasks/Task.h"
#include "SCArchive.h"
#include "Cargo/SCCargoTypes.h"

class ASCVehicle;
class ULevelStreamingDynamic;
class FSCTarPackageSource;
class USCViewerSubsystem;

class FSCCargoBoxLibrary : public FGCObject
{
public:
    enum class EState : uint8 { Queued, Streaming, Exporting, Parsing, Importing, Ready, Failed };
    struct FEntry
    {
        EState State = EState::Queued;
        FString Error;
        FSCItemOccupancy Occupancy;
        TObjectPtr<ASCVehicle> Template;
        /** A prepared box's level (its actor is the template). */
        TObjectPtr<ULevelStreamingDynamic> Level;
        double Started = 0;
    };

    void Request(const FString& Entity);
    /** Game thread, every frame: starts and adopts the prepared boxes, then advances the one running archive export (needs
     *  the viewer; none: prepared boxes only). PreparedLevels: entity -> level, the running scenario's
     *  (UUCSettings::ScenarioCargoLevels) when null. Together: the prepared boxes all at once (true) or one at a time
     *  (false); unset: as the run's order says (USCViewerSubsystem::StreamsPreparedTogether, -SCParallelStart). */
    void Tick(USCViewerSubsystem* Viewer, UWorld* World, const TMap<FString, FString>* PreparedLevels = nullptr, TOptional<bool> Together = {});
    const FEntry* Find(const FString& Entity) const { return Entries.Find(Entity); }
    /** Every requested entity (RPC catalogue). */
    TArray<FString> Entities() const { TArray<FString> Out; Entries.GetKeys(Out); return Out; }
    /** How many packages have become Ready so far (Reset does not take it back): a change means that one is new. */
    int32 ReadyCount() const { return Adopted; }
    /** Every requested entity is Ready or Failed. */
    bool IsSettled() const;
    void Reset();
#if WITH_DEV_AUTOMATION_TESTS
    /** Tests: an archive export of a queued Entity in flight (it holds the archive slot, Exporting) without an archive;
     *  TestFailArchiveExport ends it as failed. Tick with no viewer while it is set: the archive path is not advanced. */
    void TestStartArchiveExport(const FString& Entity);
    void TestFailArchiveExport();
#endif

    virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
    virtual FString GetReferencerName() const override { return TEXT("FSCCargoBoxLibrary"); }

private:
    void Fail(const FString& Entity, const FString& Error);
    /** The template is ready: its occupancy checked, the entry Ready (From: how it came, for the log). */
    void Adopt(const FString& Entity, ASCVehicle* Template, const TCHAR* From);
    /** bSerial (the default order): one box at a time, prepared or exported, in request order (a prepared one starts when it
     *  is the first queued entry and no archive export runs), and only while the scene's loads are done (bSceneIdle).
     *  True when a prepared box settled in that order: the tick's queue work ends there (no archive export starts). */
    bool StepPrepared(UWorld* World, const TMap<FString, FString>& Levels, bool bSerial, bool bSceneIdle);
    bool AnyStreaming() const;
    /** The first entry still queued, in request order (an element of Order), or null. */
    const FString* FirstQueued() const;
    /** Releases a prepared box's level; kept until the world removes it (one whose load fails meanwhile is removed then). */
    void Unload(ULevelStreamingDynamic* Level);
    void SweepReleased(UWorld* World);
    TArray<TObjectPtr<ULevelStreamingDynamic>> Released;
    TMap<FString, FEntry> Entries;
    TArray<FString> Order;
    int32 Adopted = 0;
    FString Running; // the archive export in flight (prepared boxes have no single slot)
    TSharedPtr<FSCExportProgress, ESPMode::ThreadSafe> Progress;
    UE::Tasks::TTask<FSCExportResult> Export;
    UE::Tasks::TTask<TSharedPtr<FSCTarPackageSource>> Parse;
    TSharedPtr<FSCTarPackageSource> Source;
    TSharedPtr<ISCImportJob> Job;
};
