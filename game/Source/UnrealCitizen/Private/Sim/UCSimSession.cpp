// WP-N1b: FUCSimSession and the ABI helpers (UCSimSession.h).
#include "Sim/UCSimSession.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"
#include <atomic>

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <TlHelp32.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogUCSim, Log, All);

namespace
{
std::atomic<int32> GLiveSessions{0};
bool GHideSky = false; // tests: an older library
struct FApiTable
{
    UcApi Table{};
    uint32 Code = UC_INVALID;
    FApiTable()
    {
        Code = UCSim::CheckApi(UCSim::Call(uc_get_api, uint32(UC_ABI_VERSION), uint32(sizeof(UcApi)), &Table), Table);
        UE_LOGF(LogUCSim, Log, "UCSIM_API code=%ls version=%u size=%u capabilities=0x%llx build=%ls", UCSim::CodeName(Code), Table.version,
               Table.size, (unsigned long long)Table.capabilities, *UCSim::BuildIdentity());
        if (Code == UC_OK && !UCSim::HasSky(Table))
        {
            UE_LOGF(LogUCSim, Warning, "UCSIM_API an older ucsim.dll, without UC_CAP_SKY: sessions start at tick 0, not at the wall clock's "
                                           "(game/scripts/build_ucsim.ps1 builds a current one)");
        }
        if (Code == UC_OK && !UCSim::HasPlanet(Table))
        {
            UE_LOGF(LogUCSim, Warning, "UCSIM_API an older ucsim.dll, without UC_CAP_PLANET: no planet "
                                           "(game/scripts/build_ucsim.ps1 builds a current one)");
        }
    }
};
const FApiTable& Table()
{
    static const FApiTable T;
    return T;
}
uint32 Retry(int32 Retries, int32& Busy, TFunctionRef<uint32()> Call)
{
    uint32 Rc = Call();
    for (int32 I = 0; Rc == UC_BUSY && I < Retries; ++I)
    {
        FPlatformProcess::YieldThread();
        Rc = Call();
    }
    Busy += Rc == UC_BUSY;
    return Rc;
}
/** Retry UC_BUSY for at most Seconds (the scheduler holds the session for one tick's step or the sender's copy). */
uint32 RetryFor(double Seconds, int32& Busy, TFunctionRef<uint32()> Call)
{
    const double End = FPlatformTime::Seconds() + Seconds;
    uint32 Rc = Call();
    while (Rc == UC_BUSY && FPlatformTime::Seconds() < End)
    {
        FPlatformProcess::YieldThread();
        Rc = Call();
    }
    Busy += Rc == UC_BUSY;
    return Rc;
}
} // namespace

