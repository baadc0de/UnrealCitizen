// WP-N1b: the game's tick hook and console commands for its ucsim sessions (UCSimGame.h).
#include "Sim/UCSimGame.h"
#include "Sim/UCSimCorpus.h"
#include "Sim/UCSimSubsystem.h"
#include "Sim/UCGrantSubsystem.h"
#include "SCGrants.h"
#include "SCSimTickHooks.h"
#include "Sim/UCSimSession.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogUCSimGame, Log, All);

namespace
{
/** Both points of a world go to its game instance's session (each PIE client's world to its own). */
class FUCSimTickHook final : public ISCSimTickHook
{
public:
    void Latch(UWorld& World, float DeltaSeconds) override
    {
        if (UUCSimSubsystem* S = UUCSimSubsystem::Get(&World)) S->Latch(World, DeltaSeconds);
        if (UUCGrantSubsystem* G = UUCGrantSubsystem::Get(&World)) G->Latch(World); // WP-N5b: outcomes before seats, doors and lifts move
        // Review r7 #4: the actors of proven placements (spawn, rows, registration) after both latches, outside them.
        if (UUCSimSubsystem* S = UUCSimSubsystem::Get(&World)) S->PostLatch();
        // Review r6: the one delivery point, with no lifecycle operation on the stack: the callbacks and broadcasts both
        // latches queued, then the lifecycle requests deferred meanwhile (still before the seats, doors and lifts move).
        if (UUCSimSubsystem* S = UUCSimSubsystem::Get(&World)) S->DeliverPending();
    }
    void Sample(UWorld& World, float DeltaSeconds) override
    {
        if (UUCSimSubsystem* S = UUCSimSubsystem::Get(&World)) S->Sample(World, DeltaSeconds);
        if (UUCGrantSubsystem* G = UUCGrantSubsystem::Get(&World)) G->Sample(World);
    }
};

FAutoConsoleCommandWithWorldAndArgs GSimDebug(TEXT("uc.Sim.Debug"), TEXT("uc.Sim.Debug [1|0] [scale]: the toy session's bodies in front of the view (WP-N1b)"),
                                             FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
                                                 if (UUCSimSubsystem* S = UUCSimSubsystem::Get(World))
                                                     S->SetDebug(Args.IsEmpty() || Args[0] != TEXT("0"), {}, Args.Num() > 1 ? FCString::Atod(*Args[1]) : 1.0);
                                             }));
FAutoConsoleCommandWithWorldAndArgs GSimStall(TEXT("uc.Sim.Stall"), TEXT("uc.Sim.Stall <ms> [count] [every_s]: game-thread-only stalls (WP-N1b Scheduling gate)"),
                                             FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
                                                 if (UUCSimSubsystem* S = UUCSimSubsystem::Get(World); S && !Args.IsEmpty())
                                                     S->ScheduleStalls(FCString::Atod(*Args[0]), Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 1,
                                                                       Args.Num() > 2 ? FCString::Atod(*Args[2]) : 1.0);
                                             }));
FAutoConsoleCommand GSimCorpus(TEXT("uc.Sim.Corpus"), TEXT("uc.Sim.Corpus: the WP-N2/N5 replay corpus through ucsim.dll; logs every line (WP-N1b)"),
                               FConsoleCommandDelegate::CreateLambda([] {
                                   const FUCSimCorpusResult R = UCSimCorpus::Run(UCSimCorpus::DefaultDir());
                                   for (const FString& L : R.Lines) UE_LOG(LogUCSimGame, Display, TEXT("UCSIM_CORPUS %s"), *L);
                                   for (const FString& E : R.Errors) UE_LOG(LogUCSimGame, Error, TEXT("UCSIM_CORPUS_ERROR %s"), *E);
                                   UE_LOG(LogUCSimGame, Display, TEXT("UCSIM_CORPUS pass=%d cases=%d ticks=%d perturbed=\"%s\" build=\"%s\""), R.bPass, R.Cases, R.Ticks, *R.Perturbed,
                                          *R.Build);
                               }));
} // namespace

namespace UCSimGame
{
void Register()
{
    SCSimTickHooks::Add(TEXT("UCSim"), MakeShared<FUCSimTickHook>());
    // WP-N5b: exclusive actions of every game instance with an open grant session go through its ucsim arbiter.
    SCGrants::SetProvider([](const UObject* Context) -> ISCArbiter* {
        UUCGrantSubsystem* G = UUCGrantSubsystem::Get(Context);
        // Grants configured but the session is not open: fail closed (never the grant-everything arbiter).
        if (!G) return nullptr; // -UCNoGrants, -UCNoSim, commandlets: the explicit opt-outs
        return G->IsOpen() ? static_cast<ISCArbiter*>(G) : &SCGrants::Denying();
    });
    // WP-F9 §3.7, §4.3: a world whose instance runs a bundle session (strict, or unbound under -UCNoGrants): Unreal-placed
    // ships are local and environment lifts immediate; environment doors, pads and Garage records stay shared.
    SCGrants::SetStrictQuery([](const UObject* Context) {
        const UUCSimSubsystem* S = UUCSimSubsystem::Get(Context);
        return S && S->IsBundle();
    });
    // Review r8 (I5): the actor entries ask the same admission predicate as the arbiter.
    SCGrants::SetAdmissionQuery([](const UObject* Context, uint64 Handle) {
        const UUCSimSubsystem* S = UUCSimSubsystem::Get(Context);
        return !S || S->ShipAdmits(Handle);
    });
    // Review r9 (S2): the answers a vehicle's settled per-session state owes go to the instance's delivery point.
    SCGrants::SetAnswerSink([](const UObject* Context, TFunction<void()>& Answer) {
        UUCSimSubsystem* S = UUCSimSubsystem::Get(Context);
        if (!S) return false;
        S->PostAnswer(MoveTemp(Answer));
        return true;
    });

    RegisterRpc();
    RegisterGrantRpc();
}
void Unregister()
{
    UnregisterGrantRpc();
    UnregisterRpc();
    SCSimTickHooks::Remove(TEXT("UCSim"));
    SCGrants::ClearProvider();
    SCGrants::ClearStrictQuery();
    SCGrants::ClearAdmissionQuery();
    SCGrants::ClearAnswerSink();
    // WP-F9 §2.1: the process registrar is destroyed only at module shutdown (every game instance is gone by now).
    UCSim::DestroyProcessRegistrar();
}
} // namespace UCSimGame
