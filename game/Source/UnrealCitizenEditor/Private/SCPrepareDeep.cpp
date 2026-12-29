// SCPrepareDeep (SCPrepareDeep.h): level digests, saved presentation, the pack writer and Problem(Deep) (WP-F10 §3, §4).
#include "SCPrepareDeep.h"
#include "SCEnvironment.h"
#include "SCPrepareTerrain.h"
#include "SCPrepareValley.h"
#include "SCVehicle.h"
#include "UCScenario.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/ParallelFor.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Hash/Blake3.h"
#include "LevelEditorSubsystem.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <psapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogSCPrepareDeep, Log, All);

namespace
{
/** Recorded and saved translations agree to the JSON round trip's precision. */
constexpr double TranslationToleranceCm = 1.0e-3;

FString HexOf(const FBlake3Hash& Hash)
{
    return BytesToHexLower(Hash.GetBytes(), sizeof(FBlake3Hash::ByteArray));
}
/** Ordinal (byte order for the ASCII names a package or content path has; case-sensitive). */
bool Ordinal(const FString& A, const FString& B)
{
    return FCString::Strcmp(*A, *B) < 0;
}
} // namespace

FString SCPrepareDeep::RepositoryRoot()
{
    return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
}

bool SCPrepareDeep::FileDigest(const FString& File, FString& OutDigest, FString& Error)
{
    const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*File, FILEREAD_Silent));
    if (!Reader)
    {
        Error = TEXT("cannot read ") + File;
        return false;
    }
    FBlake3 Hasher;
    TArray<uint8> Buffer;
    Buffer.SetNumUninitialized(1 << 20);
    for (int64 Left = Reader->TotalSize(); Left > 0;)
    {
        const int64 Count = FMath::Min<int64>(Left, Buffer.Num());
        Reader->Serialize(Buffer.GetData(), Count);
        if (Reader->IsError())
        {
            Error = TEXT("cannot read ") + File;
            return false;
        }
        Hasher.Update(Buffer.GetData(), uint64(Count));
        Left -= Count;
    }
    OutDigest = HexOf(Hasher.Finalize());
    return true;
}

FString SCPrepareDeep::TextDigest(const FString& Text)
{
    const FTCHARToUTF8 Utf8(*Text);
    return HexOf(FBlake3::HashBuffer(Utf8.Get(), uint64(Utf8.Length())));
}

bool SCPrepareDeep::LevelManifest(const FString& Level, FString& OutManifest, FString& Error)
{
    IAssetRegistry& Registry = IAssetRegistry::GetChecked();
    static const FString Under = TEXT("/Game/SC/");
    // The level and its /Game/SC dependencies, breadth first: each layer's files scanned again (the registry must describe
    // the files as they are now, saved by this process or another), then their dependencies read.
    TArray<TPair<FString, FString>> Packages; // name, file
    TSet<FName> Seen = {FName(*Level)};
    TArray<FName> Frontier = {FName(*Level)};
    while (!Frontier.IsEmpty())
    {
        TArray<FString> Files;
        TArray<FName> Present;
        for (const FName Package : Frontier)
        {
            FString File;
            if (!FPackageName::DoesPackageExist(Package.ToString(), &File))
            {
                // A dependency that is gone leaves the listing (the digest changes); the level itself must be there.
                if (Package == FName(*Level))
                {
                    Error = TEXT("no level ") + Level;
                    return false;
                }
                UE_LOG(LogSCPrepareDeep, Warning, TEXT("SC_PREPARE level %s depends on %s, which does not exist"), *Level, *Package.ToString());
                continue;
            }
            Files.Add(FPaths::ConvertRelativePathToFull(File));
            Present.Add(Package);
        }
        Registry.ScanFilesSynchronous(Files, /*bForceRescan*/ true);
        TArray<FName> Next;
        for (int32 I = 0; I < Present.Num(); ++I)
        {
            Packages.Emplace(Present[I].ToString(), Files[I]);
            TArray<FName> Dependencies;
            Registry.GetDependencies(Present[I], Dependencies, UE::AssetRegistry::EDependencyCategory::Package,
                                     UE::AssetRegistry::FDependencyQuery()); // hard and soft
            for (const FName Dependency : Dependencies)
                if (Dependency.ToString().StartsWith(Under, ESearchCase::CaseSensitive) && !Seen.Contains(Dependency))
                {
                    Seen.Add(Dependency);
                    Next.Add(Dependency);
                }
        }
        Frontier = MoveTemp(Next);
    }
    // The level's loose files: everything under Content/SCAudio/<level name>.
    TArray<TPair<FString, FString>> Loose; // path relative to Content/, file
    {
        FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()).Replace(TEXT("\\"), TEXT("/"));
        if (!Content.EndsWith(TEXT("/"))) Content += TEXT("/");
        const FString Folder = Content + TEXT("SCAudio/") + FPackageName::GetShortName(Level);
        TArray<FString> Found;
        if (IFileManager::Get().DirectoryExists(*Folder)) IFileManager::Get().FindFilesRecursive(Found, *Folder, TEXT("*"), true, false, false);
        for (FString& File : Found)
        {
            File = FPaths::ConvertRelativePathToFull(File).Replace(TEXT("\\"), TEXT("/"));
            if (!File.StartsWith(Content))
            {
                Error = TEXT("cannot name ") + File + TEXT(" relative to ") + Content;
                return false;
            }
            Loose.Emplace(File.RightChop(Content.Len()), File);
        }
    }
    Packages.Sort([](const auto& A, const auto& B) { return Ordinal(A.Key, B.Key); });
    Loose.Sort([](const auto& A, const auto& B) { return Ordinal(A.Key, B.Key); });
    TArray<TPair<FString, FString>> All = Packages;
    All.Append(Loose);
    TArray<FString> Digests, Errors;
    Digests.SetNum(All.Num());
    Errors.SetNum(All.Num());
    ParallelFor(All.Num(), [&](int32 I) { FileDigest(All[I].Value, Digests[I], Errors[I]); });
    FString Manifest;
    for (int32 I = 0; I < All.Num(); ++I)
    {
        if (Digests[I].IsEmpty())
        {
            Error = Errors[I];
            return false;
        }
        Manifest += All[I].Key + TEXT(" ") + Digests[I] + TEXT("\n");
    }
    UE_LOG(LogSCPrepareDeep, Display, TEXT("SC_PREPARE level_manifest %s packages=%d loose_files=%d"), *Level, Packages.Num(), Loose.Num());
    OutManifest = MoveTemp(Manifest);
    return true;
}

