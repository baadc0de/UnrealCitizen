// WP-P5: lifts and the interaction-link dispatcher of ASCVehicle, and their assembly at import.
#include "SCVehicleLifts.h"
#include "SCMeshes.h"
#include "SCVehicle.h"
#include "SCLift.h"
#include "SCGrants.h"
#include "SCRigComponent.h"
#include "SCLights.h"
#include "SCAudioSystem.h"
#include "Components/LightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

DEFINE_LOG_CATEGORY_STATIC(LogSCLiftLinks, Log, All);

namespace
{
const FName LiftTag(TEXT("SCLift"));
const TCHAR* const PortEndpointPrefix = TEXT("item-port/");
constexpr double RiddenHeightCm = 220; // what a rider takes up over the bottom of a carriage: its floor, a standing player

/** The box of the carriage's own colliders (its placement and the riders attached below it) in the vehicle frame Frame:
 *  the components that block the player. */
FBox CarriageBox(const FTransform& Frame, const USceneComponent* Carriage)
{
    FBox Local(ForceInit);
    TArray<USceneComponent*> Parts;
    Carriage->GetChildrenComponents(true, Parts);
    for (const USceneComponent* Part : Parts)
        if (const auto* P = Cast<UPrimitiveComponent>(Part);
            P && P->IsRegistered() && P->IsCollisionEnabled() && P->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block)
            Local += P->CalcBounds(P->GetComponentTransform().GetRelativeTransform(Frame)).GetBox();
    return Local;
}
}

// ----------------------------------------------------------------------------------------------------- dispatcher
int32 ASCVehicle::SendInteraction(const FString& SourceEntityId, FName Interaction)
{
    const int32 Interior = Interactions.InteriorOf(SourceEntityId);
    int32 Holders = 0;
    for (const FSCInteractionInterior& Ids : Interactions.Interiors) Holders += Ids.Entities.Contains(SourceEntityId);
    if (Holders > 1) // ids are unique within one container: a container placed twice repeats them
        UE_LOGF(LogSCLiftLinks, Warning, "LINK_SEND source=%ls is in %d interiors; sending in the first (%d). Panels send in their own.",
               *SourceEntityId, Holders, Interior);
    if (Interior == INDEX_NONE)
    {
        UE_LOGF(LogSCLiftLinks, Display, "LINK_SEND source=%ls interaction=\"%ls\" deliveries=0 reason=unknown_entity", *SourceEntityId,
               *Interaction.ToString());
        return 0;
    }
    return SendInteractionIn(Interior, SourceEntityId, Interaction);
}
// ----------------------------------------------------------------------------------------------------- WP-N5b lift grants
bool ASCVehicle::LiftInput(int32 LiftIndex, TFunction<bool()> Apply, const TCHAR* What, int32 CallStop)
{
    if (!Lifts.IsValidIndex(LiftIndex) || !Apply) return false;
    // Review r10 #16: a call to a stop the lift does not have (or that its published value cannot carry) is refused before
    // any claim, call or renewal.
    if (CallStop != INDEX_NONE && (!Lifts[LiftIndex]->Stops.IsValidIndex(CallStop) || !SCGrants::IsEncodableLiftStop(CallStop)))
    {
        UE_LOGF(LogSCLiftLinks, Display, "LIFT_INPUT_REFUSED lift=%d stop=%d via=%ls: no such stop (%d)", LiftIndex, CallStop, What, Lifts[LiftIndex]->Stops.Num());
        return false;
    }
    // The denying arbiter while the ship's placement is not registered or is being torn down (review r4 #4, #5).
    ISCArbiter& Arbiter = SCGrants::ForNew(*this, ESCGrantKind::Lift);
    if (!Arbiter.IsShared()) return Apply();
    const FSCGrantKey Key = SCGrants::LiftKey(*this, LiftIndex);
    // Review r9 (S2): the claim, its queued inputs and its hold are the current session's state, found again after every call
    // to the arbiter and to the input (I3).
    const uint64 Serial = GrantsForNew();
    const FSCGrantReleaser Release = Arbiter.Releaser();
    const bool bCached = Arbiter.Holds(Key);
    bool bLost = false;
    if (const FLiftGrant* Held = LiftGrantIn(LiftIndex, Serial); Held && Held->bHeld && !Held->bPending && bCached)
    {
        // Review r10 #15 (§5): the registrar's word now (holder, fence, expiry), never the cached hold alone. Lost: the hold
        // is claimed again (below); unknown: the input is refused.
        const ELiftAuthority Now = LiftAuthority(LiftIndex, Held->Fence);
        if (Now == ELiftAuthority::Unknown)
        {
            UE_LOGF(LogSCLiftLinks, Display, "LIFT_INPUT_REFUSED lift=%d via=%ls: grant state unavailable", LiftIndex, What);
            return false;
        }
        if (Now == ELiftAuthority::Holds)
        {
            const bool bApplied = Apply();
            if (const FLiftGrant* Still = LiftGrantIn(LiftIndex, Serial); Still && Still->bHeld)
            {
                WriteLiftCall(LiftIndex, CallStop); // strict: the call goes to the registrar (legacy: nothing)
                PublishHeldLifts();
            }
            return bApplied;
        }
        bLost = true;
    }
    FArbiterSession* State = Grants(Serial);
    if (!State) return false; // the session ended under the calls above
    FLiftGrant& Grant = State->LiftGrants.FindOrAdd(LiftIndex); // not used after the claim below is made
    if (bLost) Grant.bHeld = false;
    const TSharedRef<TOptional<bool>> Applied = MakeShared<TOptional<bool>>();
    Grant.Inputs.Add([Apply = MoveTemp(Apply), Applied] {
        const bool bApplied = Apply();
        *Applied = bApplied;
        return bApplied;
    });
    Grant.InputStops.Add(CallStop);
    if (Grant.bPending) return true;
    Grant.bPending = true;
    Grant.ClaimId = ++NextLiftClaim; // review r8 #8: its completion and loss act only on this claim
    const uint64 ClaimId = Grant.ClaimId;
    UE_LOGF(LogSCLiftLinks, Display, "LIFT_CLAIM lift=%d id=%016llx via=%ls claim=%llu", LiftIndex, (unsigned long long)Key.Id, What, (unsigned long long)ClaimId);
    Grant.Release = Release; // kept with the grant: the vehicle's teardown releases or abandons through it
    Arbiter.Claim(Key,
        [Weak = TWeakObjectPtr<ASCVehicle>(this), LiftIndex, Key, Release, ClaimId, Serial](const FSCGrantOutcome& O) {
            ASCVehicle* Self = Weak.Get();
            FLiftGrant* G = Self ? Self->LiftGrantIn(LiftIndex, Serial) : nullptr;
            if (!G || !G->bPending || G->ClaimId != ClaimId)
            {
                if (O.bGranted && Release) Release(Key, {}); // the vehicle went, or its control ended, while the claim was in flight
                return;
            }
            G->bPending = false;
            TArray<TFunction<bool()>> Inputs = MoveTemp(G->Inputs);
            const TArray<int32> Stops = MoveTemp(G->InputStops);
            UE_LOGF(LogSCLiftLinks, Display, "LIFT_GRANT lift=%d id=%016llx granted=%d superseded=%d holder=%llu inputs=%d", LiftIndex,
                   (unsigned long long)Key.Id, O.bGranted, O.bSuperseded, (unsigned long long)O.Holder, Inputs.Num());
            if (!O.IsDecided() || !O.bGranted)
            {
                // Another actor operates the lift, or nobody decided: these inputs are dropped, and the lift follows the
                // registrar's state.
                Self->EndLiftControl(LiftIndex, !O.IsDecided() ? TEXT("unknown") : O.bSuperseded ? TEXT("superseded") : TEXT("denied"));
                return;
            }
            G->bHeld = true;
            G->Fence = O.Epoch;
            // Review r9 #8 (I2, I5): each queued input runs only while this claim still holds the lift in this session: an input
            // is outside code (its delegates), so the claim is checked again before each input and before its call is written.
            for (int32 I = 0; I < Inputs.Num(); ++I)
            {
                const FLiftGrant* Now = Self->LiftGrantIn(LiftIndex, Serial);
                // Review r10 #15: a delayed input runs only while the registrar still says this claim holds the lift.
                if (!Now || Now->ClaimId != ClaimId || !Now->bHeld || Self->LiftAuthority(LiftIndex, O.Epoch) != ELiftAuthority::Holds)
                {
                    UE_LOGF(LogSCLiftLinks, Display, "LIFT_GRANT lift=%d claim=%llu ended before input %d of %d: the rest dropped", LiftIndex,
                           (unsigned long long)ClaimId, I, Inputs.Num());
                    break;
                }
                Inputs[I]();
                Now = Self->LiftGrantIn(LiftIndex, Serial);
                if (!Now || Now->ClaimId != ClaimId || !Now->bHeld) continue; // its call is not written (the loop ends next)
                if (Stops.IsValidIndex(I)) Self->WriteLiftCall(LiftIndex, Stops[I]); // strict: each queued input's call
            }
            if (Self->LiftGrantIn(LiftIndex, Serial)) Self->PublishHeldLifts(); // the first publish under this grant
            Self->UpdateTickEnabled();
        },
        [Weak = TWeakObjectPtr<ASCVehicle>(this), LiftIndex, ClaimId, Serial] {
            ASCVehicle* Self = Weak.Get();
            const FLiftGrant* G = Self ? Self->LiftGrantIn(LiftIndex, Serial) : nullptr;
            if (G && G->ClaimId == ClaimId) Self->EndLiftControl(LiftIndex, TEXT("lost")); // review r8 #8: only its own claim
        });
    // Review r10 #8 (I4): a claim refused inside the call (the admission gate) ended this control already: the input was
    // discarded, and the caller is told.
    const FLiftGrant* After = LiftGrantIn(LiftIndex, Serial);
    return Applied->Get(After && After->ClaimId == ClaimId && After->bPending);
}

bool ASCVehicle::LiftRequestInput(int32 LiftIndex, FName CarriageSlot, const TCHAR* What)
{
    if (!Lifts.IsValidIndex(LiftIndex)) return false;
    const TSharedPtr<FSCLift> Shared = Lifts[LiftIndex];
    // The stop the slot names is the call (review r4 #11: CallOf, as the press path takes it).
    return LiftInput(LiftIndex, [Shared, CarriageSlot, What] { return Shared->ReceiveCarriage(CarriageSlot, What, TEXT("request")); }, What,
                     FSCInteractionNetwork::CallOf(CarriageSlot));
}

bool ASCVehicle::LiftDoorsInput(int32 LiftIndex, bool bOpen, const TCHAR* What)
{
    if (!Lifts.IsValidIndex(LiftIndex)) return false;
    const TSharedPtr<FSCLift> Shared = Lifts[LiftIndex];
    return LiftInput(LiftIndex, [Shared, bOpen] { return bOpen ? Shared->OpenDoors() : Shared->CloseDoors(); }, What);
}

FSCLiftIntent ASCVehicle::LiftIntent(int32 LiftIndex) const
{
    FSCLiftIntent I;
    if (!Lifts.IsValidIndex(LiftIndex)) return I;
    const FSCLift& L = *Lifts[LiftIndex];
    I.At = L.CurrentStop;
    I.Target = L.TargetStop;
    I.bDoorsOpen = L.State == ESCLiftState::Opening || L.State == ESCLiftState::Open;
    for (const FSCLiftRequest& R : L.Queue)
        if (R.Stop != L.TargetStop && !I.Queue.Contains(R.Stop))
        {
            if (I.Queue.Num() == SCGrants::LiftQueueMax)
            {
                UE_LOGF(LogSCLiftLinks, Warning, "LIFT_PUBLISH lift=%d queue of %d stops: the first %d are published", LiftIndex, L.Queue.Num(),
                       SCGrants::LiftQueueMax);
                break;
            }
            I.Queue.Add(R.Stop);
        }
    return I;
}

