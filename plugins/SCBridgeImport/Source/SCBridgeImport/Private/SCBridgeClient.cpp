// libscbridge client: handle lifetime, host lock, worker execution and JSON/blob conversion.
#include "SCBridgeClient.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCBridgeClient, Log, All);

namespace
{
FText StatusText(sc_status Status, const char* Message)
{
    static const TCHAR* Names[] = {TEXT("ok"), TEXT("invalid argument"), TEXT("error"), TEXT("panic"), TEXT("unsupported"), TEXT("cancelled")};
    const TCHAR* Name = int32(Status) >= 0 && int32(Status) < UE_ARRAY_COUNT(Names) ? Names[Status] : TEXT("unknown status");
    const FString Detail = Message ? FString(UTF8_TO_TCHAR(Message)) : FString();
    return FText::FromString(Detail.IsEmpty() ? FString(Name) : FString::Printf(TEXT("%s (%s)"), *Detail, Name));
}
} // namespace

FSCBridgeClient::~FSCBridgeClient()
{
    FScopeLock Guard(&HandleLock);
    sc_close(Handle);
    Handle = nullptr;
}
bool FSCBridgeClient::IsOpen() const
{
    FScopeLock Guard(&HandleLock);
    return Handle != nullptr;
}
sc_options FSCBridgeClient::ToFfi(const FSCExportOptions& O)
{
    sc_options Out;
    FMemory::Memzero(Out);
    Out.lod = O.Lod;
    Out.mip = O.Mip;
    Out.material_mode = O.MaterialMode;
    Out.attachments = O.Attachments;
    Out.interior = O.Interior;
    Out.lights = O.Lights;
    Out.shields = O.Shields;
    Out.animations = O.Animations;
    Out.default_pose = O.DefaultPose;
    Out.collision_reserved = 0;
    return Out;
}
sc_options FSCBridgeClient::DefaultOptions()
{
    sc_options Options;
    FMemory::Memzero(Options);
    sc_default_options(&Options);
    return Options;
}
FText FSCBridgeClient::LastError(sc_status Status) const
{
    return StatusText(Status, sc_last_error(Handle));
}
FText FSCBridgeClient::FailLocked(sc_status Status, bool& bOutPanicked)
{
    bOutPanicked = Status == SC_STATUS_PANIC;
    const FText Error = LastError(Status);
    if (bOutPanicked)
    {
        // scbridge.h: PANIC poisons the handle and the call's outputs are unspecified (never read or freed);
        // close it here, under the lock, so no other path can use it. The host must reopen the archive.
        sc_close(Handle);
        Handle = nullptr;
        FScopeLock PanicGuard(&PanicLock);
        PanicError = FText::Format(NSLOCTEXT("SCBridge", "Panicked", "The archive session crashed and was closed: {0}"), Error);
        bPanicPending = true;
        UE_LOGF(LogSCBridgeClient, Error, "FFI_PANIC %ls", *Error.ToString());
    }
    return Error;
}
bool FSCBridgeClient::TakePanic(FText& OutError)
{
    FScopeLock PanicGuard(&PanicLock);
    if (!bPanicPending) return false;
    bPanicPending = false;
    OutError = PanicError;
    return true;
}