namespace UCSim
{
uint32 CheckApi(uint32 Code, const UcApi& Table)
{
    // Every slot this game always calls must have been copied (the table's prefix is negotiated). WP-F9's seven slots
    // are optional: HasIncarnations() decides whether bundle scenarios can run (§7.5).
    if (Code == UC_OK && (Table.version != UC_ABI_VERSION || Table.size < offsetof(UcApi, create_strict_with_pack))) Code = UC_INCOMPATIBLE;
    if (Code == UC_OK && !(Table.capabilities & UC_CAP_SCHEDULE)) Code = UC_INCOMPATIBLE;
    if (Code == UC_OK && (Table.capabilities & (UC_CAP_REGISTRY | UC_CAP_TOMBSTONES)) != (UC_CAP_REGISTRY | UC_CAP_TOMBSTONES)) Code = UC_INCOMPATIBLE;
    // WP-F4: the v3.2 publication (motions, actuations), pilot and demand, created orientations.
    if (Code == UC_OK && !(Table.capabilities & UC_CAP_FLIGHT)) Code = UC_INCOMPATIBLE;
    // WP-F5: the body frame, gravity and the rotating-link rule (an F4 library would deny reframes F5 admits).
    if (Code == UC_OK && !(Table.capabilities & UC_CAP_ENVIRONMENT)) Code = UC_INCOMPATIBLE;
    // WP-F6: the quantum drive (UC_QUANTUM, the v3.3 UcQuantum array, the quantum events).
    if (Code == UC_OK && !(Table.capabilities & UC_CAP_QUANTUM)) Code = UC_INCOMPATIBLE;
    // WP-F8: walking, lifts and apertures (Read submits the v3.4 walker, lift and aperture buffers, which a v3.3 library
    // refuses as UC_INVALID; review of PR #107, Kimi finding 8).
    if (Code == UC_OK && !(Table.capabilities & UC_CAP_WALK)) Code = UC_INCOMPATIBLE;
    return Code;
}
const UcApi* Api() { return Table().Code == UC_OK ? &Table().Table : nullptr; }
uint32 ApiCode() { return Table().Code; }

bool HasIncarnations(const UcApi& T)
{
    constexpr uint64 Both = UC_CAP_INCARNATION | UC_CAP_CONTENT;
    return (T.capabilities & Both) == Both && T.size >= offsetof(UcApi, content_id) + sizeof(T.content_id);
}
bool HasIncarnations() { return Api() && HasIncarnations(*Api()); }
bool HasSky(const UcApi& T) { return (T.capabilities & UC_CAP_SKY) != 0 && T.size >= offsetof(UcApi, local_sun) + sizeof(T.local_sun); }
bool HasSky() { return !GHideSky && Api() && HasSky(*Api()); }
bool HasPlanet(const UcApi& T) { return (T.capabilities & UC_CAP_PLANET) != 0 && T.size >= offsetof(UcApi, planet_map) + sizeof(T.planet_map); }
bool HasPlanet() { return Api() && HasPlanet(*Api()); }

uint64 StartLabel(const TCHAR* CommandLine, const FDateTime& UtcNow)
{
    uint64 Given = 0;
    if (FParse::Value(CommandLine, TEXT("-UCStartTick="), Given)) return Given;
    if (!HasSky()) return 0; // an older library, which said so when it was loaded
    return uint64(FMath::Max<int64>(0, (UtcNow - FDateTime(1970, 1, 1)).GetTicks())) * 60 / uint64(ETimespan::TicksPerSecond);
}
uint64 StartLabel() { return StartLabel(FCommandLine::Get(), FDateTime::UtcNow()); }

uint64 NextSessionEpoch()
{
    static std::atomic<uint64> Next{0};
    return ++Next;
}

namespace
{
FCriticalSection GRegistrarGuard;
uint64 GRegistrarToken = 0;
static TAutoConsoleVariable<int32> CVarRegistrarDelay(TEXT("uc.Grants.DelayTicks"), 1,
                                                      TEXT("The process registrar's delivery delay in ticks (WP-N5b; read when it is created)"));
} // namespace

uint64 CreateRegistrar(uint32& OutCode)
{
    const UcApi* A = Api();
    if (!A)
    {
        OutCode = ApiCode();
        return 0;
    }
    uint64 Token = 0;
    const uint32 Delay = uint32(FMath::Max(1, CVarRegistrarDelay.GetValueOnAnyThread()));
    OutCode = Call(A->registrar_create, Delay, nullptr, 0u, &Token);
    return OutCode == UC_OK ? Token : 0;
}

uint64 ProcessRegistrar(uint32& OutCode)
{
    FScopeLock Lock(&GRegistrarGuard);
    OutCode = UC_OK;
    if (GRegistrarToken) return GRegistrarToken;
    GRegistrarToken = CreateRegistrar(OutCode);
    if (GRegistrarToken)
    {
        UE_LOGF(LogUCSim, Log, "UCGRANT_REGISTRAR created token=%llu (process lifetime)", (unsigned long long)GRegistrarToken);
    }
    else
    {
        UE_LOGF(LogUCSim, Error, "UCGRANT_REGISTRAR create failed: %ls", CodeName(OutCode));
    }
    return GRegistrarToken;
}

uint64 ProcessRegistrarToken()
{
    FScopeLock Lock(&GRegistrarGuard);
    return GRegistrarToken;
}

uint32 DestroyProcessRegistrar()
{
    FScopeLock Lock(&GRegistrarGuard);
    if (!GRegistrarToken || !Api()) return UC_OK;
    const uint32 Rc = Call(Api()->registrar_destroy, GRegistrarToken);
    UE_LOGF(LogUCSim, Log, "UCGRANT_REGISTRAR destroyed token=%llu code=%ls live_sessions=%d (module shutdown)", (unsigned long long)GRegistrarToken,
           CodeName(Rc), LiveSessions());
    if (Rc == UC_OK) GRegistrarToken = 0;
    return Rc;
}

const TCHAR* CodeName(uint32 Code)
{
    // Return codes and receipt dispositions share one numbering space only in part: name the return codes here; the
    // dispositions (UC_ACCEPTED..) are named by DispositionName in the subsystem.
    switch (Code)
    {
    case UC_OK: return TEXT("ok");
    case UC_INVALID: return TEXT("invalid");
    case UC_UNSUPPORTED: return TEXT("unsupported");
    case UC_BUSY: return TEXT("busy");
    case UC_TOO_SMALL: return TEXT("too_small");
    case UC_RESYNC: return TEXT("resync");
    case UC_NO_DATA: return TEXT("no_data");
    case UC_STOPPED: return TEXT("stopped");
    case UC_PANIC: return TEXT("panic");
    case UC_POISONED: return TEXT("poisoned");
    case UC_INCOMPATIBLE: return TEXT("incompatible");
    case UC_BAD_FP_MODE: return TEXT("bad_fp_mode");
    case HistoryFull: return TEXT("history_full");
    case OutcomeUnknown: return TEXT("outcome_unknown");
    default: return TEXT("unknown");
    }
}

const TCHAR* DispositionName(uint32 Code)
{
    switch (Code)
    {
    case UC_ACCEPTED: return TEXT("accepted");
    case UC_DUPLICATE: return TEXT("duplicate");
    case UC_STALE: return TEXT("stale");
    case UC_LATE: return TEXT("late");
    case UC_FULL: return TEXT("full");
    case UC_BAD_COMMAND: return TEXT("bad_command");
    case UC_APPLIED: return TEXT("applied");
    case UC_GRANTED: return TEXT("granted");
    case UC_DENIED: return TEXT("denied");
    case UC_RELEASED: return TEXT("released");
    case UC_SUPERSEDED: return TEXT("superseded");
    case UC_CANCELLED: return TEXT("cancelled");
    case OutcomeUnknown: return TEXT("outcome_unknown");
    default: return TEXT("none");
    }
}

UcConfig ToyConfig(uint32 Mode, uint64 Registrar, uint64 Actor)
{
    UcConfig C = Api() ? Api()->toy_config : Record<UcConfig>();
    C.mode = Mode;
    C.registrar = Registrar;
    C.actor = Actor;
    return C;
}

UcCursor FreshCursor() { return Record<UcCursor>(); }

namespace
{
UcCommand Blank(uint32 Kind, uint64 Lane, uint64 Seq, uint64 Request, uint64 TargetTick)
{
    UcCommand C;
    FMemory::Memzero(C);
    C.header.size = sizeof(UcCommand);
    C.header.version = UC_ABI_VERSION;
    C.header.kind = Kind;
    C.header.entity = Lane;
    C.header.authority_epoch = 1;
    C.header.source_seq = Seq;
    C.header.request_id = Request;
    C.header.target_tick = TargetTick;
    return C;
}
} // namespace

UcCommand Command(uint32 Kind, uint64 Entity, uint64 Seq, uint64 Request, uint64 TargetTick, int64 DeltaVxMmS, uint64 SampleNs)
{
    UcCommand C = Blank(Kind, Entity, Seq, Request, TargetTick);
    C.header.frame = 0;
    C.header.generation = 1;
    C.header.frame_epoch = 1;
    C.header.sample_ns = SampleNs;
    if (Kind == UC_THRUST) C.payload.thrust.delta_v_mm_s[0] = DeltaVxMmS;
    if (Kind == UC_CLAIM || Kind == UC_RELEASE)
    {
        C.payload.seat.ship = ToySeatShip;
        C.payload.seat.ship_generation = 1;
    }
    return C;
}

UcCommand Create(uint64 Lane, uint32 Kind, uint32 Frame, uint32 Content, const int64 (&PosMm)[3], const int64 (&VelMmS)[3], uint64 Seq, uint64 Request,
                 uint64 TargetTick)
{
    UcCommand C = Blank(UC_CREATE, Lane, Seq, Request, TargetTick);
    C.payload.create.kind = Kind;
    C.payload.create.frame = Frame;
    C.payload.create.content = Content;
    for (int32 I = 0; I < 3; ++I)
    {
        C.payload.create.pos_mm[I] = PosMm[I];
        C.payload.create.vel_mm_s[I] = VelMmS[I];
    }
    return C;
}

TArray<UcCommand> ToyContent(uint64 TargetTick)
{
    // The old toy fixture's motion: one millimetre per tick in opposite directions.
    return {Create(1, UC_KIND_BODY, 0, 0, {0, 0, 0}, {60, 0, 0}, 1, 1, TargetTick), Create(2, UC_KIND_BODY, 0, 0, {0, 0, 0}, {-60, 0, 0}, 1, 1, TargetTick),
            Create(ToySeatShip, UC_KIND_SHIP, 0, 0, {0, 0, 0}, {0, 0, 0}, 1, 1, TargetTick)};
}

bool RecoverCreate(uint32 LaneCode, const UcReceipt& Lane, uint64 Request, uint64 TargetTick, const UcEntityView* Baseline, uint32& OutTerminal,
                   uint64& OutTick)
{
    if (LaneCode == UC_BUSY) return false;
    OutTerminal = OutcomeUnknown;
    OutTick = 0;
    if (LaneCode == UC_OK && Lane.request_id == Request)
    {
        OutTerminal = Lane.code;
        OutTick = Lane.tick;
    }
    else if (LaneCode == UC_OK && Lane.request_id > Request && Baseline && Baseline->generation == 1)
    {
        // A later request's receipt replaced the create's: its tick is that request's, not the create's.
        OutTerminal = UC_APPLIED;
        OutTick = TargetTick;
    }
    return true;
}

FString IdString(uint64 Id) { return FString::Printf(TEXT("%llu"), (unsigned long long)Id); }

bool ParseId(const FString& Text, uint64& Out)
{
    const FString T = Text.TrimStartAndEnd();
    if (T.IsEmpty()) return false;
    uint64 V = 0;
    for (const TCHAR Ch : T)
    {
        if (Ch < '0' || Ch > '9') return false;
        const uint64 D = uint64(Ch - '0');
        if (V > (MAX_uint64 - D) / 10) return false;
        V = V * 10 + D;
    }
    Out = V;
    return true;
}

TArray<TSharedPtr<FJsonValue>> FramesJson(TConstArrayView<UcFrame> Frames)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const UcFrame& F : Frames)
    {
        TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetNumberField(TEXT("frame"), F.frame);
        J->SetNumberField(TEXT("parent"), F.parent);
        J->SetNumberField(TEXT("kind"), F.kind);
        J->SetStringField(TEXT("epoch"), IdString(F.epoch)); // a u64: decimal text, never a double (review r3)
        TArray<TSharedPtr<FJsonValue>> Q;
        for (const int32 W : F.orientation) Q.Add(MakeShared<FJsonValueNumber>(W));
        J->SetArrayField(TEXT("orientation"), Q);
        Out.Add(MakeShared<FJsonValueObject>(J));
    }
    return Out;
}

