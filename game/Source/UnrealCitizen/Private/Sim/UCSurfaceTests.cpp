//! What outside code can write of the session's four classes, checked when this file compiles (it is a friend of none of
//! them): the queries, a raw grant request and the entries that keep the owner's order themselves. The session, its queue,
//! its ledger and its arbiter change only through UUCSimSubsystem.
#include "Sim/UCGrantSubsystem.h"
#include "Sim/UCSimSubsystem.h"
#include <type_traits>

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
/** Name<T>: outside code can write Expression with an object O of type T. */
#define UC_EXPRESSION(Name, Expression) \
    template <typename T> \
    concept Name = requires(T& O) { Expression; }
/** Outside code cannot name Class::Member. */
#define UC_HIDDEN(Class, Member) \
    template <typename T> \
    concept Names_##Class##_##Member = requires { &T::Member; }; \
    static_assert(!Names_##Class##_##Member<Class>, #Class "::" #Member " belongs to its owner")

// The checks themselves: they see a public member in every form used below, and tell a private one from it.
class FProbe
{
public:
    void Open();
    TFunction<void()> OpenHook;

private:
    [[maybe_unused]] void Shut();
    TFunction<void()> ShutHook;
};
struct FProbeOwner
{
    const FProbe& Probe() const;
};
template <typename T> concept NamesOpen = requires { &T::Open; };
template <typename T> concept NamesShut = requires { &T::Shut; };
UC_EXPRESSION(CallsOpen, O.Open());
UC_EXPRESSION(CallsShut, O.Shut());
UC_EXPRESSION(CallsOpenHook, O.Probe().OpenHook());
UC_EXPRESSION(CallsShutHook, O.Probe().ShutHook());
static_assert(NamesOpen<FProbe> && CallsOpen<FProbe> && CallsOpenHook<FProbeOwner>);
static_assert(!NamesShut<FProbe> && !CallsShut<FProbe> && !CallsShutHook<FProbeOwner>);

// The queue's view gives no session.
UC_EXPRESSION(ReadsTheQueue, O.Queue().Records());
UC_EXPRESSION(ClosesTheSessionThroughTheQueue, O.Queue().Session()->Close());
UC_EXPRESSION(ClosesTheSession, O.GetSession()->Close());
static_assert(ReadsTheQueue<UUCSimSubsystem>);
static_assert(!ClosesTheSessionThroughTheQueue<UUCSimSubsystem> && !ClosesTheSession<UUCSimSubsystem> && !ClosesTheSession<UUCGrantSubsystem>);
// The ledger's view gives none of its owner's callbacks.
UC_EXPRESSION(ReadsTheLedger, O.Identity().Find(uint64(1)));
UC_EXPRESSION(CallsOnGone, O.Identity().OnGone(*O.Identity().Find(uint64(1))));
UC_EXPRESSION(CallsOnLeaving, O.Identity().OnLeaving(*O.Identity().Find(uint64(1))));
UC_EXPRESSION(CallsOnFailClosed, O.Identity().OnFailClosed(uint64(1), uint64(1), FString()));
static_assert(ReadsTheLedger<UUCSimSubsystem>);
static_assert(!CallsOnGone<UUCSimSubsystem> && !CallsOnLeaving<UUCSimSubsystem> && !CallsOnFailClosed<UUCSimSubsystem>);
// The arbiter's drain and its terminal are the coordinator's.
UC_EXPRESSION(ReadsTheDeliveries, O.PendingDeliveries());
UC_EXPRESSION(DeliversOne, O.DeliverOne());
UC_EXPRESSION(AppliesTheTerminal, O.ApplyDeferredFail());
static_assert(ReadsTheDeliveries<UUCGrantSubsystem>);
static_assert(!DeliversOne<UUCGrantSubsystem> && !AppliesTheTerminal<UUCGrantSubsystem>);
// A lifecycle notice is listened to, never sent; the owner's subscribers are not walked.
UC_EXPRESSION(Listens, O.OnSessionFailed().Remove(FDelegateHandle()));
UC_EXPRESSION(SendsFailed, O.OnSessionFailed().Broadcast(O));
UC_EXPRESSION(SendsRefused, O.OnOpenRefused().Broadcast(O));
UC_EXPRESSION(WalksSubscribers, O.OnPublication.Subscribers);
static_assert(Listens<UUCSimSubsystem>);
static_assert(!SendsFailed<UUCSimSubsystem> && !SendsRefused<UUCSimSubsystem> && !WalksSubscribers<UUCSimSubsystem>);

// A lifecycle entry needs its owner's key, and is the call's own.
static_assert(!std::is_constructible_v<UUCSimSubsystem::FLifecycleEntry, UUCSimSubsystem&, const TCHAR*>);
static_assert(!std::is_default_constructible_v<UUCSimSubsystem::FLifecycleKey>);
static_assert(!std::is_copy_constructible_v<UUCSimSubsystem::FLifecycleEntry> && !std::is_move_constructible_v<UUCSimSubsystem::FLifecycleEntry>);

// The rest of what changes the four out of order.
UC_HIDDEN(FUCLaneQueue, Bind);
UC_HIDDEN(FUCLaneQueue, Submit);
UC_HIDDEN(FUCLaneQueue, SubmitOrdered);
UC_HIDDEN(FUCLaneQueue, SubmitRaw);
UC_HIDDEN(FUCLaneQueue, ReleaseLane);
UC_HIDDEN(FUCLaneQueue, OnReceipt);
UC_HIDDEN(FUCLaneQueue, OnTerminal);
UC_HIDDEN(FUCShipIdentity, Bind);
UC_HIDDEN(FUCShipIdentity, Place);
UC_HIDDEN(FUCShipIdentity, Teardown);
UC_HIDDEN(FUCShipIdentity, OnPublication);
UC_HIDDEN(FUCShipIdentity, Tick);
UC_HIDDEN(FUCShipIdentity, Complete);
UC_HIDDEN(FUCShipIdentity, FailProven);
UC_HIDDEN(FUCShipIdentity, FindMutable);
UC_HIDDEN(FUCShipIdentity, OnProven);
UC_HIDDEN(FUCShipIdentity, OnTerminal);
UC_HIDDEN(UUCGrantSubsystem, Latch);
UC_HIDDEN(UUCGrantSubsystem, Sample);
UC_HIDDEN(UUCGrantSubsystem, ReleaseShipHandle);
UC_HIDDEN(UUCGrantSubsystem, TakePresentedProducers);
UC_HIDDEN(UUCGrantSubsystem, HoldQueue);
UC_HIDDEN(UUCGrantSubsystem, Deinitialize);
UC_HIDDEN(UUCSimSubsystem, Latch);
UC_HIDDEN(UUCSimSubsystem, PostLatch);
UC_HIDDEN(UUCSimSubsystem, Sample);
UC_HIDDEN(UUCSimSubsystem, TickLatch);
UC_HIDDEN(UUCSimSubsystem, DeliverPending);
UC_HIDDEN(UUCSimSubsystem, FailSession);
UC_HIDDEN(UUCSimSubsystem, RequestFailSession);
UC_HIDDEN(UUCSimSubsystem, Shutdown);
UC_HIDDEN(UUCSimSubsystem, ShutdownDrain);
UC_HIDDEN(UUCSimSubsystem, Deinitialize);
#undef UC_HIDDEN
#undef UC_EXPRESSION
} // namespace
#endif