UE::Tasks::TTask<FSCOpenResult> FSCBridgeClient::Open(const FString& P4k, const FString& CacheDir)
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), P4k, CacheDir] {
        FSCOpenResult Result;
        const double Start = FPlatformTime::Seconds();
        FScopeLock Guard(&Self->HandleLock);
        sc_close(Self->Handle);
        Self->Handle = nullptr;
        ++Self->Session;
        {
            // A crash of the session this open replaces is retired with it, whether the open succeeds or not: a panic
            // notice pending from now on is the new session's (no other call runs while this one holds HandleLock).
            FScopeLock PanicGuard(&Self->PanicLock);
            Self->bPanicPending = false;
        }
        const FTCHARToUTF8 P4kUtf8(*P4k), CacheUtf8(*CacheDir);
        sc_handle* Handle = nullptr;
        const sc_status Status = sc_open(P4k.IsEmpty() ? nullptr : P4kUtf8.Get(), CacheDir.IsEmpty() ? nullptr : CacheUtf8.Get(), &Handle);
        Result.Seconds = FPlatformTime::Seconds() - Start;
        if (Status != SC_STATUS_OK)
        {
            Result.Error = StatusText(Status, sc_last_error(nullptr)); // same thread as sc_open
            return Result;
        }
        Self->Handle = Handle;
        // A panic in either metadata call closes the handle (FailLocked): the open has failed, nothing uses it after.
        auto Panicked = [&Self, &Result] {
            FScopeLock PanicGuard(&Self->PanicLock);
            Result.Error = Self->PanicError;
            return Result;
        };
        Result.Cache = Self->CacheStatsLocked(true);
        if (!Self->Handle) return Panicked();
        Result.bIndexCacheHit = Result.Cache.bLastHit;
        char* BuildId = nullptr;
        const sc_status BuildStatus = sc_archive_build_id(Self->Handle, &BuildId);
        if (BuildStatus == SC_STATUS_OK)
        {
            Result.ArchiveBuildId = UTF8_TO_TCHAR(BuildId);
            sc_free_string(BuildId);
        }
        else if (BuildStatus == SC_STATUS_PANIC)
        {
            bool bPanicked = false;
            Self->FailLocked(BuildStatus, bPanicked);
            return Panicked();
        }
        // The archive the session actually opened (WP-F10 §3: auto-discovery gives a concrete path too).
        char* Path = nullptr;
        const sc_status PathStatus = sc_archive_path(Self->Handle, &Path);
        if (PathStatus == SC_STATUS_OK)
        {
            Result.ArchivePath = UTF8_TO_TCHAR(Path);
            sc_free_string(Path);
        }
        else if (PathStatus == SC_STATUS_PANIC)
        {
            bool bPanicked = false;
            Self->FailLocked(PathStatus, bPanicked);
            return Panicked();
        }
        Result.bOK = true;
        return Result;
    }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

UE::Tasks::TTask<FSCSearchResult> FSCBridgeClient::Search(const FString& Query, int32 Limit)
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Query, Limit] {
        FSCSearchResult Result;
        Result.Query = Query;
        char* Json = nullptr;
        double Start = 0;
        {
            FScopeLock Guard(&Self->HandleLock); // blocks while an export runs (header contract)
            Start = FPlatformTime::Seconds();      // report the search itself, not the wait for the lock
            if (!Self->Handle)
            {
                Result.Error = NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
                return Result;
            }
            const sc_status Status = sc_search_entities(Self->Handle, TCHAR_TO_UTF8(*Query), uint32(FMath::Max(1, Limit)), &Json);
            if (Status != SC_STATUS_OK)
            {
                Result.Error = Self->FailLocked(Status, Result.bPanicked); // *out is NULL or unspecified: not freed
                return Result;
            }
        }
        const FString Text = UTF8_TO_TCHAR(Json);
        sc_free_string(Json);
        TArray<TSharedPtr<FJsonValue>> Values;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Values))
        {
            Result.Error = NSLOCTEXT("SCBridge", "BadSearchJson", "Malformed search result");
            return Result;
        }
        for (const auto& Value : Values)
        {
            const TSharedPtr<FJsonObject>* Object;
            if (!Value->TryGetObject(Object)) continue;
            FSCEntityHit& Hit = Result.Hits.AddDefaulted_GetRef();
            (*Object)->TryGetStringField(TEXT("name"), Hit.Name);
            (*Object)->TryGetStringField(TEXT("display_name"), Hit.DisplayName);
            (*Object)->TryGetStringField(TEXT("category"), Hit.Category);
            (*Object)->TryGetStringField(TEXT("geometry_path"), Hit.GeometryPath);
            (*Object)->TryGetStringField(TEXT("guid"), Hit.Guid);
        }
        Result.Seconds = FPlatformTime::Seconds() - Start;
        return Result;
    });
}