void ASCVehicle::WriteLiftCall(int32 LiftIndex, int32 CallStop)
{
    // Only an input that asks for a stop is a call (review r4 #11): a door-only input (the doors' open or close) writes
    // nothing and renews nothing, so an idle holder's lease still runs out TTL_TICKS after its last call.
    if (CallStop == INDEX_NONE) return;
    ISCArbiter& Arbiter = SCGrants::For(*this, ESCGrantKind::Lift);
    if (!SCGrants::IsBundleWorld(this) || !Arbiter.IsShared()) return; // legacy holders publish the runtime's state instead
    const FSCGrantKey Key = SCGrants::LiftKey(*this, LiftIndex);
    if (!Arbiter.Holds(Key)) return;
    FLiftGrant* G = LiftGrantIn(LiftIndex, 0); // found after the calls above, not used after the next one (I3)
    if (!G || !G->bHeld) return;
    // The value: the call (its stop as the target, a revision per call), from the input alone; written under the held
    // fence (UC_USE) and renewing the lease, so an idle holder's lease runs out TTL_TICKS after its last call.
    FSCLiftIntent Call;
    Call.Target = CallStop;
    Call.Revision = ++G->Calls;
    Arbiter.UseValue(Key, FSCGrantValue::Decided(SCGrants::LiftValue(Call), TEXT("ship_lift_call")));
    Arbiter.RenewNow(Key);
    ++LiftCalls;
    UE_LOGF(LogSCLiftLinks, Display, "LIFT_CALL lift=%d id=%016llx stop=%d call=%u", LiftIndex, (unsigned long long)Key.Id, CallStop, Call.Revision);
}

void ASCVehicle::PublishHeldLifts()
{
    const FArbiterSession* State = Grants();
    if (!State || State->LiftGrants.IsEmpty()) return;
    const uint64 Serial = State->Serial;
    TArray<int32> Operated;
    State->LiftGrants.GetKeys(Operated);
    // WP-F9 §5: the runtime's stop and queue are published only by legacy holders; a strict lift's value is its holder's
    // calls (and in PR 1 every lift of a bundle world is local: the immediate arbiter publishes nothing).
    ISCArbiter& Arbiter = SCGrants::For(*this, ESCGrantKind::Lift);
    if (SCGrants::IsBundleWorld(this) && Arbiter.IsShared()) return;
    for (const int32 Index : Operated)
    {
        if (!Lifts.IsValidIndex(Index)) continue;
        const FSCGrantKey Key = SCGrants::LiftKey(*this, Index);
        if (!Arbiter.Holds(Key)) continue; // lost: EndLiftControl follows from the arbiter's OnLost
        FSCLiftIntent I = LiftIntent(Index);
        FLiftGrant* G = LiftGrantIn(Index, Serial); // found after the calls above, not used after the write (I3)
        if (!G || !G->bHeld || G->bPending || (G->bPublished && I.SameState(G->Published))) continue;
        // Every transition the holder makes (a stop queued, a leg chosen, an arrival) is published under the lift's fence.
        I.Revision = G->Published.Revision + 1;
        G->Published = I;
        G->bPublished = true;
        ++LiftPublishes;
        Arbiter.Use(Key, SCGrants::LiftValue(I));
        FString Queued;
        for (int32 Stop : I.Queue) Queued += FString::Printf(TEXT("%s%d"), Queued.IsEmpty() ? TEXT("") : TEXT(","), Stop);
        UE_LOGF(LogSCLiftLinks, Display, "LIFT_PUBLISH lift=%d at=%d target=%d queue=[%ls] revision=%u", Index, I.At, I.Target, *Queued, I.Revision);
    }
}

void ASCVehicle::EndLiftControl(int32 LiftIndex, const TCHAR* Why)
{
    FArbiterSession* State = Grants();
    const FLiftGrant* G = State ? State->LiftGrants.Find(LiftIndex) : nullptr;
    const bool bMoving = Lifts.IsValidIndex(LiftIndex) && Lifts[LiftIndex]->State == ESCLiftState::Moving;
    LiftLossesWhileMoving += G && G->bHeld && bMoving;
    // From here the lift only presents the registrar's state: a leg still moving finishes locally, and its arrival and
    // gateway doors change nothing shared (OperatesLift).
    UE_LOGF(LogSCLiftLinks, Display, "LIFT_CONTROL_ENDED lift=%d why=%ls held=%d moving=%d inputs_dropped=%d", LiftIndex, Why, G && G->bHeld,
           bMoving, G ? G->Inputs.Num() : 0);
    if (State)
    {
        State->LiftGrants.Remove(LiftIndex);
        // The registrar's state is applied as a fresh revision at the next watch (ReconcileLift): stops this instance queued
        // under no grant are cancelled, the authoritative ones requested.
        State->LiftFollows.Add(LiftIndex, FLiftFollow());
    }
    DropLiftDoorWrites(LiftIndex); // its consequences not yet sent go too (their waiters are outside code: last)
    UpdateTickEnabled();
}

void ASCVehicle::CancelSettledLiftStops(int32 LiftIndex, uint64 Serial)
{
    if (!Lifts.IsValidIndex(LiftIndex)) return;
    const TSharedPtr<FSCLift> Lift = Lifts[LiftIndex];
    TArray<int32, TInlineAllocator<8>> Stops;
    for (const FSCLiftRequest& R : Lift->Queue) Stops.AddUnique(R.Stop);
    for (const int32 Stop : Stops)
    {
        // Asked before each: the listeners are outside code. Taken in the next session by now, the lift has that one's stops.
        const FArbiterSession* State = Grants(Serial);
        const FLiftGrant* G = State ? State->LiftGrants.Find(LiftIndex) : nullptr;
        if (!State || (G && G->bHeld) || State->LiftFollows.Contains(LiftIndex)) return;
        Lift->CancelStop(Stop);
    }
    UE_LOGF(LogSCLiftLinks, Display, "LIFT_SESSION_ENDED lift=%d stops_cancelled=%d", LiftIndex, Stops.Num());
}

bool ASCVehicle::ReconcileLift(int32 LiftIndex, const FSCGrantView& View)
{
    // This instance's own control (held, or a claim in flight) is the authority here: nothing to follow and nothing
    // acknowledged; the state is reconciled once that control ends.
    if (!Lifts.IsValidIndex(LiftIndex) || LiftGrantOf(LiftIndex)) return false;
    FSCLiftIntent Auth;
    if (!SCGrants::DecodeLift(View.Value, Auth)) return false;
    FSCLift& L = *Lifts[LiftIndex];
    // Review r9 #2 (I3): the follow entry is a copy while the lift's requests run (each notifies OnRequested, outside code that
    // may end this session's state), written back by its index in the same struct afterwards.
    const uint64 Serial = GrantsForNew();
    FArbiterSession* State = Grants(Serial);
    if (!State) return false;
    FLiftFollow F = State->LiftFollows.FindOrAdd(LiftIndex); // there before the first request: the session's end finds its stops
    auto Store = [this, LiftIndex, Serial, &F] {
        if (FArbiterSession* S = Grants(Serial)) S->LiftFollows.Add(LiftIndex, F);
    };
    const bool bNew = F.Epoch != View.Epoch || F.Value != View.Value;
    bool bApplied = false, bRequested = false;
    if (bNew || !F.bApplied)
    {
        TArray<int32, TInlineAllocator<8>> Want;
        if (Auth.Target != INDEX_NONE) Want.Add(Auth.Target);
        for (int32 Stop : Auth.Queue) Want.AddUnique(Stop);
        // Local requests the authority does not hold (made under no grant, or a superseded holder's) are cancelled.
        TArray<int32, TInlineAllocator<8>> Local;
        for (const FSCLiftRequest& R : L.Queue) Local.AddUnique(R.Stop);
        for (int32 Stop : Local)
            if (!Want.Contains(Stop)) L.CancelStop(Stop);
        bool bAll = true;
        for (int32 Stop : Want)
        {
            if (L.TargetStop == Stop || L.Queue.ContainsByPredicate([&](const FSCLiftRequest& R) { return R.Stop == Stop; })) continue;
            if (!Grants(Serial)) return false; // ended by a listener: these stops are not the next session's
            const bool bOk = L.RequestStop(Stop, TEXT("remote"), NAME_None);
            bAll &= bOk;
            bRequested |= bOk;
        }
        F.Epoch = View.Epoch;
        F.Value = View.Value;
        F.bApplied = bAll;
        Store();
        bApplied = bAll && bRequested;
        UE_LOGF(LogSCLiftLinks, Display, "LIFT_REMOTE lift=%d holder=%llu epoch=%llu revision=%u at=%d target=%d queued=%d doors_open=%d final=%d applied=%d requested=%d",
               LiftIndex, (unsigned long long)View.Holder, (unsigned long long)View.Epoch, Auth.Revision, Auth.At, Auth.Target, Auth.Queue.Num(),
               Auth.bDoorsOpen, Auth.Final(), bAll, bRequested);
    }
    if (!Grants(Serial)) return false;
    // State-driven, at every watch (not only for a new revision): a follower at rest at the published stop presents the
    // published door state (a stationary close it received while still travelling, or doors its own arrival opened).
    if (Auth.Target == INDEX_NONE && Auth.Queue.IsEmpty() && L.CurrentStop == Auth.At && L.TargetStop == INDEX_NONE && L.Queue.IsEmpty() &&
        L.State != ESCLiftState::Moving && L.State != ESCLiftState::WaitingForGateway)
    {
        const bool bOpenNow = L.State == ESCLiftState::Opening || L.State == ESCLiftState::Open;
        if (bOpenNow != Auth.bDoorsOpen && (Auth.bDoorsOpen ? L.OpenDoors() : L.CloseDoors()))
        {
            bRequested = true;
            ++LiftDoorFollows;
            UE_LOGF(LogSCLiftLinks, Display, "LIFT_DOORS_FOLLOW lift=%d stop=%d open=%d", LiftIndex, L.CurrentStop, Auth.bDoorsOpen);
        }
    }
    // A follower idle away from the authoritative final stop (its leg was blocked and cancelled, it missed a revision, or
    // the holder went mid-trip) goes there again, at most every two seconds.
    const int32 Final = Auth.Final();
    const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
    if (F.bApplied && Grants(Serial) && L.IsIdle() && L.Stops.IsValidIndex(Final) && L.CurrentStop != Final && Now >= F.RecoverAt)
    {
        F.RecoverAt = Now + 2.0;
        Store();
        const bool bOk = L.RequestStop(Final, TEXT("recover"), NAME_None);
        bRequested |= bOk;
        ++LiftRecoveries;
        UE_LOGF(LogSCLiftLinks, Display, "LIFT_RECOVER lift=%d at=%d final=%d requested=%d", LiftIndex, L.CurrentStop, Final, bOk);
    }
    if (bRequested) UpdateTickEnabled();
    return bApplied;
}

bool ASCVehicle::OperatesLift(int32 LiftIndex) const
{
    if (!SCGrants::For(*this, ESCGrantKind::Lift).IsShared()) return true;
    const FLiftGrant* G = LiftGrantOf(LiftIndex);
    // Held under its fence, read from the registrar now (a cached hold can outlive an expired lease).
    return G && G->bHeld && !G->bPending && LiftAuthorityNow(LiftIndex, G->Fence);
}

bool ASCVehicle::IsLiftSettled(int32 LiftIndex) const
{
    return Lifts.IsValidIndex(LiftIndex) && Lifts[LiftIndex]->IsIdle() && !LiftGrantOf(LiftIndex) &&
           !SCGrants::For(*this, ESCGrantKind::Lift).IsPending(SCGrants::LiftKey(*this, LiftIndex));
}

void ASCVehicle::ReleaseLiftsOnTeardown()
{
    // The vehicle goes (stored, unloaded): a lift it holds goes back, a claim in flight is abandoned, through the handle
    // kept with each grant. Nothing is left renewing a lift whose actor is gone. The grants are taken out first (a release
    // through the immediate arbiter answers inside the call).
    FArbiterSession* State = Grants();
    if (!State) return;
    TMap<int32, FLiftGrant> Taken = MoveTemp(State->LiftGrants);
    State->LiftGrants.Reset();
    State->LiftFollows.Reset();
    for (auto& [Index, G] : Taken)
        if (G.Release)
        {
            UE_LOGF(LogSCLiftLinks, Display, "LIFT_TEARDOWN lift=%d held=%d pending=%d", Index, G.bHeld, G.bPending);
            G.Release(SCGrants::LiftKey(*this, Index), {});
        }
}

void ASCVehicle::ReleaseIdleLifts()
{
    const FArbiterSession* State = Grants();
    if (!State || State->LiftGrants.IsEmpty()) return;
    const uint64 Serial = State->Serial;
    TArray<int32> Operated;
    State->LiftGrants.GetKeys(Operated);
    PublishHeldLifts(); // the final state (idle at its stop) goes out before the lift does
    ISCArbiter& Arbiter = SCGrants::For(*this, ESCGrantKind::Lift);
    // WP-F9 §5: release on idle is legacy only; a strict holder releases on input or expiry.
    if (SCGrants::IsBundleWorld(this) && Arbiter.IsShared()) return;
    for (const int32 Index : Operated)
    {
        FArbiterSession* S = Grants(Serial); // found again for each lift, and taken out before the arbiter is called (I3)
        const FLiftGrant* G = S ? S->LiftGrants.Find(Index) : nullptr;
        if (!G || G->bPending || !Lifts.IsValidIndex(Index) || !Lifts[Index]->IsIdle()) continue;
        S->LiftGrants.Remove(Index);
        S->LiftFollows.Remove(Index);
        const FSCGrantKey Key = SCGrants::LiftKey(*this, Index);
        if (Arbiter.Holds(Key)) Arbiter.Release(Key);
    }
}