bool SCPrepareDeep::LevelDigest(const FString& Level, FString& OutDigest, FString& Error)
{
    FString Manifest;
    if (!LevelManifest(Level, Manifest, Error)) return false;
    OutDigest = TextDigest(Manifest);
    return true;
}

/** Loads a prepared level and finds its one root actor. */
static ASCVehicle* LoadRoot(const FString& Level, FString& Error)
{
    ULevelEditorSubsystem* Levels = GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
    if (!Levels || !Levels->LoadLevel(Level))
    {
        Error = TEXT("cannot load ") + Level;
        return nullptr;
    }
    UWorld* World = GEditor->GetEditorWorldContext().World();
    TArray<ASCVehicle*> Roots;
    if (World && World->PersistentLevel)
        for (AActor* Actor : World->PersistentLevel->Actors)
            if (ASCVehicle* Vehicle = Cast<ASCVehicle>(Actor); Vehicle && !Vehicle->GetAttachParentActor()) Roots.Add(Vehicle);
    if (Roots.Num() != 1)
    {
        Error = FString::Printf(TEXT("%s holds %d root actors, not one"), *Level, Roots.Num());
        return nullptr;
    }
    return Roots[0];
}

bool SCPrepareDeep::ReadBoxSurface(const FString& Level, FString& OutGroup, FString& Error)
{
    const ASCVehicle* Root = LoadRoot(Level, Error);
    if (!Root) return false;
    OutGroup = Root->Manifest.RootOccupancy.SurfaceGroup;
    if (OutGroup.IsEmpty()) Error = Level + TEXT(": the box names no surface");
    return !OutGroup.IsEmpty();
}

bool SCPrepareDeep::ReadPresentation(const FString& Level, FVector& OutTranslationCm, FString& OutShipBay, FString& Error)
{
    ASCVehicle* Root = LoadRoot(Level, Error);
    if (!Root) return false;
    // The import places the actor at the identity and PlaceOnFloor adds a world translation only (WP-F10 §6 step 1).
    const FTransform Transform = Root->GetActorTransform();
    if (!Transform.GetRotation().Equals(FQuat::Identity, 1.0e-9) || !Transform.GetScale3D().Equals(FVector::OneVector, 1.0e-9))
    {
        Error = FString::Printf(TEXT("%s: the environment actor is rotated or scaled (%s), not only translated"), *Level, *Transform.ToHumanReadableString());
        return false;
    }
    OutTranslationCm = Transform.GetTranslation();
    FBox Bay;
    FString Name;
    OutShipBay = FSCEnvironment::FindShipBay(Root, Bay, &Name) ? Name : FString();
    return true;
}