UE::Tasks::TTask<FSCTextResult> FSCBridgeClient::ClipCatalogue(const FString& Entity)
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Entity] {
        FSCTextResult Result;
        FScopeLock Guard(&Self->HandleLock);
        char* Json = nullptr;
        const sc_status Status = Self->Handle ? sc_clip_catalogue(Self->Handle, TCHAR_TO_UTF8(*Entity), &Json) : SC_STATUS_INVALID_ARGUMENT;
        if (Status != SC_STATUS_OK)
        {
            Result.Error = Self->Handle ? Self->FailLocked(Status, Result.bPanicked) : NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        Result.Json = UTF8_TO_TCHAR(Json);
        sc_free_string(Json);
        Result.bOK = true;
        return Result;
    });
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportDecomposed(const FString& Entity, const FSCExportOptions& InOptions,
                                                                   TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    const sc_options Options = ToFfi(InOptions);
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Entity, Options, Progress] {
        FSCExportResult Result;
        const double Start = FPlatformTime::Seconds();
        FScopeLock Guard(&Self->HandleLock); // held for the whole export: search/close/last_error wait
        if (!Self->Handle)
        {
            Result.Error = NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        sc_blob Blob{nullptr, 0};
        // Progress (the callback's user context) is kept alive by this lambda until the call returns.
        const sc_status Status = sc_export_decomposed_mem(Self->Handle, TCHAR_TO_UTF8(*Entity), &Options, &FSCExportProgress::Callback,
                                                          &Progress.Get(), &Blob);
        Result.Seconds = FPlatformTime::Seconds() - Start;
        const uint64 BlobBytes = Status == SC_STATUS_OK ? uint64(Blob.len) : 0; // sc_free_blob zeroes len
        // The blob itself becomes the result's bytes (TakeBlob: no copy; a rest-stop package is 13 GB).
        Result.Tar = TakeBlob(Status, Blob);
        if (Status == SC_STATUS_OK) Result.bOK = true;
        else
        {
            Result.bCancelled = Status == SC_STATUS_CANCELLED;
            Result.Error = Self->FailLocked(Status, Result.bPanicked);
        }
        if (Self->Handle) Result.Cache = Self->CacheStatsLocked(true);
        UE_LOGF(LogSCBridgeClient, Display, "FFI_EXPORT entity=%ls status=%d seconds=%.3f bytes=%llu accepted=%d cache_hit=%d cache_bytes=%llu cache_cap=%llu evicted_bytes=%llu over_cap_bytes=%llu cache_events=\"%ls\"",
               *Entity, int32(Status), Result.Seconds, BlobBytes, Result.bOK, Result.Cache.bLastHit, Result.Cache.Bytes, Result.Cache.CapBytes,
               Result.Cache.EvictedBytes, Result.Cache.OverCapBytes, *Result.Cache.Events);
        return Result;
    }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportEnvironment(const FString& Socpak, const FSCExportOptions& InOptions,
                                                                   TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    const sc_options Options = ToFfi(InOptions);
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Socpak, Options, Progress] {
        FSCExportResult Result;
        const double Start = FPlatformTime::Seconds();
        FScopeLock Guard(&Self->HandleLock); // held for the whole export: search/close/last_error wait
        if (!Self->Handle)
        {
            Result.Error = NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        sc_blob Blob{nullptr, 0};
        // Progress (the callback's user context) is kept alive by this lambda until the call returns.
        const sc_status Status = sc_export_environment_mem(Self->Handle, TCHAR_TO_UTF8(*Socpak), &Options, &FSCExportProgress::Callback,
                                                          &Progress.Get(), &Blob);
        Result.Seconds = FPlatformTime::Seconds() - Start;
        const uint64 BlobBytes = Status == SC_STATUS_OK ? uint64(Blob.len) : 0; // sc_free_blob zeroes len
        // The blob itself becomes the result's bytes (TakeBlob: no copy; a rest-stop package is 13 GB).
        Result.Tar = TakeBlob(Status, Blob);
        if (Status == SC_STATUS_OK) Result.bOK = true;
        else
        {
            Result.bCancelled = Status == SC_STATUS_CANCELLED;
            Result.Error = Self->FailLocked(Status, Result.bPanicked);
        }
        if (Self->Handle) Result.Cache = Self->CacheStatsLocked(true);
        UE_LOGF(LogSCBridgeClient, Display, "FFI_EXPORT environment=%ls status=%d seconds=%.3f bytes=%llu accepted=%d cache_hit=%d cache_bytes=%llu cache_cap=%llu evicted_bytes=%llu over_cap_bytes=%llu cache_events=\"%ls\"",
               *Socpak, int32(Status), Result.Seconds, BlobBytes, Result.bOK, Result.Cache.bLastHit, Result.Cache.Bytes, Result.Cache.CapBytes,
               Result.Cache.EvictedBytes, Result.Cache.OverCapBytes, *Result.Cache.Events);
        return Result;
    }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportKit(const FString& Socpak,
                                                           TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    return ExportKitPackage(Socpak, &sc_export_kit, Progress);
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportBiomePatch(const FString& KeyJson,
    TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    return ExportKitPackage(KeyJson, &sc_export_biome_patch, Progress);
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportKitPackage(const FString& Argument, decltype(&sc_export_kit) Export,
    TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    const uint32 Issued = Session.load(std::memory_order_acquire);
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Argument, Export, Progress, Issued] {
        FSCExportResult Result;
        const double Start = FPlatformTime::Seconds();
        FScopeLock Guard(&Self->HandleLock);
        if (!Self->Handle || Self->Session.load(std::memory_order_acquire) != Issued)
        {
            Result.Error = NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        sc_blob Blob{nullptr, 0};
        const sc_status Status = Export(Self->Handle, TCHAR_TO_UTF8(*Argument), &FSCExportProgress::Callback, &Progress.Get(), &Blob);
        Result.Seconds = FPlatformTime::Seconds() - Start;
        Result.Tar = TakeBlob(Status, Blob);
        Result.bOK = Status == SC_STATUS_OK;
        if (!Result.bOK)
        {
            Result.bCancelled = Status == SC_STATUS_CANCELLED;
            Result.Error = Self->FailLocked(Status, Result.bPanicked);
        }
        return Result;
    }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

UE::Tasks::TTask<FSCTextResult> FSCBridgeClient::SearchEnvironments(const FString& Query, int32 Limit)
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Query, Limit] {
        FSCTextResult Result;
        FScopeLock Guard(&Self->HandleLock);
        char* Json = nullptr;
        const sc_status Status = Self->Handle ? sc_search_environments(Self->Handle, TCHAR_TO_UTF8(*Query), uint32(FMath::Max(1, Limit)), &Json)
                                              : SC_STATUS_INVALID_ARGUMENT;
        if (Status != SC_STATUS_OK)
        {
            Result.Error = Self->Handle ? Self->FailLocked(Status, Result.bPanicked) : NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        Result.Json = UTF8_TO_TCHAR(Json);
        sc_free_string(Json);
        Result.bOK = true;
        return Result;
    });
}

UE::Tasks::TTask<FSCTextResult> FSCBridgeClient::ViewerCatalog()
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Expected = Session.load()] {
        FSCTextResult Result;
        FScopeLock Guard(&Self->HandleLock);
        if (Self->Session != Expected)
        {
            Result.Error = NSLOCTEXT("SCBridge", "Superseded", "Another archive was opened"); // the host drops it
            return Result;
        }
        char* Json = nullptr;
        const sc_status Status = Self->Handle ? sc_viewer_catalog(Self->Handle, &Json) : SC_STATUS_INVALID_ARGUMENT;
        if (Status != SC_STATUS_OK)
        {
            Result.Error = Self->Handle ? Self->FailLocked(Status, Result.bPanicked) : NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        Result.Json = UTF8_TO_TCHAR(Json);
        sc_free_string(Json);
        Result.bOK = true;
        return Result;
    });
}

UE::Tasks::TTask<FSCTextResult> FSCBridgeClient::DataCoreRecord(const FString& NameOrGuid)
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), NameOrGuid] {
        FSCTextResult Result;
        FScopeLock Guard(&Self->HandleLock);
        char* Json = nullptr;
        const sc_status Status = Self->Handle ? sc_datacore_record(Self->Handle, TCHAR_TO_UTF8(*NameOrGuid), &Json) : SC_STATUS_INVALID_ARGUMENT;
        if (Status != SC_STATUS_OK)
        {
            Result.Error = Self->Handle ? Self->FailLocked(Status, Result.bPanicked) : NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        Result.Json = UTF8_TO_TCHAR(Json);
        sc_free_string(Json);
        Result.bOK = true;
        return Result;
    });
}

