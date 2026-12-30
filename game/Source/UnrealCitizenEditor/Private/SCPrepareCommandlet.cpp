// USCPrepareCommandlet (SCPrepareCommandlet.h): a scenario's environment, vehicle and player body prepared as levels.
#include "SCPrepareCommandlet.h"
#include "SCPlacement.h"
#include "SCCookLibrary.h"
#include "SCHangarIndex.h"
#include "SCImporter.h"
#include "SCLightImporter.h"
#include "SCPackageReader.h"
#include "SCPackageSource.h"
#include "SCPlayerAnimator.h"
#include "SCPlayerBody.h"
#include "SCPlayerKit.h"
#include "SCPlayerKitData.h"
#include "SCPrepareAudio.h"
#include "SCPrepareDeep.h"
#include "SCPrepareTerrain.h"
#include "SCPrepareValley.h"
#include "HAL/IConsoleManager.h"
#include "SCRigComponent.h"
#include "SCVehicle.h"
#include "SCViewOptions.h"
#include "SCViewerSettings.h"
#include "SCViewerSubsystem.h"
#include "UCScenario.h"
#include "SCGarageSubsystem.h"
#include "Cargo/SCCargoScenario.h"
#include "Cargo/SCCargoFxMapping.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "LevelEditorSubsystem.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCPrepare, Log, All);

namespace
{
constexpr double FloorZ = -5.0;             // USCViewerSubsystem's floor: the prepared levels stream in at the origin
constexpr float ArchiveTimeoutSeconds = 900.f; // a first open builds the archive's index

FString StampFile(const FString& Level)
{
    return FUCPrepared::StampFile(Level);
}
/** The level exists and was prepared in the current format (its stamp is written only once it saved). */
bool Current(const FString& Level)
{
    return FUCPrepared::IsLevelCurrent(Level);
}

/** The same paint in two manifests (the package read before the import and the imported actor's). */
bool SamePaint(const FSCPaintVariant& A, const FSCPaintVariant& B)
{
    return A.PaletteId == B.PaletteId && A.SubgeometryTag == B.SubgeometryTag && A.DisplayName == B.DisplayName;
}

class FPrepare
{
public:
    bool bForce = false;
    USCViewerSubsystem* Viewer = nullptr;