TArray<TSharedPtr<FJsonValue>> QuantumJson(TConstArrayView<UcQuantum> Quantums)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const UcQuantum& Q : Quantums)
    {
        TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("entity"), IdString(Q.entity));
        J->SetStringField(TEXT("generation"), IdString(Q.generation));
        J->SetNumberField(TEXT("state"), Q.state);
        J->SetNumberField(TEXT("phase"), Q.phase);
        J->SetNumberField(TEXT("destination"), Q.destination);
        J->SetNumberField(TEXT("flags"), Q.flags);
        J->SetNumberField(TEXT("spool"), Q.spool);
        J->SetNumberField(TEXT("spool_ticks"), Q.spool_ticks);
        J->SetNumberField(TEXT("calibration_ppm"), Q.calibration_ppm);
        J->SetNumberField(TEXT("route_frame"), Q.route_frame);
        J->SetStringField(TEXT("departure_tick"), IdString(Q.departure_tick));
        J->SetStringField(TEXT("arrival_tick"), IdString(Q.arrival_tick));
        J->SetStringField(TEXT("cooldown_end"), IdString(Q.cooldown_end));
        J->SetStringField(TEXT("travelled_mm"), LexToString(Q.travelled_mm));
        J->SetStringField(TEXT("length_mm"), LexToString(Q.length_mm));
        J->SetStringField(TEXT("speed_mm_s"), LexToString(Q.speed_mm_s));
        Out.Add(MakeShared<FJsonValueObject>(J));
    }
    return Out;
}