bool SCPrepareDeep::ResolveWriter(const FString& Params, FString& OutExe, FString& Error)
{
    FString Cli;
    if (FParse::Value(*Params, TEXT("SimPackCli="), Cli) && !Cli.IsEmpty())
    {
        OutExe = FPaths::ConvertRelativePathToFull(Cli);
        if (!FPaths::FileExists(OutExe))
        {
            Error = TEXT("-SimPackCli names no file: ") + OutExe;
            return false;
        }
        return true;
    }
    // Built once per run, then that one file runs every pack (its BLAKE3 is the record's writer).
    const FString Root = RepositoryRoot();
    const FString Home = FPlatformMisc::GetEnvironmentVariable(TEXT("CARGO_HOME"));
    FString Cargo = FPaths::Combine(Home.IsEmpty() ? FPaths::Combine(FPlatformProcess::UserHomeDir(), TEXT(".cargo")) : Home, TEXT("bin/cargo.exe"));
    if (!FPaths::FileExists(Cargo)) Cargo = TEXT("cargo");
    const FString Target = FPaths::Combine(Root, TEXT("target"));
    FPlatformMisc::SetEnvironmentVar(TEXT("CARGO_TARGET_DIR"), *Target);
    const FString Shell = FPlatformMisc::GetEnvironmentVariable(TEXT("ComSpec"));
    // Through cmd with stdin from NUL: rustup's cargo proxy fails on the missing stdin handle of a piped child.
    const FString Command = FString::Printf(TEXT("/d /s /c \"\"%s\" build --locked -q -p scviewer-cli --bin scviewer <NUL\""), *Cargo);
    int32 Code = -1;
    FString Out, Err;
    const double Start = FPlatformTime::Seconds();
    UE_LOG(LogSCPrepareDeep, Display, TEXT("SC_PREPARE building the writer: %s build -p scviewer-cli (CARGO_TARGET_DIR=%s)"), *Cargo, *Target);
    if (!FPlatformProcess::ExecProcess(Shell.IsEmpty() ? TEXT("cmd.exe") : *Shell, *Command, &Code, &Out, &Err, *Root) || Code != 0)
    {
        Error = FString::Printf(TEXT("cargo build -p scviewer-cli exited with %d: %s"), Code, *Err.TrimStartAndEnd().Right(2000));
        return false;
    }
    OutExe = FPaths::Combine(Target, TEXT("debug/scviewer.exe"));
    if (!FPaths::FileExists(OutExe))
    {
        Error = TEXT("the build left no ") + OutExe;
        return false;
    }
    UE_LOG(LogSCPrepareDeep, Display, TEXT("SC_PREPARE writer=%s built_seconds=%.1f"), *OutExe, FPlatformTime::Seconds() - Start);
    return true;
}