    /** The archive, opened once on first need. */
    bool OpenArchive(FString& Error)
    {
        if (Viewer) return true;
        // Before the session exists (its first write already follows the policy): the cap this run needs, the pin
        // that keeps a run from evicting its own inputs, and the one cache directory the writer's children share.
        const SCPrepareDeep::FCacheRun CacheRun = SCPrepareDeep::BeginCacheRun(USCViewerSettings::Get()->ResolveCacheDir());
        Viewer = USCViewerSubsystem::CreateHeadless();
        if (!Viewer)
        {
            Error = TEXT("no headless viewer to open the archive with");
            return false;
        }
        Viewer->SetEnvironment(TEXT("none")); // the headless viewer restores no saved environment of its own
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE opening the archive (%s)"), *Viewer->GetArchiveLabel());
        if (!Viewer->WaitForArchive(ArchiveTimeoutSeconds))
        {
            if (Viewer->GetArchiveState() == ESCArchiveState::Opening)
            {
                // The open cannot be cancelled and the viewer's teardown waits for it: leave the process at once.
                UE_LOG(LogSCPrepare, Error, TEXT("SC_PREPARE_FAILED the archive did not open within %.0f s"), ArchiveTimeoutSeconds);
                GLog->Flush();
                FPlatformMisc::RequestExitWithStatus(true, 1);
            }
            Error = TEXT("the archive did not open: ") + Viewer->GetArchiveError();
            return false;
        }
        // The cap in effect is the session's own answer (the user's SCVIEWER_CACHE_CAP_GB overrides the stated need).
        if (const TSharedPtr<ISCArchive, ESPMode::ThreadSafe> Client = Viewer->GetClient())
        {
            const FSCCacheStats Stats = Client->CacheStats();
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE cache dir=%s cap_gb=%.0f need_gb=%d override_gb=%s pin_since=%lld cache_mb=%llu entries=%llu"),
                   CacheRun.Dir.IsEmpty() ? TEXT("<disabled>") : *CacheRun.Dir, double(Stats.CapBytes) / 1073741824.0, CacheRun.NeedGb,
                   CacheRun.OverrideGb.IsEmpty() ? TEXT("none") : *CacheRun.OverrideGb, CacheRun.PinSinceUnix, Stats.Bytes / 1048576, Stats.Entries);
            if (Stats.bEnabled && CacheRun.NeedGb > 0 && Stats.CapBytes < uint64(CacheRun.NeedGb) * 1073741824ull)
                UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE_WARN the cache cap is %.0f GiB (SCVIEWER_CACHE_CAP_GB=%s), below the %d GiB prep needs "
                                                   "([UnrealCitizen.Prepare] CacheCapGb): this run keeps what it uses, a later one may find it evicted"),
                       double(Stats.CapBytes) / 1073741824.0, *CacheRun.OverrideGb, CacheRun.NeedGb);
        }
        return true;
    }

    /** What an export's cache did, for its SC_PREPARE line; evictions and an overshoot of the cap are warned about. */
    static FString CacheOutcome(const FString& What, const FSCCacheStats& Cache, uint64& InOutEvicted)
    {
        const uint64 Evicted = Cache.EvictedBytes >= InOutEvicted ? Cache.EvictedBytes - InOutEvicted : 0;
        InOutEvicted = Cache.EvictedBytes;
        if (Evicted > 0 || Cache.OverCapBytes > 0)
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE_WARN export %s: cache evicted_mb=%llu over_cap_mb=%llu under a cap of %.0f GiB"), *What,
                   Evicted / 1048576, (Cache.OverCapBytes + 1048575) / 1048576, double(Cache.CapBytes) / 1073741824.0);
        return FString::Printf(TEXT("cache=%s evicted_mb=%llu%s"), Cache.bLastHit ? TEXT("hit") : TEXT("miss"), Evicted / 1048576,
                               Cache.Events.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" why=\"%s\""), *Cache.Events));
    }
    uint64 EvictedSoFar = 0;

    /** One package from the archive: an environment (an object container) or an entity, at full detail. */
    TSharedPtr<FSCTarPackageSource> Export(bool bEnvironment, const FString& What, FString& Error)
    {
        if (!OpenArchive(Error)) return nullptr;
        // The prep package, by name: its options are pinned against the core's on both sides of the FFI.
        const FSCExportOptions Ffi = SCPrepareDeep::PackageOptions();
        const TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress = MakeShared<FSCExportProgress, ESPMode::ThreadSafe>();
        const TSharedPtr<ISCArchive, ESPMode::ThreadSafe> Client = Viewer->GetClient();
        return Wait(bEnvironment ? Client->ExportEnvironment(What, Ffi, Progress) : Client->ExportDecomposed(What, Ffi, Progress), What, Progress, Error);
    }
    /** The scenario's player body (its definition's "player"), as the viewer exports one (USCViewerSubsystem::RequestPlayerKit). */
    TSharedPtr<FSCTarPackageSource> ExportPlayer(const FUCScenario& Scenario, FString& Error)
    {
        if (!OpenArchive(Error)) return nullptr;
        const TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress = MakeShared<FSCExportProgress, ESPMode::ThreadSafe>();
        return Wait(Viewer->GetClient()->ExportPlayer(Scenario.PlayerGender, Scenario.PlayerLoadout, Scenario.PlayerWeapons, Scenario.bPlayerSpares, Progress),
                    TEXT("the player body"), Progress, Error);
    }
    TSharedPtr<FSCTarPackageSource> Wait(UE::Tasks::TTask<FSCExportResult> Task, const FString& What,
                                         const TSharedRef<FSCExportProgress, ESPMode::ThreadSafe>& Progress, FString& Error)
    {
        while (!Task.Wait(FTimespan::FromSeconds(15)))
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE exporting %s: %s %.0f%%"), *What, *Progress->GetPhase(), Progress->GetFraction() * 100.f);
        FSCExportResult Result = MoveTemp(Task.GetResult());
        if (!Result.bOK)
        {
            Error = FString::Printf(TEXT("export %s: %s"), *What, *Result.Error.ToString());
            return nullptr;
        }
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE exported %s bytes=%lld seconds=%.1f cache_hit=%d %s"), *What, Result.Tar.Num(), Result.Seconds,
               Result.Cache.bLastHit, *CacheOutcome(What, Result.Cache, EvictedSoFar));
        TSharedPtr<FSCTarPackageSource> Source = MakeShared<FSCTarPackageSource>(MoveTemp(Result.Tar));
        if (!Source->IsValid())
        {
            Error = FString::Printf(TEXT("export %s: %s"), *What, *Source->GetError());
            return nullptr;
        }
        return Source;
    }

    /** A new, empty level at Level in the editor world. An older one is deleted first with its materials (Root; the shared
     *  pool stays), and its stamp is removed until the new one saves. */
    UWorld* NewLevel(const FString& Level, const FString& Root, FString& Error)
    {
        IFileManager& Files = IFileManager::Get();
        // The stamp goes first: from here until the new level saved, no record can run this level.
        Files.Delete(*StampFile(Level), false, true, true);
        if (Files.FileExists(*StampFile(Level)))
        {
            Error = FString::Printf(TEXT("cannot delete %s: delete it and run again"), *StampFile(Level));
            return nullptr;
        }
        // The older level and its materials go by their files (nothing has loaded them: loading a level to delete it would
        // load its whole pool), then the asset registry forgets them (it lists what it scanned at start).
        if (FindPackage(nullptr, *Level))
        {
            Error = FString::Printf(TEXT("the older %s is loaded: it cannot be replaced in this process"), *Level);
            return nullptr;
        }
        const FString LevelFile = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Level, FPackageName::GetMapPackageExtension()));
        const FString RootFolder = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Root + TEXT("/")));
        // The level's file is rescanned also when an earlier run removed it and the registry still lists it.
        TArray<FString> Removed = {LevelFile};
        Files.FindFilesRecursive(Removed, *RootFolder, TEXT("*.uasset"), true, false, false);
        const bool bOlder = Files.FileExists(*LevelFile) || Removed.Num() > 1;
        if ((Files.FileExists(*LevelFile) && !Files.Delete(*LevelFile, false, true, true)) ||
            (Files.DirectoryExists(*RootFolder) && !Files.DeleteDirectory(*RootFolder, false, true)))
        {
            Error = FString::Printf(TEXT("cannot delete the older %s or %s: delete them and run again"), *LevelFile, *RootFolder);
            return nullptr;
        }
        IAssetRegistry::GetChecked().ScanModifiedAssetFiles(Removed);
        if (bOlder) UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE removed the older %s and its materials (%d files)"), *Level, Removed.Num());
        ULevelEditorSubsystem* Levels = GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
        if (!Levels || !Levels->NewLevel(Level, false))
        {
            Error = TEXT("cannot create the level ") + Level;
            return nullptr;
        }
        return GEditor->GetEditorWorldContext().World();
    }

    /** Audio staged (a player body's too, as its live import registers it: its items' audio actions), the actor cooked, the
     *  level saved and stamped. */
    bool Finish(ASCVehicle* Actor, const FString& Level, const FString& Root, const FString& Shared, TSharedPtr<FSCTarPackageSource> Source,
                const FString& Scene, FString& Error, bool bInstanceParts = true)
    {
        const FString Name = FPackageName::GetShortName(Level);
        const FString AudioFolder = TEXT("SCAudio/") + Name;
        int32 AudioFiles = 0;
        const FString Staged = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / AudioFolder);
        if (!SCPrepareAudio::Stage(*Source, Scene, Staged, AudioFiles, Error)) return false;
        // VIEW-4: a level without sound (a cargo box) keeps no audio: no loose files and no reference to them, so a load
        // reads and registers nothing. (A level prepared before this still names its files; the runtime registers no
        // scene for it either.)
        const bool bSilent = Actor->AudioEntities.IsEmpty() && SCPrepareAudio::IsSilent(Staged, Scene);
        if (bSilent)
        {
            IFileManager::Get().DeleteDirectory(*Staged, false, true);
            AudioFiles = 0;
            Actor->CookedAudio.Reset();
            Actor->CookedAudioScene.Reset();
            Actor->CookedAudioMedia.Reset();
        }
        else
        {
            // The media: SoundWave assets in the level's folder (deleted with an older level, NewLevel).
            if (!SCPrepareAudio::MakeWaves(*Source, Scene, Root / TEXT("Audio"), Actor->CookedAudioMedia, Error)) return false;
            Actor->CookedAudio = AudioFolder;
            Actor->CookedAudioScene = Scene;
        }
        Source.Reset(); // the audio read it last: a rest stop's 13 GB are not held through the cook
        if (!USCCookLibrary::CookEnvironment(Actor, Root, Shared, Viewer ? Viewer->GetArchiveBuildId() : FString(), /*bKeepRigs*/ true, bInstanceParts))
        {
            Error = TEXT("the cook of ") + Level + TEXT(" did not save every asset");
            return false;
        }
        ULevelEditorSubsystem* Levels = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
        if (!Levels->SaveCurrentLevel())
        {
            Error = TEXT("cannot save ") + Level;
            return false;
        }
        if (!WriteStamp(Level, Viewer->GetArchiveBuildId(), FString(), Error)) return false;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE saved level=%s audio_files=%d audio_media=%d audio_silent=%d format=%d"), *Level, AudioFiles,
               Actor->CookedAudioMedia.Num(), bSilent, FUCPrepared::StampFormat);
        return true;
    }
    /** The stamp is published whole: written beside it first, then moved into place (a level or asset counts as current only
     *  with a complete stamp, FUCPrepared::IsLevelCurrent). Its id is new with each save; Sources (the traversal clips'): the
     *  ids of the levels it was made from. */
    bool WriteStamp(const FString& Package, const FString& Build, const FString& Sources, FString& Error)
    {
        const FString Stamp = StampFile(Package), Partial = Stamp + TEXT(".partial");
        IFileManager& Files = IFileManager::Get();
        const FString Text = FString::Printf(TEXT("%d\n%s\n%s\n"), FUCPrepared::StampFormat, Build.IsEmpty() ? TEXT("unknown") : *Build,
                                             *FGuid::NewGuid().ToString(EGuidFormats::Digits)) +
            (Sources.IsEmpty() ? FString() : Sources + TEXT("\n"));
        if (!FFileHelper::SaveStringToFile(Text, *Partial) ||
            !Files.Move(*Stamp, *Partial, true, true))
        {
            Files.Delete(*Partial, false, true, true);
            Files.Delete(*Stamp, false, true, true);
            Error = TEXT("cannot write ") + Stamp;
            return false;
        }
        return true;
    }

    /** WP-F10: the resolved archive (the path the Rust session opened and its build) and the pack writer (one executable,
     *  built or named once, hashed into the record's provenance). */
    FString ArchivePath, ArchiveBuild, Writer;

    /** A level (or stamped asset) is reused only when current, prepared from the resolved archive's build (WP-F10 §3
     *  "Currency"), and not -Force. */
    bool Kept(const FString& Level) const
    {
        if (bForce || !FUCPrepared::IsLevelBuiltFrom(Level, ArchiveBuild)) return false;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE kept %s (prepared in format %d from build %s)"), *Level, FUCPrepared::StampFormat, *ArchiveBuild);
        return true;
    }

    /** One pack by the writer (docs/pu/simulation-pack.md: the codec lives only in Rust) into Temp, under the repository's
     *  ./out/ (the CLI's destination rule); its digest from the CLI's last line, checked against the file's trailer. An
     *  archive-reading command gets --p4k <the session's archive> and must report that archive's build. */
    bool WritePack(const FString& Args, bool bArchive, const FString& Temp, FString& OutDigest, FString& OutLast, FString& Error)
    {
        IFileManager::Get().Delete(*Temp, false, true, true);
        const FString Full = bArchive ? FString::Printf(TEXT("--p4k \"%s\" %s"), *ArchivePath, *Args) : Args;
        FString Out;
        double Seconds = 0, PeakMb = 0;
        if (!SCPrepareDeep::RunWriter(Writer, Full, Out, Seconds, Error, &PeakMb)) return false;
        // "<path> <bytes> bytes <digest> sections=<n> [archive=<build>] [route=<blake3>]" (scviewer-cli).
        OutLast = SCPrepareDeep::LastLine(Out);
        FString Left, Right, Printed;
        if (!OutLast.Split(TEXT(" bytes "), &Left, &Right) || !Right.Split(TEXT(" "), &Printed, &Right))
        {
            Error = FString::Printf(TEXT("scviewer %s: unexpected writer output: %s"), *Args, *Out.Right(500));
            return false;
        }
        // A pack's bytes do not name their archive: the child's report is the only guard (WP-F10 §3 "Archive").
        if (bArchive && SCPrepareDeep::Token(OutLast, TEXT("archive")) != ArchiveBuild)
        {
            Error = FString::Printf(TEXT("scviewer %s read archive build \"%s\", the session's is %s"), *Args, *SCPrepareDeep::Token(OutLast, TEXT("archive")), *ArchiveBuild);
            return false;
        }
        if (!FUCPrepared::SimPackDigest(Temp, OutDigest, Error)) return false;
        if (OutDigest != Printed)
        {
            Error = FString::Printf(TEXT("scviewer %s: the writer printed %s, the file holds %s"), *Args, *Printed, *OutDigest);
            return false;
        }
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE pack %s bytes=%lld digest=%s seconds=%.1f peak_child_mb=%.0f peak_editor_mb=%.0f"), *Temp,
               IFileManager::Get().FileSize(*Temp), *OutDigest, Seconds, PeakMb, FPlatformMemory::GetStats().PeakUsedPhysical / 1048576.0);
        return true;
    }

    /** The archive's spelling of an entity class: its DataCore record's bare name (`__record_name` without the
     *  `EntityClassDefinition.` qualifier). */
    bool RecordName(const FString& Class, FString& Out, FString& Error)
    {
        if (!OpenArchive(Error)) return false;
        static const FString Qualifier = TEXT("EntityClassDefinition.");
        auto Task = Viewer->GetClient()->DataCoreRecord(Qualifier + Class);
        Task.Wait();
        const FSCTextResult& R = Task.GetResult();
        TSharedPtr<FJsonObject> Root;
        FString Name;
        if (!R.bOK || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(R.Json), Root) || !Root ||
            !Root->TryGetStringField(TEXT("__record_name"), Name) || !Name.StartsWith(Qualifier, ESearchCase::CaseSensitive))
        {
            Error = FString::Printf(TEXT("the vehicle %s: no EntityClassDefinition record (%s)"), *Class, *R.Error.ToString());
            return false;
        }
        Out = Name.RightChop(Qualifier.Len());
        if (!Out.Equals(Class, ESearchCase::IgnoreCase))
        {
            Error = FString::Printf(TEXT("the vehicle %s resolved to the record %s"), *Class, *Name);
            return false;
        }
        return true;
    }

    bool PrepareEnvironment(const FString& Container, const FString& Level, FString& Error)
    {
        TSharedPtr<FSCTarPackageSource> Source = Export(true, Container, Error);
        if (!Source) return false;
        const FString Scene = FSCPlayerKit::FindRootScene(*Source);
        if (Scene.IsEmpty())
        {
            Error = Container + TEXT(": no single root scene.json in the export");
            return false;
        }
        const FString Name = FPackageName::GetShortName(Level);
        UWorld* World = NewLevel(Level, TEXT("/Game/SC/Hangars/") + Name, Error);
        if (!World) return false;
        ASCVehicle* Environment = USCImportLibrary::ImportEnvironmentFrom(World, *Source, Scene);
        if (!Environment)
        {
            Error = Container + TEXT(": the import failed (IMPORT_FAILED in the log)");
            return false;
        }
        Environment->SetActorLabel(TEXT("Environment ") + Name);
        const FVector Offset = USCPlacementLibrary::PresentEnvironment(Environment, TEXT("open"), FloorZ);
        const FString Path = Container.Replace(TEXT("\\"), TEXT("/"));
        bool bMeasured = false;
        if (!USCCookLibrary::RecordHangarCapacity(Environment, FPaths::GetCleanFilename(FPaths::GetPath(Path)), FPaths::GetBaseFilename(Path), bMeasured))
        {
            Error = TEXT("cannot save the hangar index ") + FString(USCHangarIndex::AssetPath);
            return false;
        }
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE environment %s offset=%s capacity_recorded=%d"), *Container, *Offset.ToCompactString(), bMeasured);
        return Finish(Environment, Level, TEXT("/Game/SC/Hangars/") + Name, TEXT("/Game/SC/Hangars/Shared"), MoveTemp(Source), Scene, Error);
    }

    /** A vehicle class's level with a paint (Skin, as the scenario's "skin" reads; the variant names it); Level and its
     *  paint key are decided once the package lists its paints. Kept when prepared from the resolved build. */
    /** A vehicle class's package and the paint a skin names in it (INDEX_NONE: the default), as the import reads its
     *  paints (FSCPackageReader leaves out a variant whose files are unavailable): a skin names the same paint here as
     *  -SCSkin does on the imported vehicle. */
    bool ReadPaint(const FString& Class, const FString& Skin, TSharedPtr<FSCTarPackageSource>& OutSource, FString& OutScene,
                   TArray<FSCPaintVariant>& OutPaints, int32& OutPaint, FString& Error)
    {
        OutSource = Export(false, Class, Error);
        if (!OutSource) return false;
        OutScene = FSCPlayerKit::FindRootScene(*OutSource);
        if (OutScene.IsEmpty())
        {
            Error = Class + TEXT(": no single root scene.json in the export");
            return false;
        }
        FSCSceneManifest Manifest;
        if (!FSCPackageReader::Read(*OutSource, Manifest, Error, OutScene))
        {
            Error = Class + TEXT(": ") + Error;
            return false;
        }
        OutPaints = Manifest.Paints;
        OutPaint = INDEX_NONE;
        if (!USCViewerSubsystem::ResolvePaint(OutPaints, Skin, OutPaint))
        {
            TArray<FString> Names;
            for (const FSCPaintVariant& P : OutPaints) Names.Add(FString::Printf(TEXT("%s (%s)"), *P.Label(), *P.PaletteId));
            Error = FString::Printf(TEXT("%s has no paint \"%s\"; its paints: %s"), *Class, *Skin,
                                    Names.IsEmpty() ? TEXT("none") : *FString::Join(Names, TEXT(", ")));
            return false;
        }
        return true;
    }
    /** The terrain level (WP-F10 PR 2): a new level holding the glb as one static mesh (SCPrepareTerrain::ImportMesh, the
     *  environments' importer path) at the identity, saved, then stamped with the glb's digest, the bundle, the frame,
     *  texels and the writer (the stamp is written only once the level saved). */
    bool PrepareTerrain(const FString& Glb, const FString& Level, const SCPrepareTerrain::FStamp& Stamp, FString& Error)
    {
        const FString Name = FPackageName::GetShortName(Level);
        const FString Root = TEXT("/Game/SC/Terrain/") + Name;
        UWorld* World = NewLevel(Level, Root, Error);
        if (!World) return false;
        UStaticMesh* Mesh = SCPrepareTerrain::ImportMesh(Glb, Root / TEXT("TerrainMesh"), Error);
        if (!Mesh || !SCPrepareTerrain::PlaceMesh(World, Mesh, TEXT("Terrain ") + Name, Error)) return false;
        ULevelEditorSubsystem* Levels = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
        if (!Levels->SaveCurrentLevel())
        {
            Error = TEXT("cannot save ") + Level;
            return false;
        }
        if (!WriteStamp(Level, ArchiveBuild, SCPrepareTerrain::StampLines(Stamp), Error)) return false;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE saved terrain level=%s mesh=%s bundle=%s texels=%d format=%d"), *Level, *Stamp.Mesh, *Stamp.Bundle, Stamp.Texels,
               FUCPrepared::StampFormat);
        // Not held while the deep check loads the environment levels.
        GEditor->NewMap(/*bIsPartitionedWorld*/ false);
        return true;
    }

    /** The level of a scenario's valley (WP-W6): the kit and the valley written anew, always; their level made from them, or
     *  kept when its stamp names exactly these. Out: the files, whose pack is the environment's. */
    bool PrepareValley(const FString& Id, const FUCScenario::FValley& Key, FUCPrepared::FEnvironmentEntry& E, SCPrepareValley::FFiles& Out, FString& Error)
    {
        const auto Pack = [this](const FString& Args, const FString& File, FString& Digest, FString& Why) {
            FString Last;
            return WritePack(Args, /*bArchive*/ false, File, Digest, Last, Why);
        };
        if (!SCPrepareValley::Write(Id, Key, Writer, ArchivePath, ArchiveBuild, Pack, Out, Error)) return false;
        E.PackDigest = Out.Stamp.Pack;
        SCPrepareValley::FStamp Saved;
        if (Kept(E.Level) && SCPrepareValley::ReadStamp(E.Level, Saved) && Saved == Out.Stamp) return true;
        const FString Root = TEXT("/Game/SC/Hangars/") + FPackageName::GetShortName(E.Level);
        UWorld* World = NewLevel(E.Level, Root, Error);
        if (!World || !SCPrepareValley::Fill(*World, Out, E.Source, Root, TEXT("/Game/SC/Hangars/Shared"), ArchiveBuild, FloorZ, Error) ||
            !WriteStamp(E.Level, ArchiveBuild, SCPrepareValley::StampLines(Out.Stamp), Error))
            return false;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE saved valley level=%s key=%s kit=%s pack=%s format=%d"), *E.Level, *Out.Stamp.Key, *Out.Stamp.Kit,
               *Out.Stamp.Pack, FUCPrepared::StampFormat);
        return true;
    }

    /** The deep check's paint resolver (SCPrepareDeep::FPaintResolver): the key a skin resolves to in the class's package
     *  now. */
    bool ResolvePaintKey(const FString& Class, const FString& Skin, FString& OutKey, FString& Error)
    {
        TSharedPtr<FSCTarPackageSource> Source;
        FString Scene;
        TArray<FSCPaintVariant> Paints;
        int32 Paint = INDEX_NONE;
        if (!ReadPaint(Class, Skin, Source, Scene, Paints, Paint, Error)) return false;
        OutKey = Paint == INDEX_NONE ? FString() : FUCPrepared::PaintKey(Paints[Paint]);
        return true;
    }

    bool PrepareVehicle(const FString& Class, const FString& Skin, FString& Level, FString& OutPaintKey, FString& Error)
    {
        TSharedPtr<FSCTarPackageSource> Source;
        FString Scene;
        TArray<FSCPaintVariant> Paints;
        int32 Paint = INDEX_NONE;
        if (!ReadPaint(Class, Skin, Source, Scene, Paints, Paint, Error)) return false;
        // The paint's key and the level derived from class and key alone (shallow verification derives it the same way).
        OutPaintKey = Paint == INDEX_NONE ? FString() : FUCPrepared::PaintKey(Paints[Paint]);
        Level = FUCPrepared::VehicleLevelPath(Class, OutPaintKey);
        if (Kept(Level)) return true;
        const FString Name = FPackageName::GetShortName(Level);
        UWorld* World = NewLevel(Level, TEXT("/Game/SC/Ships/") + Name, Error);
        if (!World) return false;
        ASCVehicle* Ship = USCImportLibrary::ImportVehicleFrom(World, *Source, true, Scene);
        if (!Ship)
        {
            Error = Class + TEXT(": the import failed (IMPORT_FAILED in the log)");
            return false;
        }
        Ship->SetActorLabel(TEXT("Ship ") + Name);
        // The same paint on the imported actor.
        const int32 Imported = Paint == INDEX_NONE ? INDEX_NONE
            : Ship->Manifest.Paints.IndexOfByPredicate([&](const FSCPaintVariant& P) { return SamePaint(P, Paints[Paint]); });
        if (Paint != INDEX_NONE && (Imported == INDEX_NONE || !Ship->SetPaint(Imported)))
        {
            Error = FString::Printf(TEXT("%s: the paint \"%s\" (%s) did not go on"), *Class, *Skin, *Paints[Paint].Label());
            return false;
        }
        const int32 GearClips = USCPlacementLibrary::RestOnFloor(Ship, FloorZ);
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE vehicle %s paint=%s gear_clips=%d"), *Class,
               Paint == INDEX_NONE ? TEXT("default") : *Paints[Paint].Label(), GearClips);
        return Finish(Ship, Level, TEXT("/Game/SC/Ships/") + Name, TEXT("/Game/SC/Ships/Shared"), MoveTemp(Source), Scene, Error);
    }

    /** The player body's level (WP-O1-4b-2): the kit actor as the viewer imports it, its rigs kept, with its kit and body clips
     *  parsed once here (USCPlayerKitData), its personal lights' cookies and its package audio, so a run attaches it without
     *  the archive. */
    bool PreparePlayer(const FUCScenario& Scenario, const FString& Level, FString& Error)
    {
        TSharedPtr<FSCTarPackageSource> Source = ExportPlayer(Scenario, Error);
        if (!Source) return false;
        const FString Scene = FSCPlayerKit::FindRootScene(*Source);
        if (Scene.IsEmpty())
        {
            Error = TEXT("the player body: no single root scene.json in the export");
            return false;
        }
        const FString Name = FPackageName::GetShortName(Level);
        UWorld* World = NewLevel(Level, TEXT("/Game/SC/Players/") + Name, Error);
        if (!World) return false;
        FSCImportResult Result;
        if (!FSCImporter::Import(*Source, USCPlayerBodyComponent::KitImportOptions(World, Scene), Result) || !Result.Vehicle.Get())
        {
            Error = TEXT("the player body: the import failed: ") + Result.Error;
            return false;
        }
        ASCVehicle* Body = Result.Vehicle.Get();
        const USCRigComponent* Leader = USCPlayerBodyComponent::FindLeader(Body);
        if (!Leader)
        {
            Error = TEXT("the player body: the package has no body rig");
            return false;
        }
        TSharedPtr<FSCPlayerKit> Kit;
        TSharedPtr<FSCPlayerClipMap> Clips;
        int32 FailedClips = 0;
        if (!SCLoadPlayerKit(*Source, Body->Manifest.ScenePath, USCPlayerBodyComponent::BoneMap(Leader), Kit, Clips, FailedClips, Error))
        {
            Error = TEXT("the player body: ") + Error;
            return false;
        }
        int32 Cookies = 0;
        for (const FSCFlashlight& Light : Kit->Flashlights)
        {
            if (FSCLightImporter::LoadGobo(*Source, Body, Light.ProjectorTexture)) ++Cookies;
            else UE_LOG(LogSCPrepare, Warning, TEXT("SC_PREPARE player light %s: cookie %s unavailable (%s)"), *Light.Entity, *Light.Cookie, *Light.ProjectorTexture);
        }
        USCPlayerKitData* Data = NewObject<USCPlayerKitData>(Body, TEXT("PlayerKit"));
        Data->Kit = Kit;
        Data->Clips = Clips;
        Body->PlayerKit = Data;
        Body->SetActorHiddenInGame(true); // unpublished until a run attaches it
        Body->SetActorLabel(TEXT("Player ") + Name);
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE player gender=%s loadout=%s weapons=%d states=%d blend_spaces=%d clips=%d clip_failures=%d rigs=%d cookies=%d"),
               *Kit->Gender, *Kit->Loadout, Kit->Weapons.Num(), Kit->States.Num(), Kit->BlendSpaces.Num(), Clips->Num(), FailedClips, Body->Rigs.Num(), Cookies);
        return Finish(Body, Level, TEXT("/Game/SC/Players/") + Name, TEXT("/Game/SC/Players/Shared"), MoveTemp(Source), Scene, Error);
    }

    /** A cargo box entity's level (WP-O1-4b-3): the box as the box library imports it (no collision: the box body collides;
     *  no clips), hidden, its parts not instanced (each box copies them); a run streams it as the box's template. */
    bool PrepareBox(const FString& Entity, const FString& Level, FString& Error)
    {
        TSharedPtr<FSCTarPackageSource> Source = Export(false, Entity, Error);
        if (!Source) return false;
        const FString Scene = FSCPlayerKit::FindRootScene(*Source);
        if (Scene.IsEmpty())
        {
            Error = Entity + TEXT(": no single root scene.json in the export");
            return false;
        }
        const FString Name = FPackageName::GetShortName(Level);
        UWorld* World = NewLevel(Level, TEXT("/Game/SC/Cargo/") + Name, Error);
        if (!World) return false;
        FSCImportOptions Options;
        Options.World = World;
        Options.ScenePath = Scene;
        Options.bBuildCollision = false;
        Options.bPublish = false;
        Options.bReplacePrevious = false;
        Options.bImportClips = false;
        FSCImportResult Result;
        if (!FSCImporter::Import(*Source, Options, Result) || !Result.Vehicle.Get())
        {
            Error = Entity + TEXT(": the import failed: ") + Result.Error;
            return false;
        }
        ASCVehicle* Box = Result.Vehicle.Get();
        const FSCItemOccupancy& Occupancy = Box->Manifest.RootOccupancy;
        if (!Occupancy.bValid || Occupancy.StandardCargoUnits <= 0)
        {
            Error = Entity + TEXT(": the package's root is not a standard cargo unit item");
            return false;
        }
        if (Occupancy.SurfaceGroup.IsEmpty())
        {
            Error = Entity + TEXT(": the package names no surface for the box (root_entity.surface: what its colliders are made of)");
            return false;
        }
        Box->SetActorHiddenInGame(true);
        Box->SetActorEnableCollision(false);
        Box->SetActorLabel(TEXT("Box ") + Name);
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE box %s scu=%d size_m=%s mass=%.0f surface=%s/%s"), *Entity, Occupancy.StandardCargoUnits,
               *Occupancy.Dimensions.ToString(), Occupancy.Mass, *Occupancy.SurfaceType, *Occupancy.SurfaceGroup);
        return Finish(Box, Level, TEXT("/Game/SC/Cargo/") + Name, TEXT("/Game/SC/Cargo/Shared"), MoveTemp(Source), Scene, Error, /*bInstanceParts*/ false);
    }

    /** The tractor record the cargo setup names, as DataCore answers it (WP-O1-4b-3): a run applies it instead of asking.
     *  Its values have no other source, so a record that cannot be read or does not apply fails the prep. */
    bool PrepareTractor(FSCCargoDroneDefinition& Drone, FString& OutJson, FString& Error)
    {
        if (!OpenArchive(Error) || !Drone.ReadTractorRecord(*Viewer->GetClient(), OutJson, Error)) return false;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE tractor record=%s bytes=%d max_force=%.0f"), *Drone.TractorRecordName(), OutJson.Len(), Drone.MaxForceN);
        return true;
    }

    /** The cargo effects (WP-O1-4b-3b): the tractor's hit and the box contacts with the scenario's ship and its obstacles,
     *  for each surface its prepared boxes (BoxLevels) have, resolved as the run would from the archive (FSCCargoFxMapping).
     *  A read that fails fails the prep (kept as "none", a prepared run would never look again). */
    bool PrepareFx(const FSCCargoScenario& Cargo, const TMap<FString, FString>& BoxLevels, const FString& Vehicle, FString& OutJson, FString& Error)
    {
        TArray<FString> Surfaces;
        for (const auto& [Entity, Level] : BoxLevels)
        {
            FString Surface;
            if (!SCPrepareDeep::ReadBoxSurface(Level, Surface, Error)) return false;
            Surfaces.AddUnique(Surface);
        }
        Surfaces.Sort();
        OutJson.Reset();
        if (!OpenArchive(Error)) return false;
        TArray<FString> Entities = {Cargo.Ship.IsEmpty() ? Vehicle : Cargo.Ship};
        for (const FSCCargoScenario::FObstacle& O : Cargo.Obstacles) Entities.AddUnique(O.Entity);
        FSCCargoFxMapping Mapping;
        FString Why;
        if (!FSCCargoFxMapping::Resolve(*Viewer->GetClient(), Cargo.Drone, Entities, Surfaces, Mapping, Why))
        {
            Error = TEXT("the cargo effects: ") + Why;
            return false;
        }
        OutJson = Mapping.ToJson();
        for (const auto& [Surface, G] : Mapping.Groups)
        {
            int32 Contacts = 0;
            for (const auto& [Entity, E] : G.Contacts) Contacts += !E.Reference.IsEmpty();
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE cargo effects surface=%s hit=%s contacts=%d/%d"), *Surface,
                   G.Hit.Reference.IsEmpty() ? TEXT("none") : *G.Hit.Reference, Contacts, G.Contacts.Num());
        }
        return true;
    }

    /** The Garage's details of prepared ships (WP-O1-4b-3c): their EntityClassDefinition and manufacturer records read as
     *  the Garage reads them (USCGarageSubsystem::ReadClassDetails), kept in the shared table (garage_details.json) a run
     *  takes them from. A ship already there is kept unless -Force. */
    /** A ship whose Garage row the prep step keeps: its entity, whether it is a fleet ship, and its prepared level (whose
     *  archive build the row must be read from; empty: not prepared yet). */
    struct FGarageShip
    {
        FString Entity;
        bool bFleet = true;
        FString Level;
    };
    bool PrepareGarageDetails(const TArray<FGarageShip>& Ships, FString& Error)
    {
        if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(USCGarageSubsystem::PreparedDetailsFile()), true))
        {
            Error = TEXT("cannot create ") + FPaths::GetPath(USCGarageSubsystem::PreparedDetailsFile());
            return false;
        }
        // The other scenarios' rows stay: a table that is there but does not read stops the prep (rewriting it would lose
        // them). (Preps run one at a time: the UE lock.)
        TMap<FString, FSCGarageShipDetails> Table;
        const FString TableFile = USCGarageSubsystem::PreparedDetailsFile();
        if (!USCGarageSubsystem::LoadPreparedDetails(Table) &&
            (IFileManager::Get().FileExists(*TableFile) || IFileManager::Get().FileExists(*(TableFile + TEXT(".older")))))
        {
            Error = USCGarageSubsystem::PreparedDetailsFile() + TEXT(" does not read: repair or delete it, then prepare every scenario again");
            return false;
        }
        bool bChanged = false;
        for (const FGarageShip& Want : Ships)
        {
            const FString& Ship = Want.Entity;
            const bool bFleet = Want.bFleet;
            const FString Build = Want.Level.IsEmpty() ? FString() : FUCPrepared::LevelBuild(Want.Level);
            // A fleet ship stays one (another scenario's vehicle may be this one's obstacle). A row read from another
            // archive build than the ship's prepared level is read again.
            if (FSCGarageShipDetails* Known = Table.Find(Ship); Known && !bForce && (Build.IsEmpty() || Known->Build == Build))
            {
                if (bFleet && !Known->bFleet)
                {
                    Known->bFleet = true;
                    bChanged = true;
                }
                continue;
            }
            if (!OpenArchive(Error)) return false;
            auto Class = Viewer->GetClient()->DataCoreRecord(TEXT("EntityClassDefinition.") + Ship);
            Class.Wait();
            FSCGarageShipDetails Details;
            FString ManufacturerRef;
            if (!Class.GetResult().bOK || !USCGarageSubsystem::ReadClassDetails(Class.GetResult().Json, Details, ManufacturerRef))
            {
                Error = FString::Printf(TEXT("the Garage details of %s: %s"), *Ship, *Class.GetResult().Error.ToString());
                return false;
            }
            if (!ManufacturerRef.IsEmpty())
            {
                auto Maker = Viewer->GetClient()->DataCoreRecord(ManufacturerRef);
                Maker.Wait();
                if (!Maker.GetResult().bOK)
                {
                    Error = FString::Printf(TEXT("the Garage details of %s: its manufacturer %s: %s"), *Ship, *ManufacturerRef,
                                            *Maker.GetResult().Error.ToString());
                    return false;
                }
                Details.Manufacturer = USCGarageSubsystem::ReadManufacturerCode(Maker.GetResult().Json);
            }
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE garage details %s manufacturer=%s role=%s size=%s"), *Ship, *Details.Manufacturer,
                   *Details.Role, *Details.Size);
            const FSCGarageShipDetails* Before = Table.Find(Ship);
            Details.bFleet = bFleet || (Before && Before->bFleet);
            Details.Build = Viewer->GetArchiveBuildId(); // the build queried (a kept level may be an older one's: read again next time)
            Table.Add(Ship, Details);
            bChanged = true;
        }
        return !bChanged || USCGarageSubsystem::SavePreparedDetails(Table, Error);
    }

    /** The scenario's music (WP-O1-4b-3c): the catalogue as the archive answers it, kept in the record, and the cue the
     *  scenario names (its id, else its title, as a run finds it) saved as a SoundWave asset (MusicWavePath). */
    bool PrepareMusic(const FString& Music, FUCPrepared& Record, FString& Error)
    {
        Record.MusicCatalogueJson.Reset();
        Record.MusicWaves.Reset();
        Record.MusicWaveIds.Reset();
        if (Music.IsEmpty()) return true;
        if (!OpenArchive(Error)) return false;
        auto Catalogue = Viewer->GetClient()->MusicCatalogue();
        Catalogue.Wait();
        const FSCTextResult& Rows = Catalogue.GetResult();
        if (!Rows.bOK)
        {
            Error = TEXT("the soundtrack catalogue: ") + Rows.Error.ToString();
            return false;
        }
        TArray<TSharedPtr<FJsonValue>> Values;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Rows.Json), Values))
        {
            Error = TEXT("the soundtrack catalogue does not read");
            return false;
        }
        const FString CueId = FUCPrepared::ResolveMusicCue(Rows.Json, Music);
        FString Title;
        for (const TSharedPtr<FJsonValue>& Value : Values)
        {
            const TSharedPtr<FJsonObject>* Row = nullptr;
            FString Id;
            if (Value && Value->TryGetObject(Row) && Row && *Row && (*Row)->TryGetStringField(TEXT("id"), Id) && Id == CueId)
                (*Row)->TryGetStringField(TEXT("title"), Title);
        }
        if (CueId.IsEmpty())
        {
            Error = FString::Printf(TEXT("the music \"%s\" is no cue of the soundtrack (an id or a title)"), *Music);
            return false;
        }
        Record.MusicCatalogueJson = Rows.Json;
        const FString Path = FUCPrepared::MusicWavePath(CueId);
        // Kept only when made from this archive build (the catalogue just read describes it: an update may change a cue's
        // recording under the same id).
        if (Current(Path) && !bForce && FUCPrepared::LevelBuild(Path) == Viewer->GetArchiveBuildId())
        {
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE kept %s (prepared in format %d)"), *Path, FUCPrepared::StampFormat);
        }
        else
        {
            // From here until the new wave saved, no record can use an older one.
            IFileManager::Get().Delete(*StampFile(Path), false, true, true);
            if (IFileManager::Get().FileExists(*StampFile(Path)))
            {
                Error = FString::Printf(TEXT("cannot delete %s: delete it and run again"), *StampFile(Path));
                return false;
            }
            auto Read = Viewer->GetClient()->MusicRead(CueId);
            Read.Wait();
            const FSCMusicBytesResult& Bytes = Read.GetResult();
            if (!Bytes.Ogg)
            {
                Error = FString::Printf(TEXT("the music %s: %s"), *CueId, *Bytes.Error.ToString());
                return false;
            }
            // The older wave goes by its file (as the traversal clips do): nothing here has loaded it.
            const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
            if (FindPackage(nullptr, *Path))
            {
                Error = FString::Printf(TEXT("the older %s is loaded: it cannot be replaced in this process"), *Path);
                return false;
            }
            if (IFileManager::Get().FileExists(*File) && !IFileManager::Get().Delete(*File, false, true, true))
            {
                Error = FString::Printf(TEXT("cannot delete the older %s: delete it and run again"), *File);
                return false;
            }
            IAssetRegistry::GetChecked().ScanModifiedAssetFiles({FPaths::ConvertRelativePathToFull(File)});
            if (!SCPrepareAudio::SaveWave(Bytes.Ogg, Path, TEXT("the music ") + CueId, Error)) return false;
            if (!WriteStamp(Path, Viewer->GetArchiveBuildId(), FString(), Error)) return false;
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE music id=%s title=\"%s\" wave=%s bytes=%d"), *CueId, *Title, *Path, Bytes.Ogg->Num());
        }
        Record.MusicWaves.Add(CueId, Path);
        Record.MusicWaveIds.Add(CueId, FUCPrepared::LevelId(Path)); // this save's (or the kept one's) id
        return true;
    }

    /** The scenario's traversal clips (WP-O1-4b-2b): every seat and ladder action its vehicle and environment can ask for
     *  (read from their prepared levels' records), exported once and read against its prepared body's skeleton, saved as one
     *  asset (USCTraversalClipsData) a run serves seats and ladders from. */
    bool PrepareTraversal(const FUCPrepared& Record, FString& Error)
    {
        // From here until the new clips saved, no record can use the older ones.
        IFileManager::Get().Delete(*StampFile(Record.TraversalClips), false, true, true);
        // The prepared levels' actors, as saved (a level this run prepared is the package it saved).
        auto Actors = [](const FString& Level, TFunctionRef<void(ASCVehicle&)> Visit) {
            UPackage* Package = Level.IsEmpty() ? nullptr : LoadPackage(nullptr, *Level, LOAD_None);
            UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
            if (!World || !World->PersistentLevel) return false;
            for (AActor* Actor : World->PersistentLevel->Actors)
                if (ASCVehicle* Vehicle = Cast<ASCVehicle>(Actor)) Visit(*Vehicle);
            return true;
        };
        TArray<FString> Names;
        for (const FString& Level : {Record.VehicleLevel, Record.EnvironmentLevel})
            if (!Level.IsEmpty() && !Actors(Level, [&](ASCVehicle& Vehicle) {
                    for (const FString& Name : SCTraversal::ClipNames(Vehicle)) Names.AddUnique(Name);
                }))
            {
                Error = TEXT("the traversal clips: cannot load ") + Level;
                return false;
            }
        Names.Sort();
        TMap<FString, int32> Bones;
        FString Gender;
        Actors(Record.PlayerLevel, [&](ASCVehicle& Vehicle) {
            const USCRigComponent* Leader = Vehicle.PlayerKit && Vehicle.PlayerKit->HasData() ? USCPlayerBodyComponent::FindLeader(&Vehicle) : nullptr;
            // A body whose rig mesh did not load (a partial copy of the prepared content) has no skeleton to read against.
            if (!Leader || !Leader->GetSkeletalMeshAsset() || !Bones.IsEmpty()) return;
            Bones = USCPlayerBodyComponent::BoneMap(Leader);
            Gender = Vehicle.PlayerKit->Kit->Gender;
        });
        if (Bones.IsEmpty())
        {
            Error = TEXT("the traversal clips: no player body with its body rig's mesh in ") + Record.PlayerLevel + TEXT(" (prepare it with -Force)");
            return false;
        }
        FSCPlayerClipMap Clips;
        TArray<FString> Skipped;
        if (!Names.IsEmpty())
        {
            if (!OpenArchive(Error)) return false;
            const TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress = MakeShared<FSCExportProgress, ESPMode::ThreadSafe>();
            const TSharedPtr<FSCTarPackageSource> Source = Wait(Viewer->GetClient()->ExportPlayerClips(Gender, Names, Progress), TEXT("the traversal clips"), Progress, Error);
            if (!Source) return false;
            if (!SCTraversal::ReadClips(*Source, Gender, Names, Bones, /*bSkipMissing*/ true, Clips, Skipped, Error))
            {
                Error = TEXT("the traversal clips: ") + Error;
                return false;
            }
        }
        // A seat lists every action it has, some of which no route uses: one the archive does not supply is left out (a route
        // that needs it reports it when it asks).
        for (const FString& Why : Skipped) UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE traversal clip left out: %s"), *Why);
        const FString& Path = Record.TraversalClips;
        const FString File = FPackageName::LongPackageNameToFilename(Path, FPackageName::GetAssetPackageExtension());
        // The older clips go by their file, as an older level does (NewLevel): nothing here has loaded them.
        if (FindPackage(nullptr, *Path))
        {
            Error = FString::Printf(TEXT("the older %s is loaded: it cannot be replaced in this process"), *Path);
            return false;
        }
        if (IFileManager::Get().FileExists(*File) && !IFileManager::Get().Delete(*File, false, true, true))
        {
            Error = FString::Printf(TEXT("cannot delete the older %s: delete it and run again"), *File);
            return false;
        }
        IAssetRegistry::GetChecked().ScanModifiedAssetFiles({FPaths::ConvertRelativePathToFull(File)});
        UPackage* Package = CreatePackage(*Path);
        USCTraversalClipsData* Data = NewObject<USCTraversalClipsData>(Package, *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
        Data->BodyLevel = Record.PlayerLevel;
        Data->Clips = MakeShared<FSCPlayerClipMap>(MoveTemp(Clips));
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        Args.SaveFlags = SAVE_NoError;
        const FSavePackageResultStruct Saved = UPackage::Save(Package, Data, *File, Args);
        if (Saved.Result != ESavePackageResult::Success)
        {
            Error = FString::Printf(TEXT("cannot save %s (result %d)"), *Path, int32(Saved.Result));
            return false;
        }
        if (Record.TraversalSources().IsEmpty())
        {
            Error = TEXT("the traversal clips: a level of the record has no id in its stamp (prepare it with -Force)");
            return false;
        }
        // The archive build of the export, or (nothing asked of it) the body's.
        if (!WriteStamp(Path, Viewer ? Viewer->GetArchiveBuildId() : FUCPrepared::LevelBuild(Record.PlayerLevel), Record.TraversalSources(), Error)) return false;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE saved traversal=%s names=%d clips=%d left_out=%d gender=%s format=%d"), *Path, Names.Num(),
               Data->Clips->Num(), Skipped.Num(), *Gender, FUCPrepared::StampFormat);
        return true;
    }
};