FString Hex(const uint8* Bytes)
{
    static const TCHAR* Digits = TEXT("0123456789abcdef");
    FString S;
    S.Reserve(64);
    for (int32 I = 0; I < 32; ++I)
    {
        S.AppendChar(Digits[Bytes[I] >> 4]);
        S.AppendChar(Digits[Bytes[I] & 15]);
    }
    return S;
}

FString LibraryDir()
{
    // The modular editor loads the game module from game/Binaries/Win64 (UBT copies ucsim.dll beside it); a packaged
    // game is one executable in its binaries directory (monolithic: the module manager has no module file names there).
#if !IS_MONOLITHIC
    const FString Module = FModuleManager::Get().GetModuleFilename(TEXT("UnrealCitizen"));
    if (!Module.IsEmpty()) return FPaths::GetPath(FPaths::ConvertRelativePathToFull(Module));
#endif
    return FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
}

FString BuildIdentity()
{
    FString Text;
    FFileHelper::LoadFileToString(Text, *(LibraryDir() / TEXT("ucsim.build.txt")));
    return Text.TrimStartAndEnd();
}

int32 LiveSessions() { return GLiveSessions.load(); }

void CountThreads(int32& OutProcess, int32& OutSim)
{
    OutProcess = OutSim = 0;
#if PLATFORM_WINDOWS
    const DWORD Pid = GetCurrentProcessId();
    HANDLE Snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (Snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 E;
    E.dwSize = sizeof(E);
    for (BOOL More = Thread32First(Snap, &E); More; More = Thread32Next(Snap, &E))
    {
        if (E.th32OwnerProcessID != Pid) continue;
        ++OutProcess;
        // Rust's std names its threads with SetThreadDescription on Windows.
        if (HANDLE T = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, false, E.th32ThreadID))
        {
            PWSTR Name = nullptr;
            if (SUCCEEDED(GetThreadDescription(T, &Name)) && Name)
            {
                OutSim += FCString::Strncmp(Name, TEXT("ucsim-"), 6) == 0;
                LocalFree(Name);
            }
            CloseHandle(T);
        }
    }
    CloseHandle(Snap);
#endif
}
} // namespace UCSim