namespace
{
/** Runs Exe with Args in Directory, stdin from NUL, stdout and stderr captured apart, and reports the child's own peak
 *  working set (§6 "Resources": the child itself, not a shell around it). False when it could not start. */
bool RunChild(const FString& Exe, const FString& Args, const FString& Directory, FString& Out, FString& Err, int32& Code, uint64& PeakBytes)
{
    Out.Reset();
    Err.Reset();
    Code = -1;
    PeakBytes = 0;
#if PLATFORM_WINDOWS
    SECURITY_ATTRIBUTES Inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, 1};
    HANDLE OutRead = nullptr, OutWrite = nullptr, ErrRead = nullptr, ErrWrite = nullptr;
    if (!::CreatePipe(&OutRead, &OutWrite, &Inherit, 0)) return false;
    if (!::CreatePipe(&ErrRead, &ErrWrite, &Inherit, 0))
    {
        ::CloseHandle(OutRead);
        ::CloseHandle(OutWrite);
        return false;
    }
    ::SetHandleInformation(OutRead, HANDLE_FLAG_INHERIT, 0);
    ::SetHandleInformation(ErrRead, HANDLE_FLAG_INHERIT, 0);
    HANDLE Nul = ::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inherit, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW Startup{};
    Startup.cb = sizeof(Startup);
    Startup.dwFlags = STARTF_USESTDHANDLES;
    Startup.hStdInput = Nul;
    Startup.hStdOutput = OutWrite;
    Startup.hStdError = ErrWrite;
    PROCESS_INFORMATION Process{};
    FString CommandLine = FString::Printf(TEXT("\"%s\" %s"), *Exe, *Args);
    TArray<TCHAR> Mutable(*CommandLine, CommandLine.Len() + 1);
    const BOOL bStarted = ::CreateProcessW(nullptr, Mutable.GetData(), nullptr, nullptr, 1, CREATE_NO_WINDOW, nullptr, *Directory, &Startup, &Process);
    ::CloseHandle(OutWrite);
    ::CloseHandle(ErrWrite);
    if (Nul != INVALID_HANDLE_VALUE) ::CloseHandle(Nul);
    if (!bStarted)
    {
        ::CloseHandle(OutRead);
        ::CloseHandle(ErrRead);
        return false;
    }
    TArray<uint8> OutBytes, ErrBytes;
    // Both pipes drained while the child runs (a full pipe would stall it), then to their ends.
    auto Drain = [](HANDLE Pipe, TArray<uint8>& Into) {
        DWORD Available = 0;
        while (::PeekNamedPipe(Pipe, nullptr, 0, nullptr, &Available, nullptr) && Available > 0)
        {
            uint8 Chunk[65536];
            DWORD Read = 0;
            if (!::ReadFile(Pipe, Chunk, FMath::Min<DWORD>(Available, sizeof(Chunk)), &Read, nullptr) || Read == 0) break;
            Into.Append(Chunk, Read);
        }
    };
    for (bool bDone = false; !bDone;)
    {
        bDone = ::WaitForSingleObject(Process.hProcess, 20) == WAIT_OBJECT_0;
        Drain(OutRead, OutBytes);
        Drain(ErrRead, ErrBytes);
    }
    DWORD Exit = 0;
    ::GetExitCodeProcess(Process.hProcess, &Exit);
    Code = int32(Exit);
    PROCESS_MEMORY_COUNTERS Memory{};
    if (::GetProcessMemoryInfo(Process.hProcess, &Memory, sizeof(Memory))) PeakBytes = Memory.PeakWorkingSetSize;
    ::CloseHandle(Process.hThread);
    ::CloseHandle(Process.hProcess);
    ::CloseHandle(OutRead);
    ::CloseHandle(ErrRead);
    auto Text = [](const TArray<uint8>& Bytes) {
        const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
        return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
    };
    Out = Text(OutBytes);
    Err = Text(ErrBytes);
    return true;
#else
    return FPlatformProcess::ExecProcess(*Exe, *Args, &Code, &Out, &Err, *Directory);
#endif
}
/** The run BeginCacheRun started (bStarted). */
SCPrepareDeep::FCacheRun GCacheRun;
bool bCacheRunStarted = false;
} // namespace

FSCExportOptions SCPrepareDeep::PackageOptions()
{
    FSCExportOptions Options; // the core's defaults (SCBridge.Archive.ExportOptionsDefaults)
    Options.Lod = 0;
    Options.Mip = 0;
    return Options;
}

SCPrepareDeep::FCacheRun SCPrepareDeep::BeginCacheRun(const FString& CacheDir)
{
    if (bCacheRunStarted) return GCacheRun;
    bCacheRunStarted = true;
    GCacheRun.Dir = CacheDir;
    GCacheRun.OverrideGb = FPlatformMisc::GetEnvironmentVariable(TEXT("SCVIEWER_CACHE_CAP_GB")).TrimStartAndEnd();
    GCacheRun.PinSinceUnix = FDateTime::UtcNow().ToUnixTimestamp();
    if (GConfig) GConfig->GetInt(TEXT("UnrealCitizen.Prepare"), TEXT("CacheCapGb"), GCacheRun.NeedGb, GGameIni);
    GCacheRun.NeedGb = FMath::Max(0, GCacheRun.NeedGb);
    // Read by the archive session of this process at each write, and inherited by every writer child.
    if (GCacheRun.NeedGb > 0) FPlatformMisc::SetEnvironmentVar(TEXT("SCVIEWER_CACHE_NEED_GB"), *FString::FromInt(GCacheRun.NeedGb));
    FPlatformMisc::SetEnvironmentVar(TEXT("SCVIEWER_CACHE_PIN_SINCE"), *FString::Printf(TEXT("%lld"), GCacheRun.PinSinceUnix));
    return GCacheRun;
}

FString SCPrepareDeep::WriterCacheArgs()
{
    return bCacheRunStarted ? CacheArgsFor(GCacheRun.Dir) : FString();
}

FString SCPrepareDeep::CacheArgsFor(const FString& InDir)
{
    FString Dir = InDir;
    while (Dir.EndsWith(TEXT("\\")) || Dir.EndsWith(TEXT("/"))) Dir.LeftChopInline(1);
    // No directory (-SCCacheDir=none), or one that cannot be quoted: no cache for the children either, never the CLI's
    // default ./cache/, which this run neither reads nor pins (cross-review round 3).
    return !Dir.IsEmpty() && !Dir.Contains(TEXT("\"")) ? FString::Printf(TEXT("--cache \"%s\" "), *Dir) : FString(TEXT("--no-cache "));
}