void FSCBridgeClient::DataCoreRecord(const FString& NameOrGuid, TFunction<void(const FSCTextResult&)> OnDone)
{
    UE::Tasks::TTask<FSCTextResult> Task = DataCoreRecord(NameOrGuid);
    UE::Tasks::Launch(UE_SOURCE_LOCATION, [Task, OnDone = MoveTemp(OnDone)]() mutable {
        AsyncTask(ENamedThreads::GameThread, [Result = Task.GetResult(), OnDone = MoveTemp(OnDone)] { OnDone(Result); });
    }, UE::Tasks::Prerequisites(Task));
}

void FSCBridgeClient::TextCall(const FString& Argument, sc_status (*Call)(sc_handle*, const char*, char**), TFunction<void(const FSCTextResult&)> OnDone)
{
    UE::Tasks::TTask<FSCTextResult> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), Argument, Call] {
        FSCTextResult Result;
        FScopeLock Guard(&Self->HandleLock);
        char* Text = nullptr;
        const sc_status Status = Self->Handle ? Call(Self->Handle, TCHAR_TO_UTF8(*Argument), &Text) : SC_STATUS_INVALID_ARGUMENT;
        if (Status != SC_STATUS_OK)
        {
            Result.Error = Self->Handle ? Self->FailLocked(Status, Result.bPanicked) : NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        Result.Json = UTF8_TO_TCHAR(Text);
        sc_free_string(Text);
        Result.bOK = true;
        return Result;
    });
    UE::Tasks::Launch(UE_SOURCE_LOCATION, [Task, OnDone = MoveTemp(OnDone)]() mutable {
        AsyncTask(ENamedThreads::GameThread, [Result = Task.GetResult(), OnDone = MoveTemp(OnDone)] { OnDone(Result); });
    }, UE::Tasks::Prerequisites(Task));
}