void FUCSimSession::HideSkyForTests(bool bHide) { GHideSky = bHide; }

TUniquePtr<FUCSimSession> FUCSimSession::Create(const UcConfig& Config, uint32& OutCode, uint64 StartTick)
{
    const UcApi* A = UCSim::Api();
    if (!A || (StartTick && !UCSim::HasSky()))
    {
        OutCode = A ? uint32(UC_UNSUPPORTED) : UCSim::ApiCode();
        return nullptr;
    }
    UcSession* Handle = nullptr;
    OutCode = StartTick ? UCSim::Call(A->create_at, &Config, (const uint8*)nullptr, 0u, 0u, StartTick, &Handle) : UCSim::Call(A->create, &Config, &Handle);
    if (OutCode != UC_OK || !Handle) return nullptr;
    return Adopt(Handle, Config, false);
}

TUniquePtr<FUCSimSession> FUCSimSession::CreateWithPack(const UcConfig& Config, TConstArrayView<uint8> Pack, bool bInStrict, uint32& OutCode, uint64 StartTick)
{
    const UcApi* A = UCSim::Api();
    if (!A || (bInStrict && !UCSim::HasIncarnations()) || (StartTick && !UCSim::HasSky()))
    {
        OutCode = A ? uint32(UC_UNSUPPORTED) : UCSim::ApiCode();
        return nullptr;
    }
    UcSession* Handle = nullptr;
    OutCode = StartTick ? UCSim::Call(A->create_at, &Config, Pack.GetData(), uint32(Pack.Num()), uint32(bInStrict), StartTick, &Handle)
                        : UCSim::Call(bInStrict ? A->create_strict_with_pack : A->create_with_pack, &Config, Pack.GetData(), uint32(Pack.Num()), &Handle);
    if (OutCode != UC_OK || !Handle) return nullptr;
    return Adopt(Handle, Config, bInStrict);
}

TUniquePtr<FUCSimSession> FUCSimSession::Adopt(UcSession* Handle, const UcConfig& Config, bool bInStrict)
{
    TUniquePtr<FUCSimSession> S(new FUCSimSession(Handle, Config.mode));
    S->bStrict = bInStrict;
    S->Registrar = Config.registrar;
    S->BoundActor = Config.actor;
    // Calibrate the session clock: the platform clock's midpoint around one status read.
    UcStatus St = UCSim::Record<UcStatus>();
    const double Before = FPlatformTime::Seconds();
    const uint32 Rc = S->Status(St, 1000);
    const double After = FPlatformTime::Seconds();
    S->ClockBaseSeconds = 0.5 * (Before + After);
    S->ClockBaseNs = Rc == UC_OK ? St.now_ns : 0;
    return S;
}

FUCSimSession::FUCSimSession(UcSession* InSession, uint32 InMode) : Session(InSession), SessionMode(InMode) { ++GLiveSessions; }

FUCSimSession::~FUCSimSession() { Close(); }

FUCSimClose FUCSimSession::Close()
{
    if (!Session) return Closed;
    const UcApi* A = UCSim::Api();
    Closed.Stop = UCSim::Call(A->stop, Session);
    // Every caller of this handle is this thread, and it is here: destroy joins the scheduler and the loopback sender, and
    // detaches the actor (WP-F9 §4.5: a strict attachment's handles are retired with it).
    Closed.Destroy = UCSim::Call(A->destroy, Session);
    if (!Closed.Ok())
    {
        UE_LOGF(LogUCSim, Error, "UCSIM_CLOSE stop=%ls destroy=%ls", UCSim::CodeName(Closed.Stop), UCSim::CodeName(Closed.Destroy));
    }
    Session = nullptr;
    --GLiveSessions;
    return Closed;
}