int32 ASCVehicle::SendInteractionIn(int32 Interior, const FString& SourceEntityId, FName Interaction)
{
    return SendInteractionIn(Interior, SourceEntityId, Interaction, {});
}

bool ASCVehicle::ResolveLinkedDoorToggle(int32 Door, bool bFenced, bool& bOpen, TOptional<FDoorSnapshot>& Snapshot) const
{
    if (IsStrictDoor(Door))
    {
        FDoorSnapshot Current;
        if (ReadDoorSnapshot(Door, SCGrants::DoorKey(*this, Door), Current))
        {
            Snapshot = Current;
            bOpen = !Current.Bits.bOpen;
            return true;
        }
        if (bFenced) return false;
    }
    bOpen = !IsDoorOpen(Door);
    return true;
}

int32 ASCVehicle::SendInteractionIn(int32 Interior, const FString& SourceEntityId, FName Interaction, const TOptional<FVector>& PlayerUse)
{
    // WP-N5b: a press that reaches a lift (its carriage or a stop) acts under that lift's grant: replayed once granted. A
    // lift's own consequences (EmittingLift) are not presses: they are delivered as they are.
    // Review r5 #2: a press on a ship whose placement is not registered yet, or is being torn down, is refused whole: with
    // no handle its links would otherwise reach the lift and its doors through the immediate arbiter.
    if (SendDepth == 0 && !bLiftGrantedSend && EmittingLift == INDEX_NONE && SCGrants::RefusesNew(*this))
    {
        UE_LOGF(LogSCLiftLinks, Display, "LIFT_PRESS_REFUSED source=%ls interaction=\"%ls\": the ship's placement is not registered yet or is being torn down",
               *SourceEntityId, *Interaction.ToString());
        return 0;
    }
    const int32 Depth = SendDepth;
    bool bTooDeep;
    const auto Deliveries = Interactions.Route(Interior, SourceEntityId, Interaction, Depth, &bTooDeep);
    if (bTooDeep)
        UE_LOGF(LogSCLiftLinks, Warning, "LINK_SEND source=%ls interaction=\"%ls\" depth=%d: link chain too deep (a cycle), not followed",
               *SourceEntityId, *Interaction.ToString(), Depth);
    if (Depth > FSCInteractionNetwork::MaxRouteDepth) return 0;
    if (SendDepth == 0 && !bLiftGrantedSend && EmittingLift == INDEX_NONE && SCGrants::For(*this, ESCGrantKind::Lift).IsShared())
    {
        int32 Reached = INDEX_NONE, CallStop = INDEX_NONE;
        for (const FSCInteractionNetwork::FDelivery& D : Deliveries)
        {
            const FSCInteractionNetwork::FEndpoint* Target = Interactions.Find(Interior, D.Target);
            // The call the press makes (review r4 #11: CallOf, the one mapping): a carriage's stop slot, or a node's ascent or
            // descent request; a door order or a cancel calls nothing.
            if (Target && Lifts.IsValidIndex(Target->Lift))
            {
                Reached = Target->Lift;
                if (const int32 Stop = FSCInteractionNetwork::CallOf(D.TargetSlot); Stop != INDEX_NONE) CallStop = Stop;
            }
            else if (Target && Lifts.IsValidIndex(Target->LiftOfNode))
            {
                Reached = Target->LiftOfNode;
                if (const int32 Stop = FSCInteractionNetwork::CallOf(D.TargetSlot, Target->Stop); Stop != INDEX_NONE) CallStop = Stop;
            }
        }
        if (Reached != INDEX_NONE)
        {
            const TSharedRef<int32> Handled = MakeShared<int32>(0);
            const bool bAccepted = LiftInput(Reached, [Weak = TWeakObjectPtr<ASCVehicle>(this), Interior, SourceEntityId, Interaction, PlayerUse, Handled] {
                ASCVehicle* Self = Weak.Get();
                if (!Self) return false;
                TGuardValue<bool> Granted(Self->bLiftGrantedSend, true);
                *Handled = Self->SendInteractionIn(Interior, SourceEntityId, Interaction, PlayerUse);
                return *Handled > 0;
            }, TEXT("press"), CallStop);
            return bAccepted ? FMath::Max(1, *Handled) : 0; // a pending claim accepts one press
        }
    }
    // WP-A1: a top-level send is a press of the source entity: its class's Activate trigger effects play (the game's
    // EntityEffectSystem fires that tag on an interaction; nested deliveries are the lift's own, not presses).
    if (SendDepth == 0)
        if (USCAudioSubsystem* Audio = USCAudioSubsystem::Get(this)) Audio->FireEntityTag(this, Interior, SourceEntityId, TEXT("Activate"));
    int32 Handled = 0;
    int32 LastHandledBranch = INDEX_NONE;
    const uint64 Session = ArbiterGeneration();
    for (const FSCInteractionNetwork::FDelivery& D : Deliveries)
    {
        if (ArbiterGeneration() != Session) break; // ended by a delivery's listener: the rest of the press is not the next session's
        TGuardValue<int32> Delivering(SendDepth, D.Depth + 1);
        const FSCInteractionNetwork::FEndpoint* Target = Interactions.Find(Interior, D.Target);
        bool bHandled = false;
        const TCHAR* Kind = TEXT("unknown");
        if (Target && Lifts.IsValidIndex(Target->Lift))
        {
            Kind = TEXT("carriage");
            bHandled = Lifts[Target->Lift]->ReceiveCarriage(D.TargetSlot, D.Source, D.SourceSlot);
        }
        else if (Target && Lifts.IsValidIndex(Target->LiftOfNode))
        {
            Kind = TEXT("stop");
            bHandled = Lifts[Target->LiftOfNode]->ReceiveNode(Target->Stop, D.TargetSlot, D.Source, D.SourceSlot);
        }
        else if (Target && Target->DoorRig.IsValid())
        {
            Kind = TEXT("door");
            LiftDoorEmissions += EmittingLift != INDEX_NONE;
            bool bOpen = false, bToggle = false;
            if (FSCInteractionNetwork::DoorVerb(D.TargetSlot, bOpen, bToggle))
            {
                USCRigComponent* Rig = Target->DoorRig.Get();
                // WP-N5b: a door the press reaches moves under its own fence, unless the lift drives it (the lift's grant).
                const int32 DoorIndex = DoorForRig(Rig);
                ISCArbiter& DoorArbiter = SCGrants::For(*this, ESCGrantKind::Door);
                const bool bStrict = SCGrants::IsBundleWorld(this) && DoorArbiter.IsShared();
                // Shared: resolved against the registrar, a no-op included (FencedDoorPlay), not this presentation. A lift's own
                // consequence (its arrival closing the hatch) is that only where this instance operates the lift; elsewhere it
                // is presentation (the holder's write reaches this instance through the watch). WP-F9 §5: in a strict world a
                // lift's emitted interactions are presentation only, everywhere.
                const bool bPresentOnly = EmittingLift != INDEX_NONE && (bStrict || !OperatesLift(EmittingLift));
                const bool bFenced = !bPresentOnly && !IsLiftDriven(Rig) && DoorIndex != INDEX_NONE && DoorArbiter.IsShared();
                // WP-F9 §5 (toggles), review r2 finding 4: strict, a toggle is decided from one registrar snapshot (two
                // clients pressing on the same value submit the same target); a written one is also fenced on it (a write
                // since fails its fence) and refused when the snapshot is unavailable, never decided from the rendered rig.
                // A toggle that only presents (a lift's emitted interaction, a lift-driven rig) decides from the snapshot
                // too, and from the rig only when there is none (it writes nothing).
                TOptional<FDoorSnapshot> Snapshot;
                const bool bRefused = bToggle && !ResolveLinkedDoorToggle(DoorIndex, bFenced, bOpen, Snapshot);
                const TOptional<uint64> Fence = bFenced && Snapshot.IsSet() ? TOptional<uint64>(Snapshot->Epoch) : TOptional<uint64>();
                if (bRefused) UE_LOGF(LogSCLiftLinks, Display, "LINK_DOOR_REFUSED door=%d: the registrar's state is unavailable", DoorIndex);
                // WP-I1: a press through a hull item port is the hull door's own order (its checks, and its grant when shared).
                const bool bPortOrder = PlayerUse.IsSet() && D.Target.StartsWith(PortEndpointPrefix);
                // Either way the write keeps the fence of the snapshot that decided it.
                bHandled = bRefused ? false
                    : bPortOrder ? RequestDoorGrant(DoorIndex, bOpen ? ESCShipDoorAction::Open : ESCShipDoorAction::Close, ShipLinkPlayer(), PlayerUse, {}, true, Fence).IsEmpty()
                    : bFenced    ? FencedDoorPlay(DoorIndex, bOpen, NAME_None, false, Target->DoorSpeed, {}, Fence)
                                 : (IsDoorStateKnown(DoorIndex) && IsDoorOpen(DoorIndex) == bOpen) || PlayDoorRig(Rig, bOpen, Target->DoorSpeed);
            }
        }
        UE_LOGF(LogSCLiftLinks, Display, "LINK_DELIVER source=%ls slot=\"%ls\" target=%ls (%ls) target_slot=\"%ls\" kind=%ls handled=%d depth=%d",
               *D.Source, *D.SourceSlot.ToString(), *D.Target, Target ? *Target->Name : TEXT("-"), *D.TargetSlot.ToString(), Kind, bHandled, D.Depth);
        if (bHandled && D.Branch != LastHandledBranch)
        {
            ++Handled;
            LastHandledBranch = D.Branch;
        }
    }
    if (Depth == 0)
        UE_LOGF(LogSCLiftLinks, Display, "LINK_SEND source=%ls interaction=\"%ls\" deliveries=%d handled=%d", *SourceEntityId,
               *Interaction.ToString(), Deliveries.Num(), Handled);
    UpdateTickEnabled();
    return Handled;
}
bool ASCVehicle::PlayDoorRig(USCRigComponent* Rig, bool bOpen, float Speed)
{
    const int32 Door = DoorForRig(Rig);
    if (Door == INDEX_NONE) return false;
    // The door's own fragments from its current pose (ASCVehicle::PlayDoor); Speed <= 0 is the door's DoorAnimationSpeed.
    const bool bPlayed = PlayDoor(Door, bOpen, Speed);
    UpdateTickEnabled();
    return bPlayed;
}
bool ASCVehicle::IsRigOpen(const USCRigComponent* Rig) const
{
    const int32 Door = DoorForRig(Rig);
    return Door != INDEX_NONE && IsDoorOpen(Door);
}
bool ASCVehicle::IsRigPlaying(const USCRigComponent* Rig) const
{
    return Rig && Playback.ContainsByPredicate([&](const FSCClipPlayback& P) { return !P.bPaused && P.TargetRig.Get() == Rig; });
}
const ASCVehicle::FLiftPanel* ASCVehicle::FindLiftPanel(FVector Eye, FVector Direction, float Reach, const AActor* Ignore) const
{
    if (LiftPanels.IsEmpty() || !GetWorld()) return nullptr;
    const FVector End = Eye + Direction.GetSafeNormal() * Reach;
    FHitResult Hit;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCLiftPanel), true, Ignore);
    double Nearest = Reach;
    if (GetWorld()->LineTraceSingleByChannel(Hit, Eye, End, ECC_Visibility, Params))
    {
        if (Hit.GetActor() == this)
            for (const USceneComponent* C = Hit.GetComponent(); C; C = C->GetAttachParent())
                if (const FLiftPanel* Panel = LiftPanels.Find(const_cast<USceneComponent*>(C))) return Panel;
        Nearest = Hit.Distance;
    }
    // A panel part without collision (the C2's call and floor buttons have none) is found by the ray against the part's own
    // bounds, when nothing that collides is in front of it.
    const FLiftPanel* Best = nullptr;
    for (const auto& [Anchor, Panel] : LiftPanels)
    {
        const USceneComponent* A = Anchor.Get();
        if (!A) continue;
        TArray<USceneComponent*> Parts;
        A->GetChildrenComponents(true, Parts);
        for (const USceneComponent* Part : Parts)
        {
            const auto* Primitive = Cast<UPrimitiveComponent>(Part);
            if (!Primitive || !Primitive->IsRegistered() || !Primitive->IsVisible() || Primitive->bHiddenInGame) continue;
            const FTransform& World = Primitive->GetComponentTransform();
            const FBox Local = Primitive->CalcBounds(FTransform::Identity).GetBox();
            FVector HitPoint, HitNormal;
            float Time = 0;
            if (Local.IsValid && FMath::LineExtentBoxIntersection(Local, World.InverseTransformPosition(Eye), World.InverseTransformPosition(End),
                                                                  FVector::ZeroVector, HitPoint, HitNormal, Time) &&
                Time * Reach < Nearest)
            {
                Nearest = Time * Reach;
                Best = &Panel;
            }
        }
    }
    return Best;
}
int32 ASCVehicle::RedeliverDoorLinks(int32 Interior, const FString& SourceEntityId, FName Interaction, int32 LiftIndex)
{
    // WP-N5b: the operating instance reopens a gateway under the door's fence; one that only presents the lift opens it
    // locally (the operator's write reaches it through the watch).
    // WP-F9 §5 (lift consequences): in a strict world a blocked leg's redelivery is presentation only, never a write.
    const bool bShared = SCGrants::For(*this, ESCGrantKind::Door).IsShared() && !SCGrants::IsBundleWorld(this);
    const bool bOperator = LiftIndex == INDEX_NONE || OperatesLift(LiftIndex);
    // Only the door deliveries of the source's interaction, and only the opening verbs: the stop request itself stays queued.
    int32 Started = 0;
    for (const FSCInteractionNetwork::FDelivery& D : Interactions.Route(Interior, SourceEntityId, Interaction))
    {
        const FSCInteractionNetwork::FEndpoint* Target = Interactions.Find(Interior, D.Target);
        bool bOpen = false, bToggle = false;
        if (!Target || !Target->DoorRig.IsValid() || !FSCInteractionNetwork::DoorVerb(D.TargetSlot, bOpen, bToggle) || !bOpen) continue;
        USCRigComponent* Rig = Target->DoorRig.Get();
        const int32 DoorIndex = DoorForRig(Rig);
        if ((IsDoorStateKnown(DoorIndex) && IsDoorOpen(DoorIndex)) || IsDoorPlaying(DoorIndex, /*bOnceOnly=*/true)) continue;
        ++LiftDoorRedeliveries;
        const bool bFenced = bShared && bOperator && DoorIndex != INDEX_NONE && !IsLiftDriven(Rig);
        TGuardValue<int32> Emitting(EmittingLift, LiftIndex); // the lift's own consequence (dropped with its control)
        if (bFenced ? FencedDoorPlay(DoorIndex, true, NAME_None, false, Target->DoorSpeed) : PlayDoorRig(Rig, true, Target->DoorSpeed))
        {
            ++Started;
            UE_LOGF(LogSCLiftLinks, Display, "LINK_REDELIVER source=%ls slot=\"%ls\" target=%ls (%ls) target_slot=\"%ls\"", *SourceEntityId,
                   *Interaction.ToString(), *D.Target, *Target->Name, *D.TargetSlot.ToString());
        }
    }
    return Started;
}
FString ASCVehicle::LiftOfferRefusal(int32 Interior, const FString& EntityId, FName Interaction, const TOptional<FVector>& PlayerUse)
{
    const TArray<FSCInteractionNetwork::FDelivery> Deliveries = Interactions.Route(Interior, EntityId, Interaction);
    TSet<int32> Opens;
    for (const FSCInteractionNetwork::FDelivery& D : Deliveries)
    {
        const auto* Target = Interactions.Find(Interior, D.Target);
        bool bOpen, bToggle;
        if (!Target || !Target->DoorRig.IsValid() || !FSCInteractionNetwork::DoorVerb(D.TargetSlot, bOpen, bToggle)) continue;
        const USCRigComponent* Rig = Target->DoorRig.Get();
        const int32 Door = DoorForRig(Rig);
        TOptional<FDoorSnapshot> Snapshot;
        if (bToggle && !ResolveLinkedDoorToggle(Door, !IsLiftDriven(Rig), bOpen, Snapshot)) return TEXT("Grant service unavailable");
        if (PlayerUse.IsSet() && D.Target.StartsWith(PortEndpointPrefix))
        {
            bool bLocked;
            if (Snapshot.IsSet()) bLocked = Snapshot->Bits.bLocked;
            else if (!RegistrarDoorLock(Door, bLocked)) return TEXT("Grant service unavailable");
            const auto Action = bOpen ? ESCShipDoorAction::Open : ESCShipDoorAction::Close;
            if (FString Why = DoorOrderRefusalAt(Door, Action, ShipLinkPlayer(), PlayerUse, bLocked); !Why.IsEmpty()) return Why;
        }
        if (Door != INDEX_NONE && bOpen) Opens.Add(OrderedDoor(Door));
    }
    for (const FSCInteractionNetwork::FDelivery& D : Deliveries)
    {
        const auto* T = Interactions.Find(Interior, D.Target);
        if (!T) continue;
        const bool bCarriage = Lifts.IsValidIndex(T->Lift);
        const int32 Index = bCarriage ? T->Lift : T->LiftOfNode;
        const int32 Stop = FSCInteractionNetwork::CallOf(D.TargetSlot, bCarriage ? INDEX_NONE : T->Stop);
        if (!Lifts.IsValidIndex(Index) || Stop == INDEX_NONE) continue;
        const FSCLift& Lift = *Lifts[Index];
        const int32 At = Lift.State == ESCLiftState::Moving ? Lift.TargetStop : Lift.CurrentStop;
        FString By;
        int32 Door = INDEX_NONE;
        if (Stop != At && SweepLiftLeg(Index, At, Stop, By, &Door, &Opens) == FSCLiftHost::ELeg::Blocked && Doors.IsValidIndex(Door))
            return ShipDoorLabel(Door) + (IsDoorPlaying(Door, /*bOnceOnly=*/true) ? TEXT(" is closing") : TEXT(" is closed"));
    }
    return {};
}

