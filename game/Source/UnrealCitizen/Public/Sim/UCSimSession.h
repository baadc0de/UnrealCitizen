// WP-N1b: the game's side of the ucsim session ABI (crates/ucsim/include/ucsim.h, staged in ThirdParty/UcSimLib): the
// negotiated function table, record initialisers, and FUCSimSession, the owner of one session handle. Everything here is
// plain C++ with Unreal-owned buffers; no Unreal type, allocator, callback or world coordinate crosses the boundary.
// One caller at a time per session: a bundle's session is created on a pool thread (UUCSimSubsystem::OpenBundle) and handed
// to the game thread, which alone calls it from then on; the handle is never used by two threads at once, so "detach
// before destroy" holds by construction, and the destructor stops and destroys (joining the session's workers).
#pragma once
#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START
#include "ucsim.h"
THIRD_PARTY_INCLUDES_END
// Every call into the library goes through UCSim::Call (the default floating-point mode for the call).
#include "Sim/UCSimFpMode.h"

// At global scope: an elaborated `class FJsonValue` inside the namespace would declare UCSim::FJsonValue (code review r9).
class FJsonValue;

namespace UCSim
{
/** The fixed tick interval of the live scheduler (uc-core TICK_NANOS, 60 Hz). */
constexpr uint64 TickNanos = 16666666;

/** The function table negotiated once per process (ABI v3), or null when the library offers another ABI. */
UNREALCITIZEN_API const UcApi* Api();
/** Why Api() is null (the negotiation's code), or UC_OK. */
UNREALCITIZEN_API uint32 ApiCode();
/** The negotiation's verdict on a copied table: `Code` (uc_get_api's) unless the version, size or a capability this game
 * needs is missing (schedule, registry and tombstones, WP-F4's flight, WP-F5's environment, WP-F6's quantum drive, WP-F8's
 * walking: UC_CAP_WALK, the v3.4 walker, lift and aperture buffers), then UC_INCOMPATIBLE. */
UNREALCITIZEN_API uint32 CheckApi(uint32 Code, const UcApi& Table);
UNREALCITIZEN_API const TCHAR* CodeName(uint32 Code);
/** A game-side result beside the ABI codes: the request history holds only unresolved requests (UCSimRequests.h). */
constexpr uint32 HistoryFull = 0x100;
/** A game-side terminal: the request's receipt fell out of the publication history before it was read (UC_RESYNC). */
constexpr uint32 OutcomeUnknown = 0x101;
/** Admission and receipt dispositions (UC_ACCEPTED .. UC_CANCELLED). */
UNREALCITIZEN_API const TCHAR* DispositionName(uint32 Code);
/** The table's toy configuration in the given mode (UC_LIVE / UC_OFFLINE), with registrar and actor. */
UNREALCITIZEN_API UcConfig ToyConfig(uint32 Mode, uint64 Registrar = 0, uint64 Actor = 0);
/** A fresh cursor: the latest baseline. */
UNREALCITIZEN_API UcCursor FreshCursor();
/** The toy debug content (WP-F1): bodies 1 and 2 moving at +60 and -60 mm/s along X, and ship 3, whose test seat the
 *  bodies claim. Created under requested ids at session start; never reframed, so their fence stays generation 1, the
 *  root frame and membership 1. */
constexpr uint64 ToySeatShip = 3;
/** The three creates of the toy content, on lanes 1, 2 and 3 with sequence and request one, for TargetTick. */
UNREALCITIZEN_API TArray<UcCommand> ToyContent(uint64 TargetTick);
/** A command on a toy entity (fence: generation 1, root frame, membership 1): a thrust along X, or a claim or release of
 *  the toy seat ship's test seat. */
UNREALCITIZEN_API UcCommand Command(uint32 Kind, uint64 Entity, uint64 Seq, uint64 Request, uint64 TargetTick, int64 DeltaVxMmS = 0,
                                    uint64 SampleNs = 0);
/** A create: Lane is the requested id, or zero to mint; Kind UC_KIND_SHIP / UC_KIND_BODY; Content a ship's vehicle ordinal. */
UNREALCITIZEN_API UcCommand Create(uint64 Lane, uint32 Kind, uint32 Frame, uint32 Content, const int64 (&PosMm)[3], const int64 (&VelMmS)[3], uint64 Seq,
                                   uint64 Request, uint64 TargetTick);
/** The outcome of a create whose terminal receipt was lost (WP-F1 recovery), from its lane's latest terminal receipt
 *  (uc_lane_receipt's code and record) and the baseline's entity of that id (or null). False while undecided: the
 *  lookup was busy, ask again. True with OutTerminal otherwise: the lane receipt's code when it is this request's; when a
 *  later request of the lane replaced it, UC_APPLIED if the baseline holds the id at generation one (the toy ids are
 *  created in a fresh session by this game alone); else UCSim::OutcomeUnknown. OutTick: the receipt's tick when it is
 *  the create's, the create's own target tick when the baseline decides, zero when unknown. */
UNREALCITIZEN_API bool RecoverCreate(uint32 LaneCode, const UcReceipt& Lane, uint64 Request, uint64 TargetTick, const UcEntityView* Baseline,
                                     uint32& OutTerminal, uint64& OutTick);
/** A u64 id as JSON carries it in this game's RPC (decimal string: JSON numbers lose ids above 2^53). */
UNREALCITIZEN_API FString IdString(uint64 Id);
/** An id from a decimal string, or from a JSON number (exact only up to 2^53); false when neither parses. */
UNREALCITIZEN_API bool ParseId(const FString& Text, uint64& Out);
template <typename T> T Record()
{
    T R;
    FMemory::Memzero(R);
    R.size = sizeof(T);
    R.version = UC_ABI_VERSION;
    return R;
}
/** Lower-case hex of a 32-byte digest (the BLAKE3 hashes of the ABI and corpus). */
UNREALCITIZEN_API FString Hex(const uint8* Bytes32);
/** WP-F5 §2.6: each published frame as JSON: `frame`, `parent`, `kind`, `epoch` and `orientation`, the four published
 *  quaternion words (x, y, z, w) at 2^30, so a spinning body's turn between publications is visible. The u64 epoch is
 *  decimal text (a double would merge 2^53 and 2^53 + 1). */
UNREALCITIZEN_API TArray<TSharedPtr<FJsonValue>> FramesJson(TConstArrayView<UcFrame> Frames);
/** WP-F6 §8.1: each ship's UcQuantum as JSON, every field by its ABI name; the u64 ids and ticks as decimal text. */
UNREALCITIZEN_API TArray<TSharedPtr<FJsonValue>> QuantumJson(TConstArrayView<UcQuantum> Quantums);
/** The library's build identity (ucsim.build.txt beside it), or empty. */
UNREALCITIZEN_API FString BuildIdentity();
/** The directory the game module and ucsim.dll live in (editor: game/Binaries/Win64; packaged: the executable's). */
UNREALCITIZEN_API FString LibraryDir();
/** Sessions held by FUCSimSession objects in this process now (all game instances, tests and corpus runs). */
UNREALCITIZEN_API int32 LiveSessions();
/** WP-F9 §7.5: the library advertises UC_CAP_INCARNATION and UC_CAP_CONTENT and the negotiated table covers their seven
 *  slots. Without both, bundle scenarios are refused ("library too old") and sessions stay legacy. */
UNREALCITIZEN_API bool HasIncarnations();
/** The same verdict for a copied table (tests: an old prefix). */
UNREALCITIZEN_API bool HasIncarnations(const UcApi& Table);
/** UC_CAP_SKY: the library starts a session at a label and has the sun's calls. Without it a session starts at 0 only. */
UNREALCITIZEN_API bool HasSky();
UNREALCITIZEN_API bool HasSky(const UcApi& Table);
/** UC_CAP_PLANET (WP-W9 section 5.2): the library bakes planets on their own threads and answers the planet
 *  slots from any. Without it there is no planet (one warning line at load). */
UNREALCITIZEN_API bool HasPlanet();
UNREALCITIZEN_API bool HasPlanet(const UcApi& Table);
/** The tick a session of this game starts at (docs/07-sky-and-weather.md section 5): the wall clock's, 60 a second since
 *  1970 (UTC), or -UCStartTick=<n>, so that a picture can be repeated and a test starts at 0. Without a shard this is the
 *  only place where a label comes from. Without UC_CAP_SKY it is 0, unless the switch asks for one (then refused). */
UNREALCITIZEN_API uint64 StartLabel();
UNREALCITIZEN_API uint64 StartLabel(const TCHAR* CommandLine, const FDateTime& UtcNow);
/** WP-F9 §2.2: a process-wide session epoch, assigned when an open is started; never reused while the process lives. */
UNREALCITIZEN_API uint64 NextSessionEpoch();
/** WP-F9 §2.1: the process registrar, created on first use under one process-wide guard (OutCode: the creation's code)
 *  and destroyed only at module shutdown (DestroyProcessRegistrar). 0 when it could not be created. */
UNREALCITIZEN_API uint64 ProcessRegistrar(uint32& OutCode);
/** The process registrar's token now (0: none). */
UNREALCITIZEN_API uint64 ProcessRegistrarToken();
/** Module shutdown: destroy the process registrar (every session must be gone). Returns the destroy's code. */
UNREALCITIZEN_API uint32 DestroyProcessRegistrar();
/** Tests: create a separate registrar with the process registrar's delay (several may live, N5b), 0 on failure. */
UNREALCITIZEN_API uint64 CreateRegistrar(uint32& OutCode);
/** Threads of this process, and those of them named by ucsim ("ucsim-tick", "ucsim-loopback"). */
UNREALCITIZEN_API void CountThreads(int32& OutProcess, int32& OutSim);
} // namespace UCSim