FString SCPrepareDeep::ChildCacheOutcome(const FString& Stderr, FString& OutWarning)
{
    OutWarning.Reset();
    FString Outcome = TEXT("none");
    TArray<FString> Lines;
    Stderr.ParseIntoArrayLines(Lines);
    for (const FString& Line : Lines)
    {
        if (!Line.StartsWith(TEXT("cache: "))) continue;
        auto Number = [&Line](const TCHAR* Key) -> int64 {
            // A whole token: "misses=" is not found inside another key, "hits=" is not "cache_hits=".
            const FString Spaced = FString(TEXT(" ")) + Key;
            const int32 At = Line.Find(Spaced, ESearchCase::CaseSensitive);
            return At != INDEX_NONE ? FCString::Atoi64(*Line.Mid(At + Spaced.Len())) : -1;
        };
        const int64 Misses = Number(TEXT("misses="));
        if (Misses >= 0)
        {
            const int64 Hits = FMath::Max<int64>(0, Number(TEXT("hits=")));
            // What its writes evicted to stay under the cache cap (entries a later pack may need again), and what the
            // run's pinned entries exceed the cap by.
            const int64 EvictedMb = FMath::Max<int64>(0, Number(TEXT("evicted_mb=")));
            const int64 OverCapMb = FMath::Max<int64>(0, Number(TEXT("over_cap_mb=")));
            Outcome = FString::Printf(TEXT("%s(hits=%lld,misses=%lld,evicted_mb=%lld)"), Misses > 0 ? TEXT("miss") : TEXT("hit"), Hits, Misses, EvictedMb);
            // Why: the reason of every miss and every adopted file, last on the line because it holds spaces.
            const int32 WhyAt = Line.Find(TEXT(" why=\""), ESearchCase::CaseSensitive);
            const int32 WhyEnd = Line.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
            if (WhyAt != INDEX_NONE && WhyEnd > WhyAt + 6) Outcome += FString::Printf(TEXT(" why=\"%s\""), *Line.Mid(WhyAt + 6, WhyEnd - WhyAt - 6));
            OutWarning.Reset();
            if (EvictedMb > 0 || OverCapMb > 0)
                OutWarning = FString::Printf(TEXT("cache evicted_mb=%lld over_cap_mb=%lld under a cap of %lld GiB (%s)"), EvictedMb, OverCapMb,
                                             FMath::Max<int64>(0, Number(TEXT("cap_gb="))), *Token(Line, TEXT("cap_source")));
        }
        else if (Line.StartsWith(TEXT("cache: hit"))) Outcome = TEXT("hit");
        else if (Line.StartsWith(TEXT("cache: miss"))) Outcome = TEXT("miss");
    }
    return Outcome;
}

bool SCPrepareDeep::RunWriter(const FString& Exe, const FString& Args, FString& Out, double& OutSeconds, FString& Error, double* OutPeakMb)
{
    const double Start = FPlatformTime::Seconds();
    int32 Code = -1;
    uint64 Peak = 0;
    FString Err;
    // The one cache directory of the run (PIPE-10): the editor's, not the child's own default.
    const FString Full = WriterCacheArgs() + Args;
    UE_LOG(LogSCPrepareDeep, Display, TEXT("SC_PREPARE writer %s"), *Full);
    const bool bRan = RunChild(Exe, Full, RepositoryRoot(), Out, Err, Code, Peak);
    OutSeconds = FPlatformTime::Seconds() - Start;
    if (OutPeakMb) *OutPeakMb = double(Peak) / 1048576.0;
    // The writer's archive cache outcome: a miss costs a minute or more per environment, so prep reports it with the
    // wall time and the reason (AGENTS.md "Testing").
    FString Warning;
    const FString CacheStatus = ChildCacheOutcome(Err, Warning);
    // Every child's wall time and peak working set (WP-F10 §6 "Resources").
    UE_LOG(LogSCPrepareDeep, Display, TEXT("SC_PREPARE_CHILD %s seconds=%.1f peak_child_mb=%.0f exit=%d cache=%s"), *Args.Left(160), OutSeconds, double(Peak) / 1048576.0, Code, *CacheStatus);
    if (!Warning.IsEmpty()) UE_LOG(LogSCPrepareDeep, Display, TEXT("SC_PREPARE_WARN %s: %s"), *Args.Left(160), *Warning);
    if (!bRan || Code != 0)
    {
        Error = FString::Printf(TEXT("scviewer %s exited with %d: %s %s"), *Args.Left(200), Code, *Out.TrimStartAndEnd().Right(1500), *Err.TrimStartAndEnd().Right(1500));
        return false;
    }
    return true;
}