int32 Failed(const FString& Id, const FString& Error)
{
    UE_LOG(LogSCPrepare, Error, TEXT("SC_PREPARE_FAILED scenario=%s %s"), *Id, *Error);
    return 1;
}

/** The route's own spelling of a listed environment: the one frame binding that SameContainer names (WP-F10 §3 "Section
 *  ids"); empty when none or several do. */
FString RouteEnvironment(const FJsonObject& Route, const FString& Source)
{
    TArray<FString> Found;
    const TArray<TSharedPtr<FJsonValue>>* Frames = nullptr;
    if (Route.TryGetArrayField(TEXT("frames"), Frames))
        for (const TSharedPtr<FJsonValue>& Value : *Frames)
        {
            FString Env;
            if (Value && Value->Type == EJson::Object && Value->AsObject()->TryGetStringField(TEXT("environment"), Env) &&
                FUCScenario::SameContainer(Env, Source))
                Found.AddUnique(Env);
        }
    return Found.Num() == 1 ? Found[0] : FString();
}
/** The route's landing area with a GUID (ignoring case): its environment, its mount (the writer's frame id) and its GUID as
 *  the route spells them. False unless exactly one. */
bool RouteLanding(const FJsonObject& Route, const FString& Guid, FString& OutEnvironment, FString& OutMount, FString& OutGuid)
{
    int32 Found = 0;
    const TArray<TSharedPtr<FJsonValue>>* Areas = nullptr;
    if (Route.TryGetArrayField(TEXT("landing_areas"), Areas))
        for (const TSharedPtr<FJsonValue>& Value : *Areas)
        {
            const TSharedPtr<FJsonObject> Area = Value && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
            FString G;
            if (Area && Area->TryGetStringField(TEXT("guid"), G) && G.TrimStartAndEnd().Equals(Guid, ESearchCase::IgnoreCase))
            {
                ++Found;
                OutGuid = G.TrimStartAndEnd();
                Area->TryGetStringField(TEXT("environment"), OutEnvironment);
                Area->TryGetStringField(TEXT("mount"), OutMount);
            }
        }
    return Found == 1 && !OutMount.IsEmpty() && !OutEnvironment.IsEmpty();
}
/** A failed child's FAIL lines (scenario-verify, pad-set), or Error when it printed none. */
FString FailLines(const FString& Out, const FString& Error)
{
    TArray<FString> Lines, Fails;
    Out.ParseIntoArrayLines(Lines);
    for (const FString& Line : Lines)
        if (Line.StartsWith(TEXT("FAIL "))) Fails.Add(Line);
    return Fails.IsEmpty() ? Error : FString::Join(Fails, TEXT("; "));
}
/** Nothing of a saved level is held while the next one imports or the writer exports (WP-F10 §6 "Resources"). */
void UnloadLevel(const FString& Level)
{
    GEditor->NewMap(/*bIsPartitionedWorld*/ false);
    CollectGarbage(RF_NoFlags, true); // the editor's own flags keep every saved asset (RF_Standalone)
    // D3D12 frees the heaps of the textures and buffers now gone, and those they were uploaded through, when frames end
    // (some at one page a frame), and a commandlet draws none: end empty ones until that frees nothing more.
    auto CommitMb = [] { return FPlatformMemory::GetStats().UsedVirtual / 1048576.0; };
    const double Before = CommitMb();
    double Last, Now = Before;
    constexpr int32 Batch = 128;
    int32 Frames = 0;
    do
    {
        Last = Now;
        ENQUEUE_RENDER_COMMAND(SCPrepareEmptyFrames)([Batch](FRHICommandListImmediate& Commands) {
            for (int32 I = 0; I < Batch; ++I) Commands.EndFrame();
            Commands.SubmitAndBlockUntilGPUIdle();
        });
        FlushRenderingCommands();
        Frames += Batch;
        Now = CommitMb();
    } while (Frames < 2 * Batch || Last - Now > 64); // what the first batch's frames held goes with the second's
    UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE unloaded %s editor_commit_mb=%.0f (%.0f before %d empty frames) peak_editor_commit_mb=%.0f"), *Level, Now, Before,
           Frames, FPlatformMemory::GetStats().PeakUsedVirtual / 1048576.0);
}
} // namespace