uint32 FUCSimSession::Register(uint64 Ship, uint64 Generation, TConstArrayView<UcShipResource> Rows, uint64& OutHandle)
{
    OutHandle = 0;
    if (!Session || !UCSim::HasIncarnations()) return UC_UNSUPPORTED;
    return Retry(8, BusyReturns, [&] {
        return UCSim::Call(UCSim::Api()->registrar_register, Session, Ship, Generation, Rows.GetData(), uint32(Rows.Num()), &OutHandle);
    });
}

uint32 FUCSimSession::Retire(uint64 Ship, uint64 Generation)
{
    if (!Session || !UCSim::HasIncarnations()) return UC_UNSUPPORTED;
    return UCSim::Call(UCSim::Api()->registrar_retire, Session, Ship, Generation);
}

uint32 FUCSimSession::AdmittedCounts(uint64& OutCommands, uint64& OutGrants)
{
    if (!Session || !UCSim::HasIncarnations()) return UC_UNSUPPORTED;
    return Retry(64, BusyReturns, [&] { return UCSim::Call(UCSim::Api()->admitted_counts, Session, &OutCommands, &OutGrants); });
}

uint32 FUCSimSession::LoadContent(uint32 Kind, const FContentKind*& Out) const
{
    Out = nullptr;
    if (!Session || !UCSim::HasIncarnations()) return UC_UNSUPPORTED;
    if (const FContentKind* Cached = ContentCache.Find(Kind))
    {
        Out = Cached;
        return UC_OK;
    }
    // The library serves the content without the host lock (never UC_BUSY); any other code fails the whole read.
    uint32 N = 0;
    uint32 Rc = UCSim::Call(UCSim::Api()->content_count, Session, Kind, &N);
    if (Rc != UC_OK) return Rc;
    FContentKind K;
    K.Items.Reserve(int32(N));
    K.Ids.Reserve(int32(N));
    for (uint32 I = 0; I < N; ++I)
    {
        UcContentItem It = UCSim::Record<UcContentItem>();
        if ((Rc = UCSim::Call(UCSim::Api()->content_item, Session, Kind, I, &It)) != UC_OK) return Rc;
        uint32 Required = 0;
        Rc = UCSim::Call(UCSim::Api()->content_id, Session, Kind, I, (uint8*)nullptr, 0u, &Required);
        if (Rc != UC_OK && Rc != UC_TOO_SMALL) return Rc;
        TArray<uint8> Bytes;
        Bytes.SetNumZeroed(int32(Required));
        if (Required && (Rc = UCSim::Call(UCSim::Api()->content_id, Session, Kind, I, Bytes.GetData(), Required, &Required)) != UC_OK) return Rc;
        K.Items.Add(It);
        K.Ids.Add(FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num())));
    }
    Out = &ContentCache.Add(Kind, MoveTemp(K));
    return UC_OK;
}

uint32 FUCSimSession::ContentCount(uint32 Kind, uint32& Out) const
{
    Out = 0;
    const FContentKind* K = nullptr;
    const uint32 Rc = LoadContent(Kind, K);
    if (Rc == UC_OK) Out = uint32(K->Items.Num());
    return Rc;
}

uint32 FUCSimSession::ContentItem(uint32 Kind, uint32 Index, UcContentItem& Out) const
{
    Out = UCSim::Record<UcContentItem>();
    const FContentKind* K = nullptr;
    const uint32 Rc = LoadContent(Kind, K);
    if (Rc != UC_OK) return Rc;
    if (!K->Items.IsValidIndex(int32(Index))) return UC_INVALID;
    Out = K->Items[int32(Index)];
    return UC_OK;
}

uint32 FUCSimSession::ContentId(uint32 Kind, uint32 Index, FString& Out) const
{
    Out.Reset();
    const FContentKind* K = nullptr;
    const uint32 Rc = LoadContent(Kind, K);
    if (Rc != UC_OK) return Rc;
    if (!K->Ids.IsValidIndex(int32(Index))) return UC_INVALID;
    Out = K->Ids[int32(Index)];
    return UC_OK;
}


uint64 FUCSimSession::NowNs() const
{
    const double Ns = (FPlatformTime::Seconds() - ClockBaseSeconds) * 1e9;
    return ClockBaseNs + uint64(FMath::Max(0.0, Ns));
}

uint32 FUCSimSession::Submit(TConstArrayView<UcCommand> Commands, TArray<UcAdmission>& Out)
{
    Out.SetNumZeroed(Commands.Num());
    if (Commands.IsEmpty()) return UC_OK;
    return RetryFor(0.0005, BusyReturns, [&] { return UCSim::Call(UCSim::Api()->submit, Session, Commands.GetData(), uint32(Commands.Num()), Out.GetData()); });
}