FSCLiftHost::ELeg ASCVehicle::SweepLiftLeg(int32 LiftIndex, int32 From, int32 To, FString& OutBy, int32* OutDoor,
                                          const TSet<int32>* DoorsOpenedByPress)
{
    OutBy.Reset();
    if (OutDoor) *OutDoor = INDEX_NONE;
    // Test the middle of the carriage's path, where a rider stands clear of rails by the edge. For a separate door
    // without collision, its placement gives the obstruction. The lift's own gate and landing doors travel with it.
    const FSCLift* Lift = Lifts.IsValidIndex(LiftIndex) ? Lifts[LiftIndex].Get() : nullptr;
    if (Lift && From == INDEX_NONE && Lift->State == ESCLiftState::Moving) From = Lift->FromStop;
    const USceneComponent* Anchor = Lift ? Lift->Anchor.Get() : nullptr;
    const USceneComponent* Carriage = Lift ? Lift->CarriageAnchor.Get() : nullptr;
    const USceneComponent* Container = Anchor ? Anchor->GetAttachParent() : nullptr;
    if (!Carriage || !Container || !GetWorld() || !Lift->Stops.IsValidIndex(From) || !Lift->Stops.IsValidIndex(To)) return FSCLiftHost::ELeg::Clear;
    const FTransform Frame = GetActorTransform();
    const FVector At = Lift->LocalAt(Lift->State == ESCLiftState::Moving && From == Lift->TargetStop ? Lift->LegEndPosition() : Lift->S);
    auto ToVehicle = [&](const FVector& Delta) { return Frame.InverseTransformVector(Container->GetComponentTransform().TransformVector(Delta)); };
    const FBox Box = CarriageBox(Frame, Carriage);
    if (!Box.IsValid) return FSCLiftHost::ELeg::Clear;
    const FBox Local = Box.ShiftBy(ToVehicle(At - Lift->LocalAt(Lift->S)));
    const FBox Here = Local;
    const FVector Leg = ToVehicle(Lift->Stops[To].Local - At);
    const FBox Path = Here + Local.ShiftBy(Leg);
    FBox HereMiddle = FBox::BuildAABB(Local.GetCenter(), Local.GetExtent() * FVector(0.5, 0.5, 1.0));
    HereMiddle.Max.Z = FMath::Min(HereMiddle.Max.Z, HereMiddle.Min.Z + RiddenHeightCm);
    const FBox PathMiddle = HereMiddle + HereMiddle.ShiftBy(Leg);
    auto Meets = [&Frame](const UPrimitiveComponent* Part, const FBox& Bounds, const FBox& Box) {
        if (!Bounds.Intersect(Box)) return false;
        const FVector Centre = Frame.TransformPosition(Box.GetCenter());
        const FQuat Rotation = Frame.GetRotation();
        const FCollisionShape Shape = FCollisionShape::MakeBox(FVector3f(Box.GetExtent() * Frame.GetScale3D().GetAbs()));
        // Imported skinned collision is one primitive body. A stock skeletal rig queries its individual bodies.
        const auto* Skin = Cast<USCRigComponent>(Part);
        return Skin && Skin->HasCollisionBody() ? Skin->UPrimitiveComponent::OverlapComponent(Centre, Rotation, Shape)
                                               : Part->OverlapComponent(Centre, Rotation, Shape);
    };
    TMap<const USCRigComponent*, int32> DoorsPerRig;
    for (const FSCDoorInteraction& D : Doors)
        if (D.Rig) ++DoorsPerRig.FindOrAdd(D.Rig.Get());
    FSCLiftHost::ELeg Result = FSCLiftHost::ELeg::Clear;
    for (int32 Door = 0; Door < Doors.Num(); ++Door)
    {
        const FSCDoorInteraction& D = Doors[Door];
        const USCRigComponent* Rig = D.Rig;
        if (!Rig || IsLiftDriven(Rig) || LiftCarrying(Rig) == LiftIndex) continue;
        if (DoorsOpenedByPress && DoorsOpenedByPress->Contains(OrderedDoor(Door))) continue;
        // A preview loop cannot clear the path by itself. A one-shot or a pending open can still finish.
        const bool bPlaying = IsDoorPlaying(Door, /*bOnceOnly=*/true);
        const bool bMoving = bPlaying || IsDoorGrantPending(Door);
        if (!bMoving && IsDoorStateKnown(Door) && IsDoorOpen(Door)) continue;
        const bool bSharedRig = DoorsPerRig.FindRef(Rig) > 1 ||
            (ClipCatalog && ClipCatalog->RootMesh && ClipCatalog->RootMesh == Rig->GetSkeletalMeshAsset());
        const auto OwnsBone = [&](FName Bone) {
            return !Bone.IsNone() && !D.Joint.IsNone() && (Bone == D.Joint || Rig->BoneIsChildOf(Bone, D.Joint));
        };
        bool bHasCollision = false;
        auto BlocksLeg = [&](const UPrimitiveComponent* Part) {
            if (!Part || !Part->IsRegistered() || !Part->IsQueryCollisionEnabled() || Part->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block) return false;
            bHasCollision = true;
            const FBox Bounds = Part->Bounds.GetBox().InverseTransformBy(Frame);
            return Meets(Part, Bounds, PathMiddle) && !Meets(Part, Bounds, HereMiddle);
        };
        // A shared rig can supply the whole skin only when every influence belongs to the leaf. Its individually
        // attached colliders have a known owner even when the skin mixes the hull and several doors.
        const TArray<int32>& SkinBones = Rig->GetSkinBones();
        const bool bOwnsSkin = !bSharedRig || (!SkinBones.IsEmpty() && !SkinBones.ContainsByPredicate([&](int32 Bone) { return !OwnsBone(Rig->GetBoneName(Bone)); }));
        const bool bOwnsRigBody = Rig->HasCollisionBody() ? bOwnsSkin : !bSharedRig && Rig->GetPhysicsAsset();
        bool bBlocked = bOwnsRigBody && BlocksLeg(Rig);
        if (!bBlocked)
        {
            TArray<USceneComponent*> Parts;
            Rig->GetChildrenComponents(true, Parts);
            bBlocked = Parts.ContainsByPredicate([&](const USceneComponent* Part) {
                const USceneComponent* Attachment = Part;
                for (const USceneComponent* Parent = Part->GetAttachParent(); Parent; Parent = Parent->GetAttachParent())
                {
                    if (Parent == Rig)
                    {
                        if (bSharedRig && !OwnsBone(Rig->GetSocketBoneName(Attachment->GetAttachSocketName()))) return false;
                        return BlocksLeg(Cast<UPrimitiveComponent>(Part));
                    }
                    if (Parent->IsA<USCRigComponent>()) break;
                    Attachment = Parent;
                }
                return false;
            });
        }
        const FVector Origin = Frame.InverseTransformPosition(Rig->GetComponentLocation());
        if (!bBlocked && (bSharedRig || bHasCollision || !Path.IsInside(Origin) || Here.IsInside(Origin))) continue;
        // Moving, or its fenced open still waiting for the grant (WP-N5b: the gateway's open is a door write): waited for.
        if (OutDoor) *OutDoor = Door;
        const FSCDoorInteraction& State = Doors[Door];
        const bool bClosing = bPlaying && !State.CloseTag.IsNone() && FragmentTargets.FindRef({State.Rig.Get(), State.Fragment}) == State.CloseTag;
        if (bMoving && !(DoorsOpenedByPress && bClosing))
        {
            Result = FSCLiftHost::ELeg::Wait;
            OutBy = Rig->OwnerEntity;
            continue;
        }
        OutBy = FString::Printf(TEXT("%s door=%d (%s) at %s"), *Rig->OwnerEntity, Door, bClosing ? TEXT("closing") : TEXT("closed"), *Origin.ToCompactString());
        return FSCLiftHost::ELeg::Blocked;
    }
    return Result;
}
const FSCLiftPoint* ASCVehicle::FindLiftPoint(FVector Eye, FVector Direction, float Reach, const AActor* Player, const AActor* PlayerBody,
                                            TArray<FSCPointInteraction>* OutOffers) const
{
    if (OutOffers) OutOffers->Reset();
    if (LiftPoints.IsEmpty() || !GetWorld()) return nullptr;
    const FTransform Frame = GetActorTransform();
    auto WithinRadius = [&](const FSCLiftPoint& P) { return FVector::DistSquared(Eye, Frame.TransformPosition(P.Local)) <= FMath::Square(double(P.RadiusCm)); };
    if (!LiftPoints.ContainsByPredicate(WithinRadius)) return nullptr;
    const bool bInside = IsInsideLightArea(Eye);
    if (bInside && !LiftPoints.ContainsByPredicate([](const FSCLiftPoint& P) { return P.Panel.bPortSwitch; })) return nullptr;
    const FVector View = Direction.GetSafeNormal();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCLiftPoint), true, Player);
    if (PlayerBody) Params.AddIgnoredActor(PlayerBody);
    // The doors a press at the point opens, and the lifts it calls.
    auto Reaches = [&](int32 Interior, const TArray<FSCInteractionNetwork::FDelivery>& Deliveries, const USceneComponent* Part) {
        const int32 Carriage = LiftCarrying(Part);
        for (const FSCInteractionNetwork::FDelivery& D : Deliveries)
        {
            const FSCInteractionNetwork::FEndpoint* T = Interactions.Find(Interior, D.Target);
            if (!T) continue;
            if (Carriage != INDEX_NONE && ((T->Lift == Carriage && FSCInteractionNetwork::CallOf(D.TargetSlot) != INDEX_NONE) ||
                (T->LiftOfNode == Carriage && FSCInteractionNetwork::CallOf(D.TargetSlot, T->Stop) != INDEX_NONE))) return true;
            bool bOpen = false, bToggle = false;
            if (!T->DoorRig.IsValid() || !FSCInteractionNetwork::DoorVerb(D.TargetSlot, bOpen, bToggle)) continue;
            TOptional<FDoorSnapshot> Snapshot;
            if (bToggle && !ResolveLinkedDoorToggle(DoorForRig(T->DoorRig.Get()), !IsLiftDriven(T->DoorRig.Get()), bOpen, Snapshot)) continue;
            if (!bOpen) continue;
            for (const USceneComponent* C = Part; C; C = C->GetAttachParent())
                if (C == T->DoorRig.Get()) return true;
        }
        return false;
    };
    // Whoever stands on a carriage has its floor buttons.
    FHitResult Under;
    const bool bRiding = GetWorld()->LineTraceSingleByChannel(Under, Eye, Eye - GetActorUpVector() * RiddenHeightCm, ECC_Pawn, Params)
        && LiftCarrying(Under.GetComponent()) != INDEX_NONE;
    // The points lie in the hull's opening, often a little inside the closed door: the way to one leads through the door that
    // its press opens and the lift it calls, and through nothing else, before or behind them.
    auto Hidden = [&](int32 Interior, const USceneComponent* Anchor, const FVector& World, const TArray<FSCInteractionNetwork::FDelivery>& Deliveries) {
        FCollisionQueryParams Way = Params;
        for (FHitResult Hit; GetWorld()->LineTraceSingleByChannel(Hit, Eye, World, ECC_Visibility, Way);)
        {
            UPrimitiveComponent* Part = Hit.GetComponent();
            if (!Part) return true;
            if (Part != Anchor && !(Anchor && Part->IsAttachedTo(Anchor)) && !Reaches(Interior, Deliveries, Part)) return true;
            Way.AddIgnoredComponent(Part);
        }
        return false;
    };
    auto AcrossClosedGateway = [&](const FSCLiftPoint& Point, const TArray<FSCInteractionNetwork::FDelivery>& Deliveries) {
        for (const auto& D : Deliveries)
        {
            const auto* T = Interactions.Find(Point.Panel.Interior, D.Target);
            if (!T) continue;
            const bool bCarriage = Lifts.IsValidIndex(T->Lift);
            const int32 Index = bCarriage ? T->Lift : T->LiftOfNode;
            const int32 Stop = FSCInteractionNetwork::CallOf(D.TargetSlot, bCarriage ? INDEX_NONE : T->Stop);
            if (!Lifts.IsValidIndex(Index) || !Lifts[Index]->Stops.IsValidIndex(Stop)) continue;
            const FSCLift& Lift = *Lifts[Index];
            const USceneComponent* Carriage = Lift.CarriageAnchor.Get();
            const USceneComponent* Container = Lift.Anchor.IsValid() ? Lift.Anchor->GetAttachParent() : nullptr;
            if (!Carriage || !Container || Lift.GatewayDoors.IsEmpty()) continue;
            const FTransform& ContainerFrame = Container->GetComponentTransform();
            const FVector CarriageLocal = Lift.LocalAt(Lift.S);
            const auto StopAt = [&](int32 I) {
                return Carriage->GetComponentLocation() +
                    ContainerFrame.TransformVector(Lift.Stops[I].Local - CarriageLocal);
            };
            const FVector First = StopAt(0);
            const FVector Shaft = StopAt(Lift.Stops.Num() - 1) - First;
            const double Length = Shaft.Size();
            const FVector Axis = Shaft.GetSafeNormal();
            const double EyeAlong = FVector::DotProduct(Eye - First, Axis);
            if (EyeAlong <= 0 || EyeAlong >= Length) continue;
            const FVector Landing = StopAt(Stop);
            const FVector End = Eye + Axis * FVector::DotProduct(Landing - Eye, Axis);
            // A room need not cover the shaft. The side with fewer stops is outside, and the lower side wins a tie.
            for (const FSCLiftDoor& Gate : Lift.GatewayDoors)
            {
                const USCRigComponent* Rig = Gate.Rig.Get();
                if (!Rig || IsRigOpen(Rig)) continue;
                TArray<USceneComponent*> Parts;
                Rig->GetChildrenComponents(true, Parts);
                Parts.Add(Gate.Rig.Get());
                for (USceneComponent* Part : Parts)
                    if (auto* Solid = Cast<UPrimitiveComponent>(Part); Solid && Solid->IsCollisionEnabled() &&
                        Solid->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block)
                    {
                        FHitResult Hit;
                        if (!Solid->LineTraceComponent(Hit, Eye, End, Params)) continue;
                        const double GateAlong = FVector::DotProduct(Solid->Bounds.Origin - First, Axis);
                        int32 Before = 0, After = 0;
                        for (int32 I = 0; I < Lift.Stops.Num(); ++I)
                        {
                            const double Along = FVector::DotProduct(StopAt(I) - First, Axis);
                            Before += Along < GateAlong;
                            After += Along > GateAlong;
                        }
                        const bool bOutsideBefore = Before < After ||
                            (Before == After && FVector::DotProduct(Axis, Container->GetUpVector()) >= 0);
                        if (bOutsideBefore ? EyeAlong > GateAlong : EyeAlong < GateAlong) return true;
                    }
            }
        }
        return false;
    };
    const FSCLiftPoint* Best = nullptr;
    TArray<FSCPointInteraction> BestOffers;
    double BestAim = -2;
    for (const FSCLiftPoint& Point : LiftPoints)
    {
        if ((bInside || bRiding) && !Point.Panel.bPortSwitch) continue;
        if (!WithinRadius(Point)) continue;
        const FVector World = Frame.TransformPosition(Point.Local);
        const double Aim = FVector::DotProduct(View, (World - Eye).GetSafeNormal());
        if (Aim <= BestAim || (Point.ViewAngleLimit > 0 && Point.ViewAngleLimit < 180 && Aim < FMath::Cos(FMath::DegreesToRadians(Point.ViewAngleLimit / 2)))) continue;
        TArray<FSCPointInteraction> Offers = LiftPanelOffers(Point.Panel);
        const USceneComponent* Housing = nullptr;
        for (const auto& [Anchor, Panel] : LiftPanels)
            if (Panel.Interior == Point.Panel.Interior && Panel.EntityId == Point.Panel.EntityId)
            {
                Housing = Anchor.Get();
                break;
            }
        Offers.RemoveAll([&](const FSCPointInteraction& Choice) {
            const auto Deliveries = Interactions.Route(Point.Panel.Interior, Point.Panel.EntityId, Choice.Name);
            return Hidden(Point.Panel.Interior, Housing, World, Deliveries) || (!Point.Panel.bPortSwitch && AcrossClosedGateway(Point, Deliveries));
        });
        if (Offers.IsEmpty()) continue;
        Best = &Point;
        BestAim = Aim;
        BestOffers = MoveTemp(Offers);
    }
    if (!Best) return nullptr;
    // Its radius takes in half the underside of a ship: what the crosshair is on comes first.
    FSCInteractionPick Pick;
    const int32 Door = FindInteraction(Eye, Direction, Reach, Player, &Pick);
    if (Pick.Via == TEXT("panel")) return nullptr;
    if (Pick.Via == TEXT("rig") && Doors.IsValidIndex(Door) && !BestOffers.ContainsByPredicate([&](const FSCPointInteraction& Choice) {
        return Reaches(Best->Panel.Interior, Interactions.Route(Best->Panel.Interior, Best->Panel.EntityId, Choice.Name), Doors[Door].Rig);
    })) return nullptr;
    if (OutOffers) *OutOffers = MoveTemp(BestOffers);
    return Best;
}
int32 ASCVehicle::LiftCarrying(const USceneComponent* C) const
{
    for (; C; C = C->GetAttachParent())
        if (C->ComponentHasTag(LiftTag))
            for (int32 I = 0; I < Lifts.Num(); ++I)
                if (Lifts[I]->Anchor.Get() == C) return I;
    return INDEX_NONE;
}
int32 ASCVehicle::LiftRiddenBy(const FVector& Bottom, const UPrimitiveComponent* Base, double FootReach) const
{
    // The carriage's members are carried with it (its own physics grid, `grid_geometry`, which the viewer does not load). A
    // rider stands on the carriage: its movement base is part of the carriage, or one of the carriage's own colliders lies
    // under its feet within FootReach (a capsule on a ledge 1 cm above the carriage's floor, the C2 hold's slab, is on it;
    // one on a landing beside the shaft, or anywhere the carriage only passes under, is not).
    const FTransform Frame = GetActorTransform();
    const FVector A = Frame.InverseTransformPosition(Bottom);
    for (int32 I = 0; I < Lifts.Num(); ++I)
    {
        const FSCLift& Lift = *Lifts[I];
        const USceneComponent* Carriage = Lift.CarriageAnchor.Get();
        if (Lift.State != ESCLiftState::Moving || !Carriage) continue;
        if (Base && LiftCarrying(Base) == I) return I;
        const FBox Box = CarriageBox(Frame, Carriage);
        if (!Box.IsValid || A.X < Box.Min.X || A.X > Box.Max.X || A.Y < Box.Min.Y || A.Y > Box.Max.Y) continue;
        TArray<USceneComponent*> Parts;
        Carriage->GetChildrenComponents(true, Parts);
        FCollisionQueryParams Params(SCENE_QUERY_STAT(SCLiftRider), true);
        for (const USceneComponent* Part : Parts)
        {
            FHitResult Hit;
            auto* P = const_cast<UPrimitiveComponent*>(Cast<UPrimitiveComponent>(Part));
            if (P && P->IsCollisionEnabled() && P->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block &&
                P->LineTraceComponent(Hit, Bottom + FVector(0, 0, 5), Bottom - FVector(0, 0, FootReach), Params))
                return I;
        }
    }
    return INDEX_NONE;
}
const TArray<TWeakObjectPtr<UPrimitiveComponent>>& ASCVehicle::LiftPathObstacles(int32 LiftIndex)
{
    static const TArray<TWeakObjectPtr<UPrimitiveComponent>> None;
    const FSCLift* Lift = Lifts.IsValidIndex(LiftIndex) ? Lifts[LiftIndex].Get() : nullptr;
    const USceneComponent* Carriage = Lift ? Lift->CarriageAnchor.Get() : nullptr;
    const USceneComponent* Anchor = Lift ? Lift->Anchor.Get() : nullptr;
    const USceneComponent* Container = Anchor ? Anchor->GetAttachParent() : nullptr;
    if (!Carriage || !Container || !GetWorld() || Lift->State != ESCLiftState::Moving) return None;
    FLiftPath& Path = LiftPaths.FindOrAdd(LiftIndex);
    if (Path.Clock == Lift->LegStartedAt && Path.To == Lift->TargetStop) return Path.Obstacles;
    Path = FLiftPath();
    Path.From = Lift->FromStop;
    Path.To = Lift->TargetStop;
    Path.Clock = Lift->LegStartedAt;
    // The leg's swept box: the carriage's colliders where it stands and where the leg ends (vehicle frame), less a skin of
    // a centimetre so the surface a leg ends on (the ground it rests on) is not "passed through".
    const FTransform Frame = GetActorTransform();
    const FBox Here = CarriageBox(Frame, Carriage);
    if (!Here.IsValid) return Path.Obstacles;
    const FVector Leg = Frame.InverseTransformVector(Container->GetComponentTransform().TransformVector(Lift->LocalAt(Lift->LegEndPosition()) - Lift->LocalAt(Lift->S)));
    const FBox Swept = (Here + Here.ShiftBy(Leg)).ExpandBy(-1.0);
    TArray<FOverlapResult> Overlaps;
    FCollisionObjectQueryParams Objects;
    Objects.AddObjectTypesToQuery(ECC_WorldStatic);
    Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    GetWorld()->OverlapMultiByObjectType(Overlaps, Frame.TransformPosition(Swept.GetCenter()), Frame.GetRotation(), Objects,
                                         FCollisionShape::MakeBox(FVector3f(Swept.GetExtent() * Frame.GetScale3D().GetAbs())),
                                         FCollisionQueryParams(SCENE_QUERY_STAT(SCLiftPath), false));
    TArray<FString> Names;
    for (const FOverlapResult& O : Overlaps)
    {
        UPrimitiveComponent* C = O.GetComponent();
        const AActor* Holder = C ? C->GetOwner() : nullptr;
        if (!C || (Holder && Holder->IsA<APawn>()) || C->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block || LiftCarrying(C) == LiftIndex) continue;
        // The lift's own doors keep a rider in. A door of the hull that the leg check let the carriage pass (open, with an edge
        // of its leaf still in the shaft as the Corsair's belly door has, or closed beside the path's middle) is passed too.
        bool bOwnDoor = false;
        for (const USceneComponent* P = C; P && !bOwnDoor; P = P->GetAttachParent()) bOwnDoor = IsLiftDriven(Cast<USCRigComponent>(P));
        if (bOwnDoor || Path.Obstacles.Contains(C)) continue;
        Path.Obstacles.Add(C);
        Names.Add(C->ComponentTags.IsEmpty() ? C->GetName() : FPaths::GetBaseFilename(C->ComponentTags[0].ToString()));
    }
    UE_LOGF(LogSCLiftLinks, Display, "LIFT_PATH lift=%d from=%d to=%d obstacles=%d passed=%ls", LiftIndex, Path.From, Path.To, Path.Obstacles.Num(),
           Names.IsEmpty() ? TEXT("-") : *FString::Join(Names, TEXT(",")));
    return Path.Obstacles;
}
bool SCVehicleLifts::GroundContact(const ASCVehicle* V, int32 LiftIndex, int32 To, double& OutTravel, FString& OutBy)
{
    // WP-P5 ground stop: the box of the carriage's colliders swept from where it stands toward stop To. The first blocking
    // surface it meets on the way down (what the player stands on: the hangar pad, terrain, cargo) ends the leg; the vehicle
    // itself (hull, gear, the carriage) and pawns (the riders) are not ground, nor is anything the box already overlaps where
    // it stands. Hits are taken in order along the sweep, and only those that face the motion (a wall the box grazes does not).
    const FSCLift* Lift = V && V->Lifts.IsValidIndex(LiftIndex) ? V->Lifts[LiftIndex].Get() : nullptr;
    const USceneComponent* Anchor = Lift ? Lift->Anchor.Get() : nullptr;
    const USceneComponent* Carriage = Lift ? Lift->CarriageAnchor.Get() : nullptr;
    const USceneComponent* Container = Anchor ? Anchor->GetAttachParent() : nullptr;
    UWorld* World = V ? V->GetWorld() : nullptr;
    if (!Carriage || !Container || !World || !Lift->Stops.IsValidIndex(To)) return false;
    const FTransform Frame = V->GetActorTransform();
    const FBox Local = CarriageBox(Frame, Carriage);
    if (!Local.IsValid) return false;
    const FVector Leg = Container->GetComponentTransform().TransformVector(Lift->Stops[To].Local - Lift->LocalAt(Lift->S));
    const double Length = Leg.Size();
    if (Length < 1.0 || Leg.Z >= 0) return false; // the ground is under the carriage: only a leg downward can meet it
    const FVector Dir = Leg / Length;
    const FVector Start = Frame.TransformPosition(Local.GetCenter());
    const FCollisionShape Box = FCollisionShape::MakeBox(FVector3f(Local.GetExtent() * Frame.GetScale3D().GetAbs()));
    FCollisionObjectQueryParams Objects;
    Objects.AddObjectTypesToQuery(ECC_WorldStatic);
    Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(SCLiftGround), false, V);
    TArray<FHitResult> Hits;
    World->SweepMultiByObjectType(Hits, Start, Start + Leg, Frame.GetRotation(), Objects, Box, Params);
    Hits.Sort([](const FHitResult& A, const FHitResult& B) { return A.Time < B.Time; });
    for (const FHitResult& H : Hits)
    {
        const UPrimitiveComponent* C = H.GetComponent();
        const AActor* A = H.GetActor();
        if (!C || H.bStartPenetrating || A == V || (A && (A->IsA<APawn>() || A->IsAttachedTo(V))) ||
            C->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block || FVector::DotProduct(H.Normal, Dir) > -0.1)
            continue;
        OutTravel = H.Time * Length / 100.0;
        const double Bottom = Frame.InverseTransformPosition(Start + Leg * H.Time).Z - Local.GetExtent().Z;
        OutBy = FString::Printf(TEXT("%s/%s (%s) carriage_bottom_z_cm=%.1f"), A ? *A->GetName() : TEXT("-"), *C->GetName(),
                                C->IsA<UStaticMeshComponent>() && Cast<UStaticMeshComponent>(C)->GetStaticMesh()
                                    ? *Cast<UStaticMeshComponent>(C)->GetStaticMesh()->GetName()
                                    : *C->GetClass()->GetName(),
                                Bottom);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------- assembly
void SCVehicleLifts::BindLift(ASCVehicle* V, FSCLift& Lift)
{
    TWeakObjectPtr<ASCVehicle> Weak = V;
    Lift.Host.PlayDoor = [Weak](USCRigComponent* Rig, bool bOpen, float Speed) { return Weak.IsValid() && Weak->PlayDoorRig(Rig, bOpen, Speed); };
    Lift.Host.IsDoorOpen = [Weak](const USCRigComponent* Rig) { return Weak.IsValid() && Weak->IsRigOpen(Rig); };
    Lift.Host.IsDoorKnown = [Weak](const USCRigComponent* Rig) {
        if (!Weak.IsValid()) return true;
        const int32 Door = Weak->DoorForRig(Rig);
        return Door == INDEX_NONE || Weak->IsDoorStateKnown(Door);
    };
    // A door whose fenced write is still waiting for its grant counts as moving (WP-N5b).
    Lift.Host.IsDoorMoving = [Weak, LiftId = Lift.Id](const USCRigComponent* Rig) {
        if (!Weak.IsValid()) return false;
        const int32 Door = Weak->DoorForRig(Rig);
        const bool bOpening = Weak->Lifts.IsValidIndex(LiftId) && Weak->Lifts[LiftId]->State == ESCLiftState::Opening;
        return Weak->IsDoorPlaying(Door, false, bOpening) || Weak->IsDoorGrantPending(Door);
    };
    const int32 LinkInterior = Lift.Interior;
    const int32 LiftId = Lift.Id;
    Lift.Host.Emit = [Weak, LinkInterior, LiftId](const FString& Entity, FName Interaction) {
        if (!Weak.IsValid()) return;
        TGuardValue<int32> Emitting(Weak->EmittingLift, LiftId); // the lift's own consequence, not a press
        Weak->SendInteractionIn(LinkInterior, Entity, Interaction);
    };
    Lift.Host.RedeliverDoors = [Weak, LinkInterior, LiftId](const FString& Source, FName Interaction) {
        return Weak.IsValid() ? Weak->RedeliverDoorLinks(LinkInterior, Source, Interaction, LiftId) : 0;
    };
    Lift.Host.SweepLeg = [Weak, LiftId](int32 From, int32 To, FString& By) {
        return Weak.IsValid() ? Weak->SweepLiftLeg(LiftId, From, To, By) : FSCLiftHost::ELeg::Clear;
    };
    Lift.Host.GroundContact = [Weak, LiftId](int32 To, double& Travel, FString& By) {
        return Weak.IsValid() && SCVehicleLifts::GroundContact(Weak.Get(), LiftId, To, Travel, By);
    };
    // WP-A1: the carriage class's sound effects follow the lift's events: each phase fires the trigger effects of the
    // same tag name (Start, RampUp, FullSpeed, RampDown, Stop, PowerUp, PowerDown), and the state tag InTransit is
    // held from Start to Stop (the brief's mapping of FSCLift's events onto the game's elevator tags).
    Lift.OnPhase.AddLambda([Weak, LinkInterior, Carriage = Lift.EntityId](FName Phase) {
        USCAudioSubsystem* Audio = Weak.IsValid() ? USCAudioSubsystem::Get(Weak.Get()) : nullptr;
        if (!Audio) return;
        Audio->FireEntityTag(Weak.Get(), LinkInterior, Carriage, Phase.ToString());
        if (Phase == TEXT("Start")) Audio->SetEntityTag(Weak.Get(), LinkInterior, Carriage, TEXT("InTransit"), true);
        else if (Phase == TEXT("Stop")) Audio->SetEntityTag(Weak.Get(), LinkInterior, Carriage, TEXT("InTransit"), false);
    });
}
bool ASCVehicle::LiftsAtRest() const
{
    if (!Playback.IsEmpty()) return false; // a clip moving any door (a lift's doors move by clips of any origin)
    for (const TSharedPtr<FSCLift>& Lift : Lifts)
        if (Lift && !Lift->IsIdle()) return false;
    return true;
}
void ASCVehicle::SaveLifts()
{
    // Only lifts at rest are saved consistently (their doors' clips are not saved): otherwise none is, and the load drops
    // their controls (the prep step refuses such a vehicle; another level save keeps the vehicle's lifts out of it).
    SavedLifts.Reset();
    bLiftsOmitted = false;
    if (Lifts.IsEmpty()) return;
    if (!LiftsAtRest())
    {
        bLiftsOmitted = true;
        UE_LOGF(LogSCLiftLinks, Warning, "LIFT_SAVE skipped: the vehicle is not at rest (a lift moving, or a clip playing); its lifts are not saved");
        return;
    }
    for (const TSharedPtr<FSCLift>& Lift : Lifts)
        if (Lift) SavedLifts.Add(Lift->Save());
}
int32 ASCVehicle::RestoreLifts()
{
    if (!Lifts.IsEmpty()) return 0;
    if (bLiftsOmitted)
    {
        // Saved without its lifts: no controller answers their panels and stops, so those are not offered.
        for (auto It = LiftPanels.CreateIterator(); It; ++It)
            if (!It.Value().bPortSwitch) It.RemoveCurrent();
        LiftPoints.RemoveAll([](const FSCLiftPoint& Point) { return !Point.Panel.bPortSwitch; });
        for (FSCInteractionInterior& Interior : Interactions.Interiors)
            for (auto& [Id, Endpoint] : Interior.Entities)
                Endpoint.Lift = Endpoint.LiftOfNode = Endpoint.Stop = INDEX_NONE;
        UE_LOGF(LogSCLiftLinks, Warning, "LIFT_RESTORE none: the level was saved with its lifts left out");
        return 0;
    }
    for (const FSCSavedLift& Saved : SavedLifts)
    {
        TSharedPtr<FSCLift> Lift = MakeShared<FSCLift>();
        Lift->Restore(Saved);
        Lift->Id = Lifts.Num(); // the network's carriage and stop entries index Lifts
        SCVehicleLifts::BindLift(this, *Lift);
        Lifts.Add(MoveTemp(Lift));
    }
    if (!Lifts.IsEmpty())
        UE_LOGF(LogSCLiftLinks, Display, "LIFT_RESTORE lifts=%d panels=%d points=%d driven_doors=%d", Lifts.Num(), LiftPanels.Num(), LiftPoints.Num(),
               LiftDrivenRigs.Num());
    return Lifts.Num();
}
TSet<FString> SCVehicleLifts::CarriageIds(const FSCInterior& Interior)
{
    TSet<FString> Out;
    for (const FSCLiftRecord& Lift : Interior.Lifts) Out.Add(Lift.EntityId);
    return Out;
}

void SCVehicleLifts::BuildInteriorLifts(ASCVehicle* V, int32 InteriorIndex, const FSCInterior& Interior, USceneComponent* Container, bool bHelper,
                                        const TMap<FString, FSCLiftBuildPart>& Parts)
{
    if (!V || !Container) return;
    // The network: every entity's links, and which entities are doors.
    for (const FSCSceneInstance& P : Interior.Placements)
    {
        if (P.EntityId.IsEmpty()) continue;
        FSCInteractionNetwork::FEndpoint& E = V->Interactions.At(InteriorIndex, P.EntityId);
        E.Links = P.InteractionLinks;
        E.Name = P.SocEntityName;
        if (const FSCLiftBuildPart* Part = Parts.Find(P.EntityId); Part && Part->Rig && P.Door.bValid)
        {
            E.DoorRig = Part->Rig;
            E.DoorSpeed = P.Door.AnimationSpeed;
        }
    }
    for (const FSCInteriorEntity& Entity : Interior.Entities)
    {
        FSCInteractionNetwork::FEndpoint& E = V->Interactions.At(InteriorIndex, Entity.EntityId);
        E.Links = Entity.InteractionLinks;
        E.Name = Entity.EntityName;
        // A door without a mesh is what it passes on: a lift shaft's door (collision proxies only) opens a door of the hull
        // (the Corsair's belly and roof, the Reclaimer's cargo door), so it stands for that one.
        for (const FSCItemPortLink& L : Entity.ItemPortLinks)
        {
            bool bOpen, bToggle;
            if (!Entity.IsDoor() || E.DoorRig.IsValid() || !FSCInteractionNetwork::DoorVerb(L.TargetSlot, bOpen, bToggle) || !bOpen) continue;
            E.DoorRig = V->PortRigs.FindRef(L.TargetPort);
            E.DoorSpeed = 0.f; // the hull door's own
            UE_LOGF(LogSCLiftLinks, Display, "LIFT_SHAFT_DOOR entity=%ls (%ls) port=%ls door=%ls", *Entity.EntityId, *Entity.EntityName, *L.TargetPort,
                   E.DoorRig.IsValid() ? *E.DoorRig->OwnerEntity : TEXT("- (no door there)"));
        }
    }
    // Bind authored item-port links to the placed door rigs. Their synthetic endpoints cannot collide with SOC entity GUIDs.
    auto BindPorts = [&](const FString& Id, const TArray<FSCItemPortLink>& Links) {
        TSet<FName> BoundSlots;
        for (const FSCItemPortLink& L : Links)
        {
            bool bOpen, bToggle;
            USCRigComponent* Rig = V->PortRigs.FindRef(L.TargetPort).Get();
            if (!Rig || L.SourceSlot.IsNone() || !FSCInteractionNetwork::DoorVerb(L.TargetSlot, bOpen, bToggle)) continue;

            const FString TargetId = FString(PortEndpointPrefix) + L.TargetPort;
            FSCInteractionNetwork::FEndpoint& Target = V->Interactions.At(InteriorIndex, TargetId);
            Target.DoorRig = Rig;
            Target.DoorSpeed = 0.f;
            Target.Name = Rig->OwnerEntity;
            FSCInteractionNetwork::FEndpoint& Source = V->Interactions.At(InteriorIndex, Id);
            if (!Source.Links.ContainsByPredicate([&](const FSCInteractionLink& Existing) {
                if (Existing.SourceSlot != L.SourceSlot) return false;
                const FSCInteractionNetwork::FEndpoint* End = V->Interactions.Find(InteriorIndex, Existing.TargetEntityId);
                bool bExistingOpen, bExistingToggle;
                return End && End->DoorRig.Get() == Rig &&
                    FSCInteractionNetwork::DoorVerb(Existing.TargetSlot, bExistingOpen, bExistingToggle) &&
                    bExistingToggle == bToggle && (bToggle || bExistingOpen == bOpen);
            }))
                Source.Links.Add({L.SourceSlot, TargetId, L.TargetSlot});
            Source.bForwardsPortLinks = true;
            BoundSlots.Add(L.SourceSlot);
        }
        return BoundSlots;
    };
    auto PortSwitch = [&](const FString& Id, const FString& Label) {
        ASCVehicle::FLiftPanel Panel;
        Panel.EntityId = Id;
        Panel.Interior = InteriorIndex;
        Panel.Label = Label;
        Panel.bPortSwitch = true;
        return Panel;
    };
    auto HasChoices = [](const TArray<FSCInteractionPoint>& Points) {
        return Points.ContainsByPredicate([](const FSCInteractionPoint& Point) { return !Point.Interactions.IsEmpty(); });
    };
    for (const FSCSceneInstance& P : Interior.Placements)
    {
        if (P.EntityId.IsEmpty() || P.Door.bValid || P.ItemPortLinks.IsEmpty()) continue;
        const FSCLiftBuildPart* Part = Parts.Find(P.EntityId);
        const TSet<FName> Slots = BindPorts(P.EntityId, P.ItemPortLinks);
        if (Slots.IsEmpty() && HasChoices(P.InteractionPoints) && !(Part && V->DoorControls.Contains(Part->Anchor)))
            UE_LOGF(LogSCLiftLinks, Warning, "SWITCH_PORT source=%ls (%ls): no usable item-port links", *P.EntityId, *P.SocEntityName);
        if (!Part || !Part->Anchor || V->DoorControls.Contains(Part->Anchor)) continue;
        ASCVehicle::FLiftPanel Panel = PortSwitch(P.EntityId, P.SocEntityName);
        for (const FSCInteractionPoint& Point : P.InteractionPoints)
            for (const FSCPointInteraction& Choice : Point.Interactions)
                if (Slots.Contains(Choice.Name) && !Panel.Choices.ContainsByPredicate([&](const FSCPointInteraction& C) { return C.Name == Choice.Name; }))
                    Panel.Choices.Add(Choice);
        if (!Panel.Choices.IsEmpty()) V->LiftPanels.Add(Part->Anchor, MoveTemp(Panel));
    }
    auto HelperPlace = [&](const FSCInteractionPoint& Point, const FMatrix& Entity) {
        return Container->GetComponentTransform().TransformPosition(
            FSCMeshes::InstanceTransform(Point.HelperTransform * Entity, FMatrix::Identity, bHelper, FSCMeshes::InCryFrame(TEXT("cryengine_z_up"), bHelper)).GetOrigin());
    };
    for (const FSCInteriorEntity& Entity : Interior.Entities)
    {
        if (Entity.IsDoor() || Entity.ItemPortLinks.IsEmpty()) continue;
        const TSet<FName> Slots = BindPorts(Entity.EntityId, Entity.ItemPortLinks);
        if (Slots.IsEmpty())
        {
            if (HasChoices(Entity.InteractionPoints))
                UE_LOGF(LogSCLiftLinks, Warning, "SWITCH_PORT source=%ls (%ls): no usable item-port links", *Entity.EntityId, *Entity.EntityName);
            continue;
        }
        for (const FSCInteractionPoint& Point : Entity.InteractionPoints)
        {
            if (!(Point.Radius > 0) || (!Point.bHasHelperTransform && !Point.HelperName.IsEmpty())) continue;
            FSCLiftPoint P;
            P.Panel = PortSwitch(Entity.EntityId, Entity.EntityName);
            P.Panel.Choices = Point.Interactions.FilterByPredicate([&](const FSCPointInteraction& C) { return Slots.Contains(C.Name); });
            if (P.Panel.Choices.IsEmpty()) continue;
            P.Local = V->GetActorTransform().InverseTransformPosition(HelperPlace(Point, Entity.LocalMatrix));
            P.RadiusCm = Point.Radius * 100.f;
            P.ViewAngleLimit = Point.ViewAngleLimit.Get(0.f);
            V->LiftPoints.Add(MoveTemp(P));
        }
    }

    auto PlacementOf = [&](const FString& Id) { return Interior.Placements.FindByPredicate([&](const FSCSceneInstance& P) { return P.EntityId == Id; }); };
    auto Door = [&](const FString& Id) -> TOptional<FSCLiftDoor> {
        const FSCSceneInstance* P = PlacementOf(Id);
        const FSCLiftBuildPart* Part = Parts.Find(Id);
        if (const FSCInteriorEntity* Shaft = P ? nullptr : Interior.Entities.FindByPredicate([&](const FSCInteriorEntity& E) { return E.EntityId == Id; }))
            if (const FSCInteractionNetwork::FEndpoint* E = V->Interactions.Find(InteriorIndex, Id); E && E->DoorRig.IsValid())
            {
                FSCLiftDoor D;
                D.EntityId = Id;
                D.Rig = E->DoorRig;
                D.Speed = E->DoorSpeed;
                D.ZCm = Shaft->LocalMatrix.M[3][2] * 100.0;
                return D;
            }
        if (!P || !Part || !Part->Rig || !P->Door.bValid) return {};
        if (!P->Door.bSpeedKnown || P->Door.AnimationSpeed <= 0)
            UE_LOGF(LogSCLiftLinks, Warning, "LIFT_BUILD door=%ls (%ls): no usable DoorAnimationSpeed in the data; its clips play at their own rate",
                   *Id, *P->SocEntityName);
        FSCLiftDoor D;
        D.EntityId = Id;
        D.Rig = Part->Rig;
        D.Speed = P->Door.AnimationSpeed;
        D.ZCm = P->LocalMatrix.M[3][2] * 100.0; // container frame (CryEngine z)
        return D;
    };
    TWeakObjectPtr<ASCVehicle> Weak = V;
    for (const FSCLiftRecord& Record : Interior.Lifts)
    {
        const FSCLiftBuildPart* Carriage = Parts.Find(Record.EntityId);
        if (!Carriage || !Carriage->Anchor)
        {
            UE_LOGF(LogSCLiftLinks, Warning, "LIFT_BUILD entity=%ls: the carriage was not placed; lift not operable", *Record.EntityId);
            continue;
        }
        TSharedPtr<FSCLift> Lift = MakeShared<FSCLift>();
        Lift->Id = V->Lifts.Num();
        Lift->Interior = InteriorIndex;
        // A stop's container-local metres map into the container like a placement's translation does (CryEngine local ->
        // glTF -> UE), so the carriage moves by the stops' differences in the frame its parts are placed in.
        Lift->Init(Record, [&](const FVector& Metres) {
            FMatrix M = FMatrix::Identity;
            M.M[3][0] = Metres.X; M.M[3][1] = Metres.Y; M.M[3][2] = Metres.Z;
            return FSCMeshes::InstanceTransform(M, FMatrix::Identity, bHelper, FSCMeshes::InCryFrame(TEXT("cryengine_z_up"), bHelper)).GetOrigin();
        });
        // Nodes of another kind (a way point passed at full speed, a pair of teleport nodes) are in no container of the game
        // (4.10.2): the lift would stop at one.
        for (const FSCLiftStopRecord& S : Record.Stops)
            if (S.Kind != TEXT("stop"))
                UE_LOGF(LogSCLiftLinks, Warning, "LIFT_BUILD lift=%d stop=%d: a node of kind %ls is treated as a stop", Lift->Id, S.Index, *S.Kind);
        // The moving anchor: identity under the container; the carriage and its riders keep their world transforms below it.
        USceneComponent* Anchor = NewObject<USceneComponent>(
            V, MakeUniqueObjectName(V, USceneComponent::StaticClass(), FName(*FString::Printf(TEXT("Lift_%s"), *Record.EntityId))), RF_Transient);
        V->AddInstanceComponent(Anchor);
        Anchor->SetMobility(EComponentMobility::Movable);
        Anchor->SetupAttachment(Container);
        Anchor->ComponentTags.Add(LiftTag);
        Anchor->RegisterComponent();
        Lift->Anchor = Anchor;
        Lift->AnchorBase = FVector::ZeroVector;
        Carriage->Anchor->AttachToComponent(Anchor, FAttachmentTransformRules::KeepWorldTransform);
        // Each rider hangs on what it is attached to (parent_attachment): the carriage or another rider, at the node it
        // names when that parent is a rig with such a socket, keeping its world transform (the authored placement).
        auto AttachRider = [&](USceneComponent* C, const FString& ParentId, const FString& Node) {
            const FSCLiftBuildPart* Parent = Parts.Find(ParentId);
            if (!C || !Parent || !Parent->Anchor) return false;
            if (Parent->Rig && !Node.IsEmpty() && Parent->Rig->DoesSocketExist(FName(*Node)))
                C->AttachToComponent(Parent->Rig, FAttachmentTransformRules::KeepWorldTransform, FName(*Node));
            else
                C->AttachToComponent(Parent->Anchor, FAttachmentTransformRules::KeepWorldTransform);
            return true;
        };
        int32 Moved = 1;
        for (const FString& Rider : Record.Riders)
        {
            const FSCSceneInstance* P = PlacementOf(Rider);
            const FSCLiftBuildPart* Part = Parts.Find(Rider);
            if (P && Part && AttachRider(Part->Anchor, P->Parent.ParentEntityId, P->Parent.AttachmentTarget)) ++Moved;
            if (TOptional<FSCLiftDoor> D = Door(Rider)) Lift->Gate.Add(*D);
        }
        // Lights attached to the carriage or a rider ride with it.
        TSet<FString> Carried{Record.EntityId};
        Carried.Append(Record.Riders);
        int32 LightsMoved = 0;
        TArray<USceneComponent*> ContainerChildren(Container->GetAttachChildren());
        for (USceneComponent* C : ContainerChildren)
            if (ULightComponent* Light = Cast<ULightComponent>(C))
                for (const FName& Tag : Light->ComponentTags)
                    if (FString Rides = Tag.ToString(); Rides.RemoveFromStart(FSCLights::RidesTagPrefix) && Carried.Contains(Rides))
                        LightsMoved += AttachRider(Light, Rides, FString());
        for (int32 S = 0; S < Record.Stops.Num() && S < Lift->Stops.Num(); ++S)
            for (const FString& Id : Record.Stops[S].LandingDoorIds)
                if (TOptional<FSCLiftDoor> D = Door(Id)) Lift->Stops[S].LandingDoors.Add(*D);
                else UE_LOGF(LogSCLiftLinks, Warning, "LIFT_BUILD lift=%d stop=%d landing door %ls has no placed door rig: the stop opens without it",
                            Lift->Id, S, *Id);
        // Run-time links the game builds from a stop's traversal tree reach a vehicle item port the export does not resolve
        // (Q4): reported, not delivered. The explicit links (the C2's panel and buttons to its hatch) carry the ride.
        for (const FSCLiftStopRecord& S : Record.Stops)
            if (const FSCInteriorEntity* Node = Interior.Entities.FindByPredicate([&](const FSCInteriorEntity& E) { return E.EntityId == S.NodeEntityId; }))
                for (const FSCTraversalLink& T : Node->TraversalLinks)
                    UE_LOGF(LogSCLiftLinks, Display, "LIFT_TRAVERSAL lift=%d stop=%d interaction=%ls item_port=%ls linked=%ls resolved=0 reason=item_port_not_exported",
                           Lift->Id, S.Index, *T.LocalInteraction.ToString(), *T.ItemPortName, *T.LinkedInteraction.ToString());
        // Who operates the lift: the carriage, its riders and every entity with a link to the carriage or a stop.
        TSet<FString> LiftIds{Record.EntityId};
        for (const FSCLiftStopRecord& S : Record.Stops) LiftIds.Add(S.NodeEntityId);
        TSet<FString> Operators{Record.EntityId};
        Operators.Append(Record.Riders);
        auto LinksOf = [&](const FString& Id) -> const TArray<FSCInteractionLink>* {
            const FSCInteractionNetwork::FEndpoint* E = V->Interactions.Find(InteriorIndex, Id);
            return E ? &E->Links : nullptr;
        };
        if (V->Interactions.Interiors.IsValidIndex(InteriorIndex))
            for (const auto& [Id, Endpoint] : V->Interactions.Interiors[InteriorIndex].Entities)
                if (Endpoint.Links.ContainsByPredicate([&](const FSCInteractionLink& L) { return LiftIds.Contains(L.TargetEntityId); })) Operators.Add(Id);
        // Gateway doors: doors a door verb of an operator's link drives (the C2 belly hatch), not a landing door or the gate.
        TSet<FString> Driven;
        for (const FSCLiftDoor& D : Lift->Gate) Driven.Add(D.EntityId);
        for (const FSCLiftStop& S : Lift->Stops)
            for (const FSCLiftDoor& D : S.LandingDoors) Driven.Add(D.EntityId);
        for (const FString& Op : Operators)
            if (const TArray<FSCInteractionLink>* Links = LinksOf(Op))
                for (const FSCInteractionLink& L : *Links)
                {
                    bool bOpen, bToggle;
                    if (!FSCInteractionNetwork::DoorVerb(L.TargetSlot, bOpen, bToggle) || Driven.Contains(L.TargetEntityId)) continue;
                    if (TOptional<FSCLiftDoor> D = Door(L.TargetEntityId))
                    {
                        Lift->GatewayDoors.Add(*D);
                        Driven.Add(L.TargetEntityId);
                    }
                }
        // Stop names: the display name of the interaction whose link asks the carriage for that stop.
        for (const FSCSceneInstance& P : Interior.Placements)
            for (const FSCInteractionLink& L : P.InteractionLinks)
            {
                int32 Stop, Dir;
                if (L.TargetEntityId != Record.EntityId || !FSCInteractionNetwork::StopSlot(L.TargetSlot, Stop, Dir) || Dir != 0 ||
                    !Lift->Stops.IsValidIndex(Stop))
                    continue;
                for (const FSCInteractionPoint& Point : P.InteractionPoints)
                    for (const FSCPointInteraction& I : Point.Interactions)
                        if (I.Name == L.SourceSlot && !I.DisplayName.IsEmpty()) Lift->Stops[Stop].Name = I.DisplayName;
            }
        // A place to call from, of an interaction point with a radius.
        int32 Points = 0;
        auto AddPoint = [&](const FString& EntityId, const FString& Label, const FSCInteractionPoint& Point, const TArray<FSCInteractionLink>& Links,
                            const FVector& World) {
            FSCLiftPoint P;
            P.Panel.Interior = InteriorIndex;
            P.Panel.EntityId = EntityId;
            P.Panel.Label = Label;
            P.Panel.Choices = Point.Interactions.FilterByPredicate([&](const FSCPointInteraction& I) {
                return Links.ContainsByPredicate([&](const FSCInteractionLink& L) { return L.SourceSlot == I.Name; });
            });
            if (P.Panel.Choices.IsEmpty()) return;
            P.Local = V->GetActorTransform().InverseTransformPosition(World);
            P.RadiusCm = Point.Radius * 100.f;
            P.ViewAngleLimit = Point.ViewAngleLimit.Get(0.f);
            V->LiftPoints.Add(MoveTemp(P));
            ++Points;
        };
        auto HasPoints = [&](const FString& EntityId) {
            return V->LiftPoints.ContainsByPredicate([&](const FSCLiftPoint& P) { return P.Panel.Interior == InteriorIndex && P.Panel.EntityId == EntityId; });
        };
        // Outside, on the hull: a button that calls the lift to a stop without a landing door.
        auto IsOutside = [&](const TArray<FSCInteractionLink>& Links) {
            return Lift->Stops.ContainsByPredicate([&](const FSCLiftStop& S) {
                return S.LandingDoors.IsEmpty() && Links.ContainsByPredicate([&](const FSCInteractionLink& L) { return L.TargetEntityId == S.NodeId; });
            });
        };
        // The press path: a placed panel whose links reach this lift, with the choices its interaction point offers.
        int32 Panels = 0;
        for (const FSCSceneInstance& P : Interior.Placements)
        {
            const FSCLiftBuildPart* Part = Parts.Find(P.EntityId);
            if (!Part || !Part->Anchor || P.EntityId == Record.EntityId ||
                !P.InteractionLinks.ContainsByPredicate([&](const FSCInteractionLink& L) { return LiftIds.Contains(L.TargetEntityId); }))
                continue;
            ASCVehicle::FLiftPanel Panel;
            Panel.Interior = InteriorIndex;
            Panel.EntityId = P.EntityId;
            Panel.Label = P.SocEntityName;
            for (const FSCInteractionPoint& Point : P.InteractionPoints)
                for (const FSCPointInteraction& I : Point.Interactions)
                    if (P.InteractionLinks.ContainsByPredicate([&](const FSCInteractionLink& L) { return L.SourceSlot == I.Name; })) Panel.Choices.Add(I);
            if (Panel.Choices.IsEmpty()) continue;
            if (const ASCVehicle::FLiftPanel* Switch = V->LiftPanels.Find(Part->Anchor); Switch && Switch->bPortSwitch)
            {
                Panel.bPortSwitch = true;
                for (const FSCPointInteraction& Choice : Switch->Choices)
                    if (!Panel.Choices.ContainsByPredicate([&](const FSCPointInteraction& C) { return C.Name == Choice.Name; }))
                        Panel.Choices.Add(Choice);
            }
            V->LiftPanels.Add(Part->Anchor, MoveTemp(Panel));
            ++Panels;
            // The points of an outside one are places as well: the Starlancer's mesh is a mark of 4 cm half a metre inside, and
            // the button that is drawn belongs to the hull.
            if (!IsOutside(P.InteractionLinks) || HasPoints(P.EntityId)) continue;
            for (const FSCInteractionPoint& Point : P.InteractionPoints)
                if (Point.Radius > 0)
                    AddPoint(P.EntityId, P.SocEntityName, Point, P.InteractionLinks,
                             Point.bHasHelperTransform ? HelperPlace(Point, P.LocalMatrix) : Part->Anchor->GetComponentLocation());
        }
        // A call button without a mesh has only its points: a place each, with a radius, in the ship's frame. All that ships have
        // are outside (4.10.2); one at a landing would be offered to nobody who stands there, and is reported instead.
        for (const FSCInteriorEntity& Entity : Interior.Entities)
        {
            if (Record.Riders.Contains(Entity.EntityId) ||
                !Entity.InteractionLinks.ContainsByPredicate([&](const FSCInteractionLink& L) { return LiftIds.Contains(L.TargetEntityId); }) ||
                HasPoints(Entity.EntityId))
                continue;
            if (!IsOutside(Entity.InteractionLinks))
            {
                UE_LOGF(LogSCLiftLinks, Warning, "LIFT_BUILD lift=%d button %ls (%ls) has no mesh and calls to a landing: not offered", Lift->Id,
                       *Entity.EntityId, *Entity.EntityName);
                continue;
            }
            for (const FSCInteractionPoint& Point : Entity.InteractionPoints)
                if (Point.bHasHelperTransform && Point.Radius > 0)
                    AddPoint(Entity.EntityId, Entity.EntityName, Point, Entity.InteractionLinks, HelperPlace(Point, Entity.LocalMatrix));
        }
        for (const FSCLiftDoor& D : Lift->Gate) V->LiftDrivenRigs.Add(const_cast<USCRigComponent*>(D.Rig.Get()));
        for (const FSCLiftStop& S : Lift->Stops)
            for (const FSCLiftDoor& D : S.LandingDoors) V->LiftDrivenRigs.Add(const_cast<USCRigComponent*>(D.Rig.Get()));
        V->Interactions.At(InteriorIndex, Record.EntityId).Lift = Lift->Id;
        for (const FSCLiftStop& S : Lift->Stops)
        {
            FSCInteractionNetwork::FEndpoint& E = V->Interactions.At(InteriorIndex, S.NodeId);
            E.LiftOfNode = Lift->Id;
            E.Stop = S.Index;
        }
        Lift->CarriageAnchor = Carriage->Anchor;
        SCVehicleLifts::BindLift(V, *Lift);
        UE_LOGF(LogSCLiftLinks, Display,
               "LIFT_BUILD lift=%d entity=%ls class=%ls stops=%d rest=%d riders=%d moved=%d lights=%d gate=%d gateways=%d panels=%d points=%d", Lift->Id,
               *Record.EntityId, *Record.EntityClass, Lift->Stops.Num(), Lift->RestStop, Record.Riders.Num(), Moved, LightsMoved, Lift->Gate.Num(),
               Lift->GatewayDoors.Num(), Panels, Points);
        V->Lifts.Add(MoveTemp(Lift));
    }
    if (!Interior.Lifts.IsEmpty()) V->UpdateTickEnabled();
}