void FSCBridgeClient::P4kReadXml(const FString& Path, TFunction<void(const FSCTextResult&)> OnDone)
{
    TextCall(Path, &sc_p4k_read_xml, MoveTemp(OnDone));
}

void FSCBridgeClient::MaterialEffect(const FString& LibraryAndEffect, TFunction<void(const FSCTextResult&)> OnDone)
{
    TextCall(LibraryAndEffect, &sc_material_effect, MoveTemp(OnDone));
}

UE::Tasks::TTask<FSCTextResult> FSCBridgeClient::MusicCatalogue()
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this)] {
        FSCTextResult Result;
        FScopeLock Guard(&Self->HandleLock);
        char* Json = nullptr;
        const sc_status Status = Self->Handle ? sc_music_catalogue(Self->Handle, &Json) : SC_STATUS_INVALID_ARGUMENT;
        if (Status == SC_STATUS_OK)
        {
            Result.Json = UTF8_TO_TCHAR(Json);
            sc_free_string(Json);
            Result.bOK = true;
        }
        else
        {
            Result.Error = Self->Handle ? Self->FailLocked(Status, Result.bPanicked) : NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
        }
        return Result;
    });
}

UE::Tasks::TTask<FSCMusicBytesResult> FSCBridgeClient::MusicRead(const FString& CueId)
{
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), CueId] {
        FSCMusicBytesResult Result;
        FScopeLock Guard(&Self->HandleLock);
        sc_blob Blob{};
        const sc_status Status = Self->Handle ? sc_music_read(Self->Handle, TCHAR_TO_UTF8(*CueId), &Blob) : SC_STATUS_INVALID_ARGUMENT;
        if (Status == SC_STATUS_OK)
        {
            if (Blob.len > 0 && Blob.len <= MAX_int32)
            {
                auto Bytes = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
                Bytes->Append(Blob.data, int32(Blob.len));
                Result.Ogg = MoveTemp(Bytes);
            }
            else
            {
                Result.Error = NSLOCTEXT("SCBridge", "InvalidMusicSize", "Invalid music payload size.");
            }
            sc_free_blob(&Blob);
        }
        else
        {
            bool bPanicked = false;
            Result.Error = Self->Handle ? Self->FailLocked(Status, bPanicked) : NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
        }
        return Result;
    });
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportPlayer(const FString& Gender, const FString& Loadout, const TArray<FString>& Weapons,
                                                               bool bSpareAttachments, TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("gender"), Gender.IsEmpty() ? DefaultPlayerGender : *Gender);
    if (Loadout.IsEmpty()) Request->SetField(TEXT("loadout"), MakeShared<FJsonValueNull>());
    else Request->SetStringField(TEXT("loadout"), Loadout);
    if (Weapons.IsEmpty()) Request->SetField(TEXT("weapons"), MakeShared<FJsonValueNull>());
    else
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& W : Weapons) Names.Add(MakeShared<FJsonValueString>(W));
        Request->SetArrayField(TEXT("weapons"), Names);
    }
    Request->SetBoolField(TEXT("spare_attachments"), bSpareAttachments);
    return ExportPlayerJson(Request, &scbridge_export_player_request, Progress);
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportPlayerClips(const FString& Gender, const TArray<FString>& Clips,
    TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("gender"), Gender);
    TArray<TSharedPtr<FJsonValue>> Names;
    for (const FString& Clip : Clips) Names.Add(MakeShared<FJsonValueString>(Clip));
    Request->SetArrayField(TEXT("clips"), Names);
    return ExportPlayerJson(Request, &scbridge_export_player_clips, Progress);
}