uint32 FUCSimSession::Read(const UcCursor& Since, FUCSimPublication& Out, int32 BusyRetries)
{
    const UcApi* A = UCSim::Api();
    for (int32 Attempt = 0; Attempt < 4; ++Attempt)
    {
        UcBuffers B = UCSim::Record<UcBuffers>(); // v3.4: with the tombstone, motion, actuation, quantum and walk arrays
        B.frames = Out.Frames.GetData();
        B.frame_capacity = uint32(Out.Frames.Max());
        B.frame_stride = sizeof(UcFrame);
        B.entities = Out.Entities.GetData();
        B.entity_capacity = uint32(Out.Entities.Max());
        B.entity_stride = sizeof(UcEntityView);
        B.receipts = Out.Receipts.GetData();
        B.receipt_capacity = uint32(Out.Receipts.Max());
        B.receipt_stride = sizeof(UcReceipt);
        B.events = Out.Events.GetData();
        B.event_capacity = uint32(Out.Events.Max());
        B.event_stride = sizeof(UcEvent);
        B.tombstones = Out.Tombstones.GetData();
        B.tombstone_capacity = uint32(Out.Tombstones.Max());
        B.tombstone_stride = sizeof(UcTombstone);
        B.motions = Out.Motions.GetData();
        B.motion_capacity = uint32(Out.Motions.Max());
        B.motion_stride = sizeof(UcMotion);
        B.actuations = Out.Actuations.GetData();
        B.actuation_capacity = uint32(Out.Actuations.Max());
        B.actuation_stride = sizeof(UcActuation);
        B.quantums = Out.Quantums.GetData();
        B.quantum_capacity = uint32(Out.Quantums.Max());
        B.quantum_stride = sizeof(UcQuantum);
        // WP-F8 §7.4 (v3.4): the walkers, every lift and the aperture rows that differ from their initial row.
        B.walkers = Out.Walkers.GetData();
        B.walker_capacity = uint32(Out.Walkers.Max());
        B.walker_stride = sizeof(UcWalker);
        B.lifts = Out.Lifts.GetData();
        B.lift_capacity = uint32(Out.Lifts.Max());
        B.lift_stride = sizeof(UcLiftState);
        B.apertures = Out.Apertures.GetData();
        B.aperture_capacity = uint32(Out.Apertures.Max());
        B.aperture_stride = sizeof(UcAperture);
        UcPublication H = UCSim::Record<UcPublication>();
        const uint32 Rc = Retry(BusyRetries, BusyReturns, [&] { return UCSim::Call(A->read, Session, &Since, &B, &H); });
        if (Rc == UC_TOO_SMALL)
        {
            // Only the header was written, with the required counts: grow (with headroom) and read again.
            ++Grown;
            auto Grow = [](auto& Array, uint32 Need) { if (uint32(Array.Max()) < Need) Array.Reserve(int32(FMath::Max(Need, 2u * uint32(Array.Max())))); };
            Grow(Out.Frames, H.frame_count);
            Grow(Out.Entities, H.entity_count);
            Grow(Out.Receipts, H.receipt_count);
            Grow(Out.Events, H.event_count);
            Grow(Out.Tombstones, H.tombstone_count);
            Grow(Out.Motions, H.motion_count);
            Grow(Out.Actuations, H.actuation_count);
            Grow(Out.Quantums, H.quantum_count);
            Grow(Out.Walkers, H.walker_count);
            Grow(Out.Lifts, H.lift_count);
            Grow(Out.Apertures, H.aperture_count);
            continue;
        }
        if (Rc == UC_OK || Rc == UC_RESYNC)
        {
            Out.Header = H;
            // The rows were written into the reserved storage; make them the arrays' elements (no reallocation).
            Out.Frames.SetNumUninitialized(int32(H.frame_count), EAllowShrinking::No);
            Out.Entities.SetNumUninitialized(int32(H.entity_count), EAllowShrinking::No);
            Out.Receipts.SetNumUninitialized(int32(H.receipt_count), EAllowShrinking::No);
            Out.Events.SetNumUninitialized(int32(H.event_count), EAllowShrinking::No);
            Out.Tombstones.SetNumUninitialized(int32(H.tombstone_count), EAllowShrinking::No);
            Out.Motions.SetNumUninitialized(int32(H.motion_count), EAllowShrinking::No);
            Out.Actuations.SetNumUninitialized(int32(H.actuation_count), EAllowShrinking::No);
            Out.Quantums.SetNumUninitialized(int32(H.quantum_count), EAllowShrinking::No);
            Out.Walkers.SetNumUninitialized(int32(H.walker_count), EAllowShrinking::No);
            Out.Lifts.SetNumUninitialized(int32(H.lift_count), EAllowShrinking::No);
            Out.Apertures.SetNumUninitialized(int32(H.aperture_count), EAllowShrinking::No);
        }
        return Rc;
    }
    return UC_TOO_SMALL;
}