FString SCPrepareDeep::Token(const FString& Line, const FString& Key)
{
    TArray<FString> Tokens;
    Line.ParseIntoArray(Tokens, TEXT(" "));
    const FString Prefix = Key + TEXT("=");
    for (const FString& T : Tokens)
        if (T.StartsWith(Prefix, ESearchCase::CaseSensitive)) return T.RightChop(Prefix.Len());
    return FString();
}

FString SCPrepareDeep::LastLine(const FString& Out)
{
    TArray<FString> Lines;
    Out.ParseIntoArrayLines(Lines);
    for (int32 I = Lines.Num() - 1; I >= 0; --I)
        if (!Lines[I].TrimStartAndEnd().IsEmpty()) return Lines[I].TrimStartAndEnd();
    return FString();
}

FString SCPrepareDeep::PaintProblem(const FUCPrepared& Record, const FUCScenario& Source, FPaintResolver Resolve)
{
    if (Record.Vehicles.IsEmpty() || Source.HasDefaultSkin()) return FString();
    const FUCPrepared::FVehicleEntry& V = Record.Vehicles[0];
    FString Key, Error;
    if (!Resolve(V.Record, Source.Skin, Key, Error))
        return FString::Printf(TEXT("scenario %s: the skin \"%s\" of %s does not resolve: %s"), *Record.Scenario, *Source.Skin, *V.Record, *Error);
    if (!Key.Equals(V.PaintKey, ESearchCase::CaseSensitive))
        return FString::Printf(TEXT("scenario %s: vehicles[0] (%s) records the paint key \"%s\", its skin \"%s\" resolves to \"%s\": run %s"), *Record.Scenario,
                               *V.Record, *V.PaintKey, *Source.Skin, *Key, *FUCPrepared::PrepareCommand(Record.Scenario));
    return FString();
}

FString SCPrepareDeep::StartSeatProblem(const FUCPrepared& Record, const FUCScenario& Source)
{
    if (Source.StartSeat.IsEmpty()) return FString();
    if (Record.Vehicles.IsEmpty()) return FString::Printf(TEXT("scenario %s: start_seat %s, but the record has no vehicle"), *Record.Scenario, *Source.StartSeat);
    // child/<i>:<entity>/<bone>
    FString Child, Bone, Index, Entity;
    if (!Source.StartSeat.Split(TEXT("/"), &Child, &Bone, ESearchCase::CaseSensitive, ESearchDir::FromEnd) || !Child.StartsWith(TEXT("child/")) ||
        !Child.Split(TEXT(":"), &Index, &Entity) || Entity.IsEmpty() || Bone.IsEmpty())
        return FString::Printf(TEXT("scenario %s: start_seat %s is no child seat pose id (child/<i>:<entity>/<bone>)"), *Record.Scenario, *Source.StartSeat);
    const FString& Level = Record.Vehicles[0].Level;
    UPackage* Package = LoadPackage(nullptr, *Level, LOAD_None);
    UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
    if (!World || !World->PersistentLevel) return FString::Printf(TEXT("scenario %s: cannot load %s for its start seat"), *Record.Scenario, *Level);
    // The indexed child (`child/<i>`) of the vehicle, not every instance sharing its entity and attachment (Astra r3 of PR #107,
    // finding 18).
    const int32 Ordinal = Index.RightChop(6).IsNumeric() ? FCString::Atoi(*Index.RightChop(6)) : INDEX_NONE;
    TArray<FString> Seats;
    FString Why;
    for (AActor* Actor : World->PersistentLevel->Actors)
        if (const ASCVehicle* Vehicle = Cast<ASCVehicle>(Actor))
        {
            for (const FSCSceneInstance& I : Vehicle->Manifest.Children)
                if (I.Seat.IsSet()) Seats.Add(FString::Printf(TEXT("%s/%s"), *I.EntityName, *I.Seat->Attachment.ToString()));
            bool bNoSeat = false;
            const FString Problem = IndexedSeatProblem(Vehicle->Manifest.Children, Ordinal, Entity, Bone, bNoSeat);
            if (Problem.IsEmpty()) return FString();
            if (!bNoSeat || Why.IsEmpty()) Why = Problem;
        }
    if (Why.IsEmpty()) Why = TEXT("names no seat record");
    return FString::Printf(TEXT("scenario %s: start_seat %s %s in %s (its seats: %s)"), *Record.Scenario, *Source.StartSeat, *Why, *Level,
                           *FString::Join(Seats, TEXT(", ")));
}