UE::Tasks::TTask<FSCExportResult> FSCBridgeClient::ExportPlayerJson(const TSharedRef<FJsonObject>& Request, FPlayerExport Export,
    TSharedRef<FSCExportProgress, ESPMode::ThreadSafe> Progress)
{
    FString RequestJson;
    FJsonSerializer::Serialize(Request, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&RequestJson));
    return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Self = SharedThis(this), RequestJson, Progress, Export] {
        FSCExportResult Result;
        const double Start = FPlatformTime::Seconds();
        FScopeLock Guard(&Self->HandleLock);
        if (!Self->Handle)
        {
            Result.Error = NSLOCTEXT("SCBridge", "NoArchive", "No archive is open");
            return Result;
        }
        sc_blob Blob{nullptr, 0};
        const FTCHARToUTF8 RequestUtf8(*RequestJson);
        const sc_status Status = Export(Self->Handle, RequestUtf8.Get(), &FSCExportProgress::Callback, &Progress.Get(), &Blob);
        Result.Seconds = FPlatformTime::Seconds() - Start;
        const uint64 BlobBytes = Status == SC_STATUS_OK ? uint64(Blob.len) : 0;
        // The blob itself becomes the result's bytes (TakeBlob: no copy; a rest-stop package is 13 GB).
        Result.Tar = TakeBlob(Status, Blob);
        if (Status == SC_STATUS_OK) Result.bOK = true;
        else
        {
            Result.bCancelled = Status == SC_STATUS_CANCELLED;
            Result.Error = Self->FailLocked(Status, Result.bPanicked);
        }
        if (Self->Handle) Result.Cache = Self->CacheStatsLocked(true);
        UE_LOGF(LogSCBridgeClient, Display, "FFI_EXPORT_PLAYER request=%ls status=%d seconds=%.3f bytes=%llu accepted=%d cache_hit=%d cache_events=\"%ls\"",
               *RequestJson, int32(Status), Result.Seconds,
               BlobBytes, Result.bOK, Result.Cache.bLastHit, *Result.Cache.Events);
        return Result;
    }, UE::Tasks::ETaskPriority::BackgroundNormal);
}