/** One publication copied out of the session: the header and the rows, in buffers reused from read to read. */
struct FUCSimPublication
{
    UcPublication Header{};
    TArray<UcFrame> Frames;
    TArray<UcEntityView> Entities;
    TArray<UcReceipt> Receipts;
    TArray<UcEvent> Events;
    TArray<UcTombstone> Tombstones;
    /** WP-F4: every entity's exact motion (s-units, v-units, w-units) and every ship's actuation summary, id order. */
    TArray<UcMotion> Motions;
    TArray<UcActuation> Actuations;
    /** WP-F6 §8.1: every ship's quantum drive (UcQuantum, v3.3), id order. */
    TArray<UcQuantum> Quantums;
    /** WP-F8 §7.4 (UcBuffers and UcPublication v3.4): the walkers (id order), every lift of every live ship and the
     *  aperture rows that differ from their initial row (ship then ordinal order). Presentation is F8 Part B's (PR 4). */
    TArray<UcWalker> Walkers;
    TArray<UcLiftState> Lifts;
    TArray<UcAperture> Apertures;
    /** The entity with this id, or null (entities are in id order). */
    const UcEntityView* Find(uint64 Entity) const
    {
        return Entities.FindByPredicate([Entity](const UcEntityView& E) { return E.entity == Entity; });
    }
};