USCPrepareCommandlet::USCPrepareCommandlet()
{
    // A client: the levels it builds need a render scene (skeletal meshes, runtime textures, Nanite builds).
    IsClient = true;
    IsEditor = true;
    LogToConsole = true;
    ShowErrorCount = true;
}

int32 USCPrepareCommandlet::Main(const FString& Params)
{
    // -WriterDigest=<exe>: the engine's BLAKE3 of a pack writer's bytes, for package_showcase.ps1 -ListOnly (WP-F10 PR 2
    // review r1): a writer never attests to its own identity.
    if (FString WriterPath; FParse::Value(*Params, TEXT("WriterDigest="), WriterPath))
    {
        FString Digest, DigestError;
        if (!SCPrepareDeep::FileDigest(WriterPath, Digest, DigestError))
        {
            UE_LOG(LogSCPrepare, Error, TEXT("SC_WRITER_DIGEST_FAILED %s"), *DigestError);
            return 1;
        }
        UE_LOG(LogSCPrepare, Display, TEXT("SC_WRITER_DIGEST %s %s"), *Digest, *WriterPath);
        return 0;
    }
    FString Id;
    if (!FParse::Value(*Params, TEXT("Scenario="), Id) || Id.IsEmpty())
    {
        UE_LOG(LogSCPrepare, Error, TEXT("SC_PREPARE_FAILED no -Scenario=<name> (a file under Config/Scenarios, without .json)"));
        return 1;
    }
    FUCScenario Scenario;
    FString Error;
    if (!FUCScenario::Load(Id, Scenario, Error)) return Failed(Id, Error);
    FString LeafSetting;
    const bool bLeafError = FParse::Value(*Params, TEXT("LeafErrorTexels="), LeafSetting);
    const bool bUncut = FParse::Param(*Params, TEXT("UncutLeaves"));
    if (bLeafError || bUncut)
    {
        float Texels = 0;
        if (!Scenario.Valley || (bLeafError && (bUncut || !LeafSetting.IsNumeric() ||
            !LexTryParseString(Texels, *LeafSetting) || !FMath::IsFinite(Texels) || Texels < 0 || Texels > 64)))
            return Failed(Id, TEXT("Choose -LeafErrorTexels=0..64 or -UncutLeaves for a valley."));
        const auto& Vars = IConsoleManager::Get();
        auto* Cut = Vars.FindConsoleVariable(TEXT("sc.Import.CutLeaves"));
        auto* ErrorVar = Vars.FindConsoleVariable(TEXT("sc.Import.LeafErrorTexels"));
        if (!Cut || !ErrorVar) return Failed(Id, TEXT("The leaf cutter console variables were not registered."));
        Cut->SetWithCurrentPriority(bUncut ? 0 : 1);
        if (bLeafError) ErrorVar->SetWithCurrentPriority(Texels);
    }
    FPrepare Prepare;
    // The archive's headless viewer goes before the process exits, also after a failure (its world's subsystems).
    ON_SCOPE_EXIT
    {
        if (Prepare.Viewer) USCViewerSubsystem::DestroyHeadless(Prepare.Viewer);
    };
    Prepare.bForce = FParse::Param(*Params, TEXT("Force"));
    // WP-F10 §3 "Archive": the archive resolved once, the path the Rust session opened (auto-discovery included) and its
    // build; every archive-reading child gets that path. And the one pack writer, built or named once.
    auto Resolve = [&](FString& Why) {
        if (!Prepare.OpenArchive(Why)) return false;
        Prepare.ArchiveBuild = Prepare.Viewer->GetArchiveBuildId();
        Prepare.ArchivePath = Prepare.Viewer->GetArchivePath();
        if (Prepare.ArchiveBuild.IsEmpty() || Prepare.ArchivePath.IsEmpty())
        {
            Why = TEXT("the archive opened without a build or a path (an older bridge library: run scripts/build_ffi.ps1)");
            return false;
        }
        if (!SCPrepareDeep::ResolveWriter(Params, Prepare.Writer, Why)) return false;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE archive=%s build=%s writer=%s"), *Prepare.ArchivePath, *Prepare.ArchiveBuild, *Prepare.Writer);
        return true;
    };
    // The deep check resolves the scenario vehicle's skin against its package again (SCPrepareDeep::PaintProblem).
    auto PaintResolver = [&Prepare](const FString& Class, const FString& Skin, FString& Key, FString& Why) {
        return Prepare.ResolvePaintKey(Class, Skin, Key, Why);
    };
    // -Check: whether the prepared record runs and is current, deeply (WP-F10 §4: levels, stamps, presentation, the route
    // and, in Rust, the packs); the packaging asks it (WP-O1-4b-3c).
    if (FParse::Param(*Params, TEXT("Check")))
    {
        FUCPrepared Prepared;
        FString Why;
        if (!FUCPrepared::Load(Id, Prepared, Why)) Why += TEXT(": run ") + FUCPrepared::PrepareCommand(Id);
        else if (!Resolve(Why)) Why = TEXT("cannot check deeply: ") + Why;
        else Why = SCPrepareDeep::Problem(Prepared, Scenario, FUCPrepared::File(Id), Prepare.ArchiveBuild, Prepare.Writer, PaintResolver);
        if (!Why.IsEmpty())
        {
            UE_LOG(LogSCPrepare, Error, TEXT("SC_PREPARE_CHECK scenario=%s stale: %s"), *Id, *Why);
            return 1;
        }
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE_CHECK scenario=%s current"), *Id);
        return 0;
    }
    if (!IsAllowCommandletRendering())
        return Failed(Id, TEXT("the prep step needs a renderer for runtime textures and Nanite builds: add -AllowCommandletRendering"));
    const double Start = FPlatformTime::Seconds();
    double StepStart = Start;
    // Wall time and the editor's peak working set per step (WP-F10 §6 "Resources").
    auto Step = [&StepStart](const TCHAR* Name) {
        const double Now = FPlatformTime::Seconds();
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE_STEP %s seconds=%.1f peak_editor_mb=%.0f"), Name, Now - StepStart,
               FPlatformMemory::GetStats().PeakUsedPhysical / 1048576.0);
        StepStart = Now;
    };
    // The actor pack's entity class (WP-F8 §3.5; §3.1's `Player`): the prep step's configuration names it, never a literal
    // here (DefaultGame.ini [UnrealCitizen.Prepare] ActorClass), read before any work so that a missing key fails at once.
    FString ActorClass;
    if (!GConfig->GetString(TEXT("UnrealCitizen.Prepare"), TEXT("ActorClass"), ActorClass, GGameIni) ||
        (ActorClass = ActorClass.TrimStartAndEnd()).IsEmpty() || ActorClass.Contains(TEXT("\"")))
        return Failed(Id, TEXT("no actor class: set ActorClass under [UnrealCitizen.Prepare] in game/Config/DefaultGame.ini (WP-F8 §3.5)"));
    if (!Resolve(Error)) return Failed(Id, Error);
    FString WriterDigest;
    if (!SCPrepareDeep::FileDigest(Prepare.Writer, WriterDigest, Error)) return Failed(Id, Error);
    // The route the definition names (Load checked the definition against it).
    TSharedPtr<FJsonObject> Route;
    FString RouteFile;
    if (!Scenario.World.IsEmpty())
    {
        RouteFile = FPaths::ConvertRelativePathToFull(FUCScenario::WorldFile(Scenario.World));
        FString RouteJson;
        if (!FFileHelper::LoadFileToString(RouteJson, *RouteFile) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RouteJson), Route) || !Route)
            return Failed(Id, TEXT("the route does not read: ") + RouteFile);
    }
    Step(TEXT("resolve"));

    FUCPrepared Record;
    Record.Format = FUCPrepared::RecordFormat;
    Record.Scenario = Id;
    Record.Definition = Scenario.Json;
    Record.CargoDefinition = Scenario.CargoJson;
    Record.ProvenanceArchive = Prepare.ArchiveBuild;
    Record.ProvenanceWriter = WriterDigest;
    Record.ProvenanceStampFormat = FUCPrepared::StampFormat;
    // The cargo setup, and the tractor record it names: one read, so a missing one fails before the exports.
    FSCCargoScenario Cargo;
    if (!Scenario.Cargo.IsEmpty())
    {
        if (!FSCCargoScenario::Parse(Scenario.CargoJson, Cargo, Error) || !Prepare.PrepareTractor(Cargo.Drone, Record.TractorRecordJson, Error))
            return Failed(Id, TEXT("cargo setup ") + Scenario.Cargo + TEXT(": ") + Error);
    }
    // 1. Each environment, in list order: its level (presentation unchanged: rigs open, PlaceOnFloor). A valley is its
    // scenario's only one, and its pack is written with its level.
    SCPrepareValley::FFiles Valley;
    for (int32 I = 0; I < Scenario.Environments.Num(); ++I)
    {
        FUCPrepared::FEnvironmentEntry E;
        E.Source = Scenario.Environments[I];
        E.Level = USCViewerSubsystem::EnvironmentLevelPath(E.Source);
        E.Pack = FUCPrepared::EnvironmentPackPath(Id, I);
        E.Rigs = TEXT("open"); // PrepareEnvironment's presentation state
        if (Scenario.Valley)
        {
            if (!Prepare.PrepareValley(Id, *Scenario.Valley, E, Valley, Error)) return Failed(Id, TEXT("the valley: ") + Error);
            UnloadLevel(E.Level);
        }
        else if (!Prepare.Kept(E.Level))
        {
            if (!Prepare.PrepareEnvironment(E.Source, E.Level, Error)) return Failed(Id, Error);
            UnloadLevel(E.Level);
        }
        Record.Environments.Add(E);
    }
    Record.EnvironmentLevel = Record.Environments.IsValidIndex(Scenario.StartEnvironment) ? Record.Environments[Scenario.StartEnvironment].Level : FString();
    Step(TEXT("environments"));
    // 2. Each vehicle class (the scenario's first, then the placements', once per class ignoring case), under the archive's
    // spelling: the scenario's skin for its own vehicle, the default paint for the others.
    const TArray<FString> Classes = Scenario.VehicleClasses();
    for (int32 I = 0; I < Classes.Num(); ++I)
    {
        FUCPrepared::FVehicleEntry V;
        if (!Prepare.RecordName(Classes[I], V.Record, Error)) return Failed(Id, Error);
        V.Pack = FUCPrepared::VehiclePackPath(Id, I);
        // A default paint's level is known before the export (a named paint's only from the package's paints).
        const bool bDefaultPaint = I > 0 || Scenario.HasDefaultSkin();
        V.Level = FUCPrepared::VehicleLevelPath(V.Record, FString());
        if (!(bDefaultPaint && Prepare.Kept(V.Level)))
        {
            if (!Prepare.PrepareVehicle(V.Record, bDefaultPaint ? FString(TEXT("default")) : Scenario.Skin, V.Level, V.PaintKey, Error))
                return Failed(Id, Error);
            UnloadLevel(V.Level);
        }
        Record.Vehicles.Add(V);
    }
    Record.VehicleLevel = Record.Vehicles[0].Level;
    Step(TEXT("vehicles"));
    // The player body: one level per body (its definition's "player"), shared by the scenarios that name the same one.
    Record.PlayerLevel = Scenario.PlayerLevel();
    if (!Prepare.Kept(Record.PlayerLevel) && !Prepare.PreparePlayer(Scenario, Record.PlayerLevel, Error)) return Failed(Id, Error);
    // The cargo setup's boxes (a level per box entity, shared by scenarios) and the effects on them (WP-O1-4b-3).
    if (!Scenario.Cargo.IsEmpty())
    {
        for (const FString& Entity : Cargo.Entities())
        {
            const FString Level = FUCPrepared::CargoLevelPath(Entity);
            if (Level.IsEmpty()) return Failed(Id, TEXT("cargo box entity \"") + Entity + TEXT("\" names no level"));
            Record.CargoLevels.Add(Entity, Level);
            if (!Prepare.Kept(Level) && !Prepare.PrepareBox(Entity, Level, Error)) return Failed(Id, Error);
        }
        // Its obstacles (WP-O1-4b-3c): each entity's ship level, default paint (an extra instance streams it).
        for (const FSCCargoScenario::FObstacle& O : Cargo.Obstacles)
        {
            if (Record.ObstacleLevels.Contains(O.Entity)) continue;
            // Its Garage row first ("fleet": false unless it is a fleet ship already): its level, once stamped, is not taken
            // for a fleet ship whatever fails later.
            if (O.Entity != Scenario.Vehicle && !Prepare.PrepareGarageDetails({{O.Entity, false, FString()}}, Error)) return Failed(Id, Error);
            FString Level = USCViewerSubsystem::ShipLevelPath(O.Entity), Key;
            if (!Prepare.Kept(Level))
            {
                if (!Prepare.PrepareVehicle(O.Entity, TEXT("default"), Level, Key, Error))
                    return Failed(Id, TEXT("obstacle ") + O.Entity + TEXT(": ") + Error);
                UnloadLevel(Level);
            }
            Record.ObstacleLevels.Add(O.Entity, Level);
        }
        if (!Prepare.PrepareFx(Cargo, Record.CargoLevels, Scenario.Vehicle, Record.CargoFxJson, Error)) return Failed(Id, Error);
    }
    // The Garage's details of its prepared ships (WP-O1-4b-3c): the vehicle and the obstacles, in the shared table.
    {
        TArray<FPrepare::FGarageShip> Ships = {{Scenario.Vehicle, true, Record.VehicleLevel}};
        for (const auto& [Entity, Level] : Record.ObstacleLevels)
            if (Entity != Scenario.Vehicle) Ships.Add({Entity, false, Level});
        if (!Prepare.PrepareGarageDetails(Ships, Error)) return Failed(Id, Error);
    }
    // Its music (WP-O1-4b-3c): the catalogue kept, its cue saved as a wave (kept only from the same build, as before).
    if (!Prepare.PrepareMusic(Scenario.Music, Record, Error)) return Failed(Id, Error);
    // The seat and ladder clips for that body: read again unless they were read from these very levels (their stamps' ids:
    // a level saved again since, by this run or another scenario's sharing it, makes them stale) and from this build.
    // Their names come from the levels' records, their bones from the body.
    Record.TraversalClips = USCViewerSubsystem::TraversalClipsPath(Record.PlayerLevel, Record.VehicleLevel, Record.EnvironmentLevel);
    if (!(Prepare.Kept(Record.TraversalClips) && !Record.TraversalSources().IsEmpty() &&
          FUCPrepared::RecordedSources(Record.TraversalClips) == Record.TraversalSources()) &&
        !Prepare.PrepareTraversal(Record, Error))
        return Failed(Id, Error);
    Step(TEXT("player, cargo, music, traversal"));
    // Each environment's presentation as its saved level has it: the actor's transform (a translation) and the ship bay
    // FindShipBay finds on it (the deep check reads the same).
    for (FUCPrepared::FEnvironmentEntry& E : Record.Environments)
    {
        if (!SCPrepareDeep::ReadPresentation(E.Level, E.TranslationCm, E.ShipBay, Error)) return Failed(Id, Error);
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE presentation %s level_from_authored_cm=%s ship_bay=%s"), *E.Source, *E.TranslationCm.ToString(),
               E.ShipBay.IsEmpty() ? TEXT("(none)") : *E.ShipBay);
    }
    UnloadLevel(TEXT("the levels read back")); // the writer exports each source again, beside this process
    Step(TEXT("presentation"));

    // 3. The packs, always regenerated, by the one writer with the resolved archive, each to a temporary file under ./out/,
    // then moved under Content/SCPacks/<id>/ (WP-F10 §3 "Files"). Environment sections under the route's spelling (with
    // "world"), vehicle sections under the archive's class name.
    const FString Temp = FPaths::Combine(SCPrepareDeep::RepositoryRoot(), TEXT("out/sim-packs"), Id);
    const FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
    TArray<TPair<FString, FString>> Moves; // temporary file, its path relative to Content/
    TArray<FString> SectionSources;
    FString Last;
    for (FUCPrepared::FEnvironmentEntry& E : Record.Environments)
    {
        const FString Section = Route ? RouteEnvironment(*Route, E.Source) : E.Source;
        if (Section.IsEmpty()) return Failed(Id, FString::Printf(TEXT("the route %s binds %s not exactly once"), *Scenario.World, *E.Source));
        const FString File = FPaths::Combine(Temp, FPaths::GetCleanFilename(E.Pack));
        if (Scenario.Valley) // the valley's own folder stays whole
        {
            if (IFileManager::Get().Copy(*File, *Valley.Pack()) != COPY_OK) return Failed(Id, TEXT("cannot copy ") + Valley.Pack() + TEXT(" to ") + File);
        }
        else if (!Prepare.WritePack(FString::Printf(TEXT("sim-pack \"%s\" \"%s\""), *Section, *File), true, File, E.PackDigest, Last, Error))
            return Failed(Id, Error);
        SectionSources.Add(Section);
        Moves.Emplace(File, E.Pack);
    }
    for (FUCPrepared::FVehicleEntry& V : Record.Vehicles)
    {
        const FString File = FPaths::Combine(Temp, FPaths::GetCleanFilename(V.Pack));
        if (!Prepare.WritePack(FString::Printf(TEXT("sim-pack \"%s\" \"%s\""), *V.Record, *File), true, File, V.PackDigest, Last, Error)) return Failed(Id, Error);
        Moves.Emplace(File, V.Pack);
    }
    if (Route)
    {
        FUCPrepared::FWorldEntry W;
        W.Route = Scenario.World;
        W.Pack = FUCPrepared::WorldPackPath(Id);
        if (!SCPrepareDeep::FileDigest(RouteFile, W.RouteDigest, Error)) return Failed(Id, Error);
        const FString File = FPaths::Combine(Temp, FPaths::GetCleanFilename(W.Pack));
        // The route's terrain sections only when the definition asks for the surface mesh (WP-F10 §6 step 3).
        if (!Prepare.WritePack(FString::Printf(TEXT("world-pack --route \"%s\"%s \"%s\""), *RouteFile, Scenario.TerrainMesh ? TEXT(" --terrain") : TEXT(""), *File),
                               true, File, W.PackDigest, Last, Error))
            return Failed(Id, Error);
        // The route bytes the child parsed are the requested file's (WP-F10 §4).
        if (SCPrepareDeep::Token(Last, TEXT("route")) != W.RouteDigest)
            return Failed(Id, FString::Printf(TEXT("world-pack parsed a route with digest \"%s\", %s has %s"), *SCPrepareDeep::Token(Last, TEXT("route")), *RouteFile,
                                              *W.RouteDigest));
        Moves.Emplace(File, W.Pack);
        Record.World = W;
    }
    // The actor pack (WP-F8 §3.5): the player's `actor` section, for every scenario, of the configured entity class (above).
    {
        FUCPrepared::FActorEntry A;
        A.Pack = FUCPrepared::ActorPackPath(Id);
        const FString File = FPaths::Combine(Temp, FPaths::GetCleanFilename(A.Pack));
        if (!Prepare.WritePack(FString::Printf(TEXT("actor-pack \"%s\" \"%s\""), *ActorClass, *File), true, File, A.PackDigest, Last, Error))
            return Failed(Id, Error);
        Moves.Emplace(File, A.Pack);
        Record.Actor = A;
    }
    // The bundle, for every scenario (WP-F8 §3.5; worldless ones included): its inputs in the order the record's one rule
    // gives (FUCPrepared::BundleInputPacks: [world] + environments + vehicles + actor), which Problem requires of
    // bundle.inputs; the merge runs the cross-section checks.
    {
        FUCPrepared::FBundleEntry B;
        B.Pack = FUCPrepared::BundlePackPath(Id);
        FString Inputs;
        for (const auto& [Relative, Digest] : Record.BundleInputPacks())
        {
            const TPair<FString, FString>* Written = Moves.FindByPredicate([&Relative](const TPair<FString, FString>& M) { return M.Value == Relative; });
            if (!Written) return Failed(Id, FString::Printf(TEXT("the bundle input %s was not written by this run"), *Relative));
            Inputs += FString::Printf(TEXT(" \"%s\""), *Written->Key);
            B.Inputs.Add(Digest);
        }
        const FString BundleFile = FPaths::Combine(Temp, FPaths::GetCleanFilename(B.Pack));
        if (!Prepare.WritePack(FString::Printf(TEXT("sim-pack-merge \"%s\"%s"), *BundleFile, *Inputs), false, BundleFile, B.Digest, Last, Error))
            return Failed(Id, Error);
        Moves.Emplace(BundleFile, B.Pack);
        Record.Bundle = B;
    }
    // WP-F8 §8 (note i29): the prepared start, when the definition names player.start_seat — the seat resolved on the
    // primary vehicle's pack by `scviewer scenario-start` (archive-free: the full pose id, the exit route present; for a
    // standing start or an exit witness also the exit derived on the vehicle's own deck: the initial support query, the
    // first tick executed, the facing), and a pilot seat by vehicles[0]'s saved seat records; a refusal fails the prep.
    if (!Scenario.StartSeat.IsEmpty())
    {
        auto Written = [&Moves](const FString& Relative) -> const FString*
        {
            const TPair<FString, FString>* M = Moves.FindByPredicate([&Relative](const TPair<FString, FString>& P) { return P.Value == Relative; });
            return M ? &M->Key : nullptr;
        };
        const FString* VehicleFile = Written(Record.Vehicles[0].Pack);
        const FString* ActorFile = Record.Actor ? Written(Record.Actor->Pack) : nullptr;
        if (!VehicleFile || !ActorFile) return Failed(Id, TEXT("the prepared start needs this run's vehicles[0] and actor packs"));
        if (FString Why = SCPrepareDeep::StartSeatProblem(Record, Scenario); !Why.IsEmpty()) return Failed(Id, Why);
        FString Out;
        double Seconds = 0;
        const bool bDerives = Scenario.StartMode == TEXT("standing") || Scenario.bExitWitness;
        const FString Args = FString::Printf(TEXT("scenario-start --vehicle \"%s\" --actor \"%s\" --seat \"%s\" --mode %s%s"), **VehicleFile, **ActorFile,
                                             *Scenario.StartSeat, *Scenario.StartMode, Scenario.bExitWitness ? TEXT(" --exit-witness") : TEXT(""));
        if (!SCPrepareDeep::RunWriter(Prepare.Writer, Args, Out, Seconds, Error))
            return Failed(Id, FString::Printf(TEXT("the prepared start of %s: %s"), *Scenario.StartSeat, *FailLines(Out, Error)));
        const FString Line = SCPrepareDeep::LastLine(Out);
        TArray<FString> Feet;
        SCPrepareDeep::Token(Line, TEXT("feet_mm")).ParseIntoArray(Feet, TEXT(","));
        FUCPrepared::FPlayerStartEntry P;
        P.VehicleIndex = 0;
        P.Seat = SCPrepareDeep::Token(Line, TEXT("seat"));
        P.Mode = SCPrepareDeep::Token(Line, TEXT("mode"));
        P.bExit = bDerives;
        if (!Line.StartsWith(TEXT("player_start ")) || P.Seat != Scenario.StartSeat || P.Mode != Scenario.StartMode || (Feet.Num() == 3) != bDerives)
            return Failed(Id, TEXT("scenario-start: unexpected output: ") + Line);
        if (bDerives)
        {
            P.FacingUdeg = FCString::Atoi64(*SCPrepareDeep::Token(Line, TEXT("facing_udeg")));
            for (int32 K = 0; K < 3; ++K) P.FeetMm[K] = FCString::Atoi(*Feet[K]);
        }
        Record.PlayerStart = P;
        UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE start %s seconds=%.1f"), *Line, Seconds);
    }
    for (const auto& [File, Relative] : Moves)
    {
        const FString Final = FPaths::Combine(Content, Relative);
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Final), true);
        if (!IFileManager::Get().Move(*Final, *File, true, true)) return Failed(Id, FString::Printf(TEXT("cannot move %s to %s"), *File, *Final));
    }
    Record.EnvironmentPackDigest = Record.Environments.IsValidIndex(Scenario.StartEnvironment) ? Record.Environments[Scenario.StartEnvironment].PackDigest : FString();
    Record.VehiclePackDigest = Record.Vehicles[0].PackDigest;
    Step(TEXT("packs"));
    // 4. The placements, from the definition, the route's landing areas (the world section's, which scenario-verify checks)
    // and the lists.
    for (int32 I = 0; I < Scenario.Placements.Num(); ++I)
    {
        const FUCScenario::FPlacement& D = Scenario.Placements[I];
        FUCPrepared::FPlacementEntry P;
        FString Environment, Mount, Guid;
        if (!Route || !RouteLanding(*Route, D.LandingArea, Environment, Mount, Guid))
            return Failed(Id, FString::Printf(TEXT("the placement on %s: not exactly one route landing area with a mount"), *D.LandingArea));
        P.Id = I;
        P.Vehicle = D.Vehicle;
        P.LandingArea = D.LandingArea;
        P.bPilot = D.bPilot;
        P.EnvironmentIndex = Record.Environments.IndexOfByPredicate([&](const FUCPrepared::FEnvironmentEntry& E) { return FUCScenario::SameContainer(E.Source, Environment); });
        P.VehicleIndex = Record.Vehicles.IndexOfByPredicate([&](const FUCPrepared::FVehicleEntry& V) { return V.Record.Equals(D.Vehicle, ESearchCase::IgnoreCase); });
        if (P.EnvironmentIndex == INDEX_NONE || P.VehicleIndex == INDEX_NONE)
            return Failed(Id, FString::Printf(TEXT("the placement on %s: its environment or vehicle is not listed"), *D.LandingArea));
        P.Environment = Record.Environments[P.EnvironmentIndex].Source;
        P.Pad = Mount + TEXT("/") + Guid;
        Record.Placements.Add(P);
    }
    // 5. The terrain level (PR 2, §7): the glb terrain-mesh writes from the bundle, imported into its own level, stamped with
    // what it was made from; kept only when its stamp records exactly these inputs, this writer and this glb.
    if (Scenario.TerrainMesh)
    {
        if (!Record.World || !Record.Bundle) return Failed(Id, TEXT("terrain_mesh without a world"));
        FUCPrepared::FTerrainLevelEntry T;
        T.Frame = Scenario.TerrainMesh->Frame;
        T.Level = FUCPrepared::TerrainLevelPath(Id, T.Frame, Scenario.TerrainMesh->Texels);
        const FString Glb = FPaths::Combine(Temp, TEXT("terrain"), FPackageName::GetShortName(T.Level) + TEXT(".glb"));
        FString Read;
        if (!SCPrepareTerrain::WriteMesh(Prepare.Writer, FPaths::Combine(Content, Record.Bundle->Pack), T.Frame, Scenario.TerrainMesh->Texels, Glb, T.MeshDigest,
                                         Read, Last, Error))
            return Failed(Id, Error);
        if (Read != Record.Bundle->Digest)
            return Failed(Id, FString::Printf(TEXT("terrain-mesh read the bundle %s, the record's is %s"), *Read, *Record.Bundle->Digest));
        const SCPrepareTerrain::FStamp Stamp{T.MeshDigest, Record.Bundle->Digest, FUCScenario::FrameJson(T.Frame), WriterDigest, Scenario.TerrainMesh->Texels};
        SCPrepareTerrain::FStamp Saved;
        if (Prepare.Kept(T.Level) && SCPrepareTerrain::ReadStamp(T.Level, Saved) && Saved == Stamp)
        {
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE terrain kept %s (its stamp records this glb, bundle, frame, texels and writer)"), *T.Level);
        }
        else if (!Prepare.PrepareTerrain(Glb, T.Level, Stamp, Error))
            return Failed(Id, Error);
        Record.TerrainLevel = T;
        Step(TEXT("terrain level"));
    }
    // 6. The level digests of every level the record names.
    for (const FString& Level : Record.NamedLevels())
    {
        FString Digest;
        if (!SCPrepareDeep::LevelDigest(Level, Digest, Error)) return Failed(Id, Error);
        Record.LevelDigests.Add(Level, Digest);
    }
    Step(TEXT("level digests"));
    // The archive builds the levels were prepared from (information; provenance.archive is the resolved one).
    TArray<FString> Builds;
    TArray<FString> Prepared = Record.NamedLevels();
    Prepared.Add(Record.TraversalClips);
    for (const auto& [Cue, Wave] : Record.MusicWaves) Prepared.Add(Wave);
    for (const FString& Level : Prepared)
        if (const FString Build = FUCPrepared::LevelBuild(Level); !Level.IsEmpty()) Builds.AddUnique(Build.IsEmpty() ? FString(TEXT("unknown")) : Build);
    Record.Archive = FString::Join(Builds, TEXT(", "));
    Record.PreparedAt = FDateTime::UtcNow().ToIso8601();
    // 7. The structural pad check (with "world"): each environment pack against the LandingArea entities of every SOC of
    // every mount of its own hierarchy, enumerated by the check (scviewer pad-set), not by the writer.
    if (Route)
        for (int32 I = 0; I < Record.Environments.Num(); ++I)
        {
            const FString Pack = FPaths::Combine(Content, Record.Environments[I].Pack);
            FString Out;
            double Seconds = 0;
            const FString Args = FString::Printf(TEXT("--p4k \"%s\" pad-set \"%s\" --pack \"%s\""), *Prepare.ArchivePath, *SectionSources[I], *Pack);
            if (!SCPrepareDeep::RunWriter(Prepare.Writer, Args, Out, Seconds, Error))
                return Failed(Id, FString::Printf(TEXT("environments[%d] %s: the pad check: %s"), I, *SectionSources[I], *FailLines(Out, Error)));
            if (SCPrepareDeep::Token(SCPrepareDeep::LastLine(Out), TEXT("archive")) != Prepare.ArchiveBuild)
                return Failed(Id, FString::Printf(TEXT("pad-set read another archive: %s"), *SCPrepareDeep::LastLine(Out)));
            UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE pads environments[%d] %s seconds=%.1f"), I, *SCPrepareDeep::LastLine(Out), Seconds);
        }
    Step(TEXT("pad check"));
    // 8. The candidate record beside the published one, checked deeply against the new outputs, then moved over it (a
    // failed prep leaves the previous record).
    IFileManager::Get().MakeDirectory(*FUCPrepared::Directory(), true);
    const FString Final = FUCPrepared::File(Id), Candidate = Final + TEXT(".candidate");
    if (!FFileHelper::SaveStringToFile(Record.ToJson(), *Candidate, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        return Failed(Id, TEXT("cannot write ") + Candidate);
    if (const FString Why = SCPrepareDeep::Problem(Record, Scenario, Candidate, Prepare.ArchiveBuild, Prepare.Writer, PaintResolver); !Why.IsEmpty())
        return Failed(Id, TEXT("the candidate record ") + Candidate + TEXT(" fails its deep check: ") + Why);
    if (!IFileManager::Get().Move(*Final, *Candidate, true, true)) return Failed(Id, FString::Printf(TEXT("cannot move %s to %s"), *Candidate, *Final));
    Step(TEXT("deep check"));
    TArray<FString> PackDigests;
    for (const FUCPrepared::FEnvironmentEntry& E : Record.Environments) PackDigests.Add(E.Pack + TEXT("=") + E.PackDigest);
    for (const FUCPrepared::FVehicleEntry& V : Record.Vehicles) PackDigests.Add(V.Pack + TEXT("=") + V.PackDigest);
    if (Record.World) PackDigests.Add(Record.World->Pack + TEXT("=") + Record.World->PackDigest);
    if (Record.Actor) PackDigests.Add(Record.Actor->Pack + TEXT("=") + Record.Actor->PackDigest);
    if (Record.Bundle) PackDigests.Add(Record.Bundle->Pack + TEXT("=") + Record.Bundle->Digest);
    UE_LOG(LogSCPrepare, Display, TEXT("SC_PREPARE_DONE scenario=%s environments=%d vehicles=%d player=%s record=%s writer=%s packs=%s seconds=%.0f"), *Id,
           Record.Environments.Num(), Record.Vehicles.Num(), *Record.PlayerLevel, *Final, *WriterDigest, *FString::Join(PackDigests, TEXT(",")),
           FPlatformTime::Seconds() - Start);
    return 0;
}