FSCCacheStats FSCBridgeClient::CacheStats()
{
    FScopeLock Guard(&HandleLock);
    return CacheStatsLocked();
}
FSCCacheStats FSCBridgeClient::CacheStatsLocked(bool bTakeEvents)
{
    FSCCacheStats Stats;
    // The size-negotiated snapshot: the library writes no more than this struct's size, and a library older than
    // this header leaves the newer fields as zeroed here.
    sc_cache_info2 Info;
    FMemory::Memzero(Info);
    const sc_status Status = Handle ? sc_cache_stats2(Handle, &Info, sizeof(Info), nullptr) : SC_STATUS_INVALID_ARGUMENT;
    if (Status == SC_STATUS_PANIC)
    {
        bool bPanicked;
        FailLocked(Status, bPanicked);
    }
    else if (Status == SC_STATUS_OK)
    {
        Stats.bEnabled = Info.enabled != 0;
        Stats.bLastHit = Info.last_hit != 0;
        Stats.Bytes = Info.bytes;
        Stats.Entries = Info.entries;
        Stats.CapBytes = Info.cap_bytes;
        Stats.EvictedBytes = Info.evicted_bytes;
        Stats.OverCapBytes = Info.over_cap_bytes;
    }
    if (bTakeEvents && Handle)
    {
        char* Json = nullptr;
        const sc_status EventStatus = sc_cache_events(Handle, &Json);
        if (EventStatus == SC_STATUS_PANIC)
        {
            bool bPanicked;
            FailLocked(EventStatus, bPanicked);
        }
        else if (EventStatus == SC_STATUS_OK)
        {
            TArray<TSharedPtr<FJsonValue>> Events;
            if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(UTF8_TO_TCHAR(Json))), Events))
            {
                TArray<FString> Lines;
                for (const TSharedPtr<FJsonValue>& Event : Events) Lines.Add(Event->AsString().Replace(TEXT("\""), TEXT("'")));
                Stats.Events = FString::Join(Lines, TEXT("; "));
            }
            sc_free_string(Json);
        }
    }
    return Stats;
}
FSCPackageBytes FSCBridgeClient::TakeBlob(sc_status Status, sc_blob& Blob, void (*Free)(sc_blob*))
{
    // After PANIC the blob is unspecified: not read, not freed.
    if (Status == SC_STATUS_PANIC)
    {
        Blob = sc_blob{nullptr, 0};
        return FSCPackageBytes();
    }
    // An ordinary failure returns an empty blob; freeing it is a no-op that keeps the rule "free once".
    if (Status != SC_STATUS_OK)
    {
        Free(&Blob);
        Blob = sc_blob{nullptr, 0};
        return FSCPackageBytes();
    }
    sc_blob Owned = Blob;
    Blob = sc_blob{nullptr, 0};
    // The bytes stay the library's allocation (data and len untouched, as sc_blob requires) until the last holder goes.
    return FSCPackageBytes::Adopt(Owned.data, int64(Owned.len), [Owned, Free]() mutable { Free(&Owned); });
}