/** WP-F9 §2.2: what a close reported (uc_stop's and uc_destroy's codes); UC_POISONED from stop is a poisoned registrar. */
struct FUCSimClose
{
    uint32 Stop = UC_OK, Destroy = UC_OK;
    bool Ok() const { return Stop == UC_OK && Destroy == UC_OK; }
};

/** The owner of one session handle; one calling thread at a time (created on a pool thread for a bundle, then the game
 *  thread's). Commands go in only through FUCLaneQueue (WP-F9 §5). */
class UNREALCITIZEN_API FUCSimSession
{
public:
    /** A new session (UC_LIVE starts the scheduler and the loopback sender); null with OutCode on failure. StartTick: the
     *  label of its first state; one other than 0 needs UC_CAP_SKY (UC_UNSUPPORTED). */
    static TUniquePtr<FUCSimSession> Create(const UcConfig& Config, uint32& OutCode, uint64 StartTick = 0);
    static TUniquePtr<FUCSimSession> Create(uint32 Mode, uint32& OutCode) { return Create(UCSim::ToyConfig(Mode), OutCode); }
    /** WP-F9 §2.3: a session on an encoded bundle: strict through uc_create_strict_with_pack (live, bound), else
     *  uc_create_with_pack (always legacy when bound; unbound under -UCNoGrants). Safe on any thread. */
    static TUniquePtr<FUCSimSession> CreateWithPack(const UcConfig& Config, TConstArrayView<uint8> Pack, bool bStrict, uint32& OutCode,
                                                   uint64 StartTick = 0);
    ~FUCSimSession();
    FUCSimSession(const FUCSimSession&) = delete;
    FUCSimSession& operator=(const FUCSimSession&) = delete;
    /** Stop and destroy now, with their codes (idempotent: a second close reports what the first did). */
    FUCSimClose Close();
    bool IsClosed() const { return Session == nullptr; }
    bool IsStrict() const { return bStrict; }
    bool IsBound() const { return Registrar != 0; }
    uint64 Actor() const { return BoundActor; }