uint32 FUCSimSession::Status(UcStatus& Out, int32 BusyRetries)
{
    Out = UCSim::Record<UcStatus>();
    return Retry(BusyRetries, BusyReturns, [&] { return UCSim::Call(UCSim::Api()->status, Session, &Out); });
}

uint32 FUCSimSession::StatusFor(UcStatus& Out, double Seconds)
{
    Out = UCSim::Record<UcStatus>();
    return RetryFor(Seconds, BusyReturns, [&] { return UCSim::Call(UCSim::Api()->status, Session, &Out); });
}

uint32 FUCSimSession::Schedule(UcSchedule& Out, int32 BusyRetries)
{
    Out = UCSim::Record<UcSchedule>();
    return Retry(BusyRetries, BusyReturns, [&] { return UCSim::Call(UCSim::Api()->schedule, Session, &Out); });
}

uint32 FUCSimSession::Diagnostics(UcSendSample& Out)
{
    Out = UCSim::Record<UcSendSample>();
    return Retry(1, BusyReturns, [&] { return UCSim::Call(UCSim::Api()->diagnostics, Session, &Out); });
}

uint32 FUCSimSession::Stop() { return UCSim::Call(UCSim::Api()->stop, Session); }
uint32 FUCSimSession::Step(uint32 Ticks) { return UCSim::Call(UCSim::Api()->step, Session, Ticks); }

uint32 FUCSimSession::RunCorpus(TConstArrayView<UcCorpusCommand> Commands, uint32 Ticks, TArray<UcCorpusTick>& Out)
{
    Out.Init(UCSim::Record<UcCorpusTick>(), int32(Ticks));
    return UCSim::Call(UCSim::Api()->run_corpus, Session, Commands.GetData(), uint32(Commands.Num()), Ticks, Out.GetData(), uint32(Out.Num()));
}

uint32 FUCSimSession::LaneReceipt(uint64 Lane, UcReceipt& Out)
{
    Out = UCSim::Record<UcReceipt>();
    return UCSim::Call(UCSim::Api()->lane_receipt, Session, Lane, &Out);
}

uint32 FUCSimSession::Checkpoint(TArray<uint8>& Out)
{
    uint32 Required = 0;
    uint32 Rc = UCSim::Call(UCSim::Api()->checkpoint, Session, nullptr, 0, &Required);
    if (Rc != UC_TOO_SMALL && Rc != UC_OK) return Rc;
    Out.SetNumUninitialized(int32(Required));
    return UCSim::Call(UCSim::Api()->checkpoint, Session, Out.GetData(), uint32(Out.Num()), &Required);
}

uint32 FUCSimSession::Restore(TConstArrayView<uint8> Bytes) { return UCSim::Call(UCSim::Api()->restore, Session, Bytes.GetData(), uint32(Bytes.Num())); }

int32 FUCSimSession::SubmitInOrder(TArray<UcCommand>& Commands, TArray<UcAdmission>& Out, TFunctionRef<uint64()> NextTarget, uint32& OutCode,
                                  int32& OutRetargeted, int32 Retries)
{
    Out.Reset();
    OutCode = UC_OK;
    for (int32 I = 0; I < Commands.Num(); ++I)
    {
        for (int32 Attempt = 0;; ++Attempt)
        {
            TArray<UcAdmission> One;
            OutCode = Submit(TConstArrayView<UcCommand>(&Commands[I], 1), One);
            if (OutCode != UC_OK) return I;
            // The scheduler sealed the target between the target choice and the submit. A refused command raised no
            // watermark and nothing later has been admitted: the same ids go again for a later tick.
            if (One[0].code == UC_LATE && Attempt < Retries)
            {
                Commands[I].header.target_tick = FMath::Max(NextTarget(), One[0].tick + 1);
                ++OutRetargeted;
                continue;
            }
            Out.Add(One[0]);
            break;
        }
    }
    return Commands.Num();
}

uint32 FUCSimSession::GrantSubmit(const UcGrantCommand& Command, UcGrantAdmission& Out)
{
    Out = UCSim::Record<UcGrantAdmission>();
    return UCSim::Call(UCSim::Api()->grant_submit, Session, &Command, &Out);
}

uint32 FUCSimSession::GrantRead(uint32 Kind, uint64 Resource, uint64 Actor, uint64 Request, UcGrantView& Out)
{
    Out = UCSim::Record<UcGrantView>();
    return UCSim::Call(UCSim::Api()->grant_read, Session, Kind, Resource, Actor, Request, &Out);
}