FString SCPrepareDeep::IndexedSeatProblem(const TArray<FSCSceneInstance>& Children, int32 Index, const FString& Entity, const FString& Bone, bool& bNoSeat)
{
    bNoSeat = true;
    if (!Children.IsValidIndex(Index)) return TEXT("names no child of the vehicle at its index");
    const FSCSceneInstance& I = Children[Index];
    if (!I.Seat.IsSet() || !I.EntityName.Equals(Entity, ESearchCase::CaseSensitive) || I.Seat->Attachment != FName(*Bone))
        return TEXT("names no seat record at its index (entity and attachment)");
    bNoSeat = false;
    if (I.Seat->Role != ESCSeatRole::Driver)
    {
        const TCHAR* Role = I.Seat->Role == ESCSeatRole::Crew ? TEXT("crew") : TEXT("unknown");
        return FString::Printf(TEXT("is no pilot seat (role %s): a scenario starts the player in a pilot seat of its vehicle"), Role);
    }
    return FString();
}

FString SCPrepareDeep::Problem(const FUCPrepared& Record, const FUCScenario& Source, const FString& RecordFile, const FString& ArchiveBuild,
                               const FString& Writer, FPaintResolver ResolvePaint)
{
    const FString Fix = TEXT(": run ") + FUCPrepared::PrepareCommand(Record.Scenario);
    // The shallow check first, against the definition and cargo setup on disk (their copies equal the sources).
    if (FString Why = Record.Problem(&Source); !Why.IsEmpty()) return Why;
    if (ArchiveBuild.IsEmpty()) return TEXT("the installed archive's build is unknown (the archive did not open)");
    if (Record.ProvenanceArchive != ArchiveBuild)
        return FString::Printf(TEXT("scenario %s was prepared from archive build %s, the installed archive is %s%s"), *Record.Scenario,
                               *Record.ProvenanceArchive, *ArchiveBuild, *Fix);
    // Every stamped package the record names was made from that build (the level digest excludes stamps).
    TArray<FString> Stamped = Record.NamedLevels();
    Stamped.AddUnique(Record.TraversalClips);
    for (const auto& [Cue, Wave] : Record.MusicWaves) Stamped.AddUnique(Wave);
    for (const FString& Package : Stamped)
        if (const FString Build = FUCPrepared::LevelBuild(Package); Build != ArchiveBuild)
            return FString::Printf(TEXT("scenario %s: %s was prepared from archive build %s, not %s%s"), *Record.Scenario, *Package,
                                   Build.IsEmpty() ? TEXT("(none)") : *Build, *ArchiveBuild, *Fix);
    // The paint the skin resolves to now (the shallow check binds level and key, not key and skin).
    if (FString Why = PaintProblem(Record, Source, ResolvePaint); !Why.IsEmpty()) return Why;
    // Each level as saved.
    for (const FString& Level : Record.NamedLevels())
    {
        FString Digest, Error;
        if (!LevelDigest(Level, Digest, Error)) return FString::Printf(TEXT("scenario %s: the digest of %s: %s%s"), *Record.Scenario, *Level, *Error, *Fix);
        if (Digest != Record.LevelDigests.FindRef(Level))
            return FString::Printf(TEXT("scenario %s: %s changed since it was prepared (digest %s, recorded %s)%s"), *Record.Scenario, *Level, *Digest,
                                   *Record.LevelDigests.FindRef(Level), *Fix);
    }
    // Each environment's presentation as its saved level has it.
    for (int32 I = 0; I < Record.Environments.Num(); ++I)
    {
        const FUCPrepared::FEnvironmentEntry& E = Record.Environments[I];
        FVector Translation;
        FString Bay, Error;
        if (!ReadPresentation(E.Level, Translation, Bay, Error)) return FString::Printf(TEXT("scenario %s: environments[%d]: %s%s"), *Record.Scenario, I, *Error, *Fix);
        if (!Translation.Equals(E.TranslationCm, TranslationToleranceCm))
            return FString::Printf(TEXT("scenario %s: environments[%d] records level_from_authored %s, its level has %s%s"), *Record.Scenario, I,
                                   *E.TranslationCm.ToString(), *Translation.ToString(), *Fix);
        if (!Bay.Equals(E.ShipBay, ESearchCase::CaseSensitive))
            return FString::Printf(TEXT("scenario %s: environments[%d] records the ship bay \"%s\", its level has \"%s\"%s"), *Record.Scenario, I, *E.ShipBay,
                                   *Bay, *Fix);
    }
    // The route: its bytes as recorded, and the definition's checks against it. Its `name` identifies the world section
    // (§4): scenario-verify requires the world pack's section id to equal it exactly.
    FString RouteName;
    if (!Source.World.IsEmpty())
    {
        FString Digest, Error, RouteJson;
        const FString File = FUCScenario::WorldFile(Source.World);
        if (!FileDigest(File, Digest, Error) || !FFileHelper::LoadFileToString(RouteJson, *File))
            return FString::Printf(TEXT("scenario %s: %s%s"), *Record.Scenario, *Error, *Fix);
        if (!Record.World || Digest != Record.World->RouteDigest)
            return FString::Printf(TEXT("scenario %s: the route %s changed since it was prepared%s"), *Record.Scenario, *Source.World, *Fix);
        if (!Source.CheckWorld(RouteJson, Error)) return FString::Printf(TEXT("scenario %s: %s"), *Record.Scenario, *Error);
        TSharedPtr<FJsonObject> Route;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RouteJson), Route) || !Route || !Route->HasTypedField<EJson::String>(TEXT("name")) ||
            (RouteName = Route->GetStringField(TEXT("name"))).IsEmpty() || RouteName.Contains(TEXT("\"")))
            return FString::Printf(TEXT("scenario %s: the route %s has no usable \"name\" (a non-empty string without quotes)"), *Record.Scenario, *Source.World);
    }
    // The terrain level (PR 2): the writer's identity first (a rebuilt writer is refused before it runs anything).
    if (FString Why = SCPrepareTerrain::WriterProblem(Record, Writer); !Why.IsEmpty()) return Why;
    // A valley's level: by this writer, for the definition's key, with the record's pack.
    if (FString Why = SCPrepareValley::Problem(Record, Source, Writer); !Why.IsEmpty()) return Why;
    // The packs, in Rust. With a world, the route file too: its terrain list selects the world pack's terrain sections when
    // the definition has terrain_mesh.
    FString Out, Error;
    double Seconds = 0;
    const FString RouteArgs = RouteName.IsEmpty() ? FString()
                                                  : FString::Printf(TEXT(" --route-name \"%s\" --route \"%s\""), *RouteName,
                                                                    *FPaths::ConvertRelativePathToFull(FUCScenario::WorldFile(Source.World)));
    // WP-F8 §3.5: the configured actor class is the actor section's id, so a record prepared for another class is stale
    // (review round 3, Astra finding 12; the prep step reads the same key before any work).
    FString ActorClass;
    if (!GConfig->GetString(TEXT("UnrealCitizen.Prepare"), TEXT("ActorClass"), ActorClass, GGameIni) ||
        (ActorClass = ActorClass.TrimStartAndEnd()).IsEmpty() || ActorClass.Contains(TEXT("\"")))
        return FString::Printf(TEXT("scenario %s: no actor class: set ActorClass under [UnrealCitizen.Prepare] in game/Config/DefaultGame.ini (WP-F8 §3.5)"),
                               *Record.Scenario);
    const FString Args = FString::Printf(TEXT("scenario-verify --scenario %s --record \"%s\"%s --actor-class \"%s\""), *Record.Scenario, *RecordFile,
                                         *RouteArgs, *ActorClass);
    if (!RunWriter(Writer, Args, Out, Seconds, Error))
    {
        TArray<FString> Lines, Fails;
        Out.ParseIntoArrayLines(Lines);
        for (const FString& Line : Lines)
            if (Line.StartsWith(TEXT("FAIL "))) Fails.Add(Line);
        return FString::Printf(TEXT("scenario %s: scenario-verify refuses its packs: %s%s"), *Record.Scenario,
                               Fails.IsEmpty() ? *Error : *FString::Join(Fails, TEXT("; ")), *Fix);
    }
    UE_LOG(LogSCPrepareDeep, Display, TEXT("SC_PREPARE scenario_verify %s seconds=%.1f"), *LastLine(Out), Seconds);
    // The terrain level's stamp: made from this glb, bundle, frame, texels and writer; then the glb terrain-mesh writes now
    // hashes to the recorded mesh digest.
    if (FString Why = SCPrepareTerrain::StampProblem(Record, Source); !Why.IsEmpty()) return Why;
    if (FString Why = SCPrepareTerrain::RegenerationProblem(Record, Source, Writer); !Why.IsEmpty()) return Why;
    return FString();
}