    /** The successor of Since (or the latest baseline for a fresh cursor), copied into Out; buffers grow on UC_TOO_SMALL
     *  and the read is repeated. UC_BUSY is retried BusyRetries times (yielding), then returned. */
    uint32 Read(const UcCursor& Since, FUCSimPublication& Out, int32 BusyRetries = 2);
    uint32 Status(UcStatus& Out, int32 BusyRetries = 64);
    /** uc_status retried for at most Seconds (the scheduler holds the session for one tick's step or the sender's copy):
     *  a metrics window's dropped-send read at either edge. UC_BUSY after that: the window's count is not measured. */
    uint32 StatusFor(UcStatus& Out, double Seconds);
    /** The scheduler's timeline (uc_schedule): the first admissible tick, its deadline and the tick-to-time origin. */
    uint32 Schedule(UcSchedule& Out, int32 BusyRetries = 64);
    uint32 Diagnostics(UcSendSample& Out);
    uint32 Stop();
    uint32 Step(uint32 Ticks);
    uint32 RunCorpus(TConstArrayView<UcCorpusCommand> Commands, uint32 Ticks, TArray<UcCorpusTick>& Out);
    /** The lane's latest terminal receipt (uc_lane_receipt); UC_NO_DATA when it has none. */
    uint32 LaneReceipt(uint64 Lane, UcReceipt& Out);
    uint32 Checkpoint(TArray<uint8>& Out);
    uint32 Restore(TConstArrayView<uint8> Bytes);
    uint32 GrantSubmit(const UcGrantCommand& Command, UcGrantAdmission& Out);
    uint32 GrantRead(uint32 Kind, uint64 Resource, uint64 Actor, uint64 Request, UcGrantView& Out);
    /** WP-F9 §7.1: register a live ship incarnation (strict sessions); UC_BUSY retried a few times. */
    uint32 Register(uint64 Ship, uint64 Generation, TConstArrayView<UcShipResource> Rows, uint64& OutHandle);
    /** WP-F9 §7.1: retire its handle; nonblocking (UC_BUSY returned, the caller retries next frame). */
    uint32 Retire(uint64 Ship, uint64 Generation);
    /** WP-F9 §5: the library's first-admission counts (commands of this session, grants of its attachment). */
    uint32 AdmittedCounts(uint64& OutCommands, uint64& OutGrants);
    /** WP-F9 §7.2: the content queries. The content is immutable: each kind is read once per session (every item and
     *  id) and served from that cache; any code but UC_OK fails the query (holistic review F9-2) and caches nothing. */
    uint32 ContentCount(uint32 Kind, uint32& Out) const;
    uint32 ContentItem(uint32 Kind, uint32 Index, UcContentItem& Out) const;
    uint32 ContentId(uint32 Kind, uint32 Index, FString& Out) const;

    /** Review r10 #1: the raw handle only from a mutable session (a read-only view gives no way around the wrapper). */
    UcSession* Handle() { return Session; }
    uint32 Mode() const { return SessionMode; }
    /** The session clock (monotonic ns since creation) estimated on this thread from the platform clock, calibrated
     *  against uc_status at creation (both read the performance counter). */
    uint64 NowNs() const;
    /** Grow-and-retry count (UC_TOO_SMALL) and UC_BUSY returns so far. */
    int32 Grown = 0, BusyReturns = 0;

private:
    struct FContentKind
    {
        TArray<UcContentItem> Items;
        TArray<FString> Ids;
    };
    mutable TMap<uint32, FContentKind> ContentCache;
    /** The cached items and ids of Kind, read once (UC_OK), else the failing call's code. */
    uint32 LoadContent(uint32 Kind, const FContentKind*& Out) const;
    friend class FUCLaneQueue;
    friend struct FUCSimTestAccess;
    /** WP-F9 §5: private to the wrapper, called only by FUCLaneQueue (and FUCSimTestAccess for the ABI tests). */
    uint32 Submit(TConstArrayView<UcCommand> Commands, TArray<UcAdmission>& Out);
    /** Submit in array order, one command per call, so a later command of an actor is never admitted before an earlier
     *  one: a late command is retargeted (NextTarget, after the sealed tick it reports) and submitted again, up to Retries
     *  times, before the next. Returns how many have their admission in Out; stops at the first failing call (OutCode,
     *  e.g. UC_BUSY), leaving the rest unsubmitted. */
    int32 SubmitInOrder(TArray<UcCommand>& Commands, TArray<UcAdmission>& Out, TFunctionRef<uint64()> NextTarget, uint32& OutCode, int32& OutRetargeted,
                        int32 Retries = 2);
    static TUniquePtr<FUCSimSession> Adopt(UcSession* Handle, const UcConfig& Config, bool bInStrict);
    /** Tests: UCSim::HasSky() answers as for an older library, without UC_CAP_SKY. */
    static void HideSkyForTests(bool bHide);
    FUCSimSession(UcSession* InSession, uint32 InMode);
    UcSession* Session = nullptr;
    uint32 SessionMode = UC_OFFLINE;
    bool bStrict = false;
    uint64 Registrar = 0, BoundActor = 0;
    FUCSimClose Closed;
    double ClockBaseSeconds = 0;
    uint64 ClockBaseNs = 0;
};

